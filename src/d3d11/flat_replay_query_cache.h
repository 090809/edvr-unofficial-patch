#pragma once
// ABA-safe, lock-free 1024-slot pointer cache for ID3D11Asynchronous query kinds (issue #285).
// Each slot packs an 8-byte-aligned ID3D11Asynchronous* and a non-zero (Kind + 1) tag in the low 3 bits
// of a single atomic uintptr_t so concurrent eviction never tears (pointer, kind). On first miss, a tiny
// IUnknown destruction watcher is attached via ID3D11Asynchronous::SetPrivateDataInterface; D3D11 invokes
// watcher->Release() synchronously during COM teardown before the object's address can be reused, clearing
// the slot via CAS(expected, 0). Objects that refuse SetPrivateDataInterface or are not 8-byte aligned
// simply fall back to direct classification without caching.
#include "flat_replay_query_tracker.h"
#include <windows.h>
#include <d3d11.h>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace edvr {

class FlatReplayQueryKindCache {
public:
    static constexpr size_t kSlots = 1024;
    static constexpr size_t kMask = kSlots - 1;
    static constexpr uintptr_t kTagMask = 7u;

    static constexpr GUID kWatcherGuid = {
        0x7e42b91au, 0x5c3du, 0x4f0eu, {0x9au, 0x11u, 0x48u, 0x7cu, 0x20u, 0x85u, 0x3bu, 0x62u}
    };

    static size_t slotIndex(uintptr_t ptr) noexcept {
        return static_cast<size_t>((ptr * 0x9E3779B97F4A7C15ull) >> 54) & kMask;
    }

    static uintptr_t pack(ID3D11Asynchronous* async, FlatReplayQueryTracker::Kind kind) noexcept {
        const uintptr_t p = reinterpret_cast<uintptr_t>(async);
        const uintptr_t tag = static_cast<uintptr_t>(kind) + 1u;
        return (p & ~kTagMask) | (tag & kTagMask);
    }

    bool lookup(ID3D11Asynchronous* async, FlatReplayQueryTracker::Kind& out) const noexcept {
        if (!async) return false;
        const uintptr_t p = reinterpret_cast<uintptr_t>(async);
        if ((p & kTagMask) != 0u) return false;
        const uintptr_t entry = slots_[slotIndex(p)].load(std::memory_order_acquire);
        if ((entry & ~kTagMask) != p) return false;
        const uintptr_t tag = entry & kTagMask;
        if (tag == 0u || tag > 4u) return false;
        out = static_cast<FlatReplayQueryTracker::Kind>(tag - 1u);
        return true;
    }

    bool store(ID3D11Asynchronous* async, FlatReplayQueryTracker::Kind kind) noexcept {
        if (!async) return false;
        const uintptr_t p = reinterpret_cast<uintptr_t>(async);
        if ((p & kTagMask) != 0u) return false;
        const size_t idx = slotIndex(p);
        const uintptr_t packed = pack(async, kind);
        auto* watcher = new (std::nothrow) Watcher(this, idx, packed);
        if (!watcher) return false;
        const HRESULT hr = async->SetPrivateDataInterface(kWatcherGuid, watcher);
        watcher->Release();   // D3D11 now holds the sole reference if SetPrivateDataInterface succeeded
        if (FAILED(hr)) return false;
        slots_[idx].store(packed, std::memory_order_release);
        return true;
    }

    void clearSlotIf(size_t idx, uintptr_t expected) noexcept {
        if (idx >= kSlots) return;
        uintptr_t cur = expected;
        slots_[idx].compare_exchange_strong(cur, 0u, std::memory_order_acq_rel, std::memory_order_relaxed);
    }

    void resetForTest() noexcept {
        for (auto& s : slots_) s.store(0u, std::memory_order_relaxed);
    }

private:
    class Watcher final : public IUnknown {
    public:
        Watcher(FlatReplayQueryKindCache* owner, size_t idx, uintptr_t packed) noexcept
            : owner_(owner), idx_(idx), packed_(packed) {}

        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
            if (!ppv) return E_POINTER;
            if (riid == __uuidof(IUnknown)) {
                *ppv = static_cast<IUnknown*>(this);
                AddRef();
                return S_OK;
            }
            *ppv = nullptr;
            return E_NOINTERFACE;
        }
        ULONG STDMETHODCALLTYPE AddRef() override {
            return refs_.fetch_add(1u, std::memory_order_relaxed) + 1u;
        }
        ULONG STDMETHODCALLTYPE Release() override {
            const ULONG r = refs_.fetch_sub(1u, std::memory_order_acq_rel) - 1u;
            if (r == 0u) {
                if (owner_) owner_->clearSlotIf(idx_, packed_);
                delete this;
            }
            return r;
        }

    private:
        std::atomic<ULONG> refs_{1u};
        FlatReplayQueryKindCache* owner_;
        size_t idx_;
        uintptr_t packed_;
    };

    std::atomic<uintptr_t> slots_[kSlots]{};
};

}  // namespace edvr