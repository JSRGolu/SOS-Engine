#include "assets/AssetCache.hpp"
#include "assets/AssetPaths.hpp"
#include "assets/ModelLoader.hpp"
#include "assets/TextureLoader.hpp"
#include "audio/AudioEngine.hpp"
#include "game/GameHost.hpp"
#include "render/FrameSize.hpp"
#include "render/GltfManager.hpp"
#include "render/GraphicsSettings.hpp"
#include "scene/Components.hpp"
#include "scene/Scene.hpp"
#include <nlohmann/json.hpp>
#include <filament/Engine.h>
#include <filament/RenderableManager.h>
#include <filament/Scene.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

void check(bool ok, const char *msg) {
    if (!ok)
        throw std::runtime_error(msg);
}

struct BinBuilder {
    std::vector<std::uint8_t> data;

    struct View {
        std::size_t offset = 0;
        std::size_t length = 0;
    };

    void pad4() {
        while (data.size() % 4 != 0)
            data.push_back(0);
    }

    View appendFloats(std::initializer_list<float> vals) {
        pad4();
        const std::size_t off = data.size();
        for (float v : vals) {
            std::uint8_t bytes[4];
            std::memcpy(bytes, &v, 4);
            data.insert(data.end(), bytes, bytes + 4);
        }
        return {off, data.size() - off};
    }

    View appendU16(std::initializer_list<std::uint16_t> vals) {
        pad4();
        const std::size_t off = data.size();
        for (std::uint16_t v : vals) {
            data.push_back(std::uint8_t(v & 0xFFu));
            data.push_back(std::uint8_t((v >> 8) & 0xFFu));
        }
        return {off, data.size() - off};
    }

    View appendU8(std::initializer_list<std::uint8_t> vals) {
        pad4();
        const std::size_t off = data.size();
        data.insert(data.end(), vals.begin(), vals.end());
        return {off, data.size() - off};
    }
};

std::vector<std::uint8_t> makeGlb(const std::string &jsonStr,
                                  const std::vector<std::uint8_t> &bin) {
    std::string padded(jsonStr);
    while (padded.size() % 4 != 0)
        padded.push_back(' ');
    std::vector<std::uint8_t> binPad = bin;
    while (binPad.size() % 4 != 0)
        binPad.push_back(0);

    const std::uint32_t total =
        12u + 8u + static_cast<std::uint32_t>(padded.size()) +
        (binPad.empty() ? 0u : (8u + static_cast<std::uint32_t>(binPad.size())));
    std::vector<std::uint8_t> out;
    out.reserve(total);
    auto pushU32 = [&](std::uint32_t v) {
        out.push_back(std::uint8_t(v & 0xFFu));
        out.push_back(std::uint8_t((v >> 8) & 0xFFu));
        out.push_back(std::uint8_t((v >> 16) & 0xFFu));
        out.push_back(std::uint8_t((v >> 24) & 0xFFu));
    };
    pushU32(0x46546C67u); // "glTF"
    pushU32(2u);
    pushU32(total);
    pushU32(static_cast<std::uint32_t>(padded.size()));
    pushU32(0x4E4F534Au); // "JSON"
    out.insert(out.end(), padded.begin(), padded.end());
    if (!binPad.empty()) {
        pushU32(static_cast<std::uint32_t>(binPad.size()));
        pushU32(0x004E4942u); // "BIN\0"
        out.insert(out.end(), binPad.begin(), binPad.end());
    }
    return out;
}

