#include "scene/SceneSerializer.hpp"
#include "ai/NavAgentComponent.hpp"
#include "assets/AssetCache.hpp"
#include "assets/AssetPaths.hpp"
#include "assets/ModelLoader.hpp"
#include "assets/TextureLoader.hpp"
#include "core/Log.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/InstancedMeshComponent.hpp"
#include "scene/JsonHelpers.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sos::SceneSerializer {
namespace {

constexpr std::uintmax_t kMaxSceneBytes = 64ull * 1024ull * 1024ull;

float sf(float v, float fb = 0.f) { return std::isfinite(v) ? v : fb; }
double sd(double v, double fb = 0.0) { return std::isfinite(v) ? v : fb; }

nlohmann::json jVec3(Vec3 v) {
    return nlohmann::json::array({sf(v.x), sf(v.y), sf(v.z)});
}

nlohmann::json jQuat(Quat q) {
    return nlohmann::json::array({sf(q.x), sf(q.y), sf(q.z), sf(q.w, 1.f)});
}

const nlohmann::json *jGet(const nlohmann::json &obj, const char *key) {
    if (!obj.is_object())
        return nullptr;
    auto it = obj.find(key);
    return it == obj.end() ? nullptr : &(*it);
}

double jDouble(const nlohmann::json &obj, const char *key, double fb = 0.0) {
    if (const auto *p = jGet(obj, key); p && p->is_number()) {
        double d = p->get<double>();
        return std::isfinite(d) ? d : fb;
    }
    return fb;
}

float jFloat(const nlohmann::json &obj, const char *key, float fb = 0.f) {
    double d = jDouble(obj, key, double(fb));
    if (!std::isfinite(d))
        return fb;
    double clamped = std::clamp(d, double(std::numeric_limits<float>::lowest()),
                                double(std::numeric_limits<float>::max()));
    return float(clamped);
}

int jInt(const nlohmann::json &obj, const char *key, int fb = 0) {
    if (const auto *p = jGet(obj, key); p && p->is_number()) {
        if (p->is_number_integer()) {
            std::int64_t v = p->get<std::int64_t>();
            return int(std::clamp<std::int64_t>(v, std::numeric_limits<int>::min(),
                                                std::numeric_limits<int>::max()));
        }
        double d = p->get<double>();
        if (!std::isfinite(d))
            return fb;
        double clamped = std::clamp(d, double(std::numeric_limits<int>::min()),
                                    double(std::numeric_limits<int>::max()));
        return int(std::llround(clamped));
    }
    return fb;
}

std::uint32_t jU32(const nlohmann::json &obj, const char *key, std::uint32_t fb = 0) {
    if (const auto *p = jGet(obj, key); p && p->is_number()) {
        if (p->is_number_unsigned()) {
            std::uint64_t v = p->get<std::uint64_t>();
            return std::uint32_t(
                std::min<std::uint64_t>(v, std::numeric_limits<std::uint32_t>::max()));
        }
        if (p->is_number_integer()) {
            std::int64_t v = p->get<std::int64_t>();
            if (v < 0)
                return 0u;
            return std::uint32_t(
                std::min<std::uint64_t>(std::uint64_t(v), std::numeric_limits<std::uint32_t>::max()));
        }
        double d = p->get<double>();
        if (!std::isfinite(d))
            return fb;
        double clamped = std::clamp(d, 0.0, double(std::numeric_limits<std::uint32_t>::max()));
        return std::uint32_t(std::llround(clamped));
    }
    return fb;
}

std::uint64_t jU64(const nlohmann::json &obj, const char *key, std::uint64_t fb = 0) {
    if (const auto *p = jGet(obj, key); p && p->is_number()) {
        if (p->is_number_unsigned())
            return p->get<std::uint64_t>();
        if (p->is_number_integer()) {
            std::int64_t v = p->get<std::int64_t>();
            return v < 0 ? fb : std::uint64_t(v);
        }
        double d = p->get<double>();
        if (!std::isfinite(d) || d < 0.0)
            return fb;
        constexpr double maxSafe = 9007199254740991.0; // 2^53 - 1
        return std::uint64_t(std::llround(std::min(d, maxSafe)));
    }
    return fb;
}

bool jBool(const nlohmann::json &obj, const char *key, bool fb = false) {
    if (const auto *p = jGet(obj, key); p && p->is_boolean())
        return p->get<bool>();
    return fb;
}

std::string jStr(const nlohmann::json &obj, const char *key, std::string fb = {}) {
    if (const auto *p = jGet(obj, key); p && p->is_string())
        return p->get<std::string>();
    return fb;
}

Vec3 jReadVec3(const nlohmann::json &obj, const char *key, Vec3 fb = {}) {
    if (const auto *p = jGet(obj, key); p && p->is_array() && p->size() >= 3) {
        if ((*p)[0].is_number() && (*p)[1].is_number() && (*p)[2].is_number()) {
            float x = (*p)[0].get<float>();
            float y = (*p)[1].get<float>();
            float z = (*p)[2].get<float>();
            if (std::isfinite(x) && std::isfinite(y) && std::isfinite(z))
                return {x, y, z};
        }
    }
    return fb;
}

std::optional<Quat> jOptQuat(const nlohmann::json &obj, const char *key) {
    if (const auto *p = jGet(obj, key); p && p->is_array() && p->size() >= 4) {
        if ((*p)[0].is_number() && (*p)[1].is_number() && (*p)[2].is_number() &&
            (*p)[3].is_number()) {
            float x = (*p)[0].get<float>();
            float y = (*p)[1].get<float>();
            float z = (*p)[2].get<float>();
            float w = (*p)[3].get<float>();
            if (std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && std::isfinite(w)) {
                Quat q{w, x, y, z};
                float len2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
                if (len2 > 1e-12f)
                    return glm::normalize(q);
            }
        }
    }
    return std::nullopt;
}

std::string toLowerAscii(std::string_view s) {
    std::string out(s);
    for (char &c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

AttenuationModel parseAttenuationModel(const nlohmann::json &asj, AttenuationModel fb) {
    if (const auto *p = jGet(asj, "attenuation")) {
        if (p->is_number()) {
            int val = jInt(asj, "attenuation", int(fb));
            return AttenuationModel(std::clamp(val, 0, int(AttenuationModel::Linear)));
        }
        if (p->is_string()) {
            std::string name = toLowerAscii(p->get<std::string>());
            if (name == "none") return AttenuationModel::None;
            if (name == "inverse") return AttenuationModel::Inverse;
            if (name == "inverseclamped" || name == "inverse_clamped")
                return AttenuationModel::InverseClamped;
            if (name == "linear") return AttenuationModel::Linear;
        }
    }
    return fb;
}

std::string pathToGenericUtf8(const std::filesystem::path &p) {
    auto u8 = p.generic_u8string();
    return std::string(reinterpret_cast<const char *>(u8.data()), u8.size());
}

std::string toRelativeAssetPath(std::string_view rawPath, std::string_view assetRoot) {
    if (rawPath.empty() || rawPath.find('\0') != std::string_view::npos)
        return {};
    std::string normalized(rawPath);
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    if (assetRoot.empty())
        return normalized;
    std::error_code ec;
    auto p = AssetPaths::utf8ToPath(normalized);
    auto r = AssetPaths::utf8ToPath(std::string(assetRoot));
    if (p.is_absolute()) {
        auto cp = std::filesystem::weakly_canonical(p, ec);
        if (ec) cp = p;
        auto cr = std::filesystem::weakly_canonical(r, ec);
        if (ec) cr = r;
        auto rel = std::filesystem::relative(cp, cr, ec);
        if (!ec && !rel.empty()) {
            std::string rs = pathToGenericUtf8(rel);
            if (rs.rfind("..", 0) != 0)
                return rs;
        }
    }
    return normalized;
}

std::optional<std::filesystem::path> resolveAssetFilePath(std::string_view rawPath,
                                                        const SceneSerializeOptions &opt) {
    if (rawPath.empty() || rawPath.find('\0') != std::string_view::npos)
        return std::nullopt;
    if (!opt.assetRoot.empty()) {
        auto resolved = AssetPaths::resolveWithin(AssetPaths::utf8ToPath(opt.assetRoot), rawPath);
        if (!resolved) {
            SOS_LOG_WARN("SceneSerializer: rejected unsafe asset path '" + std::string(rawPath) +
                         "' outside assetRoot");
            return std::nullopt;
        }
        return resolved;
    }
    return AssetPaths::utf8ToPath(rawPath);
}

TextureImagePtr loadTextureAsset(std::string_view pathStr, bool srgb,
                                 const SceneSerializeOptions &opt) {
    if (pathStr.empty())
        return {};
    auto full = resolveAssetFilePath(pathStr, opt);
    if (!full)
        return {};
    auto res = opt.assets ? opt.assets->texture(*full, srgb, true)
                          : (srgb ? TextureLoader::loadAlbedo(*full, true)
                                  : TextureLoader::loadLinear(*full, true));
    if (res && res.value) {
        auto mut = std::const_pointer_cast<TextureImage>(res.value);
        mut->sourcePath = toRelativeAssetPath(pathStr, opt.assetRoot);
        return res.value;
    }
    return {};
}

bool readTextFile(const std::string &path, std::string &outText, std::string &outErr) {
    if (path.empty() || path.find('\0') != std::string::npos) {
        outErr = "Invalid file path";
        return false;
    }
    auto fsPath = AssetPaths::utf8ToPath(path);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(fsPath, ec) || ec) {
        outErr = "Could not open file: " + path;
        return false;
    }
    auto fsz = std::filesystem::file_size(fsPath, ec);
    if (ec || fsz > kMaxSceneBytes) {
        outErr = "File exceeds size limit: " + path;
        return false;
    }
    std::ifstream in(fsPath, std::ios::binary);
    if (!in) {
        outErr = "Could not open file: " + path;
        return false;
    }
    outText.assign(static_cast<std::size_t>(fsz), '\0');
    if (fsz > 0 && !in.read(outText.data(), static_cast<std::streamsize>(fsz))) {
        outErr = "Could not read file: " + path;
        return false;
    }
    if (outText.size() >= 3 && std::uint8_t(outText[0]) == 0xEF &&
        std::uint8_t(outText[1]) == 0xBB && std::uint8_t(outText[2]) == 0xBF) {
        outText.erase(0, 3);
    }
    return true;
}

bool writeTextFileAtomic(const std::string &path, std::string_view body) {
    if (path.empty() || path.find('\0') != std::string::npos)
        return false;
    auto fsPath = AssetPaths::utf8ToPath(path);
    std::error_code ec;
    if (fsPath.has_parent_path())
        std::filesystem::create_directories(fsPath.parent_path(), ec);
    std::filesystem::path tmpPath = fsPath;
    tmpPath += ".tmp";
    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out)
            return false;
        out.write(body.data(), static_cast<std::streamsize>(body.size()));
        out.flush();
        if (!out.good()) {
            out.close();
            std::filesystem::remove(tmpPath, ec);
            return false;
        }
    }
    std::filesystem::rename(tmpPath, fsPath, ec);
    if (ec) {
        std::filesystem::remove(tmpPath, ec);
        return false;
    }
    return true;
}

