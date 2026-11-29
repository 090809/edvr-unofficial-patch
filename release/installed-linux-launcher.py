#!/usr/bin/env python3
"""Start the packaged launcher with a host path visible to Proton."""

import fcntl
import hashlib
import os
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from linux_desktop_window import identify_window  # noqa: E402


def run_launcher(command, env, fd, exe):
    # Keep the lease if this supervisor exits. The helper retains it until Wine exits
    # and closes it on exec so wineserver and its children never inherit it.
    helper = [sys.executable, __file__, "--hold-launch-lock", str(fd), *command]
    with subprocess.Popen(helper, env=env, pass_fds=(fd,)) as process:
        identify_window(process, exe)
        return process.wait()


def hold_launch_lock(fd, command):
    try:
        with os.fdopen(fd, "a"):
            os.set_inheritable(fd, False)
            return subprocess.run(command, check=False).returncode
    except OSError as error:
        print(f"ED-UP: could not start the selected Wine/Proton runtime: {error}", file=sys.stderr)
        return 1


def main(arguments):
    package = Path(__file__).resolve().parent
    wrapper_path = package / "ed-up-launcher-linux.py"
    wrapper = runpy.run_path(str(wrapper_path))
    options = wrapper["parse_argv"](arguments)
    if options.launcher_exe is not None:
        print("ED-UP: --launcher-exe is only available for the portable launcher.", file=sys.stderr)
        return 2
    if not options.dry_run and os.geteuid() == 0:
        print("ED-UP: " + wrapper["RUN_AS_USER_MESSAGE"], file=sys.stderr)
        return 2
    # Keep a writable copy outside package storage. A package with a different
    # bundled EXE starts from its own copy.
    data = Path(os.environ.pop("EDUP_LAUNCHER_DATA_HOME", ""))
    if not data.is_absolute():
        data = Path(os.environ.get("XDG_DATA_HOME", ""))
    if not data.is_absolute():
        data = Path.home() / ".local/share"
    bundled = package / "ed-up-launcher.exe"
    digest = hashlib.sha256(bundled.read_bytes()).hexdigest()
    folder = data / "ed-up-launcher" / digest
    exe = folder / bundled.name
    backup = exe.with_name(exe.name + ".old")
    launcher_args = ["--desktop", "--managed-launcher", "--launcher-exe", str(exe), *arguments]
    if options.dry_run:
        return wrapper["main"](launcher_args)

    # Steam and Epic can be in separate prefixes. Serialize access to the
    # executable across their Windows instance locks.
    folder.mkdir(mode=0o700, parents=True, exist_ok=True)
    with (folder / "launch.lock").open("a") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return 0
        if not exe.is_file():
            if backup.is_file():
                os.replace(backup, exe)
            else:
                with tempfile.TemporaryDirectory(dir=folder) as seed:
                    staged = Path(seed) / exe.name
                    shutil.copyfile(bundled, staged)
                    os.link(staged, exe)

        def launch(command, *, env, check):
            fd = lock.fileno()
            while True:
                old_exe = exe.stat()
                result = run_launcher(command, env, fd, exe)
                if result or not backup.is_file() or not exe.is_file() or os.path.samestat(old_exe, exe.stat()):
                    return subprocess.CompletedProcess(command, result)
                # Resume in the same game and prefix even if store discovery
                # changes while the launcher is open.
                if "--updated" not in command:
                    command = [*command, "--updated"]

        return wrapper["main"](launcher_args, launch=launch)


if __name__ == "__main__":
    if len(sys.argv) >= 4 and sys.argv[1] == "--hold-launch-lock":
        sys.exit(hold_launch_lock(int(sys.argv[2]), sys.argv[3:]))
    sys.exit(main(sys.argv[1:]))