std::vector<std::uint8_t> buildSkinnedTwoClipGlb() {
    BinBuilder bin;
    auto bvPos = bin.appendFloats({0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f});
    auto bvNorm = bin.appendFloats({0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f});
    auto bvJoints = bin.appendU8({0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0});
    auto bvWeights = bin.appendFloats(
        {0.5f, 0.5f, 0.f, 0.f, 0.5f, 0.5f, 0.f, 0.f, 0.5f, 0.5f, 0.f, 0.f});
    auto bvIdx = bin.appendU16({0, 1, 2});
    auto bvIbm = bin.appendFloats({
        1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f,
        1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, -1.f, 0.f, 1.f,
    });
    auto bvTime = bin.appendFloats({0.f, 1.f});
    auto bvClip0 = bin.appendFloats({0.f, 1.f, 0.f, 0.f, 2.f, 0.f});
    auto bvClip1 = bin.appendFloats({2.f, 1.f, 0.f, 4.f, 1.f, 0.f});
    bin.pad4();

    nlohmann::json j = {
        {"asset", {{"version", "2.0"}}},
        {"scene", 0},
        {"scenes", {{{"nodes", {0, 1}}}}},
        {"buffers", {{{"byteLength", bin.data.size()}}}},
        {"bufferViews",
         {
             {{"buffer", 0}, {"byteOffset", bvPos.offset}, {"byteLength", bvPos.length}},
             {{"buffer", 0}, {"byteOffset", bvNorm.offset}, {"byteLength", bvNorm.length}},
             {{"buffer", 0}, {"byteOffset", bvJoints.offset}, {"byteLength", bvJoints.length}},
             {{"buffer", 0}, {"byteOffset", bvWeights.offset}, {"byteLength", bvWeights.length}},
             {{"buffer", 0}, {"byteOffset", bvIdx.offset}, {"byteLength", bvIdx.length}},
             {{"buffer", 0}, {"byteOffset", bvIbm.offset}, {"byteLength", bvIbm.length}},
             {{"buffer", 0}, {"byteOffset", bvTime.offset}, {"byteLength", bvTime.length}},
             {{"buffer", 0}, {"byteOffset", bvClip0.offset}, {"byteLength", bvClip0.length}},
             {{"buffer", 0}, {"byteOffset", bvClip1.offset}, {"byteLength", bvClip1.length}},
         }},
        {"accessors",
         {
             {{"bufferView", 0},
              {"componentType", 5126},
              {"count", 3},
              {"type", "VEC3"},
              {"min", {0.0, 0.0, 0.0}},
              {"max", {1.0, 1.0, 0.0}}},
             {{"bufferView", 1}, {"componentType", 5126}, {"count", 3}, {"type", "VEC3"}},
             {{"bufferView", 2}, {"componentType", 5121}, {"count", 3}, {"type", "VEC4"}},
             {{"bufferView", 3}, {"componentType", 5126}, {"count", 3}, {"type", "VEC4"}},
             {{"bufferView", 4}, {"componentType", 5123}, {"count", 3}, {"type", "SCALAR"}},
             {{"bufferView", 5}, {"componentType", 5126}, {"count", 2}, {"type", "MAT4"}},
             {{"bufferView", 6},
              {"componentType", 5126},
              {"count", 2},
              {"type", "SCALAR"},
              {"min", {0.0}},
              {"max", {1.0}}},
             {{"bufferView", 7}, {"componentType", 5126}, {"count", 2}, {"type", "VEC3"}},
             {{"bufferView", 8}, {"componentType", 5126}, {"count", 2}, {"type", "VEC3"}},
         }},
        {"meshes",
         {{{"name", "SkinnedTri"},
           {"primitives",
            {{{"attributes", {{"POSITION", 0}, {"NORMAL", 1}, {"JOINTS_0", 2}, {"WEIGHTS_0", 3}}},
              {"indices", 4}}}}}}},
        {"skins", {{{"joints", {1, 2}}, {"inverseBindMatrices", 5}}}},
        {"nodes",
         {
             {{"name", "MeshNode"}, {"mesh", 0}, {"skin", 0}},
             {{"name", "RootBone"}, {"translation", {0.0, 0.0, 0.0}}, {"children", {2}}},
             {{"name", "Hand_R"}, {"translation", {0.0, 1.0, 0.0}}},
         }},
        {"animations",
         {
             {{"name", "Idle"},
              {"samplers", {{{"input", 6}, {"output", 7}, {"interpolation", "LINEAR"}}}},
              {"channels", {{{"sampler", 0}, {"target", {{"node", 2}, {"path", "translation"}}}}}}},
             {{"name", "Swing"},
              {"samplers", {{{"input", 6}, {"output", 8}, {"interpolation", "LINEAR"}}}},
              {"channels", {{{"sampler", 0}, {"target", {{"node", 2}, {"path", "translation"}}}}}}},
         }},
    };
    return makeGlb(j.dump(), bin.data);
}

