#pragma once
#include "core/Math.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
namespace sos {
/// Built-in seed-driven procedural surface patterns generated on CPU and cached on GPU.
enum class ProceduralTexture { None, Stone, DirtRoad, Grass, CliffRock, Brick, Metal, Checker };

/// Material transparency mode (Milestone 3).
enum class AlphaMode { Opaque, Mask, Blend };
/// Blending equation for AlphaMode::Blend surfaces.
enum class BlendStyle { Alpha, Additive };
/// Surface shading model for dual-range AAA PBR + Stylized Toon rendering.
enum class ShadingModel { StandardPbr, StylizedToon, Unlit };

/// CPU-side RGBA8 texture payload. Works identically for procedural textures or decoded image files.
/// Color contract: albedo & emissive maps use srgb = true; normal, height, roughness & AO use false.
struct TextureImage {
    unsigned width = 0, height = 0;
    bool srgb = true;
    bool topDown = false; // false = OpenGL bottom-up rows (default); true = top-down UI/memory rows
    std::vector<std::uint8_t> pixels; // width * height * 4 bytes, row-major RGBA8
    std::string sourcePath;           // Optional source file path (project-relative or UTF-8 path)
    bool valid() const {
        return width > 0 && height > 0 && width <= 65536u && height <= 65536u &&
               pixels.size() == std::size_t(width) * std::size_t(height) * 4;
    }
};
using TextureImagePtr = std::shared_ptr<const TextureImage>;

/// Shareable 6-channel PBR surface material. Existing scenes without a MaterialAsset continue to
/// work via MeshComponent::tint and MeshComponent::emission.
struct MaterialAsset {
    Vec3 baseColor{1, 1, 1};
    float roughness = .82f; // 0.04 = mirror smooth, 1.0 = completely matte
    float metallic = 0.f;   // 0.0 = dielectric, 1.0 = metal
    float emission = 0.f;
    Vec3 emissiveColor{1, 1, 1}; // Multiplies customEmissive (sRGB -> linear)
    float uvScale = 1.f;
    ProceduralTexture texture = ProceduralTexture::None;
    bool proceduralRelief = false; // Synthesize matching normal & height maps for procedural textures

    // Imported or custom texture maps (Milestone 2):
    TextureImagePtr customAlbedo;    // Base Color (sRGB)
    TextureImagePtr customNormal;    // Tangent-space normal map (linear RGB -> [-1, 1])
    TextureImagePtr customHeight;    // Parallax height map (linear R: 0 = recessed, 1 = raised)
    TextureImagePtr customRoughness; // Linear roughness (R) or packed MR (R = roughness, G = metallic)
    TextureImagePtr customAo;        // Material ambient occlusion (linear R)
    TextureImagePtr customEmissive;  // Emissive color map (sRGB)

    float normalStrength = 1.f;
    float heightScale = 0.f;         // Parallax depth in UV units (e.g. 0.025..0.05); 0 disables
    float aoStrength = 1.f;
    bool metallicRoughnessPacked = false; // When true, customRoughness.g scales metallic
    bool triplanar = false;          // Project texture in world space (avoids cliff stretching)
    bool planarReflection = false;   // Opt-in planar reflection surface (e.g. calm water)
    bool doubleSided = false;        // Disable back-face culling for thin/open surfaces

    // Transparency & alpha-cutout controls (Milestone 3):
    AlphaMode alphaMode = AlphaMode::Opaque;
    BlendStyle blendStyle = BlendStyle::Alpha;
    float opacity = 1.f;             // Multiplies albedoMap.a for AlphaMode::Blend
    float alphaCutoff = 0.5f;        // Discard threshold for AlphaMode::Mask (color + shadows)

    // Dual-range Filament PBR + Stylized Toon controls (v2 Phase 2):
    ShadingModel shadingModel = ShadingModel::StandardPbr;
    float clearCoat = 0.f;
    float clearCoatRoughness = 0.1f;
    float reflectance = 0.5f;
    float subsurface = 0.f;
    Vec3 subsurfaceColor{1.f, 0.4f, 0.25f};
    int toonSteps = 3;
    float toonSmoothness = 0.08f;
    Vec3 shadowTint{0.35f, 0.30f, 0.45f};
    Vec3 rimColor{1.f, 1.f, 1.f};
    float rimStrength = 0.f;
    float rimPower = 3.0f;

    std::string sourcePath;          // Optional .sosmat.json path for reusable Material Assets

