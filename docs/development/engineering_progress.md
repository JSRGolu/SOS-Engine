# SOS Engine v2.0 (`v2-filament`) — Engineering Progress Report

- **Repository:** `JSRGolu/SOS-Engine`
- **Target Branch:** `v2-filament`
- **Baseline Commit:** `61d0761` (`Update README.md`, 2026-12-20)
- **Chief Architect / Supervisor:** Gemini Neon (Extra High)
- **Development Team:** 10 Helium Medium Developers (`dev1_core_ecs` – `dev10_qa_perf_docs`)
- **Acceptance Target:** ≥ 7.5 / 10 on all 14 parameters and ≥ 7.5 / 10 overall unweighted mean.

---

## 14-Parameter Master Scorecard

| # | Parameter | Baseline | Current | Target | Owner | Status |
|---:|---|---:|---:|---:|---|---|
| 1 | System Architecture & Modularity | 6.5 | 6.5 | 7.5+ | Dev 1, Dev 7, Dev 9 | Planned |
| 2 | Core Utilities, EnTT ECS & Scene Lifecycle | 5.0 | 5.0 | 7.5+ | Dev 1 | Planned |
| 3 | 3D Rendering, Materials & Visual Fidelity | 4.5 | 4.5 | 7.5+ | Dev 2 | Planned |
| 4 | Asset Pipeline, glTF & Animation | 4.5 | 4.5 | 7.5+ | Dev 3 | Planned |
| 5 | Physics & Character Controller (Jolt) | 5.0 | 5.0 | 7.5+ | Dev 4 | Planned |
| 6 | 3D AI Navigation & Gameplay AI (Recast) | 3.5 | 3.5 | 7.5+ | Dev 5 | Planned |
| 7 | Audio Engine & Spatial Sound (miniaudio) | 4.5 | 4.5 | 7.5+ | Dev 6 | Planned |
| 8 | Platform Layer, Windowing & Input (SDL3) | 4.5 | 4.5 | 7.5+ | Dev 6 | Planned |
| 9 | UI System & HUD (Hybrid UI v2) | 6.5 | 6.5 | 7.5+ | Dev 7, Dev 2 | Planned |
| 10 | Gameplay Scripting & Serialization | 4.0 | 4.0 | 7.5+ | Dev 8 | Planned |
| 11 | Editor IDE & Export Workflow (SOS Studio) | 3.5 | 3.5 | 7.5+ | Dev 7, Dev 9 | Planned |
| 12 | Build System, Dependencies & CI/CD | 4.0 | 4.0 | 7.5+ | Dev 9 | In Progress (Wave A0) |
| 13 | Testing, Security & Code Safety | 5.5 | 5.5 | 7.5+ | Dev 9, Dev 10, All | In Progress (Wave A0) |
| 14 | Documentation, Performance & Solo Readiness | 4.0 | 4.0 | 7.5+ | Dev 10 | Planned |
| — | **Overall Score (Unweighted Mean)** | **4.7** | **4.7** | **7.5+** | **Neon** | **Phase A Starting** |

---

## Baseline Verification Findings (Live Source & CI Audit)

All 18 P0 defects (B01–B18) from the audit report were independently verified against `v2-filament` @ `61d0761` and GitHub Actions run `50657316983`.

### Additional Root Causes Discovered Beyond Original Audit
1. **macOS & Linux Filament Archive Layout Mismatch (`cmake/Dependencies.cmake`):** Both `filament-*-mac.tgz` and `filament-*-linux.tgz` extract into a nested `filament/` directory (`filament/include`, `filament/lib`, `filament/bin`), and macOS ships libraries under `filament/lib/arm64` rather than `lib/universal`. This caused both macOS CI jobs (`156312042396`, `156312042086`) to fail at CMake Generate with `Imported target "Filament::Filament" includes non-existent path .../include`.
2. **Filament `v1.82.0` Linux GLIBC_2.43 Incompatibility & `libc++` ABI:** `filament-v1.82.0-linux.tgz`'s `matc` links against `GLIBC_2.43` (`asinf@GLIBC_2.43`, etc.), which fails on Ubuntu 24.04 (`GLIBC 2.39`). Verification across releases confirmed **`v1.81.0`** is the latest release compatible with Ubuntu 24.04 (`GLIBC_2.38`), and Filament's Linux static archives are compiled against Clang `libc++` (`std::__1`).