std::string detectPrimitiveFromMesh(const MeshAsset &asset) {
    if (!asset)
        return {};
    if (asset == PrimitiveFactory::createCube()) return "cube";
    if (asset == PrimitiveFactory::createSphere()) return "sphere";
    if (asset == PrimitiveFactory::createPlane()) return "plane";
    if (asset == PrimitiveFactory::createCylinder()) return "cylinder";
    return {};
}

std::string detectPrimitiveTag(const MeshComponent &mc, std::string_view assetRoot) {
    if (!mc.sourceTag.empty()) {
        if (mc.sourceTag.rfind("asset:", 0) == 0) {
            auto hashPos = mc.sourceTag.rfind('#');
            if (hashPos != std::string::npos) {
                std::string rel = toRelativeAssetPath(
                    std::string_view(mc.sourceTag).substr(6, hashPos - 6), assetRoot);
                return "asset:" + rel + mc.sourceTag.substr(hashPos);
            }
        }
        return mc.sourceTag;
    }
    return detectPrimitiveFromMesh(mc.asset);
}

MeshAsset resolvePrimitiveTag(std::string_view tag) {
    if (tag == "cube") return PrimitiveFactory::createCube();
    if (tag == "sphere") return PrimitiveFactory::createSphere();
    if (tag == "plane") return PrimitiveFactory::createPlane();
    if (tag == "cylinder") return PrimitiveFactory::createCylinder();
    return {};
}

bool loadModelSubmeshFromSource(std::string_view srcTag, const SceneSerializeOptions &opt,
                                MeshAsset &outMesh, UvAsset *outUvs, SkinDataPtr *outSkin,
                                MaterialPtr *outMat, bool &outRejectedSecurity) {
    outRejectedSecurity = false;
    if (srcTag.empty())
        return false;
    if (auto prim = resolvePrimitiveTag(srcTag)) {
        outMesh = std::move(prim);
        return true;
    }
    std::string relPath;
    std::size_t smIdx = 0;
    if (srcTag.rfind("asset:", 0) == 0) {
        auto hashPos = srcTag.rfind('#');
        relPath = hashPos != std::string::npos ? std::string(srcTag.substr(6, hashPos - 6))
                                               : std::string(srcTag.substr(6));
        if (hashPos != std::string::npos) {
            try {
                smIdx = std::stoull(std::string(srcTag.substr(hashPos + 1)));
            } catch (...) {
                smIdx = 0;
            }
        }
    } else {
        relPath = std::string(srcTag);
    }

    auto full = resolveAssetFilePath(relPath, opt);
    if (!full) {
        outRejectedSecurity = true;
        return false;
    }
    auto mres = opt.assets ? opt.assets->model(*full) : ModelLoader::load(*full);
    if (mres && mres.value && smIdx < mres.value->subMeshes.size()) {
        const auto &sm = mres.value->subMeshes[smIdx];
        outMesh = sm.mesh;
        if (outUvs) *outUvs = sm.uvs;
        if (outSkin) *outSkin = sm.skin;
        if (outMat) *outMat = sm.material;
        return true;
    }
    return false;
}

nlohmann::json materialToJson(const MaterialAsset &mat, std::string_view assetRoot) {
    nlohmann::json j = {
        {"baseColor", jVec3(mat.baseColor)},
        {"roughness", sf(mat.roughness, 0.82f)},
        {"metallic", sf(mat.metallic, 0.f)},
        {"emission", sf(mat.emission, 0.f)},
        {"emissiveColor", jVec3(mat.emissiveColor)},
        {"uvScale", sf(mat.uvScale, 1.f)},
        {"texture", int(mat.texture)},
        {"proceduralRelief", mat.proceduralRelief},
        {"normalStrength", sf(mat.normalStrength, 1.f)},
        {"heightScale", sf(mat.heightScale, 0.f)},
        {"aoStrength", sf(mat.aoStrength, 1.f)},
        {"metallicRoughnessPacked", mat.metallicRoughnessPacked},
        {"triplanar", mat.triplanar},
        {"planarReflection", mat.planarReflection},
        {"doubleSided", mat.doubleSided},
        {"alphaMode", int(mat.alphaMode)},
        {"blendStyle", int(mat.blendStyle)},
        {"opacity", sf(mat.opacity, 1.f)},
        {"alphaCutoff", sf(mat.alphaCutoff, 0.5f)},
        {"shadingModel", int(mat.shadingModel)},
        {"clearCoat", sf(mat.clearCoat, 0.f)},
        {"clearCoatRoughness", sf(mat.clearCoatRoughness, 0.1f)},
        {"reflectance", sf(mat.reflectance, 0.5f)},
        {"subsurface", sf(mat.subsurface, 0.f)},
        {"subsurfaceColor", jVec3(mat.subsurfaceColor)},
        {"toonSteps", mat.toonSteps},
        {"toonSmoothness", sf(mat.toonSmoothness, 0.08f)},
        {"shadowTint", jVec3(mat.shadowTint)},
        {"rimColor", jVec3(mat.rimColor)},
        {"rimStrength", sf(mat.rimStrength, 0.f)},
        {"rimPower", sf(mat.rimPower, 3.0f)},
    };
    if (!mat.sourcePath.empty())
        j["sourcePath"] = toRelativeAssetPath(mat.sourcePath, assetRoot);
    auto writeTex = [&](const char *key, const TextureImagePtr &tex) {
        if (tex && !tex->sourcePath.empty())
            j[key] = toRelativeAssetPath(tex->sourcePath, assetRoot);
    };
    writeTex("albedoPath", mat.customAlbedo);
    writeTex("normalPath", mat.customNormal);
    writeTex("heightPath", mat.customHeight);
    writeTex("roughnessPath", mat.customRoughness);
    writeTex("aoPath", mat.customAo);
    writeTex("emissivePath", mat.customEmissive);
    return j;
}

std::shared_ptr<MaterialAsset> parseMaterialObject(const nlohmann::json &matj,
                                                   const SceneSerializeOptions &opt,
                                                   const MaterialPtr &fallbackPrev = {}) {
    auto mat = std::make_shared<MaterialAsset>();
    mat->baseColor = jReadVec3(matj, "baseColor", mat->baseColor);
    mat->roughness = jFloat(matj, "roughness", mat->roughness);
    mat->metallic = jFloat(matj, "metallic", mat->metallic);
    mat->emission = jFloat(matj, "emission", mat->emission);
    mat->emissiveColor = jReadVec3(matj, "emissiveColor", mat->emissiveColor);
    mat->uvScale = jFloat(matj, "uvScale", mat->uvScale);
    mat->texture = ProceduralTexture(std::clamp(jInt(matj, "texture", 0), 0, 7));
    mat->proceduralRelief = jBool(matj, "proceduralRelief", false);
    mat->normalStrength = jFloat(matj, "normalStrength", 1.f);
    mat->heightScale = jFloat(matj, "heightScale", 0.f);
    mat->aoStrength = jFloat(matj, "aoStrength", 1.f);
    mat->metallicRoughnessPacked = jBool(matj, "metallicRoughnessPacked", false);
    mat->triplanar = jBool(matj, "triplanar", false);
    mat->planarReflection = jBool(matj, "planarReflection", false);
    mat->doubleSided = jBool(matj, "doubleSided", false);
    mat->alphaMode = AlphaMode(std::clamp(jInt(matj, "alphaMode", 0), 0, 2));
    mat->blendStyle = BlendStyle(std::clamp(jInt(matj, "blendStyle", 0), 0, 1));
    mat->opacity = jFloat(matj, "opacity", 1.f);
    mat->alphaCutoff = jFloat(matj, "alphaCutoff", 0.5f);
    mat->shadingModel = ShadingModel(std::clamp(jInt(matj, "shadingModel", 0), 0, 2));
    mat->clearCoat = jFloat(matj, "clearCoat", 0.f);
    mat->clearCoatRoughness = jFloat(matj, "clearCoatRoughness", 0.1f);
    mat->reflectance = jFloat(matj, "reflectance", 0.5f);
    mat->subsurface = jFloat(matj, "subsurface", 0.f);
    mat->subsurfaceColor = jReadVec3(matj, "subsurfaceColor", mat->subsurfaceColor);
    mat->toonSteps = jInt(matj, "toonSteps", 3);
    mat->toonSmoothness = jFloat(matj, "toonSmoothness", 0.08f);
    mat->shadowTint = jReadVec3(matj, "shadowTint", mat->shadowTint);
    mat->rimColor = jReadVec3(matj, "rimColor", mat->rimColor);
    mat->rimStrength = jFloat(matj, "rimStrength", 0.f);
    mat->rimPower = jFloat(matj, "rimPower", 3.0f);

    if (std::string rawSrc = jStr(matj, "sourcePath"); !rawSrc.empty()) {
        if (resolveAssetFilePath(rawSrc, opt).has_value())
            mat->sourcePath = toRelativeAssetPath(rawSrc, opt.assetRoot);
    }

    auto loadSlot = [&](const char *key, bool srgb, const TextureImagePtr &prevTex) -> TextureImagePtr {
        std::string p = jStr(matj, key);
        if (!p.empty())
            return loadTextureAsset(p, srgb, opt);
        if (prevTex && prevTex->sourcePath.empty())
            return prevTex; // Preserve embedded GLB textures during in-place Undo
        return {};
    };
    mat->customAlbedo =
        loadSlot("albedoPath", true, fallbackPrev ? fallbackPrev->customAlbedo : TextureImagePtr{});
    mat->customNormal =
        loadSlot("normalPath", false, fallbackPrev ? fallbackPrev->customNormal : TextureImagePtr{});
    mat->customHeight =
        loadSlot("heightPath", false, fallbackPrev ? fallbackPrev->customHeight : TextureImagePtr{});
    mat->customRoughness = loadSlot("roughnessPath", false,
                                    fallbackPrev ? fallbackPrev->customRoughness : TextureImagePtr{});
    mat->customAo =
        loadSlot("aoPath", false, fallbackPrev ? fallbackPrev->customAo : TextureImagePtr{});
    mat->customEmissive = loadSlot("emissivePath", true,
                                   fallbackPrev ? fallbackPrev->customEmissive : TextureImagePtr{});
    return mat;
}

