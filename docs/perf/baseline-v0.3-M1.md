> [!WARNING] Archived v1 OpenGL 3.3 Legacy Baseline
> This document records measurements from the legacy **v1 OpenGL 3.3 Core** renderer (2026-12-08) and is retained for historical reference only. For current **SOS Engine v2 (Google Filament / Jolt / Recast / miniaudio)** performance numbers, see [`docs/perf/baseline-v2.md`](baseline-v2.md).

# v0.3 Milestone 1 — 10× Geometry Performance Baseline

**Captured:** 2026-12-08  
**Hardware / Driver:** Apple M4 (`OpenGL 4.1 Metal - 91.7`)  
**Window / Drawable:** `1180x740` / `1180x740` (100% scale, MSAA 4×, 2 shadow cascades, VSync off, 24 measured frames after 6 warmup frames)  
**Target budget:** 16.7 ms (60 FPS)

| Scene | CPU med (ms) | CPU p95 (ms) | GPU Shadow (ms) | GPU Scene (ms) | Draws (Shadow) | Visible Inst | Culled | Tris |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 5K Regular Entities (MSAA 4×) | 3.32 | 4.08 | 0.49 | 0.84 | 7 (4 shad) | 1,649 | 3,243 | 89K |
| 5K Regular Entities (MSAA 4× + Z-PrePass) | 3.13 | 4.09 | 0.36 | 0.84 | 7 (4 shad) | 1,649 | 3,243 | 89K |
| 10K Trees = 20K Instances (MSAA 4×) | 4.19 | 6.46 | 0.90 | 2.07 | 9 (6 shad) | 5,228 | 14,773 | 1,399K |
| 200 Animated 7-Part Rigs = 1,400 Moving Entities (MSAA 4×) | 2.75 | 4.20 | 0.34 | 0.34 | 8 (4 shad) | 967 | 434 | 58K |

## Comparison vs. v0.2

- In **v0.2**, `Top-Down PBR + HUD` with **143** posts & walls required **288 draw calls** (`1.83–3.04 ms` CPU).
- In **v0.3 Milestone 1**, **5,000** regular PBR entities (~35× more objects!) collapse into **7 draw calls total** (`3` color + `4` shadow) at **3.13–3.32 ms** median CPU and **1.20–1.33 ms** total GPU.
- **20,000** instanced forest elements (`1.4M` visible triangles, `14,773` cluster-culled outside the frustum) render in **9 draw calls** at **4.19 ms** median CPU (`2.97 ms` GPU).
- **200** multi-part hierarchical walking rigs (**1,400** animated child entities with 3-level parent-child transforms + bloom) render in **8 draw calls** at **2.75 ms** median CPU (`0.68 ms` GPU).
