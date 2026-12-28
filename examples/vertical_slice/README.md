# SOS Engine v2 — Outpost Dawn (Vertical Slice)

`examples/vertical_slice/` is a complete playable 3D vertical-slice game exercising all 15 SOS Engine v2 subsystems end-to-end:

1. **Sculpted Heightfield Terrain** (`assets/terrain/outpost.sosterrain`) with central plateau, valley, perimeter hills, 4-layer PBR splatting, and 1:1 Jolt `HeightFieldShape`.
2. **GPU-Instanced Foliage & Rocks** (`InstancedMeshComponent` + Filament `InstanceBuffer`, 152 instances placed via `TerrainAsset::sampleHeight`).
3. **Static GLB Environment Props** (`assets/models/ruins_arch.glb` with Jolt `Shape::Mesh` colliders).
4. **Rigged & Animated GLB Hero** (`assets/models/hero_rigged.glb` with `Root`, `Torso`, `Arm_R`, `Hand_R` bone socket, and `"Idle"` / `"Run"` clips).
5. **3rd-Person CharacterController & Orbit Camera** (`HeroControllerBehavior` driving `CharacterControllerComponent`, `CameraRig` orbit, and `GltfModelComponent::blendToClip`).
6. **Jolt Dynamic Physics Crates** (`assets/models/supply_crate.glb` with `Shape::ConvexHull` and `CrateImpactBehavior` `ContactInfo` callbacks).
7. **JumpPad Trigger** (`JumpPadBehavior` on `ColliderComponent::isTrigger = true`, upward launch, particle burst, spatial `.ogg` audio).
8. **AI Patrol & Line-of-Sight Perception** (`assets/nav/outpost.sosnav` Recast/Detour `NavMesh` driving `SentinelAiBehavior` (`WaypointPatrol` + `AiPerception::hasLineOfSight` + `FiniteStateMachine`) and built-in `PatrolAgent`).
9. **Raycast Interaction** (`InteractBeaconBehavior` toggling `PointLightComponent`, particle burst, score/counter, spatial chime).
10. **Spatial Ogg Vorbis Audio** (`assets/audio/jump_pad.ogg`, `beacon_chime.ogg`, `ambient_wind.ogg` decoded via miniaudio/`stb_vorbis`).
11. **Declarative HUD** (`assets/ui/hud.ui.json` loaded via `UiDocument` with live `UiBindings`).
12. **Custom C++20 Behaviors** (`src/Behaviors.hpp` & `src/Behaviors.cpp` registered with `SOS_REGISTER_BEHAVIOR_WITH_DEFAULTS`).
13. **Scene Save/Load** (`assets/Scenes/Main.sos.json` & `assets/game.sosproj.json`).
14. **Studio Play-In-Editor (PIE)** (`VerticalSliceEditor` built via `add_sos_game_editor`).
15. **Standalone Executable & C++20 CMake Export** (`VerticalSliceGame`, `VerticalSliceTests`, and `ProjectExporter` verification).

## Building

From the repository root:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DSOS_BUILD_TESTS=ON -DSOS_BUILD_EDITOR=ON -DSOS_BUILD_EXAMPLES=ON
cmake --build build -j4
```

## Running the Standalone Game

```bash
./build/examples/vertical_slice/VerticalSliceGame
# Or headless/Xvfb smoke test (90 rendered frames):
xvfb-run -a ./build/examples/vertical_slice/VerticalSliceGame --smoke-test
```

Controls: `WASD` Move | `Shift` Sprint | `Space` Jump | `RMB Drag` / `Q` / `C` / Scroll: Orbit Camera | `E` / Click: Activate Beacon | `F1`: Settings Menu.

## Opening & Playing in SOS Studio (PIE)

```bash
./build/examples/vertical_slice/VerticalSliceEditor \
  --project examples/vertical_slice/assets/game.sosproj.json \
  --open examples/vertical_slice/assets/Scenes/Main.sos.json
```

Press `F5` (or click **Play**) in SOS Studio to test all custom C++20 behaviors (`HeroController`, `JumpPad`, `InteractBeacon`, `SentinelAi`, `CrateImpact`) live inside the editor.

## Running Automated Verification

```bash
ctest --test-dir build --output-on-failure -R SosVerticalSlice
```

## Regenerating Binary Assets

All `.glb`, `.ogg`, `.sosterrain`, `.sosnav`, and `.sos.json` assets are committed to git so builds require no external tools. To regenerate from scratch:

```bash
python3 examples/vertical_slice/tools/generate_assets.py
./build/examples/vertical_slice/VerticalSliceGame --generate-scene --assets examples/vertical_slice/assets
```
