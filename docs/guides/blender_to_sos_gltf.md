# Blender 4.x to SOS Engine glTF 2.0 Pipeline

SOS Engine v2 loads glTF 2.0 assets (`.glb` / `.gltf`) directly through Google Filament's native `gltfio` pipeline (`GltfManager`) for GPU rendering, skeletal skinning, and animation blending, while `ModelLoader::extractGltfGeometry` provides a pure headless (`SosCore`) geometry extractor for Jolt Physics colliders, Recast/Detour NavMesh baking, and Studio viewport picking.

---

## 1. Preparing the Asset in Blender 4.x

Before exporting:

1. **Units & Scale:** Work in **Metric** (`1 Blender Unit = 1 meter`).
2. **Coordinate Orientation:** Model facing **`-Y` in Blender** so that Blender's glTF exporter (`+Y Up` enabled) maps forward to **`-Z` in SOS Engine** (right-handed `+Y` up, `+X` right, `-Z` forward).
3. **Apply Object Transforms:** Select objects in **Object Mode** and press `Ctrl+A` → **All Transforms** (or *Rotation & Scale*) so root scale is `(1, 1, 1)` and mesh origins are intentional.
4. **UVs & Normals:** Ensure every renderable mesh has at least one UV map (`UVMap` → `TEXCOORD_0`), consistent outward normals (`Shift+N` in Edit Mode), and no non-manifold degenerate zero-area faces.
5. **Materials (Principled BSDF):**
   - **Base Color** → sRGB image or constant RGB (`alphaMode`: `OPAQUE`, `MASK` with threshold, or `BLEND`).
   - **Metallic / Roughness** → glTF 2.0 packs **Roughness in G** and **Metallic in B** (Filament `gltfio` reads the standard glTF 2.0 `metallicRoughnessTexture` directly).
   - **Normal Map** → Tangent-space linear normal map connected through a **Normal Map** node.
   - **Emission** → `Emission Color` + `Emission Strength` (drives HDR bloom when Filament Bloom is enabled).
6. **Skeletal Rig & Animations:**
   - Keep bone weights normalized (at most 4 bone influences per vertex; `GltfManager` sets `normalizeSkinningWeights = true`).
   - Push animation actions onto **NLA Tracks** (or export *Actions*) with clean clip names (`Idle`, `Run`, `Jump`, `Attack`).
   - **Sockets / Attachment Bones:** Name attachment bones or empties clearly (e.g., `Hand_R`, `WeaponSocket`, `Head`) so gameplay code can query their world transforms at runtime.

---

## 2. Recommended Blender 4.x glTF Exporter Settings

Open **File → Export → glTF 2.0 (.glb/.gltf)**:

| Category | Setting | Recommended Value | Notes |
|---|---|---|---|
| **Format** | Format | **glTF Binary (`.glb`)** | Single self-contained binary; avoids external URI path issues. (`.gltf` + textures in the same directory is also supported.) |
| **Include** | Selected Objects / Visible | As needed | Export only final game meshes/armatures (exclude cameras/lights/reference helpers). |
| **Transform** | `+Y Up` | **Checked** | Required for SOS Engine right-handed `+Y` up convention. |
| **Data → Mesh** | Apply Modifiers | **Checked** | Bakes non-armature modifiers cleanly. |
| | UVs / Normals / Tangents | **Checked** | Exporting Tangents ensures exact normal-map parity with Blender (MikkTSpace). |
| **Data → Material** | Materials | **Export** | Exports PBR metallic-roughness parameters and textures. |
| | Images | **Automatic** (PNG/JPEG) | `GltfManager` registers `stb` (`image/png`, `image/jpeg`) and `ktx2` (`image/ktx2`) providers. |
| **Animation** | Animation | **Checked** | Exports clip names and timelines. |
| | Animation Mode | **Actions** or **NLA Tracks** | Use **NLA Tracks** for multi-clip characters. |
| | Sampling / Always Sample | **Checked** (30 or 60 fps) | Avoids interpolation mismatches on complex IK/constraints. |
| | Skinning | **Checked** | Exports `JOINTS_0` / `WEIGHTS_0` and inverse bind matrices. |

> **Security & Size Limits:** `GltfManager` enforces a **64 MB** file cap (`ModelLoader` enforces 256 MB for headless inspection) and validates all external `.gltf` URIs with `AssetPaths::resolveWithin(modelDir, uri, true)`—any `..` traversal or path outside the model's directory is rejected.

---

## 3. Importing & Using in SOS Studio and C++20

### In SOS Studio (`SosEditor`)

1. Copy or import (`File → Import Asset...`) your `.glb` into your project's `Assets/Models/` folder.
2. Drag the model from the **Assets** panel into the **3D Viewport** (or create an entity and assign `GltfModelComponent` in the **Inspector**).
3. In the **Inspector**:
   - Set **Clip** (`activeClip`), **Playing**, **Loop**, **Speed**, and **Casts Shadow**.
   - Optionally attach a `ColliderComponent` with `Shape::ConvexHull` or `Shape::Mesh` (for static world props) — Jolt builds the physics shape directly from `ModelLoader::extractGltfGeometry(path)`.
   - Static entities with `GltfModelComponent` (`visible = true`) are also automatically included in `NavMesh::bakeFromScene(...)`.

### In C++20 Gameplay Code

```cpp
auto hero = spawn("Hero", {0.f, 0.f, -4.f});
auto &gm = hero.emplace<sos::GltfModelComponent>();
gm.path = sos::AssetPaths::pathToUtf8(assetRoot / "Assets/Models/hero.glb");
gm.activeClip = 0; // e.g., Idle
gm.playing = true;
gm.loop = true;
```

- **Template Instancing:** `GltfManager` shares a single parsed `FilamentAsset` template across all entities referencing the same canonical `.glb` path (`createInstancedAsset` + `createInstance`) and pools freed instances automatically.
- **Crossfade Animation Clips:** Call `gm.blendToClip(runClipIdx, 0.2f)` from a `Behavior`; `GltfManager::syncAndAnimate` executes Filament's `Animator::applyAnimation` + `applyCrossFade` and updates bone matrices automatically.
- **Attaching Equipment to Bone Sockets:** Query `renderer.gltfBoneWorldTransform(hero.id(), "Hand_R")` (or list available node names with `renderer.gltfBoneNames(hero.id())`) to snap weapons, shields, or muzzle emitters to animated sockets.
