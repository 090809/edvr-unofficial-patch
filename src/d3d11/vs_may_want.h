// The "may want" byte: one byte per vertex shader, computed once when the shader is bound (hookedVSSetShader) and stored beside its
// content hash in the binding shadow (bindingVsMayWant), so a draw reads it with one load. A set bit means the subscriber may want the
// draw and runs exactly as before; a clear bit means the subscriber's own pure predicate rejects this vertex shader with every pixel
// shader, so the call is skipped. Hash 0 (a shader EDVR never hashed) is "may want" for every subscriber.
//
// The byte holds shader-hash terms only. Every runtime term (live and failed flags, sourceFrame == frame, native on foot, scope-mark
// arming, stand-downs, target kind) is still tested per draw after a set bit, so the byte cannot go stale and needs no invalidation.
// Not in it, on purpose: engine velocity (its miss path restores the game's shaders), the temporal rigid draw (already an inline hash
// test), UI depth's eye classifier, uiLayerNoteOther, star glow, target sharp and the marker tee (per-draw resets, counters and the draw
// serial). The hologram depth pass is in it (kVsMayHoloDepth): its two first declines read the vertex shader's hash and constexpr lists only.
// That bit is built from the constexpr lists (kHoloWorldMarkers, kHoloPanel, kHoloFamiliesBuiltIn), a superset of the runtime list
// (ui_depth.cpp g_holoFamilies) at every moment, with no exclusion term, so the byte stays correct for a shader never invalidated.
#pragma once

#include <cstdint>

#include "holo_families.h"
#include "motion_vs.h"
#include "ui_layer_math.h"

