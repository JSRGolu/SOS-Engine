> [!WARNING] Archived v1 OpenGL 3.3 Legacy Baseline
> This document records measurements from the legacy **v1 OpenGL 3.3 Core** renderer (2026-12-08) and is retained for historical reference only. For current **SOS Engine v2 (Google Filament / Jolt / Recast / miniaudio)** performance numbers, see [`docs/perf/baseline-v2.md`](baseline-v2.md).

# Milestone A performance baseline

**Captured:** 2026-12-08  
**Hardware / Driver:** Apple M4 (`OpenGL 4.1 Metal - 91.7`)  
**Window / Drawable:** `1180x740` / `1180x740` (VSync off, 12 measured frames after 4 warmup frames per scale)  
**Target budget:** 16.7 ms (60 FPS)

| Scene | Scale | Scene px | CPU med (ms) | CPU p95 (ms) | GPU Shadow (ms) | GPU Scene (ms) | GPU Present (ms) | GPU HUD (ms) | Draws | Target (MB) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Lighting Courtyard | 100% | 1180x740 | 1.64 | 2.72 | 0.10 | 0.71 | 0.00 | 0.21 | 28 | 0.00 |
| Lighting Courtyard | 85% | 1003x629 | 1.28 | 2.88 | 0.05 | 0.23 | 0.00 | 0.17 | 28 | 4.81 |
| Lighting Courtyard | 75% | 885x555 | 1.57 | 2.97 | 0.03 | 0.12 | 0.00 | 0.18 | 28 | 3.75 |
| Lighting Courtyard | 50% | 590x370 | 1.15 | 2.55 | 0.03 | 0.08 | 0.00 | 0.15 | 28 | 1.67 |
| FP Terrain Route | 100% | 1180x740 | 2.64 | 4.26 | 0.22 | 0.55 | 0.00 | 0.16 | 92 | 0.00 |
| FP Terrain Route | 85% | 1003x629 | 2.37 | 3.16 | 0.48 | 0.84 | 0.00 | 0.45 | 98 | 4.81 |
| FP Terrain Route | 75% | 885x555 | 2.37 | 2.82 | 0.46 | 0.63 | 0.00 | 0.13 | 98 | 3.75 |
| FP Terrain Route | 50% | 590x370 | 2.34 | 3.06 | 0.47 | 0.54 | 0.00 | 0.18 | 98 | 1.67 |
| Top-Down Posts + HUD | 100% | 1180x740 | 1.67 | 3.02 | 0.13 | 0.44 | 0.00 | 0.13 | 288 | 0.00 |
| Top-Down Posts + HUD | 85% | 1003x629 | 1.81 | 2.86 | 0.10 | 0.28 | 0.00 | 0.16 | 288 | 4.81 |
| Top-Down Posts + HUD | 75% | 885x555 | 1.41 | 2.36 | 0.09 | 0.22 | 0.00 | 0.15 | 288 | 3.75 |
| Top-Down Posts + HUD | 50% | 590x370 | 1.25 | 2.21 | 0.13 | 0.15 | 0.00 | 0.30 | 288 | 1.67 |

## Notes

- At **100%** scale with AA off, `GameHost` bypasses the off-screen `RenderTarget` (`Target = 0.00 MB`, `GPU Present = 0.00 ms`) and renders straight to the window framebuffer, remaining byte-identical to the pre-Milestone A lighting courtyard baseline.
- `GPU Present` reads `0.00 ms` on Apple M4 because the `glBlitFramebuffer` upscale completes below 0.005 ms at `1180x740`.
- `FP Terrain Route` draw count rises from 92 to 98 as additional terrain chunks stream in along the fixed camera path.
- `SOS Engine Core` leaves `SOS Engine Test` untouched; this baseline reflects `SOS Engine Core` only.