nlohmann::json entityToJson(const Entity &e, std::string_view assetRoot = {}) {
    nlohmann::json j = nlohmann::json::object();
    j["id"] = e.uuid();
    j["parentId"] = e.parentId();
    j["name"] = e.name();
    const auto *tag = e.tryGet<TagComponent>();
    j["active"] = tag ? tag->active : true;

    const auto &tr = e.transform();
    nlohmann::json trJson = {
        {"position", jVec3(tr.position)},
        {"rotation", jVec3(tr.rotation)},
        {"scale", jVec3(tr.scale)},
    };
    if (tr.orientation)
        trJson["orientation"] = jQuat(*tr.orientation);
    j["transform"] = std::move(trJson);

    if (const auto *mp = e.tryGet<MeshComponent>()) {
        const auto &m = *mp;
        nlohmann::json mj = {
            {"source", detectPrimitiveTag(m, assetRoot)},
            {"tint", jVec3(m.tint)},
            {"emission", sf(m.emission)},
            {"visible", m.visible},
            {"castsShadow", m.castsShadow},
            {"doubleSided", m.doubleSided},
            {"maxDrawDistance", sf(m.maxDrawDistance)},
            {"shadowMaxDistance", sf(m.shadowMaxDistance)},
        };
        if (m.material)
            mj["material"] = materialToJson(*m.material, assetRoot);
        j["mesh"] = std::move(mj);
    }

    if (const auto *imp = e.tryGet<InstancedMeshComponent>()) {
        const auto &im = *imp;
        nlohmann::json imj = {
            {"source", detectPrimitiveFromMesh(im.asset)},
            {"visible", im.visible},
            {"castsShadow", im.castsShadow},
            {"doubleSided", im.doubleSided},
            {"maxDrawDistance", sf(im.maxDrawDistance)},
            {"shadowMaxDistance", sf(im.shadowMaxDistance)},
        };
        if (im.material)
            imj["material"] = materialToJson(*im.material, assetRoot);
        nlohmann::json instArr = nlohmann::json::array();
        for (const auto &inst : im.instances) {
            instArr.push_back({
                {"position", jVec3(inst.position)},
                {"rotation", jVec3(inst.rotation)},
                {"scale", jVec3(inst.scale)},
                {"tint", jVec3(inst.tint)},
                {"emission", sf(inst.emission)},
            });
        }
        imj["instances"] = std::move(instArr);
        j["instancedMesh"] = std::move(imj);
    }

    if (const auto *cp = e.tryGet<ColliderComponent>()) {
        const auto &c = *cp;
        j["collider"] = {
            {"shape", int(c.shape)},
            {"half", jVec3(c.half)},
            {"offset", jVec3(c.offset)},
            {"radius", sd(c.radius, 0.5)},
            {"segment", sd(c.segment, 0.0)},
            {"isTrigger", c.isTrigger},
            {"layer", c.layer},
            {"mask", c.mask},
        };
    }

    if (const auto *bp = e.tryGet<RigidBodyComponent>()) {
        const auto &b = *bp;
        j["body"] = {
            {"motion", int(b.motion)},
            {"velocity", jVec3(b.velocity)},
            {"inverseMass", sd(b.inverseMass, 1.0)},
            {"mass", sf(b.mass, 1.f)},
            {"gravity", sd(b.gravity, 1.0)},
            {"friction", sd(b.friction, 0.55)},
            {"restitution", sd(b.restitution, 0.0)},
            {"linearDamping", sf(b.linearDamping, 0.05f)},
            {"angularDamping", sf(b.angularDamping, 0.05f)},
            {"lockRotationX", b.lockRotationX},
            {"lockRotationY", b.lockRotationY},
            {"lockRotationZ", b.lockRotationZ},
        };
    }

    if (const auto *ccp = e.tryGet<CharacterControllerComponent>()) {
        const auto &cc = *ccp;
        j["characterController"] = {
            {"radius", sf(cc.radius, 0.4f)},
            {"height", sf(cc.height, 1.8f)},
            {"maxSlopeAngleDeg", sf(cc.maxSlopeAngleDeg, 45.f)},
            {"stepUpHeight", sf(cc.stepUpHeight, 0.35f)},
            {"walkSpeed", sf(cc.walkSpeed, 6.f)},
            {"jumpSpeed", sf(cc.jumpSpeed, 7.5f)},
            {"gravityScale", sf(cc.gravityScale, 1.f)},
            {"layer", cc.layer},
            {"mask", cc.mask},
        };
    }

    if (const auto *nap = e.tryGet<NavAgentComponent>()) {
        const auto &na = *nap;
        j["navAgent"] = {
            {"radius", sf(na.radius, 0.5f)},
            {"height", sf(na.height, 2.0f)},
            {"maxSpeed", sf(na.maxSpeed, 3.5f)},
            {"maxAcceleration", sf(na.maxAcceleration, 8.0f)},
            {"stoppingDistance", sf(na.stoppingDistance, 0.25f)},
            {"autoBrake", na.autoBrake},
            {"target", jVec3(na.target)},
            {"hasTarget", na.hasTarget},
        };
    }

    if (const auto *plp = e.tryGet<PointLightComponent>()) {
        const auto &pl = *plp;
        j["pointLight"] = {
            {"color", jVec3(pl.color)},
            {"intensity", sf(pl.intensity, 1.f)},
            {"range", sf(pl.range, 8.f)},
            {"direction", jVec3(pl.direction)},
            {"innerConeCos", sf(pl.innerConeCos, -1.f)},
            {"outerConeCos", sf(pl.outerConeCos, -1.f)},
            {"castsShadow", pl.castsShadow},
        };
    }

    if (const auto *gmp = e.tryGet<GltfModelComponent>()) {
        j["gltfModel"] = {
            {"path", toRelativeAssetPath(gmp->path, assetRoot)},
            {"activeClip", gmp->activeClip},
            {"playing", gmp->playing},
            {"loop", gmp->loop},
            {"speed", sf(gmp->speed, 1.f)},
            {"blendDuration", sf(gmp->blendDuration, 0.2f)},
            {"visible", gmp->visible},
            {"castsShadow", gmp->castsShadow},
        };
    }

    if (const auto *camp = e.tryGet<CameraComponent>()) {
        j["cameraComponent"] = {
            {"primary", camp->primary},
            {"fovDeg", sf(camp->fovDeg, 60.f)},
            {"nearPlane", sf(camp->nearPlane, 0.1f)},
            {"farPlane", sf(camp->farPlane, 500.f)},
        };
    }

    if (const auto *sbp = e.tryGet<SkyboxComponent>()) {
        j["skybox"] = {
            {"hdriPath", toRelativeAssetPath(sbp->hdriPath, assetRoot)},
            {"intensity", sf(sbp->intensity, 1.f)},
            {"rotationDeg", sf(sbp->rotationDeg, 0.f)},
        };
    }

    if (const auto *rpp = e.tryGet<ReflectionProbeComponent>()) {
        const auto &rp = *rpp;
        j["reflectionProbe"] = {
            {"radius", sf(rp.radius, 14.f)},
            {"intensity", sf(rp.intensity, 1.f)},
        };
    }

    if (const auto *ptp = e.tryGet<ParticleEmitterComponent>()) {
        const auto &pt = *ptp;
        nlohmann::json ptj = {
            {"shape", int(pt.shape)},
            {"sprite", int(pt.sprite)},
            {"blend", int(pt.blend)},
            {"playing", pt.playing},
            {"worldSpace", pt.worldSpace},
            {"stretchWithVelocity", pt.stretchWithVelocity},
            {"stretchFactor", sf(pt.stretchFactor)},
            {"rotationSpeedMin", sf(pt.rotationSpeedMin)},
            {"rotationSpeedMax", sf(pt.rotationSpeedMax)},
            {"localOffset", jVec3(pt.localOffset)},
            {"rate", sf(pt.rate)},
            {"maxParticles", pt.maxParticles},
            {"shapeExtents", jVec3(pt.shapeExtents)},
            {"direction", jVec3(pt.direction)},
            {"lifetimeMin", sf(pt.lifetimeMin)},
            {"lifetimeMax", sf(pt.lifetimeMax)},
            {"speedMin", sf(pt.speedMin)},
            {"speedMax", sf(pt.speedMax)},
            {"spread", sf(pt.spread)},
            {"gravity", jVec3(pt.gravity)},
            {"drag", sf(pt.drag)},
            {"sizeStart", sf(pt.sizeStart)},
            {"sizeEnd", sf(pt.sizeEnd)},
            {"colorStart", jVec3(pt.colorStart)},
            {"colorEnd", jVec3(pt.colorEnd)},
            {"opacityStart", sf(pt.opacityStart)},
            {"opacityEnd", sf(pt.opacityEnd)},
            {"emissionStart", sf(pt.emissionStart)},
            {"emissionEnd", sf(pt.emissionEnd)},
            {"bounceFloor", pt.bounceFloor},
            {"floorY", sd(pt.floorY)},
            {"restitution", sf(pt.restitution)},
            {"seed", pt.seed},
        };
        if (pt.customSprite && !pt.customSprite->sourcePath.empty())
            ptj["customSpritePath"] = toRelativeAssetPath(pt.customSprite->sourcePath, assetRoot);
        j["particles"] = std::move(ptj);
    }

    if (const auto *trp = e.tryGet<TrailComponent>()) {
        const auto &tr = *trp;
        j["trail"] = {
            {"emitting", tr.emitting},
            {"lifetime", sf(tr.lifetime)},
            {"minVertexDistance", sf(tr.minVertexDistance)},
            {"maxPoints", tr.maxPoints},
            {"widthStart", sf(tr.widthStart)},
            {"widthEnd", sf(tr.widthEnd)},
            {"colorStart", jVec3(tr.colorStart)},
            {"colorEnd", jVec3(tr.colorEnd)},
            {"opacityStart", sf(tr.opacityStart)},
            {"opacityEnd", sf(tr.opacityEnd)},
            {"emission", sf(tr.emission)},
            {"blend", int(tr.blend)},
        };
    }

    if (const auto *asp = e.tryGet<AudioSourceComponent>()) {
        const auto &as = *asp;
        j["audioSource"] = {
            {"clipPath", toRelativeAssetPath(as.clipPath, assetRoot)},
            {"bus", int(as.bus)},
            {"volume", sf(as.volume, 1.f)},
            {"pitch", sf(as.pitch, 1.f)},
            {"loop", as.loop},
            {"playOnStart", as.playOnStart},
            {"spatial", as.spatial},
            {"minDistance", sf(as.minDistance, 2.f)},
            {"maxDistance", sf(as.maxDistance, 36.f)},
            {"rolloff", sf(as.rolloff, 1.f)},
            {"attenuation", int(as.attenuation)},
            {"dopplerFactor", sf(as.dopplerFactor, 0.f)},
            {"reverbSend", sf(as.reverbSend, 0.25f)},
            {"lowPassCutoff", sf(as.lowPassCutoff, 0.f)},
            {"fadeInSec", sf(as.fadeInSec, 0.005f)},
            {"stopFadeSec", sf(as.stopFadeSec, 0.01f)},
        };
    }

    if (const auto *tp = e.tryGet<TerrainComponent>(); tp && tp->asset && tp->asset->valid()) {
        const auto &tc = *tp;
        const auto &ta = *tc.asset;
        std::string tPath = !tc.terrainPath.empty() ? tc.terrainPath : ta.sourcePath;
        nlohmann::json layersArr = nlohmann::json::array();
        for (int li = 0; li < 4; ++li) {
            const auto &ly = ta.layers[std::size_t(li)];
            nlohmann::json lyj = {
                {"name", ly.name},
                {"texture", int(ly.texture)},
                {"uvScale", sf(ly.uvScale, 0.22f)},
                {"roughness", sf(ly.roughness, 0.88f)},
                {"metallic", sf(ly.metallic, 0.f)},
                {"normalStrength", sf(ly.normalStrength, 1.f)},
                {"tint", jVec3(ly.tint)},
            };
            if (ly.customAlbedo && !ly.customAlbedo->sourcePath.empty())
                lyj["albedoPath"] = toRelativeAssetPath(ly.customAlbedo->sourcePath, assetRoot);
            if (ly.customNormal && !ly.customNormal->sourcePath.empty())
                lyj["normalPath"] = toRelativeAssetPath(ly.customNormal->sourcePath, assetRoot);
            layersArr.push_back(std::move(lyj));
        }
        j["terrain"] = {
            {"terrainPath", toRelativeAssetPath(tPath, assetRoot)},
            {"width", ta.width},
            {"height", ta.height},
            {"cellSize", sf(ta.cellSize, 1.f)},
            {"visible", tc.visible},
            {"castsShadow", tc.castsShadow},
            {"layer", tc.layer},
            {"mask", tc.mask},
            {"layers", std::move(layersArr)},
        };
    }

    if (const auto *scp = e.tryGet<ScriptComponent>()) {
        const auto &sc = *scp;
        nlohmann::json propsObj = nlohmann::json::object();
        for (const auto &[pk, pv] : sc.properties)
            propsObj[pk] = pv;
        nlohmann::json rulesArr = nlohmann::json::array();
        for (const auto &r : sc.rules) {
            rulesArr.push_back({
                {"enabled", r.enabled},
                {"trigger", int(r.trigger)},
                {"action", int(r.action)},
                {"interval", sf(r.interval, 1.f)},
                {"keyName", r.keyName},
                {"vecParam", jVec3(r.vecParam)},
                {"floatParam", sf(r.floatParam, 1.f)},
                {"stringParam", r.stringParam},
            });
        }
        j["script"] = {
            {"enabled", sc.enabled},
            {"behaviorId", sc.behaviorId},
            {"properties", std::move(propsObj)},
            {"rules", std::move(rulesArr)},
        };
    }

    return j;
}