namespace edvr {

enum VsMayWantBit : uint8_t {
    kVsMayScreenUi = 1,         // screenMotionUiDraw
    kVsMayScreenRecognize = 2,  // screenMotionDraw (through screenMotionRecognize)
    kVsMayWeaponMotion = 4,     // weaponMotionWants, offscreen draws
    kVsMayUiFamily = 8,         // uiLayerFamilyOf on the HDR target (kind 1) only
    kVsMayHoloDepth = 0x10,     // uiDepthHologramOnEyeDraw: the hash is a world marker, kHoloPanel or a built-in hologram family
};
constexpr uint8_t kVsMayWantAll = 0x1F;

// True when `vs` is in the constexpr lists the hologram depth pass classifies from. Hash 0 is handled by the caller (vsMayWantByte).
inline bool holoDepthVsMayWant(uint64_t vs) {
    if (vs == kHoloPanel) return true;
    for (uint64_t m : kHoloWorldMarkers) if (vs == m) return true;
    for (uint64_t f : kHoloFamiliesBuiltIn) if (vs == f) return true;
    return false;
}

inline uint8_t vsMayWantByte(uint64_t vs) {
    if (!vs) return kVsMayWantAll;
    uint8_t m = 0;
    if (screenMotionUiPairVs(vs)) m |= kVsMayScreenUi;
    if (vs == kScreenMotionRecognizePair.vs) m |= kVsMayScreenRecognize;
    if (weaponMotionFamilyHash(vs)) m |= kVsMayWeaponMotion;
    if (uiLayerFamilyHdrVsMayWant(vs)) m |= kVsMayUiFamily;
    if (holoDepthVsMayWant(vs)) m |= kVsMayHoloDepth;
    return m;
}

// True when the subscriber behind `bit` would reject this draw on the vertex shader alone.
inline bool vsMaySkip(uint8_t mayWant, uint8_t bit) { return (mayWant & bit) == 0; }

// Extra bit stored in the binding shadow's may-want byte (outside kVsMayWantAll = 0x1F so
// existing callers and hologram_depth_test's 0x1F check stay unchanged): set for any vertex
// shader that is NOT already covered by kVsMayScreenUi / kVsMayScreenRecognize /
// kVsMayUiFamily / kVsMayHoloDepth, yet is matched by any other VR eye-draw subscriber
// (particle billboards, witchspace stars, night vision, RemLok visor, optimized station sun,
// native on-foot coat pack, intro composite, FSS prepass / null-PS mesh, celestial patch,
// UI depth direct/planet/solar/ring/smoke/world-screen/GUI families, SRV turret families &
// radar writers, Galaxy Map panel C, concourse glass panes).
constexpr uint8_t kVsMayBlocksWorldBypass = 0x20;
constexpr uint8_t kVsMayWantAllWithBypass = kVsMayWantAll | kVsMayBlocksWorldBypass;  // 0x3F
// Mask tested by the DLSS-ON world-mesh bypass (Opt2a): note kVsMayWeaponMotion is omitted
// on purpose because weapon motion is offscreen-only (!rtv0Eye) and shares VS AACFDCF2 with
// rigid world meshes.
constexpr uint8_t kVsMayWorldBypassMask =
    kVsMayScreenUi | kVsMayScreenRecognize | kVsMayUiFamily | kVsMayHoloDepth | kVsMayBlocksWorldBypass;

// Vertex shaders matched by VR eye-draw subscribers outside the four eye-draw may-want bits above.
// Hash 0 is handled by vsDrawFlagsByte (returns kVsMayWantAllWithBypass).
inline bool vsBlocksWorldBypassExtra(uint64_t vs) {
    // Particle billboards + witchspace stars (particle_fix.h kBillboardVs, all 15)
    constexpr uint64_t kExtra[] = {
        // Particle transcriptions (plume, flare, explosions, witchspace stars, fireballs)
        0xEB787F983BC1F5A3ull, 0x6041FD2D3D0164E1ull, 0x9F4BBCFCD3B68BC9ull, 0xBBAD1CA808E1E292ull,
        0x9AEC596A2B036EA6ull, 0xAFBCD3ADB9092F78ull, 0x4BDE4DBF88C2BA27ull,
        // Roll-free billboard families (particle_fix.cpp kRollFreeVs)
        0x1B285CBC9F185D4Dull, 0x78F5F08D02EE38CCull, 0x1FBA99C4911D7ACFull, 0x2BF557356A28AA0Dull,
        0xDB113566B6A59C5Bull, 0x68DDDEF04D9894AFull, 0xF7A6E916F14A3B1Aull, 0xF1502353BE051A2Dull,
        // Night vision (night_vision.cpp)
        0xFCF7BD2896751D96ull,
        // RemLok on-foot visor diagnostic (remlok_fix.h kRemlokOnFootVisorVs)
        0xB553BB479B7C0B97ull,
        // Optimized station hangar sun skip (optimized_station.cpp kSunVs)
        0x7E38A6AA1269C901ull,
        // Native on-foot coat pack skip F157 (native_on_foot_f157.h kCoatPackVs)
        0x7B0DC42D383F694Cull,
        // Intro movie / splash composite (intro_curve.h kIntroCompositeVsHash)
        0xEF103A7CB4A8369Aull,
        // FSS prepass / UI depth null-PS excluded mesh (ui_depth.cpp kNullPsMesh, fss_panel.cpp kPrepassHash)
        0xB018D143700AB803ull,
        // Celestial patch motion (celestial_motion.h kCelestialPatchVs)
        0x72BDD292154158ADull,
        // UI depth direct/planet/solar/ring/smoke/world-screen/GUI families
        0x5E417E9DF2E7F9E6ull,  // kSmokeVs
        0x71DD9863DCFC0986ull,  // kPlanetSurfaceVs
        0x4D516EF05C68FFA5ull,  // kSolarSurfaceVs
        0xB12F7A618E1BDE98ull,  // kRingVs
        0x889A5279E68F0672ull,  // kWorldScreenVs
        0x666EF0C4C616F67Eull,  // kUiVsGuiVector
        0x1012E00B3CB44469ull,  // kUiVsGuiText
        0xA3E5D3FCBC1165F8ull,  // kUiVsGuiIcons
        // SRV turret HUD families not already in kVsMayUiFamily/kVsMayHoloDepth, gunner sheet, radar writers
        0x2CECEC3065EF0D4Aull,  // srv_turret family 1
        0x44DDCDEBAEA137D8ull,  // srv_turret family 3
        0x5DAD41AA66757CE3ull,  // srv_turret kGunnerSheetVs & galaxy_map kVsPanelC
        0x4EDE4BC9003BE352ull,  // srv_turret kSchematicTerrainVs
        0x5B0068AF5630F96Bull,  // srv_turret kRadarIconVs
        // Concourse glass pane family (concourse_cull_core.h kPaneFamilyVs)
        0x98397963AAEC45D3ull,
    };
    for (uint64_t h : kExtra) {
        if (vs == h) return true;
    }
    return false;
}

// Full per-VS flags byte stored in ShaderMemo and binding shadow at hookedVSSetShader.
// Preserves bits 0..4 of vsMayWantByte(vs) identically and adds bit 5 (kVsMayBlocksWorldBypass).
inline uint8_t vsDrawFlagsByte(uint64_t vs) {
    if (!vs) return kVsMayWantAllWithBypass;
    uint8_t m = vsMayWantByte(vs);
    if (vsBlocksWorldBypassExtra(vs)) m |= kVsMayBlocksWorldBypass;
    return m;
}

// True when this bound vertex shader has no eye-draw subscriber bit and is eligible for the
// DLSS-ON world-mesh bypass (subject to draw count and runtime state checks in draw_fast_path.h).
inline bool vsMayBypassWorld(uint8_t drawFlags) {
    return (drawFlags & kVsMayWorldBypassMask) == 0;
}

}  // namespace edvr