std::vector<std::uint8_t> makeTgaRgba(int w, int h, const std::vector<std::array<std::uint8_t, 4>> &px) {
    std::vector<std::uint8_t> out(18 + std::size_t(w) * std::size_t(h) * 4, 0);
    out[2] = 2; // Uncompressed true-color
    out[12] = std::uint8_t(w & 0xFF);
    out[13] = std::uint8_t((w >> 8) & 0xFF);
    out[14] = std::uint8_t(h & 0xFF);
    out[15] = std::uint8_t((h >> 8) & 0xFF);
    out[16] = 32;
    out[17] = 0x28; // top-down origin
    for (std::size_t i = 0; i < px.size(); ++i) {
        out[18 + i * 4 + 0] = px[i][2]; // B
        out[18 + i * 4 + 1] = px[i][1]; // G
        out[18 + i * 4 + 2] = px[i][0]; // R
        out[18 + i * 4 + 3] = px[i][3]; // A
    }
    return out;
}

std::vector<std::uint8_t> makePng1x1(std::uint8_t r, std::uint8_t g, std::uint8_t b,
                                     std::uint8_t a) {
    auto crc32 = [](const std::uint8_t *buf, std::size_t len) -> std::uint32_t {
        std::uint32_t c = 0xFFFFFFFFu;
        for (std::size_t i = 0; i < len; ++i) {
            c ^= buf[i];
            for (int k = 0; k < 8; ++k)
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        return c ^ 0xFFFFFFFFu;
    };
    auto adler32 = [](const std::uint8_t *buf, std::size_t len) -> std::uint32_t {
        std::uint32_t s1 = 1, s2 = 0;
        for (std::size_t i = 0; i < len; ++i) {
            s1 = (s1 + buf[i]) % 65521u;
            s2 = (s2 + s1) % 65521u;
        }
        return (s2 << 16) | s1;
    };
    std::vector<std::uint8_t> out = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    auto pushBe32 = [&](std::uint32_t v) {
        out.push_back(std::uint8_t((v >> 24) & 0xFFu));
        out.push_back(std::uint8_t((v >> 16) & 0xFFu));
        out.push_back(std::uint8_t((v >> 8) & 0xFFu));
        out.push_back(std::uint8_t(v & 0xFFu));
    };
    auto pushChunk = [&](const char tag[4], const std::vector<std::uint8_t> &payload) {
        pushBe32(static_cast<std::uint32_t>(payload.size()));
        const std::size_t tagPos = out.size();
        out.insert(out.end(), tag, tag + 4);
        out.insert(out.end(), payload.begin(), payload.end());
        pushBe32(crc32(out.data() + tagPos, 4 + payload.size()));
    };
    pushChunk("IHDR", {0, 0, 0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0});
    const std::uint8_t raw[5] = {0, r, g, b, a};
    const std::uint32_t ad = adler32(raw, sizeof(raw));
    std::vector<std::uint8_t> idat = {
        0x78, 0x01, 0x01, 0x05, 0x00, 0xFA, 0xFF, raw[0], raw[1], raw[2], raw[3], raw[4],
        std::uint8_t((ad >> 24) & 0xFFu), std::uint8_t((ad >> 16) & 0xFFu),
        std::uint8_t((ad >> 8) & 0xFFu),  std::uint8_t(ad & 0xFFu),
    };
    pushChunk("IDAT", idat);
    pushChunk("IEND", {});
    return out;
}

void writeFileBytes(const std::filesystem::path &p, const std::vector<std::uint8_t> &bytes) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    check(bool(out), "Failed to open test output file");
    out.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
    check(bool(out), "Failed to write test output file");
}

void writeFileText(const std::filesystem::path &p, const std::string &text) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    check(bool(out), "Failed to open test text file");
    out.write(text.data(), std::streamsize(text.size()));
    check(bool(out), "Failed to write test text file");
}

} // namespace

