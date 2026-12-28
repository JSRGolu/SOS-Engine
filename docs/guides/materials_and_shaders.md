# Materials, Shaders & Rendering Pipeline

SOS Engine v2 compiles custom Filament `.mat` shader packages at build time via `matc` (`SosMaterials`) and exposes high-level C++20 material presets and texture slots through `sos::MaterialAsset` ([`MaterialAsset.hpp`](../../include/render/MaterialAsset.hpp)).

---

## 1. Built-In Shader Packages (`materials/`)

[`cmake/FilamentMaterials.cmake`](../../cmake/FilamentMaterials.cmake) compiles all 10 `.mat` files in `materials/` into `${CMAKE_BINARY_DIR}/materials/*.filamat` for OpenGL + Vulkan (Linux/Windows) or Metal + OpenGL (macOS) using `FILAMENT_MATC --platform desktop -O`:

| Shader Source | Purpose |
|---|---|
| `sos_standard_pbr.mat` | Lit metallic-roughness PBR with ClearCoat, AO, emissive, normal map, and packed MR support |
| `sos_standard_pbr_mask.mat` | Alpha-tested PBR (`AlphaMode::Mask`, casts perforated shadows) |
| `sos_standard_pbr_fade.mat` | Alpha-blended PBR (`AlphaMode::Blend`, transparent glass/holograms) |
| `sos_stylized_toon.mat` | Lit cel-shaded dual-range PBR with quantized steps, shadow tint, Fresnel rim, and ClearCoat |
| `sos_terrain_4layer.mat` | 4-layer world-space triplanar PBR terrain shader driven by RGBA8 splatmap |
| `sos_ui_sdf.mat` | Single-pass unlit SDF UI shader (bitmap glyphs, TrueType R8, images, rounded borders, soft shadows, radial arcs) |
| `sos_solid_matcap.mat` | Viewport *Solid* clay/matcap shading mode |
| `sos_wireframe.mat` | Viewport *Wireframe* line overlay |
| `sos_debug_line.mat` | Depth-tested 3D debug lines and dynamic VFX batch |
| `sos_debug_line_xray.mat` | Always-on-top X-ray gizmos and debug lines |

The CMake helper `sos_deploy_runtime_assets(<target> "${SOS_ALL_FILAMAT}")` automatically copies all `.filamat` binaries and `assets/fonts/` beside your executable after build.

---

## 2. `MaterialAsset` Parameters & Texture Color Contract

Every `MeshComponent` holds a `MaterialPtr` (`std::shared_ptr<const MaterialAsset>`). Configure mutable fields before assigning to `mc.material`:

- **Color-Space Contract (`TextureImage::srgb`):**
  - **sRGB (`srgb = true`):** `customAlbedo`, `customEmissive`
  - **Linear (`srgb = false`):** `customNormal`, `customHeight`, `customRoughness`, `customAo`
- **Packed Metallic/Roughness:** Set `metallicRoughnessPacked = true` when `customRoughness` stores Roughness in **R** and Metallic in **G** (note `GltfLoader::swizzleGltfMetallicRoughness` handles glTF's `G/B` channel layout automatically when loading through `ModelLoader`).
- **Dual-Range Shading Models:**
  - `ShadingModel::StandardPbr` — physically based `baseColor`, `metallic`, `roughness`, `reflectance`, `clearCoat`, `clearCoatRoughness`, `emission` / `emissiveColor`.
  - `ShadingModel::StylizedToon` — quantized light ramp (`toonSteps`, `toonSmoothness`), `shadowTint`, Fresnel `rimColor` / `rimStrength` / `rimPower`, plus `clearCoat`.

### Built-In Material Presets

```cpp
auto stone   = sos::MaterialAsset::stone({0.42f, 0.45f, 0.49f});
auto metal   = sos::MaterialAsset::metal({0.88f, 0.84f, 0.76f}, /*roughness=*/0.18f);
auto paint   = sos::MaterialAsset::carPaint({0.88f, 0.12f, 0.14f}, /*roughness=*/0.22f);
auto plastic = sos::MaterialAsset::stylizedPlastic({0.96f, 0.32f, 0.44f}, 0.32f, 0.45f);
auto cel     = sos::MaterialAsset::toon({0.28f, 0.76f, 0.96f}, {0.22f, 0.24f, 0.46f}, /*steps=*/3);
auto glass   = sos::MaterialAsset::glass({0.58f, 0.86f, 0.98f}, /*opacity=*/0.34f, 0.06f);
auto holo    = sos::MaterialAsset::hologram({0.22f, 0.85f, 1.0f}, /*emission=*/3.2f, 0.55f);
```

Material assets also serialize cleanly to/from `.sosmat.json` files via `SceneSerializer::saveMaterialFile` / `loadMaterialFile` and can be created, edited, and drag-dropped in SOS Studio.

---

## 3. Registering Custom Compiled `.filamat` Materials

To ship a custom Filament material compiled with `matc`:

1. Compile your `.mat` file in CMake using `sos_compile_material(MY_MAT_OUT "materials/my_fx.mat" "${CMAKE_BINARY_DIR}/materials")` from [`cmake/FilamentMaterials.cmake`](../../cmake/FilamentMaterials.cmake).
2. Read the `.filamat` bytes at startup and register them on `FilamentRenderer`:

```cpp
auto bytes = readBinaryFile(resRoot / "materials/my_fx.filamat");
if (renderer.registerCustomMaterial("my_fx", bytes.data(), bytes.size())) {
    filament::Material *mat = renderer.findCustomMaterial("my_fx");
    // Create filament::MaterialInstance* via mat->createInstance()
}
```

---

## 4. 4-Layer Triplanar Terrain Material (`sos_terrain_4layer.mat`)

`TerrainAsset` stores an RGBA8 `splats` texture (`width * height * 4`, weights normalized across the 4 channels) and 4 `TerrainLayer` definitions (`texture` or `customAlbedo`, `uvScale`, `roughness`, `tint`). `TerrainRenderer` uploads only dirty 32×32 patches and binds `splatMap`, `layer0..3`, `layerScales`, `layerRoughness`, and `layerTint0..3`. In the fragment shader:

- Weights below `0.001` skip triplanar texture fetches (`if (w.r > 0.001) ...`), avoiding unnecessary texture sampling on unpainted layers.
- World-space triplanar projection (`SAMPLE_TRIPLANAR`) eliminates UV stretching on steep cliffs without manual UV unwrapping.

---

## 5. Analytical SDF UI Shader (`sos_ui_sdf.mat`)

`FilamentHudRenderer` batches all `HudCanvas` primitives (`UiContext`, `UiDocument`, and the Studio viewport `ExternalTexture`) into a single vertex/index stream rendered by `sos_ui_sdf.mat` using `vExtra.z` (`mode`):

| Mode | Primitive |
|---|---|
| `0` | Built-in 5×8 bitmap font & UI icons |
| `1` | Smooth antialiased TrueType R8 font atlas (`Roboto-Regular.ttf` / custom `.ttf`) |
| `2` | Textured image / 9-slice / offscreen `RenderTarget` (uses `uvToRenderTargetUV` when `vExtra.w > 1.5` so Vulkan, Metal, and OpenGL orient identically) |
| `3` | Flat rect, SDF rounded rect, circle, or bilinear gradient rect with analytical anti-aliased border |
| `4` | Soft analytical SDF drop shadow |
| `5` | Analytical SDF radial progress/dial arc |