bool sceneHasId(const Scene &scene, std::uint64_t id) {
    if (id == 0)
        return false;
    for (auto &&[h, idc] : scene.registry().view<IdComponent>().each()) {
        (void)h;
        if (idc.id == id)
            return true;
    }
    return false;
}

void applyEntityComponents(const nlohmann::json &item, Entity &e,
                           const SceneSerializeOptions &opt = {},
                           bool *outDeferredActive = nullptr) {
    e.name() = jStr(item, "name", e.name());
    if (auto *tag = e.tryGet<TagComponent>()) {
        const bool targetActive = jBool(item, "active", tag->active);
        if (outDeferredActive)
            *outDeferredActive = targetActive;
        else
            tag->active = targetActive;
    }

    if (const auto *tj = jGet(item, "transform"); tj && tj->is_object()) {
        auto &tr = e.transform();
        tr.position = jReadVec3(*tj, "position", {});
        tr.rotation = jReadVec3(*tj, "rotation", {});
        tr.scale = jReadVec3(*tj, "scale", {1, 1, 1});
        tr.orientation = jOptQuat(*tj, "orientation");
        tr.hasPrevious = false;
        tr.dirty = true;
    }

    if (const auto *mj = jGet(item, "mesh"); mj && mj->is_object()) {
        std::string srcTag = jStr(*mj, "source");
        if (srcTag.empty())
            srcTag = jStr(*mj, "meshSourcePath");
        MeshComponent mc;
        mc.sourceTag = srcTag;
        bool rejectedSecurity = false;
        loadModelSubmeshFromSource(srcTag, opt, mc.asset, &mc.uvs, &mc.skin, &mc.material,
                                   rejectedSecurity);
        if (rejectedSecurity)
            mc.sourceTag.clear();

        const auto *prevMesh = e.tryGet<MeshComponent>();
        if (!mc.asset && !rejectedSecurity && prevMesh && prevMesh->asset) {
            mc.asset = prevMesh->asset;
            mc.uvs = prevMesh->uvs;
            mc.skin = prevMesh->skin;
        }
        mc.tint = jReadVec3(*mj, "tint", {1, 1, 1});
        mc.emission = jFloat(*mj, "emission", 0.f);
        mc.visible = jBool(*mj, "visible", true);
        mc.castsShadow = jBool(*mj, "castsShadow", true);
        mc.doubleSided = jBool(*mj, "doubleSided", false);
        mc.maxDrawDistance = std::max(0.f, jFloat(*mj, "maxDrawDistance", 0.f));
        mc.shadowMaxDistance = std::max(0.f, jFloat(*mj, "shadowMaxDistance", 0.f));
        if (const auto *matj = jGet(*mj, "material"); matj && matj->is_object()) {
            MaterialPtr prevMat = prevMesh ? prevMesh->material : MaterialPtr{};
            if (!prevMat)
                prevMat = mc.material;
            mc.material = parseMaterialObject(*matj, opt, prevMat);
        }
        e.emplace<MeshComponent>(std::move(mc));
    } else {
        e.remove<MeshComponent>();
    }

    if (const auto *imj = jGet(item, "instancedMesh"); imj && imj->is_object()) {
        InstancedMeshComponent im;
        std::string srcTag = jStr(*imj, "source");
        if (srcTag.empty())
            srcTag = jStr(*imj, "primitive");
        if (srcTag.empty())
            srcTag = jStr(*imj, "meshSourcePath");
        bool rejectedSecurity = false;
        loadModelSubmeshFromSource(srcTag, opt, im.asset, &im.uvs, nullptr, &im.material,
                                   rejectedSecurity);
        const auto *prevIm = e.tryGet<InstancedMeshComponent>();
        if (!im.asset && !rejectedSecurity && prevIm && prevIm->asset) {
            im.asset = prevIm->asset;
            im.uvs = prevIm->uvs;
        }
        im.visible = jBool(*imj, "visible", true);
        im.castsShadow = jBool(*imj, "castsShadow", true);
        im.doubleSided = jBool(*imj, "doubleSided", false);
        im.maxDrawDistance = std::max(0.f, jFloat(*imj, "maxDrawDistance", 0.f));
        im.shadowMaxDistance = std::max(0.f, jFloat(*imj, "shadowMaxDistance", 0.f));
        if (const auto *matj = jGet(*imj, "material"); matj && matj->is_object()) {
            MaterialPtr prevMat = prevIm ? prevIm->material : MaterialPtr{};
            if (!prevMat)
                prevMat = im.material;
            im.material = parseMaterialObject(*matj, opt, prevMat);
        }
        const Vec3 defaultTint = jReadVec3(*imj, "tint", {1.f, 1.f, 1.f});
        const nlohmann::json *arr = jGet(*imj, "instances");
        if (!arr || !arr->is_array())
            arr = jGet(*imj, "transforms");
        if (arr && arr->is_array()) {
            im.instances.reserve(arr->size());
            for (const auto &instJ : *arr) {
                if (!instJ.is_object())
                    continue;
                MeshInstance inst;
                inst.position = jReadVec3(instJ, "position", {});
                inst.rotation = jReadVec3(instJ, "rotation", {});
                inst.scale = jReadVec3(instJ, "scale", {1.f, 1.f, 1.f});
                inst.tint = jReadVec3(instJ, "tint", defaultTint);
                inst.emission = jFloat(instJ, "emission", 0.f);
                im.instances.push_back(inst);
            }
        }
        im.dirty = true;
        e.emplace<InstancedMeshComponent>(std::move(im));
    } else {
        e.remove<InstancedMeshComponent>();
    }

    if (const auto *colj = jGet(item, "collider"); colj && colj->is_object()) {
        ColliderComponent c;
        c.shape = Shape(std::clamp(jInt(*colj, "shape", int(Shape::Box)), 0, 4));
        c.half = jReadVec3(*colj, "half", {.5f, .5f, .5f});
        c.offset = jReadVec3(*colj, "offset", {0.f, 0.f, 0.f});
        c.radius = jDouble(*colj, "radius", .5);
        c.segment = jDouble(*colj, "segment", 0.0);
        c.isTrigger = jBool(*colj, "isTrigger", false);
        c.layer = jU32(*colj, "layer", PhysicsLayer::Default);
        c.mask = jU32(*colj, "mask", PhysicsLayer::All);
        e.emplace<ColliderComponent>(c);
    } else {
        e.remove<ColliderComponent>();
    }

    if (const auto *bj = jGet(item, "body"); bj && bj->is_object()) {
        RigidBodyComponent b;
        b.motion = MotionType(std::clamp(jInt(*bj, "motion", int(MotionType::Dynamic)), 0, 2));
        b.velocity = jReadVec3(*bj, "velocity", {});
        b.inverseMass = jDouble(*bj, "inverseMass", 1.0);
        b.mass = jFloat(*bj, "mass", 1.0f);
        b.gravity = jDouble(*bj, "gravity", 1.0);
        b.friction = jDouble(*bj, "friction", .55);
        b.restitution = jDouble(*bj, "restitution", 0.0);
        b.linearDamping = jFloat(*bj, "linearDamping", 0.05f);
        b.angularDamping = jFloat(*bj, "angularDamping", 0.05f);
        b.lockRotationX = jBool(*bj, "lockRotationX", false);
        b.lockRotationY = jBool(*bj, "lockRotationY", false);
        b.lockRotationZ = jBool(*bj, "lockRotationZ", false);
        e.emplace<RigidBodyComponent>(b);
    } else {
        e.remove<RigidBodyComponent>();
    }

    if (const auto *ccj = jGet(item, "characterController"); ccj && ccj->is_object()) {
        CharacterControllerComponent cc;
        cc.radius = jFloat(*ccj, "radius", 0.4f);
        cc.height = jFloat(*ccj, "height", 1.8f);
        cc.maxSlopeAngleDeg = jFloat(*ccj, "maxSlopeAngleDeg", 45.0f);
        cc.stepUpHeight = jFloat(*ccj, "stepUpHeight", 0.35f);
        cc.walkSpeed = jFloat(*ccj, "walkSpeed", 6.0f);
        cc.jumpSpeed = jFloat(*ccj, "jumpSpeed", 7.5f);
        cc.gravityScale = jFloat(*ccj, "gravityScale", 1.0f);
        cc.layer = jU32(*ccj, "layer", cc.layer);
        cc.mask = jU32(*ccj, "mask", cc.mask);
        e.emplace<CharacterControllerComponent>(cc);
    } else {
        e.remove<CharacterControllerComponent>();
    }

    if (const auto *naj = jGet(item, "navAgent"); naj && naj->is_object()) {
        NavAgentComponent na;
        na.radius = std::clamp(jFloat(*naj, "radius", na.radius), 0.05f, 50.f);
        na.height = std::clamp(jFloat(*naj, "height", na.height), 0.1f, 50.f);
        na.maxSpeed = std::clamp(jFloat(*naj, "maxSpeed", na.maxSpeed), 0.f, 500.f);
        na.maxAcceleration = std::clamp(jFloat(*naj, "maxAcceleration", na.maxAcceleration), 0.f, 1000.f);
        na.stoppingDistance = std::clamp(jFloat(*naj, "stoppingDistance", na.stoppingDistance), 0.01f, 50.f);
        na.autoBrake = jBool(*naj, "autoBrake", na.autoBrake);
        na.target = jReadVec3(*naj, "target", na.target);
        na.hasTarget = jBool(*naj, "hasTarget", na.hasTarget);
        e.emplace<NavAgentComponent>(na);
    } else {
        e.remove<NavAgentComponent>();
    }

    if (const auto *plj = jGet(item, "pointLight"); plj && plj->is_object()) {
        PointLightComponent pl;
        pl.color = jReadVec3(*plj, "color", {1, 1, 1});
        pl.intensity = jFloat(*plj, "intensity", 1.f);
        pl.range = jFloat(*plj, "range", jFloat(*plj, "radius", 8.f));
        pl.direction = jReadVec3(*plj, "direction", {0, -1, 0});
        pl.innerConeCos = jFloat(*plj, "innerConeCos", -1.f);
        pl.outerConeCos = jFloat(*plj, "outerConeCos", -1.f);
        pl.castsShadow = jBool(*plj, "castsShadow", false);
        e.emplace<PointLightComponent>(pl);
    } else {
        e.remove<PointLightComponent>();
    }

    if (const auto *gmj = jGet(item, "gltfModel"); gmj && gmj->is_object()) {
        GltfModelComponent gm;
        const auto *prevGm = e.tryGet<GltfModelComponent>();
        if (jGet(*gmj, "path") != nullptr) {
            std::string rawPath = jStr(*gmj, "path");
            if (!rawPath.empty()) {
                if (auto resolved = resolveAssetFilePath(rawPath, opt))
                    gm.path = pathToGenericUtf8(*resolved);
            }
        } else if (prevGm && !prevGm->path.empty()) {
            gm.path = prevGm->path;
        }
        gm.activeClip = jInt(*gmj, "activeClip", 0);
        gm.playing = jBool(*gmj, "playing", true);
        gm.loop = jBool(*gmj, "loop", true);
        gm.speed = jFloat(*gmj, "speed", 1.0f);
        gm.blendDuration = std::clamp(jFloat(*gmj, "blendDuration", 0.2f), 0.f, 10.f);
        gm.visible = jBool(*gmj, "visible", true);
        gm.castsShadow = jBool(*gmj, "castsShadow", true);
        e.emplace<GltfModelComponent>(std::move(gm));
    } else {
        e.remove<GltfModelComponent>();
    }

    if (const auto *camj = jGet(item, "cameraComponent"); camj && camj->is_object()) {
        CameraComponent cc;
        cc.primary = jBool(*camj, "primary", false);
        cc.fovDeg = std::clamp(jFloat(*camj, "fovDeg", 60.0f), 5.f, 170.f);
        cc.nearPlane = std::clamp(jFloat(*camj, "nearPlane", 0.1f), 0.001f, 100.f);
        cc.farPlane = std::max(cc.nearPlane + 1.f, jFloat(*camj, "farPlane", 500.0f));
        e.emplace<CameraComponent>(cc);
    } else {
        e.remove<CameraComponent>();
    }

    if (const auto *sbj = jGet(item, "skybox"); sbj && sbj->is_object()) {
        SkyboxComponent sb;
        if (std::string rawHdri = jStr(*sbj, "hdriPath"); !rawHdri.empty()) {
            if (auto resolved = resolveAssetFilePath(rawHdri, opt))
                sb.hdriPath = pathToGenericUtf8(*resolved);
        }
        sb.intensity = jFloat(*sbj, "intensity", 1.0f);
        sb.rotationDeg = jFloat(*sbj, "rotationDeg", 0.0f);
        e.emplace<SkyboxComponent>(std::move(sb));
    } else {
        e.remove<SkyboxComponent>();
    }

    if (const auto *rpj = jGet(item, "reflectionProbe"); rpj && rpj->is_object()) {
        ReflectionProbeComponent rp;
        rp.radius = jFloat(*rpj, "radius", 14.f);
        rp.intensity = jFloat(*rpj, "intensity", 1.f);
        rp.dirty = true;
        e.emplace<ReflectionProbeComponent>(rp);
    } else {
        e.remove<ReflectionProbeComponent>();
    }

    if (const auto *ptj = jGet(item, "particles"); ptj && ptj->is_object()) {
        ParticleEmitterComponent pt;
        pt.shape = EmitterShape(std::clamp(jInt(*ptj, "shape", 0), 0, 3));
        pt.sprite = ParticleSprite(std::clamp(jInt(*ptj, "sprite", 0), 0, 3));
        pt.blend = BlendStyle(std::clamp(jInt(*ptj, "blend", 1), 0, 1));
        pt.playing = jBool(*ptj, "playing", true);
        pt.worldSpace = jBool(*ptj, "worldSpace", true);
        pt.stretchWithVelocity = jBool(*ptj, "stretchWithVelocity", false);
        pt.stretchFactor = jFloat(*ptj, "stretchFactor", pt.stretchFactor);
        pt.rotationSpeedMin = jFloat(*ptj, "rotationSpeedMin", pt.rotationSpeedMin);
        pt.rotationSpeedMax = jFloat(*ptj, "rotationSpeedMax", pt.rotationSpeedMax);
        pt.localOffset = jReadVec3(*ptj, "localOffset", pt.localOffset);
        pt.rate = std::clamp(jFloat(*ptj, "rate", 35.f), 0.f, 50000.f);
        pt.maxParticles = std::clamp(jU32(*ptj, "maxParticles", 256), 1u, 100000u);
        pt.shapeExtents = jReadVec3(*ptj, "shapeExtents", pt.shapeExtents);
        pt.direction = jReadVec3(*ptj, "direction", pt.direction);
        pt.lifetimeMin = jFloat(*ptj, "lifetimeMin", pt.lifetimeMin);
        pt.lifetimeMax = jFloat(*ptj, "lifetimeMax", pt.lifetimeMax);
        pt.speedMin = jFloat(*ptj, "speedMin", pt.speedMin);
        pt.speedMax = jFloat(*ptj, "speedMax", pt.speedMax);
        pt.spread = jFloat(*ptj, "spread", pt.spread);
        pt.gravity = jReadVec3(*ptj, "gravity", pt.gravity);
        pt.drag = jFloat(*ptj, "drag", pt.drag);
        pt.sizeStart = jFloat(*ptj, "sizeStart", pt.sizeStart);
        pt.sizeEnd = jFloat(*ptj, "sizeEnd", pt.sizeEnd);
        pt.colorStart = jReadVec3(*ptj, "colorStart", pt.colorStart);
        pt.colorEnd = jReadVec3(*ptj, "colorEnd", pt.colorEnd);
        pt.opacityStart = jFloat(*ptj, "opacityStart", pt.opacityStart);
        pt.opacityEnd = jFloat(*ptj, "opacityEnd", pt.opacityEnd);
        pt.emissionStart = jFloat(*ptj, "emissionStart", pt.emissionStart);
        pt.emissionEnd = jFloat(*ptj, "emissionEnd", pt.emissionEnd);
        pt.bounceFloor = jBool(*ptj, "bounceFloor", false);
        pt.floorY = jDouble(*ptj, "floorY", 0.0);
        pt.restitution = jFloat(*ptj, "restitution", pt.restitution);
        pt.seed = jU64(*ptj, "seed", 1);
        const auto *prevPt = e.tryGet<ParticleEmitterComponent>();
        if (std::string sp = jStr(*ptj, "customSpritePath"); !sp.empty())
            pt.customSprite = loadTextureAsset(sp, true, opt);
        else if (prevPt && prevPt->customSprite && prevPt->customSprite->sourcePath.empty())
            pt.customSprite = prevPt->customSprite;
        e.emplace<ParticleEmitterComponent>(std::move(pt));
    } else {
        e.remove<ParticleEmitterComponent>();
    }

    if (const auto *trj = jGet(item, "trail"); trj && trj->is_object()) {
        TrailComponent tr;
        tr.emitting = jBool(*trj, "emitting", true);
        tr.lifetime = std::clamp(jFloat(*trj, "lifetime", tr.lifetime), 0.01f, 3600.f);
        tr.minVertexDistance =
            std::clamp(jFloat(*trj, "minVertexDistance", tr.minVertexDistance), 0.001f, 1000.f);
        tr.maxPoints = std::clamp(jU32(*trj, "maxPoints", tr.maxPoints), 2u, 4096u);
        tr.widthStart = jFloat(*trj, "widthStart", tr.widthStart);
        tr.widthEnd = jFloat(*trj, "widthEnd", tr.widthEnd);
        tr.colorStart = jReadVec3(*trj, "colorStart", tr.colorStart);
        tr.colorEnd = jReadVec3(*trj, "colorEnd", tr.colorEnd);
        tr.opacityStart = jFloat(*trj, "opacityStart", tr.opacityStart);
        tr.opacityEnd = jFloat(*trj, "opacityEnd", tr.opacityEnd);
        tr.emission = jFloat(*trj, "emission", tr.emission);
        tr.blend = BlendStyle(std::clamp(jInt(*trj, "blend", 1), 0, 1));
        e.emplace<TrailComponent>(std::move(tr));
    } else {
        e.remove<TrailComponent>();
    }

    if (const auto *asj = jGet(item, "audioSource"); asj && asj->is_object()) {
        AudioSourceComponent as;
        if (std::string rawClip = jStr(*asj, "clipPath"); !rawClip.empty()) {
            if (auto resolved = resolveAssetFilePath(rawClip, opt))
                as.clipPath = pathToGenericUtf8(*resolved);
        }
        as.bus = AudioBus(std::clamp(jInt(*asj, "bus", int(AudioBus::Sfx)), 0, int(audioBusCount) - 1));
        as.volume = std::clamp(jFloat(*asj, "volume", 1.f), 0.f, 4.f);
        as.pitch = std::clamp(jFloat(*asj, "pitch", 1.f), 0.1f, 4.f);
        as.loop = jBool(*asj, "loop", false);
        as.playOnStart = jBool(*asj, "playOnStart", false);
        as.spatial = jBool(*asj, "spatial", true);
        as.minDistance = std::max(0.1f, jFloat(*asj, "minDistance", 2.f));
        as.maxDistance = std::max(as.minDistance + 0.1f, jFloat(*asj, "maxDistance", 36.f));
        as.rolloff = std::clamp(jFloat(*asj, "rolloff", 1.f), 0.f, 8.f);
        as.attenuation = parseAttenuationModel(*asj, AttenuationModel::InverseClamped);
        as.dopplerFactor = std::clamp(jFloat(*asj, "dopplerFactor", 0.f), 0.f, 4.f);
        as.reverbSend = std::clamp(jFloat(*asj, "reverbSend", 0.25f), 0.f, 1.f);
        as.lowPassCutoff = std::clamp(jFloat(*asj, "lowPassCutoff", 0.f), 0.f, 22000.f);
        as.fadeInSec = std::clamp(jFloat(*asj, "fadeInSec", as.fadeInSec), 0.f, 60.f);
        as.stopFadeSec = std::clamp(jFloat(*asj, "stopFadeSec", as.stopFadeSec), 0.f, 60.f);
        e.emplace<AudioSourceComponent>(std::move(as));
    } else {
        e.remove<AudioSourceComponent>();
    }

    if (const auto *tj = jGet(item, "terrain"); tj && tj->is_object()) {
        TerrainComponent tc;
        std::string rawTerrain = jStr(*tj, "terrainPath");
        tc.visible = jBool(*tj, "visible", true);
        tc.castsShadow = jBool(*tj, "castsShadow", false);
        tc.layer = jU32(*tj, "layer", PhysicsLayer::World);
        tc.mask = jU32(*tj, "mask", PhysicsLayer::All);
        int tw = std::clamp(jInt(*tj, "width", 128), 2, 1025);
        int th = std::clamp(jInt(*tj, "height", 128), 2, 1025);
        float tcs = std::clamp(jFloat(*tj, "cellSize", 1.f), 0.1f, 64.f);

        TerrainAssetPtr asset;
        const auto *prevTerrain = e.tryGet<TerrainComponent>();
        if (prevTerrain && prevTerrain->asset && prevTerrain->asset->width == tw &&
            prevTerrain->asset->height == th) {
            asset = prevTerrain->asset;
        } else {
            asset = TerrainAsset::createFlat(tw, tcs);
            if (tw != th)
                asset->reset(tw, th, tcs);
        }
        if (!rawTerrain.empty()) {
            if (auto resolved = resolveAssetFilePath(rawTerrain, opt)) {
                tc.terrainPath = toRelativeAssetPath(rawTerrain, opt.assetRoot);
                asset->loadBinary(AssetPaths::pathToUtf8(*resolved));
                asset->sourcePath = tc.terrainPath;
            }
        }
        if (const auto *larr = jGet(*tj, "layers"); larr && larr->is_array()) {
            for (std::size_t li = 0; li < std::min<std::size_t>(4, larr->size()); ++li) {
                const auto &lyj = (*larr)[li];
                if (!lyj.is_object())
                    continue;
                auto &ly = asset->layers[li];
                ly.name = jStr(lyj, "name", ly.name);
                ly.texture = ProceduralTexture(std::clamp(jInt(lyj, "texture", int(ly.texture)), 0, 7));
                ly.uvScale = std::clamp(jFloat(lyj, "uvScale", ly.uvScale), 0.01f, 32.f);
                ly.roughness = std::clamp(jFloat(lyj, "roughness", ly.roughness), 0.04f, 1.f);
                ly.metallic = std::clamp(jFloat(lyj, "metallic", ly.metallic), 0.f, 1.f);
                ly.normalStrength = std::clamp(jFloat(lyj, "normalStrength", ly.normalStrength), 0.f, 3.f);
                ly.tint = jReadVec3(lyj, "tint", ly.tint);
                if (std::string ap = jStr(lyj, "albedoPath"); !ap.empty())
                    ly.customAlbedo = loadTextureAsset(ap, true, opt);
                if (std::string np = jStr(lyj, "normalPath"); !np.empty())
                    ly.customNormal = loadTextureAsset(np, false, opt);
            }
        }
        tc.asset = std::move(asset);
        e.emplace<TerrainComponent>(std::move(tc));
    } else {
        e.remove<TerrainComponent>();
    }

    if (const auto *scj = jGet(item, "script"); scj && scj->is_object()) {
        ScriptComponent sc;
        sc.enabled = jBool(*scj, "enabled", true);
        sc.behaviorId = jStr(*scj, "behaviorId", "ScriptRules");
        if (const auto *pj = jGet(*scj, "properties"); pj && pj->is_object()) {
            for (auto it = pj->begin(); it != pj->end(); ++it) {
                if (it.value().is_string())
                    sc.properties[it.key()] = it.value().get<std::string>();
            }
        }
        if (const auto *rj = jGet(*scj, "rules"); rj && rj->is_array()) {
            for (const auto &rv : *rj) {
                if (!rv.is_object())
                    continue;
                ScriptRule r;
                r.enabled = jBool(rv, "enabled", true);
                r.trigger = ScriptTrigger(std::clamp(jInt(rv, "trigger", 1), 0, 5));
                r.action = ScriptAction(std::clamp(jInt(rv, "action", 0), 0, 10));
                r.interval = std::clamp(jFloat(rv, "interval", 1.f), 0.01f, 3600.f);
                r.keyName = jStr(rv, "keyName", "Space");
                r.vecParam = jReadVec3(rv, "vecParam", {0.0f, 1.0f, 0.0f});
                r.floatParam = jFloat(rv, "floatParam", 1.f);
                r.stringParam = jStr(rv, "stringParam");
                sc.rules.push_back(std::move(r));
            }
        }
        sc.runtimeAttached = false;
        e.emplace<ScriptComponent>(std::move(sc));
    } else {
        e.remove<ScriptComponent>();
    }
}