int main() {
    using namespace sos;
    namespace fs = std::filesystem;

    // 1. Existing Engine link & stack-footprint checks
    static_assert(sizeof(AudioEngine) <= 4096, "AudioEngine must stay lightweight on the stack");
    AudioEngine audio(/*openDevice=*/false);
    check(!audio.isDeviceOpen(), "Headless AudioEngine must not open OS output");

    GraphicsSettings gs;
    check(std::max(gs.width, gs.height) >= 740u, "Default GraphicsSettings window size valid");
    auto frame = FrameSize::make({1280, 720}, {2560, 1440}, gs.resolvedScale(2.0));
    check(frame.contentScale == 2.0, "FrameSize computes 2x Retina content scale");
    check(frame.scene.x > 0 && frame.scene.y > 0, "FrameSize computes positive scene extents");
    GameHost host{gs};
    (void)host;

    const fs::path tmpDir = fs::temp_directory_path() / "sos_b1_dev3_tests";
    std::error_code ec;
    fs::remove_all(tmpDir, ec);
    fs::create_directories(tmpDir, ec);

    const fs::path glbPath = tmpDir / "character.glb";
    const auto glbBytes = buildSkinnedTwoClipGlb();
    writeFileBytes(glbPath, glbBytes);

    // External .gltf + .bin + external .png indexed quad translated by (5, 0, 0)
    const fs::path gltfPath = tmpDir / "quad.gltf";
    const fs::path binPath = tmpDir / "quad.bin";
    const fs::path texPath = tmpDir / "albedo.png";
    {
        writeFileBytes(texPath, makePng1x1(255, 128, 64, 255));
        BinBuilder qbin;
        auto bvP = qbin.appendFloats({0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 1.f, 0.f});
        auto bvN = qbin.appendFloats({0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f});
        auto bvUv = qbin.appendFloats({0.f, 0.f, 1.f, 0.f, 1.f, 1.f, 0.f, 1.f});
        auto bvI = qbin.appendU16({0, 1, 2, 0, 2, 3});
        qbin.pad4();
        writeFileBytes(binPath, qbin.data);

        nlohmann::json gj = {
            {"asset", {{"version", "2.0"}}},
            {"scene", 0},
            {"scenes", {{{"nodes", {0}}}}},
            {"buffers", {{{"uri", "quad.bin"}, {"byteLength", qbin.data.size()}}}},
            {"bufferViews",
             {
                 {{"buffer", 0}, {"byteOffset", bvP.offset}, {"byteLength", bvP.length}},
                 {{"buffer", 0}, {"byteOffset", bvN.offset}, {"byteLength", bvN.length}},
                 {{"buffer", 0}, {"byteOffset", bvUv.offset}, {"byteLength", bvUv.length}},
                 {{"buffer", 0}, {"byteOffset", bvI.offset}, {"byteLength", bvI.length}},
             }},
            {"accessors",
             {
                 {{"bufferView", 0},
                  {"componentType", 5126},
                  {"count", 4},
                  {"type", "VEC3"},
                  {"min", {0.0, 0.0, 0.0}},
                  {"max", {1.0, 1.0, 0.0}}},
                 {{"bufferView", 1}, {"componentType", 5126}, {"count", 4}, {"type", "VEC3"}},
                 {{"bufferView", 2}, {"componentType", 5126}, {"count", 4}, {"type", "VEC2"}},
                 {{"bufferView", 3}, {"componentType", 5123}, {"count", 6}, {"type", "SCALAR"}},
             }},
            {"images", {{{"uri", "albedo.png"}}}},
            {"textures", {{{"source", 0}}}},
            {"materials",
             {{{"pbrMetallicRoughness", {{"baseColorTexture", {{"index", 0}}}}}}}},
            {"meshes",
             {{{"name", "Quad"},
               {"primitives",
                {{{"attributes", {{"POSITION", 0}, {"NORMAL", 1}, {"TEXCOORD_0", 2}}},
                  {"indices", 3},
                  {"material", 0}}}}}}},
            {"nodes",
             {
                 {{"name", "RootOffset"}, {"translation", {5.0, 0.0, 0.0}}, {"children", {1}}},
                 {{"name", "QuadMesh"}, {"mesh", 0}},
             }},
        };
        writeFileText(gltfPath, gj.dump());
    }

    // Structurally valid glTF attempting directory traversal via external URI
    const fs::path evilGltfPath = tmpDir / "evil.gltf";
    {
        nlohmann::json ej = {
            {"asset", {{"version", "2.0"}}},
            {"scene", 0},
            {"scenes", {{{"nodes", {0}}}}},
            {"buffers", {{{"uri", "../secret.bin"}, {"byteLength", 36}}}},
            {"bufferViews", {{{"buffer", 0}, {"byteOffset", 0}, {"byteLength", 36}}}},
            {"accessors",
             {{{"bufferView", 0},
               {"componentType", 5126},
               {"count", 3},
               {"type", "VEC3"},
               {"min", {0.0, 0.0, 0.0}},
               {"max", {1.0, 1.0, 0.0}}}}},
            {"meshes", {{{"primitives", {{{"attributes", {{"POSITION", 0}}}}}}}}},
            {"nodes", {{{"name", "EvilNode"}, {"mesh", 0}}}},
        };
        writeFileText(evilGltfPath, ej.dump());
    }

    // 2. Pure-SosCore ModelLoader::extractGltfGeometry tests
    ModelLoader::clearExtractedGeometryCache();
    {
        const std::string glbStr = AssetPaths::pathToUtf8(glbPath);
        const std::string gltfStr = AssetPaths::pathToUtf8(gltfPath);
        auto gGlb = ModelLoader::extractGltfGeometry(glbStr);
        check(gGlb && gGlb->valid && gGlb->positions.size() == 3 && gGlb->indices.size() == 3,
              "extractGltfGeometry extracts indexed GLB geometry");
        check(std::abs(gGlb->boundsMin.x) < 1e-4f && std::abs(gGlb->boundsMax.x - 1.f) < 1e-4f &&
                  std::abs(gGlb->boundsMax.y - 1.f) < 1e-4f,
              "extractGltfGeometry computes accurate GLB AABB");

        auto gGltf = ModelLoader::extractGltfGeometry(gltfStr);
        check(gGltf && gGltf->valid && gGltf->positions.size() == 4 && gGltf->indices.size() == 6,
              "extractGltfGeometry loads external .gltf + .bin indexed quad");
        check(std::abs(gGltf->boundsMin.x - 5.f) < 1e-4f &&
                  std::abs(gGltf->boundsMax.x - 6.f) < 1e-4f &&
                  std::abs(gGltf->boundsMax.y - 1.f) < 1e-4f,
              "extractGltfGeometry bakes node hierarchy world transforms into vertices & AABB");

        auto gGltfCached = ModelLoader::extractGltfGeometry(gltfStr);
        check(gGltfCached.get() == gGltf.get(), "extractGltfGeometry caches extracted geometry");

        auto gMissing = ModelLoader::extractGltfGeometry(AssetPaths::pathToUtf8(tmpDir / "none.glb"));
        check(gMissing && !gMissing->valid, "extractGltfGeometry handles missing file cleanly");

        auto gEvil = ModelLoader::extractGltfGeometry(AssetPaths::pathToUtf8(evilGltfPath));
        check(gEvil && !gEvil->valid, "extractGltfGeometry rejects external URI path traversal");

        ModelLoader::clearExtractedGeometryCache();
        auto gGltfReloaded = ModelLoader::extractGltfGeometry(gltfStr);
        check(gGltfReloaded && gGltfReloaded->valid && gGltfReloaded.get() != gGltf.get(),
              "clearExtractedGeometryCache drops cached entries");
    }

    // 3. ObjLoader map_Ns roughness inversion & grayscale map_Bump -> tangent-space normal map
    {
        const fs::path shinyTga = tmpDir / "shiny.tga";
        writeFileBytes(shinyTga, makeTgaRgba(2, 2,
                                             {
                                                 {{255, 255, 255, 255}},
                                                 {{0, 0, 0, 255}},
                                                 {{255, 255, 255, 255}},
                                                 {{0, 0, 0, 255}},
                                             }));

        const fs::path bumpTga = tmpDir / "bump.tga";
        writeFileBytes(bumpTga, makeTgaRgba(4, 4,
                                            {
                                                {{0, 0, 0, 255}}, {{0, 0, 0, 255}}, {{255, 255, 255, 255}}, {{255, 255, 255, 255}},
                                                {{0, 0, 0, 255}}, {{0, 0, 0, 255}}, {{255, 255, 255, 255}}, {{255, 255, 255, 255}},
                                                {{0, 0, 0, 255}}, {{0, 0, 0, 255}}, {{255, 255, 255, 255}}, {{255, 255, 255, 255}},
                                                {{0, 0, 0, 255}}, {{0, 0, 0, 255}}, {{255, 255, 255, 255}}, {{255, 255, 255, 255}},
                                            }));

        const std::string objSrc = "usemtl Mat\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
        const std::string mtlSrc = "newmtl Mat\nmap_Ns shiny.tga\nmap_Bump -bm 1.0 bump.tga\n";
        auto objRes = ModelLoader::loadObjMemory(objSrc, mtlSrc, tmpDir);
        check(objRes.ok() && !objRes.value->subMeshes.empty() && objRes.value->subMeshes[0].material,
              "ObjLoader loads material with map_Ns and map_Bump");
        const auto &mat = *objRes.value->subMeshes[0].material;
        check(mat.customRoughness && mat.customRoughness->valid(),
              "ObjLoader map_Ns produces valid roughness texture");
        // White shininess (255) -> 0 roughness; Black shininess (0) -> 255 roughness
        check(mat.customRoughness->pixels[0] <= 2 && mat.customRoughness->pixels[4] >= 253,
              "ObjLoader map_Ns inverts shininess to roughness (1 - gloss)");

        check(mat.customNormal && mat.customNormal->valid(),
              "ObjLoader grayscale map_Bump converts to tangent-space normal map");
        bool sawTiltedNormal = false;
        for (std::size_t i = 0; i < mat.customNormal->pixels.size(); i += 4) {
            const float nx = (float(mat.customNormal->pixels[i + 0]) / 255.f) * 2.f - 1.f;
            const float ny = (float(mat.customNormal->pixels[i + 1]) / 255.f) * 2.f - 1.f;
            const float nz = (float(mat.customNormal->pixels[i + 2]) / 255.f) * 2.f - 1.f;
            const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            check(nz > 0.5f, "Converted normal map has Z > 0.5");
            check(std::abs(len - 1.f) < 0.03f, "Converted normal map has unit-length normals");
            if (std::abs(nx) > 0.2f)
                sawTiltedNormal = true;
        }
        check(sawTiltedNormal, "Sobel bump conversion produces tilted X normal at height step");
    }

    // 4. AssetCache thread-safety & bounded soft LRU retention
    {
        const fs::path obj1 = tmpDir / "m1.obj";
        const fs::path obj2 = tmpDir / "m2.obj";
        const fs::path obj3 = tmpDir / "m3.obj";
        const std::string triObj = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
        writeFileText(obj1, triObj);
        writeFileText(obj2, triObj);
        writeFileText(obj3, triObj);

        AssetCache cache;
        cache.setSoftRetentionCapacity(2);

        std::array<ModelAssetPtr, 4> concurrentRes;
        std::vector<std::thread> threads;
        for (int t = 0; t < 4; ++t) {
            threads.emplace_back([&, t]() {
                auto r = cache.model(obj1);
                if (r.ok())
                    concurrentRes[std::size_t(t)] = r.value;
            });
        }
        for (auto &th : threads)
            th.join();
        for (int t = 0; t < 4; ++t) {
            check(concurrentRes[std::size_t(t)] &&
                      concurrentRes[std::size_t(t)].get() == concurrentRes[0].get(),
                  "AssetCache concurrent loads are thread-safe and deduplicated");
        }
        concurrentRes = {};

        // Load obj2 and obj3 without keeping external shared_ptrs -> soft LRU capacity 2 keeps obj2, obj3
        check(cache.model(obj2).ok() && cache.model(obj3).ok(), "AssetCache loads obj2 and obj3");
        check(cache.softRetentionCount() == 2, "AssetCache bounds soft LRU retention count to 2");

        // obj2/obj3 remain alive in soft LRU without external references
        auto obj2Again = cache.model(obj2);
        auto obj3Again = cache.model(obj3);
        check(obj2Again.ok() && obj3Again.ok() && cache.modelEntryCount() <= 3,
              "AssetCache soft LRU retains recent assets across reloads");
        obj2Again.value.reset();
        obj3Again.value.reset();

        cache.prune();
        check(cache.softRetentionCount() == 0 && cache.modelEntryCount() == 0,
              "AssetCache::prune drops soft pins and reclaims unreferenced weak entries");
    }

    // 5. GltfManager headless Filament NOOP tests
    {
        auto *engine = filament::Engine::create(filament::Engine::Backend::NOOP);
        check(engine != nullptr, "Filament Engine(Backend::NOOP) initializes cleanly");
        auto *filScene = engine->createScene();
        check(filScene != nullptr, "Filament Scene initializes cleanly");

        GltfManager gltfMgr;
        gltfMgr.init(engine, filScene);

        struct TestScene final : Scene {
            void build() override {}
        } sc;

        // 5a. Template sharing across 5 entities using same .glb
        const std::string glbStr = AssetPaths::pathToUtf8(glbPath);
        std::vector<Entity> sharedEnts;
        for (int i = 0; i < 5; ++i) {
            auto e = sc.spawn("Char_" + std::to_string(i), {float(i) * 3.0f, 0.0f, 0.0f});
            GltfModelComponent gm;
            gm.path = glbStr;
            gm.activeClip = 0;
            gm.time = 0.0f;
            e.emplace<GltfModelComponent>(std::move(gm));
            sharedEnts.push_back(e);
        }
        sc.updateWorldTransforms();
        gltfMgr.syncAndAnimate(sc, 0.0f);

        check(gltfMgr.templateCount() == 1,
              "GltfManager shares 1 FilamentAsset template across 5 entities");
        check(gltfMgr.activeInstanceCount() == 5,
              "GltfManager allocates 5 FilamentInstances for 5 entities");

        // 5b. External .gltf + .bin loading
        auto extEnt = sc.spawn("ExtQuad", {0.f, 0.f, 0.f});
        {
            GltfModelComponent gm;
            gm.path = AssetPaths::pathToUtf8(gltfPath);
            extEnt.emplace<GltfModelComponent>(std::move(gm));
        }
        // Traversal .gltf should be rejected and negatively cached
        auto evilEnt = sc.spawn("EvilGltf");
        {
            GltfModelComponent gm;
            gm.path = AssetPaths::pathToUtf8(evilGltfPath);
            evilEnt.emplace<GltfModelComponent>(std::move(gm));
        }
        sc.updateWorldTransforms();
        gltfMgr.syncAndAnimate(sc, 0.0f);
        check(gltfMgr.templateCount() == 2 && gltfMgr.activeInstanceCount() == 6,
              "GltfManager loads external .gltf+.bin and rejects traversal URI");

        // 5c. Negative caching + invalidatePath
        const fs::path lateGlbPath = tmpDir / "late_created.glb";
        auto lateEnt = sc.spawn("LateGlb");
        {
            GltfModelComponent gm;
            gm.path = AssetPaths::pathToUtf8(lateGlbPath);
            lateEnt.emplace<GltfModelComponent>(std::move(gm));
        }
        sc.updateWorldTransforms();
        gltfMgr.syncAndAnimate(sc, 0.0f);
        check(gltfMgr.activeInstanceCount() == 6, "Missing glTF path fails cleanly");

        // Create file on disk; negative cache prevents retry until invalidatePath()
        writeFileBytes(lateGlbPath, glbBytes);
        gltfMgr.syncAndAnimate(sc, 0.0f);
        check(gltfMgr.activeInstanceCount() == 6,
              "GltfManager negative cache prevents disk retry on failed path");

        gltfMgr.invalidatePath(AssetPaths::pathToUtf8(lateGlbPath));
        gltfMgr.syncAndAnimate(sc, 0.0f);
        check(gltfMgr.activeInstanceCount() == 7 && gltfMgr.templateCount() == 3,
              "GltfManager::invalidatePath allows loading after negative cache invalidation");
        lateEnt.destroy();
        sc.tick(0.0, {});

        // 5d. animationNames() & 2-clip crossfade without const_cast UB + bone sockets
        auto anims = gltfMgr.animationNames(glbStr);
        check(anims.size() == 2 && anims[0] == "Idle" && anims[1] == "Swing",
              "GltfManager::animationNames returns all glTF clip names");

        Entity hero = sharedEnts[0]; // at (0,0,0)
        auto bNames = gltfMgr.boneNames(hero.uuid());
        check(std::find(bNames.begin(), bNames.end(), "Hand_R") != bNames.end(),
              "GltfManager::boneNames discovers named glTF bone socket");

        auto bone0 = gltfMgr.getBoneWorldTransform(hero.uuid(), "Hand_R");
        check(bone0.has_value() && std::abs(bone0->position.x) < 1e-3f &&
                  std::abs(bone0->position.y - 1.0f) < 1e-3f,
              "getBoneWorldTransform returns initial bone socket position");

        // Initiate 2-clip crossfade from Idle (X=0) to Swing (X=2..4) over 0.4s
        hero.get<GltfModelComponent>().blendToClip(1, 0.4f);
        gltfMgr.syncAndAnimate(sc, 0.2f); // alpha = 0.5
        auto boneMid = gltfMgr.getBoneWorldTransform(hero.uuid(), "Hand_R");
        check(boneMid.has_value() && boneMid->position.x > 0.2f && boneMid->position.x < 3.5f,
              "2-clip blendToClip crossfade blends bone socket transform at alpha=0.5");

        // Finish blend -> pure Swing clip
        gltfMgr.syncAndAnimate(sc, 0.25f);
        auto boneEnd = gltfMgr.getBoneWorldTransform(hero.uuid(), "Hand_R");
        check(boneEnd.has_value() && boneEnd->position.x >= 2.0f,
              "2-clip crossfade settles into target clip");

        // Move hero entity -> bone world transform follows parent transform
        hero.transform().position = {10.0f, 0.0f, 0.0f};
        sc.updateWorldTransforms();
        gltfMgr.syncAndAnimate(sc, 0.0f);
        auto boneMoved = gltfMgr.getBoneWorldTransform(hero.uuid(), "Hand_R");
        check(boneMoved.has_value() && boneMoved->position.x >= 12.0f,
              "getBoneWorldTransform incorporates owning SOS entity WorldTransform");

        // Verify distinct instances have distinct bone transforms (inst 1 stays near x=3)
        auto boneOther = gltfMgr.getBoneWorldTransform(sharedEnts[1].uuid(), "Hand_R");
        check(boneOther.has_value() && std::abs(boneOther->position.x - 3.0f) < 0.1f,
              "Instanced glTF entities animate and transform independently");

        // 5e. Renderable-to-entity picking lookup & stats
        std::uint32_t dcBefore = 0, trisBefore = 0;
        gltfMgr.accumulateStats(dcBefore, trisBefore);
        check(dcBefore >= 6 && trisBefore >= 7,
              "GltfManager::accumulateStats reports draw calls and actual triangles");

        bool foundPickedHero = false;
        const auto &rm = engine->getRenderableManager();
        filScene->forEach([&](utils::Entity filEnt) {
            if (rm.hasComponent(filEnt) &&
                gltfMgr.entityUuidForRenderable(filEnt.getId()) == hero.uuid()) {
                foundPickedHero = true;
            }
        });
        check(foundPickedHero,
              "GltfManager::entityUuidForRenderable maps Filament renderable back to SOS UUID");

        // 5f. Visibility toggling & castsShadow
        hero.get<GltfModelComponent>().visible = false;
        hero.get<GltfModelComponent>().castsShadow = false;
        gltfMgr.syncAndAnimate(sc, 0.0f);
        std::uint32_t dcHidden = 0, trisHidden = 0;
        gltfMgr.accumulateStats(dcHidden, trisHidden);
        check(dcHidden < dcBefore && trisHidden < trisBefore,
              "GltfModelComponent::visible=false removes renderables from scene");

        hero.get<GltfModelComponent>().visible = true;
        gltfMgr.syncAndAnimate(sc, 0.0f);
        std::uint32_t dcRestored = 0, trisRestored = 0;
        gltfMgr.accumulateStats(dcRestored, trisRestored);
        check(dcRestored == dcBefore && trisRestored == trisBefore,
              "GltfModelComponent::visible=true restores renderables cleanly");

        // 5g. Cleanup & template pruning
        for (auto &e : sharedEnts)
            e.destroy();
        extEnt.destroy();
        evilEnt.destroy();
        sc.tick(0.0, {});
        gltfMgr.syncAndAnimate(sc, 0.0f);
        check(gltfMgr.activeInstanceCount() == 0 && gltfMgr.templateCount() == 0,
              "Destroying all glTF entities prunes unused instances and templates");

        gltfMgr.clear();
        engine->destroy(filScene);
        filament::Engine::destroy(&engine);
    }

    fs::remove_all(tmpDir, ec);
    std::cout << "PASS Engine link, AssetPipeline, GeometryExtractor & GltfManager checks\n";
    return 0;
}
