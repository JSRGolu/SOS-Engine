> [!WARNING] Archived v1 OpenGL 3.3 Legacy Baseline
> This document records measurements from the legacy **v1 OpenGL 3.3 Core** renderer (2026-12-08) and is retained for historical reference only. For current **SOS Engine v2 (Google Filament / Jolt / Recast / miniaudio)** performance numbers, see [`docs/perf/baseline-v2.md`](baseline-v2.md).

# Milestones B–E performance baseline

**Captured:** 2026-12-08  
**Hardware / Driver:** Apple M4 (`OpenGL 4.1 Metal - 91.7`)  
**Window / Drawable:** `1180x740` / `1180x740` (100% scale, VSync off, 24 measured frames after 6 warmup frames per profile)  
**Target budget:** 16.7 ms (60 FPS)

| Scene | Config | CPU med (ms) | CPU p95 (ms) | GPU Shadow (ms) | GPU Scene (ms) | GPU Post (ms) | GPU HUD (ms) | Draws | Targets (MB) |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Courtyard + Water + Probe | HDR Off | 1.98 | 3.31 | 0.04 | 0.36 | 0.04 | 0.00 | 45 | 17.0 |
| Courtyard + Water + Probe | MSAA 4x | 2.34 | 3.08 | 0.04 | 0.39 | 0.00 | 0.00 | 45 | 57.0 |
| Courtyard + Water + Probe | FXAA | 1.44 | 3.04 | 0.09 | 0.25 | 0.09 | 0.00 | 45 | 20.4 |
| Courtyard + Water + Probe | MSAA 4x + Bloom + AO | 2.60 | 3.86 | 0.04 | 0.35 | 0.49 | 0.00 | 45 | 62.0 |
| FP Triplanar Terrain | HDR + 2 Cascades | 2.45 | 4.46 | 0.33 | 1.34 | 0.03 | 0.00 | 107 | 18.3 |
| FP Triplanar Terrain | MSAA 4x + 2 Cascades + Bloom | 3.03 | 5.46 | 0.37 | 1.30 | 0.14 | 0.00 | 107 | 61.6 |
| Top-Down PBR + HUD | HDR Off | 1.83 | 3.05 | 0.08 | 1.15 | 0.02 | 0.13 | 288 | 14.3 |
| Top-Down PBR + HUD | MSAA 4x + AO | 3.04 | 4.32 | 0.08 | 1.36 | 0.17 | 0.22 | 288 | 55.9 |

## Notes

- **Courtyard + Water + Probe** runs with procedural stone/dirt/metal PBR materials, a spotlight, a local reflection probe (captured once on load), and a half-resolution planar water reflection updated every frame.
- **FP Triplanar Terrain** streams procedural chunks with world-space triplanar Grass / CliffRock / DirtRoad blending and two stabilized shadow cascades (`14` + `64` units).
- **Targets (MB)** includes the linear HDR `RenderTarget` (plus multisampled attachments for MSAA 4×), active post-processing targets (bloom / AO / FXAA), shadow cascade maps, cubemap probes, and planar reflection target.
- Every tested configuration stays well below the 16.7 ms (60 FPS) budget on Apple M4 (`1.44–3.04 ms` median CPU, `0.43–1.83 ms` total GPU).