nlohmann::json parseJsonString(std::string_view src, std::string *errOut = nullptr) {
    if (src.size() >= 3 && static_cast<unsigned char>(src[0]) == 0xEF &&
        static_cast<unsigned char>(src[1]) == 0xBB &&
        static_cast<unsigned char>(src[2]) == 0xBF) {
        src.remove_prefix(3);
    }
    return nlohmann::json::parse(src);
    (void)errOut;
}

bool validateSceneVersion(const nlohmann::json &root, std::string &outErr) {
    const auto *vj = jGet(root, "version");
    if (!vj)
        return true; // Allow version-less legacy snapshots as v1
    if (!vj->is_number_integer()) {
        outErr = "Invalid scene version type";
        SOS_LOG_WARN("SceneSerializer: " + outErr);
        return false;
    }
    int ver = vj->get<int>();
    if (ver <= 0 || ver > kCurrentSceneVersion) {
        outErr = "Unsupported scene version: " + std::to_string(ver) +
                 " (supported: 1.." + std::to_string(kCurrentSceneVersion) + ")";
        SOS_LOG_WARN("SceneSerializer: " + outErr);
        return false;
    }
    return true;
}

std::vector<Entity> collectSubtreeEntities(const Scene &scene, std::uint64_t rootId) {
    Entity root = scene.find(rootId);
    if (!root)
        return {};
    std::vector<Entity> ordered;
    std::vector<Entity> stack{root};
    while (!stack.empty()) {
        Entity cur = stack.back();
        stack.pop_back();
        ordered.push_back(cur);
        auto kids = cur.children();
        for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
            if (Entity child = scene.find(*it))
                stack.push_back(child);
        }
    }
    return ordered;
}