    static std::shared_ptr<MaterialAsset> stone(Vec3 tint = {.78, .75, .70}) {
        auto m = std::make_shared<MaterialAsset>();
        m->baseColor = tint;
        m->roughness = .84f;
        m->texture = ProceduralTexture::Stone;
        m->proceduralRelief = true;
        m->normalStrength = .75f;
        m->triplanar = true;
        m->uvScale = .5f;
        return m;
    }
    static std::shared_ptr<MaterialAsset> dirtRoad(Vec3 tint = {.68, .58, .46}) {
        auto m = std::make_shared<MaterialAsset>();
        m->baseColor = tint;
        m->roughness = .92f;
        m->texture = ProceduralTexture::DirtRoad;
        m->proceduralRelief = true;
        m->normalStrength = .55f;
        m->triplanar = true;
        m->uvScale = .45f;
        return m;
    }
    static std::shared_ptr<MaterialAsset> grass(Vec3 tint = {.52, .68, .42}) {
        auto m = std::make_shared<MaterialAsset>();
        m->baseColor = tint;
        m->roughness = .88f;
        m->texture = ProceduralTexture::Grass;
        m->proceduralRelief = true;
        m->normalStrength = .50f;
        m->triplanar = true;
        m->uvScale = .45f;
        return m;
    }
    static std::shared_ptr<MaterialAsset> cliffRock(Vec3 tint = {.58, .55, .52}) {
        auto m = std::make_shared<MaterialAsset>();
        m->baseColor = tint;
        m->roughness = .86f;
        m->texture = ProceduralTexture::CliffRock;
        m->proceduralRelief = true;
        m->normalStrength = .85f;
        m->triplanar = true;
        m->uvScale = .35f;
        return m;
    }
    static std::shared_ptr<MaterialAsset> metal(Vec3 tint = {.84, .86, .90},
                                                float roughness = .18f) {
        auto m = std::make_shared<MaterialAsset>();
        m->baseColor = tint;
        m->roughness = roughness;
        m->metallic = 1.f;
        m->texture = ProceduralTexture::Metal;
        return m;
    }
    static std::shared_ptr<MaterialAsset> water(Vec3 tint = {.14, .34, .42}) {
        auto m = std::make_shared<MaterialAsset>();
        m->baseColor = tint;
        m->roughness = .08f;
        m->metallic = 0.f;
        m->planarReflection = true;
        return m;
    }
    static std::shared_ptr<MaterialAsset> glass(Vec3 tint = {.65, .86, .96}, float opacity = .28f,
                                                float roughness = .06f) {
        auto m = std::make_shared<MaterialAsset>();
        m->baseColor = tint;
        m->roughness = roughness;
        m->metallic = 0.f;
        m->alphaMode = AlphaMode::Blend;
        m->blendStyle = BlendStyle::Alpha;
        m->opacity = opacity;
        m->doubleSided = true;
        return m;
    }
    static std::shared_ptr<MaterialAsset> hologram(Vec3 color = {.22, .85, 1.0},
                                                   float emission = 3.2f, float opacity = .55f) {
        auto m = std::make_shared<MaterialAsset>();
        m->baseColor = color;
        m->roughness = .15f;
        m->emission = emission;
        m->alphaMode = AlphaMode::Blend;
        m->blendStyle = BlendStyle::Additive;
        m->opacity = opacity;
        m->doubleSided = true;
        return m;
    }
    static std::shared_ptr<MaterialAsset> stylizedPlastic(Vec3 tint = {.96f, .32f, .44f},
                                                          float roughness = .32f,
                                                          float clearCoat = .45f) {
        auto m = std::make_shared<MaterialAsset>();
        m->baseColor = tint;
        m->roughness = roughness;
        m->clearCoat = clearCoat;
        m->clearCoatRoughness = .08f;
        m->reflectance = .55f;
        return m;
    }
    static std::shared_ptr<MaterialAsset> toon(Vec3 tint = {.28f, .76f, .96f},
                                               Vec3 shadowTint = {.22f, .24f, .46f},
                                               int steps = 3) {
        auto m = std::make_shared<MaterialAsset>();
        m->shadingModel = ShadingModel::StylizedToon;
        m->baseColor = tint;
        m->shadowTint = shadowTint;
        m->toonSteps = steps;
        m->toonSmoothness = .08f;
        m->rimColor = {1.f, .96f, .88f};
        m->rimStrength = .45f;
        m->rimPower = 3.0f;
        m->clearCoat = .25f;
        return m;
    }
    static std::shared_ptr<MaterialAsset> carPaint(Vec3 tint = {.88f, .12f, .14f},
                                                   float roughness = .22f) {
        auto m = std::make_shared<MaterialAsset>();
        m->baseColor = tint;
        m->roughness = roughness;
        m->metallic = .65f;
        m->clearCoat = 1.0f;
        m->clearCoatRoughness = .04f;
        return m;
    }
};
using MaterialPtr = std::shared_ptr<const MaterialAsset>;
} // namespace sos