---

## P0 Defect Register (B01–B18)

| ID | Area | Owner | Status | Notes |
|---|---|---|---|---|
| B01 | CI / Build (Linux & macOS Configure + SFML) | Dev 9 | In Progress | Pin Filament `v1.81.0` + nested layout + arm64 + Clang/libc++ + remove SFML |
| B02 | Platform (`SdlWindow` macOS Metal + Linux Wayland/X11) | Dev 6 | Pending | Wave A1 |
| B03 | Editor / Serializer (`.sosterrain` disk write in `const serialize`) | Dev 8, Dev 7 | Pending | Wave A1 |
| B04 | Export / Build (`ProjectExporter` CMake & assets) | Dev 9 | In Progress | Wave A0 |
| B05 | Physics / Math (Euler yaw sign & hierarchy) | Dev 1, Dev 4 | Pending | Wave A1 |
| B06 | Physics (Dynamic `rb->velocity` & property sync) | Dev 4 | Pending | Wave A1 |
| B07 | Physics (`CharacterVirtual` inner body, triggers, raycasts) | Dev 4 | Pending | Wave A1 |
| B08 | Scripting / Editor (Custom C++20 behaviors in PIE) | Dev 8, Dev 7, Dev 9 | Pending | Phase B |
| B09 | Rendering / Assets (Dual glTF split-brain consolidation) | Dev 3, Dev 7 | Pending | Phase B |
| B10 | Security / UI (Slider `snprintf` format-string UB) | Dev 7 | Pending | Wave A1 |
| B11 | Security / Physics (Terrain non-square OOB, odd default, layer) | Dev 4, Dev 8 | Pending | Wave A1 |
| B12 | Editor / Physics (Inspector RigidBody Mass broken) | Dev 7 | Pending | Wave A1 |
| B13 | ECS / Scene (`TagComponent::active == false` corruption) | Dev 1, Dev 8 | Pending | Wave A1 |
| B14 | Audio (Fades/crossfades hard cut + missing `.ogg`) | Dev 6 | Pending | Wave A1 |
| B15 | AI / NavMesh (128-agent leak, glTF/colliders, serialization, `stop()`) | Dev 5, Dev 8 | Pending | Phase B |
| B16 | Rendering (Per-frame rebuilds, GPU leaks, Mesh+Light, PIE debug) | Dev 2 | Pending | Phase B |
| B17 | Input / GameHost (v2 regressions, >60 FPS jump drops, audio wipe) | Dev 6, Dev 1 | Pending | Wave A1 |
| B18 | Concurrency / Safety (`Log` & `SdlWindow` races, UBSan recover) | Dev 1, Dev 6, Dev 9 | In Progress | Wave A0/A1 |

---

## CI & Test Status
- **Baseline Run `50657316983` (`61d0761`):** Windows PASS; Linux FAIL (Configure/SFML UDev); macOS Release FAIL (Filament nested `include/`); macOS Sanitizers FAIL (Filament nested `include/`).
- **Local Ubuntu 24.04 VM:** Dev packages (`libx11-dev`, `libwayland-dev`, `libvulkan-dev`, `libgl1-mesa-dev`, `libasound2-dev`, `clang-18`, `libc++-dev`, `libc++abi-dev`, `lld`, `ninja`, `ccache`, `xvfb-run`) installed. Filament `v1.81.0` Linux `matc --version` verified (`81`).

## Recent Commits
- `61d0761` (Baseline) — Update README.md

## Next Priorities
1. Complete Wave A0 (Dev 9): Green Linux local build + headless tests + sanitizers + `ProjectExporter` fix.
2. Execute Wave A1 in parallel across Devs 1, 4, 6, 7, 8 to resolve all remaining Phase A P0 bugs.
3. Verify Phase A locally (tests + ASan/UBSan + TSan + GPU smoke) and push to `v2-filament` to verify 3-OS GitHub Actions CI.