bool saveTerrainBinaries(const std::vector<Entity> &entities, std::string_view assetRoot) {
    if (assetRoot.empty())
        return true;
    const auto rootPath = AssetPaths::utf8ToPath(std::string(assetRoot));
    for (const auto &e : entities) {
        const auto *tp = e.tryGet<TerrainComponent>();
        if (!tp || !tp->asset || !tp->asset->valid())
            continue;
        std::string tPath = !tp->terrainPath.empty() ? tp->terrainPath : tp->asset->sourcePath;
        if (tPath.empty())
            continue;
        std::string rel = toRelativeAssetPath(tPath, assetRoot);
        auto resolved = AssetPaths::resolveWithin(rootPath, rel);
        if (!resolved) {
            SOS_LOG_WARN("SceneSerializer: refused to write terrain binary outside assetRoot: '" +
                         tPath + "'");
            return false;
        }
        std::error_code ec;
        if (resolved->has_parent_path())
            std::filesystem::create_directories(resolved->parent_path(), ec);
        if (!tp->asset->saveBinary(AssetPaths::pathToUtf8(*resolved)))
            return false;
    }
    return true;
}

} // namespace

std::string serialize(const Scene &scene) { return serialize(scene, {}); }

std::string serialize(const Scene &scene, std::string_view assetRoot) {
    nlohmann::json root = nlohmann::json::object();
    root["version"] = kCurrentSceneVersion;
    root["nextEntityId"] = scene.nextEntityId();

    const auto &l = scene.lighting;
    root["lighting"] = {
        {"sunDirection", jVec3(l.sunDirection)},
        {"sunColor", jVec3(l.sunColor)},
        {"sunIntensity", sf(l.sunIntensity, 0.83f)},
        {"ambient", jVec3(l.ambient)},
        {"groundFill", jVec3(l.groundFill)},
        {"horizonColor", jVec3(l.horizonColor)},
        {"zenithColor", jVec3(l.zenithColor)},
        {"shadows", l.shadows},
        {"shadowRange", sf(l.shadowRange, 48.f)},
        {"shadowResolution", l.shadowResolution},
        {"shadowCascades", l.shadowCascades},
        {"shadowNearRange", sf(l.shadowNearRange, 14.f)},
        {"shadowFar", sf(l.shadowFar, 120.f)},
        {"contactShadows", l.contactShadows},
        {"planarReflectionInterval", l.planarReflectionInterval},
        {"hdriPath", toRelativeAssetPath(l.hdriPath, assetRoot)},
        {"iblIntensity", sf(l.iblIntensity, 1.f)},
        {"iblRotationDeg", sf(l.iblRotationDeg, 0.f)},
        {"environmentReflections", sf(l.environmentReflections, 1.f)},
        {"fogDistanceScale", sf(l.fogDistanceScale, 1.f)},
        {"heightFogDensity", sf(l.heightFogDensity, 0.f)},
        {"heightFogBase", sf(l.heightFogBase, 0.f)},
        {"heightFogFalloff", sf(l.heightFogFalloff, 0.2f)},
        {"heightFogColor", jVec3(l.heightFogColor)},
        {"heightFogSunInscatter", sf(l.heightFogSunInscatter, 0.45f)},
        {"cloudCoverage", sf(l.cloudCoverage, 0.f)},
        {"cloudSpeed", sf(l.cloudSpeed, 0.018f)},
        {"nightStars", l.nightStars},
        {"post",
         {
             {"exposure", sf(l.post.exposure, 1.f)},
             {"toneMap", int(l.post.toneMap)},
             {"bloom", l.post.bloom},
             {"bloomThreshold", sf(l.post.bloomThreshold, 1.15f)},
             {"bloomIntensity", sf(l.post.bloomIntensity, 0.22f)},
             {"ambientOcclusion", l.post.ambientOcclusion},
             {"aoRadius", sf(l.post.aoRadius, 0.85f)},
             {"aoIntensity", sf(l.post.aoIntensity, 0.5f)},
             {"saturation", sf(l.post.saturation, 1.f)},
             {"contrast", sf(l.post.contrast, 1.f)},
             {"vibrance", sf(l.post.vibrance, 1.f)},
             {"temperature", sf(l.post.temperature, 0.f)},
             {"tint", sf(l.post.tint, 0.f)},
             {"colorGain", jVec3(l.post.colorGain)},
             {"colorLift", jVec3(l.post.colorLift)},
             {"dofEnabled", l.post.dofEnabled},
             {"dofFocusDistance", sf(l.post.dofFocusDistance, 8.f)},
             {"dofBlurScale", sf(l.post.dofBlurScale, 1.f)},
             {"vignetteEnabled", l.post.vignetteEnabled},
             {"vignetteStrength", sf(l.post.vignetteStrength, 0.35f)},
             {"ssrEnabled", l.post.ssrEnabled},
             {"taaEnabled", l.post.taaEnabled},
         }},
    };

    const auto &rig = scene.rig;
    root["camera"] = {
        {"mode", int(rig.mode)},
        {"position", jVec3(rig.camera.position)},
        {"yaw", sd(rig.camera.yaw)},
        {"pitch", sd(rig.camera.pitch)},
        {"followOffset", jVec3(rig.followOffset)},
        {"overheadOffset", jVec3(rig.overheadOffset)},
        {"eyeHeight", sd(rig.eyeHeight, 0.67)},
        {"pivotOffset", jVec3(rig.pivotOffset)},
        {"avoidCollisions", rig.avoidCollisions},
        {"collisionRadius", sd(rig.collisionRadius, 0.3)},
        {"minFollowDistance", sd(rig.minFollowDistance, 1.1)},
        {"pullInSpeed", sd(rig.pullInSpeed, 22.0)},
        {"recoverSpeed", sd(rig.recoverSpeed, 6.0)},
        {"collisionMask", rig.collisionMask},
        {"projection",
         {
             {"focal", sd(rig.projection.focal, 1.0)},
             {"nearPlane", sd(rig.projection.nearPlane, 0.1)},
             {"farPlane", sd(rig.projection.farPlane, 1000.0)},
         }},
        {"cameraTarget", scene.cameraTarget},
    };

    nlohmann::json busVolumes = nlohmann::json::array();
    nlohmann::json busMuted = nlohmann::json::array();
    for (std::size_t i = 0; i < audioBusCount; ++i) {
        busVolumes.push_back(sf(scene.audio.busVolume(AudioBus(i)), 1.f));
        busMuted.push_back(scene.audio.busMuted(AudioBus(i)));
    }
    root["audio"] = {
        {"reverb", int(scene.audio.reverb())},
        {"busVolumes", std::move(busVolumes)},
        {"busMuted", std::move(busMuted)},
    };

    nlohmann::json entitiesArr = nlohmann::json::array();
    for (const auto &ep : scene.entities()) {
        if (ep.has<PendingDestroyComponent>())
            continue;
        entitiesArr.push_back(entityToJson(ep, assetRoot));
    }
    root["entities"] = std::move(entitiesArr);

    return root.dump(2) + "\n";
}

SceneLoadResult deserialize(std::string_view json, Scene &scene, bool clearExisting) {
    return deserialize(json, scene, clearExisting, SceneSerializeOptions{});
}

SceneLoadResult deserialize(std::string_view json, Scene &scene, bool clearExisting,
                            bool preserveIds) {
    SceneSerializeOptions opt;
    opt.preserveIds = preserveIds;
    return deserialize(json, scene, clearExisting, opt);
}

SceneLoadResult deserialize(std::string_view json, Scene &scene, bool clearExisting,
                            const SceneSerializeOptions &opt) {
    nlohmann::json root;
    try {
        root = parseJsonString(json);
    } catch (const nlohmann::json::exception &e) {
        return {false, 0, std::string("Invalid JSON scene snapshot: ") + e.what()};
    }
    if (!root.is_object())
        return {false, 0, "Invalid JSON scene snapshot"};

    std::string verErr;
    if (!validateSceneVersion(root, verErr))
        return {false, 0, verErr};

    const bool preserveIds = opt.preserveIds;

    try {
        if (clearExisting)
            scene.clear();

        std::uint64_t savedCamTarget = 0;
        if (clearExisting) {
            if (const auto *lj = jGet(root, "lighting"); lj && lj->is_object()) {
                auto &l = scene.lighting;
                l.sunDirection = jReadVec3(*lj, "sunDirection", l.sunDirection);
                l.sunColor = jReadVec3(*lj, "sunColor", l.sunColor);
                l.sunIntensity = jFloat(*lj, "sunIntensity", l.sunIntensity);
                l.ambient = jReadVec3(*lj, "ambient", l.ambient);
                l.groundFill = jReadVec3(*lj, "groundFill", l.groundFill);
                l.horizonColor = jReadVec3(*lj, "horizonColor", l.horizonColor);
                l.zenithColor = jReadVec3(*lj, "zenithColor", l.zenithColor);
                l.shadows = jBool(*lj, "shadows", l.shadows);
                l.shadowRange = jFloat(*lj, "shadowRange", l.shadowRange);
                l.shadowResolution = jU32(*lj, "shadowResolution", l.shadowResolution);
                l.shadowCascades = jInt(*lj, "shadowCascades", l.shadowCascades);
                l.shadowNearRange = jFloat(*lj, "shadowNearRange", l.shadowNearRange);
                l.shadowFar = jFloat(*lj, "shadowFar", l.shadowFar);
                l.contactShadows = jBool(*lj, "contactShadows", l.contactShadows);
                l.planarReflectionInterval =
                    std::max(1u, jU32(*lj, "planarReflectionInterval", l.planarReflectionInterval));
                if (std::string rawHdri = jStr(*lj, "hdriPath"); !rawHdri.empty()) {
                    if (auto resolved = resolveAssetFilePath(rawHdri, opt))
                        l.hdriPath = pathToGenericUtf8(*resolved);
                    else
                        l.hdriPath.clear();
                } else {
                    l.hdriPath.clear();
                }
                l.iblIntensity = jFloat(*lj, "iblIntensity", l.iblIntensity);
                l.iblRotationDeg = jFloat(*lj, "iblRotationDeg", l.iblRotationDeg);
                l.environmentReflections =
                    jFloat(*lj, "environmentReflections", l.environmentReflections);
                l.fogDistanceScale = jFloat(*lj, "fogDistanceScale", l.fogDistanceScale);
                l.heightFogDensity = jFloat(*lj, "heightFogDensity", l.heightFogDensity);
                l.heightFogBase = jFloat(*lj, "heightFogBase", l.heightFogBase);
                l.heightFogFalloff = jFloat(*lj, "heightFogFalloff", l.heightFogFalloff);
                l.heightFogColor = jReadVec3(*lj, "heightFogColor", l.heightFogColor);
                l.heightFogSunInscatter =
                    jFloat(*lj, "heightFogSunInscatter", l.heightFogSunInscatter);
                l.cloudCoverage = jFloat(*lj, "cloudCoverage", l.cloudCoverage);
                l.cloudSpeed = jFloat(*lj, "cloudSpeed", l.cloudSpeed);
                l.nightStars = jBool(*lj, "nightStars", l.nightStars);
                if (const auto *pj = jGet(*lj, "post"); pj && pj->is_object()) {
                    l.post.exposure = jFloat(*pj, "exposure", l.post.exposure);
                    l.post.toneMap =
                        ToneMap(std::clamp(jInt(*pj, "toneMap", int(l.post.toneMap)), 0, 3));
                    l.post.bloom = jBool(*pj, "bloom", l.post.bloom);
                    l.post.bloomThreshold = jFloat(*pj, "bloomThreshold", l.post.bloomThreshold);
                    l.post.bloomIntensity = jFloat(*pj, "bloomIntensity", l.post.bloomIntensity);
                    l.post.ambientOcclusion =
                        jBool(*pj, "ambientOcclusion", l.post.ambientOcclusion);
                    l.post.aoRadius = jFloat(*pj, "aoRadius", l.post.aoRadius);
                    l.post.aoIntensity = jFloat(*pj, "aoIntensity", l.post.aoIntensity);
                    l.post.saturation = jFloat(*pj, "saturation", l.post.saturation);
                    l.post.contrast = jFloat(*pj, "contrast", l.post.contrast);
                    l.post.vibrance = jFloat(*pj, "vibrance", l.post.vibrance);
                    l.post.temperature = jFloat(*pj, "temperature", l.post.temperature);
                    l.post.tint = jFloat(*pj, "tint", l.post.tint);
                    l.post.colorGain = jReadVec3(*pj, "colorGain", l.post.colorGain);
                    l.post.colorLift = jReadVec3(*pj, "colorLift", l.post.colorLift);
                    l.post.dofEnabled = jBool(*pj, "dofEnabled", l.post.dofEnabled);
                    l.post.dofFocusDistance =
                        jFloat(*pj, "dofFocusDistance", l.post.dofFocusDistance);
                    l.post.dofBlurScale = jFloat(*pj, "dofBlurScale", l.post.dofBlurScale);
                    l.post.vignetteEnabled = jBool(*pj, "vignetteEnabled", l.post.vignetteEnabled);
                    l.post.vignetteStrength =
                        jFloat(*pj, "vignetteStrength", l.post.vignetteStrength);
                    l.post.ssrEnabled = jBool(*pj, "ssrEnabled", l.post.ssrEnabled);
                    l.post.taaEnabled = jBool(*pj, "taaEnabled", l.post.taaEnabled);
                }
            }

            if (const auto *cj = jGet(root, "camera"); cj && cj->is_object()) {
                auto &rig = scene.rig;
                rig.mode = CameraMode(std::clamp(jInt(*cj, "mode", int(rig.mode)), 0, 2));
                rig.camera.position = jReadVec3(*cj, "position", rig.camera.position);
                rig.camera.yaw = jDouble(*cj, "yaw", rig.camera.yaw);
                rig.camera.pitch = jDouble(*cj, "pitch", rig.camera.pitch);
                rig.followOffset = jReadVec3(*cj, "followOffset", rig.followOffset);
                rig.overheadOffset = jReadVec3(*cj, "overheadOffset", rig.overheadOffset);
                rig.eyeHeight = jDouble(*cj, "eyeHeight", rig.eyeHeight);
                rig.pivotOffset = jReadVec3(*cj, "pivotOffset", rig.pivotOffset);
                rig.avoidCollisions = jBool(*cj, "avoidCollisions", rig.avoidCollisions);
                rig.collisionRadius = jDouble(*cj, "collisionRadius", rig.collisionRadius);
                rig.minFollowDistance = jDouble(*cj, "minFollowDistance", rig.minFollowDistance);
                rig.pullInSpeed = jDouble(*cj, "pullInSpeed", rig.pullInSpeed);
                rig.recoverSpeed = jDouble(*cj, "recoverSpeed", rig.recoverSpeed);
                rig.collisionMask = jU32(*cj, "collisionMask", rig.collisionMask);
                if (const auto *prj = jGet(*cj, "projection"); prj && prj->is_object()) {
                    double focal =
                        std::clamp(jDouble(*prj, "focal", rig.projection.focal), 0.2, 20.0);
                    double nearP = std::clamp(
                        jDouble(*prj, "nearPlane", rig.projection.nearPlane), 0.005, 50.0);
                    double farP = std::clamp(jDouble(*prj, "farPlane", rig.projection.farPlane),
                                             nearP + 1.0, 100000.0);
                    rig.projection = Projection::perspective(focal, nearP, farP);
                }
                savedCamTarget = jU64(*cj, "cameraTarget", 0);
            }

            if (const auto *aj = jGet(root, "audio"); aj && aj->is_object()) {
                scene.audio.setReverb(ReverbPreset(std::clamp(jInt(*aj, "reverb", 0), 0, 4)));
                if (const auto *bv = jGet(*aj, "busVolumes"); bv && bv->is_array()) {
                    for (std::size_t i = 0; i < std::min(bv->size(), audioBusCount); ++i)
                        if ((*bv)[i].is_number())
                            scene.audio.setBusVolume(AudioBus(i),
                                                     sf((*bv)[i].get<float>(), 1.f));
                }
                if (const auto *bm = jGet(*aj, "busMuted"); bm && bm->is_array()) {
                    for (std::size_t i = 0; i < std::min(bm->size(), audioBusCount); ++i)
                        if ((*bm)[i].is_boolean())
                            scene.audio.setBusMuted(AudioBus(i), (*bm)[i].get<bool>());
                }
            }
        }

        std::unordered_map<std::uint64_t, std::uint64_t> idRemap;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> pendingParents;
        std::vector<Entity> pendingInactive;
        std::size_t loaded = 0;

        if (const auto *ej = jGet(root, "entities"); ej && ej->is_array()) {
            for (const auto &item : *ej) {
                if (!item.is_object())
                    continue;
                std::uint64_t oldId = jU64(item, "id", 0);
                std::uint64_t oldParent = jU64(item, "parentId", 0);
                Entity e = (preserveIds && oldId != 0 && !sceneHasId(scene, oldId))
                               ? scene.spawnWithId(oldId, jStr(item, "name", "Entity"))
                               : scene.spawn(jStr(item, "name", "Entity"));
                if (oldId != 0)
                    idRemap[oldId] = e.uuid();
                if (oldParent != 0)
                    pendingParents.emplace_back(e.uuid(), oldParent);

                bool targetActive = true;
                applyEntityComponents(item, e, opt, &targetActive);
                if (!targetActive)
                    pendingInactive.push_back(e);
                ++loaded;
            }
        }

        // Pass 2: Restore parent-child hierarchy & cameraTarget using remapped IDs.
        for (const auto &[childId, oldParentId] : pendingParents) {
            auto it = idRemap.find(oldParentId);
            if (it == idRemap.end())
                continue;
            if (Entity child = scene.find(childId)) {
                try {
                    child.setParent(it->second);
                } catch (...) {
                    // Ignore cyclic/broken links in malformed files
                }
            }
        }
        for (Entity &inactiveEnt : pendingInactive) {
            if (auto *tag = inactiveEnt.tryGet<TagComponent>())
                tag->active = false;
        }
        if (clearExisting && savedCamTarget != 0) {
            if (auto it = idRemap.find(savedCamTarget); it != idRemap.end())
                scene.cameraTarget = it->second;
        }
        if (preserveIds) {
            std::uint64_t savedNext = jU64(root, "nextEntityId", 0);
            if (savedNext > 0)
                scene.setNextEntityId(savedNext);
        }

        return {true, loaded, {}};
    } catch (const nlohmann::json::exception &e) {
        return {false, 0, std::string("Malformed scene JSON: ") + e.what()};
    }
}

std::string serializeEntity(const Entity &entity, std::string_view assetRoot) {
    return entityToJson(entity, assetRoot).dump(2) + "\n";
}

bool applyEntitySnapshot(std::string_view json, Entity &entity, const SceneSerializeOptions &opt) {
    try {
        auto val = parseJsonString(json);
        if (!val.is_object())
            return false;
        applyEntityComponents(val, entity, opt);
        return true;
    } catch (const nlohmann::json::exception &) {
        return false;
    }
}

std::string serializeEntitySubtree(const Scene &scene, std::uint64_t rootId,
                                   std::string_view assetRoot) {
    auto ordered = collectSubtreeEntities(scene, rootId);
    if (ordered.empty())
        return {};
    nlohmann::json entitiesArr = nlohmann::json::array();
    for (const auto &ent : ordered)
        entitiesArr.push_back(entityToJson(ent, assetRoot));
    nlohmann::json root = {
        {"version", kCurrentSceneVersion},
        {"rootId", rootId},
        {"entities", std::move(entitiesArr)},
    };
    return root.dump(2) + "\n";
}

std::uint64_t deserializeEntitySubtree(std::string_view json, Scene &scene,
                                       std::uint64_t overrideParentId, bool preserveIds) {
    SceneSerializeOptions opt;
    opt.preserveIds = preserveIds;
    return deserializeEntitySubtree(json, scene, overrideParentId, opt);
}

std::uint64_t deserializeEntitySubtree(std::string_view json, Scene &scene,
                                       std::uint64_t overrideParentId,
                                       const SceneSerializeOptions &opt) {
    try {
        auto root = parseJsonString(json);
        if (!root.is_object())
            return 0;
        std::string verErr;
        if (!validateSceneVersion(root, verErr))
            return 0;
        const auto *ej = jGet(root, "entities");
        if (!ej || !ej->is_array() || ej->empty())
            return 0;

        const bool preserveIds = opt.preserveIds;
        std::uint64_t savedRootId = jU64(root, "rootId", 0);
        std::unordered_map<std::uint64_t, std::uint64_t> idRemap;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> pendingParents;
        std::vector<Entity> pendingInactive;
        std::uint64_t spawnedRootId = 0;

        for (const auto &item : *ej) {
            if (!item.is_object())
                continue;
            std::uint64_t oldId = jU64(item, "id", 0);
            std::uint64_t oldParent = jU64(item, "parentId", 0);
            Entity e = (preserveIds && oldId != 0 && !sceneHasId(scene, oldId))
                           ? scene.spawnWithId(oldId, jStr(item, "name", "Entity"))
                           : scene.spawn(jStr(item, "name", "Entity"));
            if (oldId != 0)
                idRemap[oldId] = e.uuid();
            if (spawnedRootId == 0 || (savedRootId != 0 && oldId == savedRootId))
                spawnedRootId = e.uuid();
            if (oldParent != 0)
                pendingParents.emplace_back(e.uuid(), oldParent);
            bool targetActive = true;
            applyEntityComponents(item, e, opt, &targetActive);
            if (!targetActive)
                pendingInactive.push_back(e);
        }

        for (const auto &[childId, oldParentId] : pendingParents) {
            if (childId == spawnedRootId)
                continue;
            auto it = idRemap.find(oldParentId);
            if (it == idRemap.end())
                continue;
            if (Entity child = scene.find(childId)) {
                try {
                    child.setParent(it->second);
                } catch (...) {
                }
            }
        }
        if (overrideParentId != 0 && spawnedRootId != 0) {
            if (Entity r = scene.find(spawnedRootId); r && scene.find(overrideParentId)) {
                try {
                    r.setParent(overrideParentId);
                } catch (...) {
                }
            }
        }
        for (Entity &inactiveEnt : pendingInactive) {
            if (auto *tag = inactiveEnt.tryGet<TagComponent>())
                tag->active = false;
        }
        return spawnedRootId;
    } catch (const nlohmann::json::exception &) {
        return 0;
    }
}

bool savePrefabFile(const std::string &path, const Scene &scene, std::uint64_t rootId,
                    std::string_view assetRoot) {
    if (path.empty())
        return false;
    auto ordered = collectSubtreeEntities(scene, rootId);
    if (ordered.empty())
        return false;
    if (!saveTerrainBinaries(ordered, assetRoot))
        return false;
    std::string body = serializeEntitySubtree(scene, rootId, assetRoot);
    if (body.empty())
        return false;
    return writeTextFileAtomic(path, body);
}

std::uint64_t instantiatePrefabFile(const std::string &path, Scene &scene, std::uint64_t parentId,
                                    Vec3 spawnPos, const SceneSerializeOptions &opt) {
    std::string text, err;
    if (!readTextFile(path, text, err))
        return 0;
    SceneSerializeOptions localOpt = opt;
    localOpt.preserveIds = false;
    std::uint64_t rootId = deserializeEntitySubtree(text, scene, parentId, localOpt);
    if (Entity e = scene.find(rootId))
        e.transform().position = spawnPos;
    return rootId;
}

std::string serializeMaterial(const MaterialAsset &mat, std::string_view assetRoot) {
    nlohmann::json root = materialToJson(mat, assetRoot);
    root["version"] = 1;
    return root.dump(2) + "\n";
}

std::shared_ptr<MaterialAsset> deserializeMaterial(std::string_view json,
                                                   const SceneSerializeOptions &opt) {
    try {
        auto root = parseJsonString(json);
        if (!root.is_object())
            return {};
        return parseMaterialObject(root, opt);
    } catch (const nlohmann::json::exception &) {
        return {};
    }
}

bool saveMaterialFile(const std::string &path, const MaterialAsset &mat,
                      std::string_view assetRoot) {
    return writeTextFileAtomic(path, serializeMaterial(mat, assetRoot));
}

std::shared_ptr<MaterialAsset> loadMaterialFile(const std::string &path,
                                                const SceneSerializeOptions &opt) {
    std::string text, err;
    if (!readTextFile(path, text, err))
        return {};
    auto mat = deserializeMaterial(text, opt);
    if (mat)
        mat->sourcePath = toRelativeAssetPath(path, opt.assetRoot);
    return mat;
}

bool saveFile(const std::string &path, const Scene &scene, std::string_view assetRoot) {
    if (path.empty())
        return false;
    auto ents = scene.entities();
    if (!saveTerrainBinaries(ents, assetRoot))
        return false;
    return writeTextFileAtomic(path, serialize(scene, assetRoot));
}

SceneLoadResult loadFile(const std::string &path, Scene &scene, bool clearExisting) {
    return loadFile(path, scene, clearExisting, SceneSerializeOptions{});
}

SceneLoadResult loadFile(const std::string &path, Scene &scene, bool clearExisting,
                         const SceneSerializeOptions &opt) {
    std::string text, err;
    if (!readTextFile(path, text, err))
        return {false, 0, err};
    return deserialize(text, scene, clearExisting, opt);
}

} // namespace sos::SceneSerializer
