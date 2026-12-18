#include "scene/SceneSerializer.hpp"
#include "assets/AssetCache.hpp"
#include "assets/AssetPaths.hpp"
#include "assets/ModelLoader.hpp"
#include "assets/TextureLoader.hpp"
#include "audio/AudioLoader.hpp"
#include "mesh/PrimitiveFactory.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/JsonHelpers.hpp"
#include "scene/Scene.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <sstream>
#include <unordered_map>
#include <variant>
#include <vector>

namespace sos::SceneSerializer {
namespace {

// --- Minimal zero-dependency JSON DOM & recursive-descent parser ---
struct JsonVal {
    using Arr = std::vector<JsonVal>;
    using Obj = std::map<std::string, JsonVal>;
    std::variant<std::nullptr_t, bool, std::uint64_t, double, std::string, Arr, Obj> v = nullptr;

    bool isObj() const { return std::holds_alternative<Obj>(v); }
    bool isArr() const { return std::holds_alternative<Arr>(v); }
    bool isNum() const {
        return std::holds_alternative<double>(v) || std::holds_alternative<std::uint64_t>(v);
    }
    bool isBool() const { return std::holds_alternative<bool>(v); }
    bool isStr() const { return std::holds_alternative<std::string>(v); }

    double asDouble() const {
        if (std::holds_alternative<double>(v))
            return std::get<double>(v);
        if (std::holds_alternative<std::uint64_t>(v))
            return double(std::get<std::uint64_t>(v));
        return 0.0;
    }

    const JsonVal *get(const std::string &k) const {
        if (!isObj())
            return nullptr;
        const auto &o = std::get<Obj>(v);
        auto it = o.find(k);
        return it == o.end() ? nullptr : &it->second;
    }
    double num(const std::string &k, double fb = 0.0) const {
        if (auto *p = get(k); p && p->isNum()) {
            double d = p->asDouble();
            return std::isfinite(d) ? d : fb;
        }
        return fb;
    }
    float flt(const std::string &k, float fb = 0.f) const {
        double d = num(k, double(fb));
        if (!std::isfinite(d))
            return fb;
        double clamped = std::clamp(d, double(std::numeric_limits<float>::lowest()),
                                    double(std::numeric_limits<float>::max()));
        return float(clamped);
    }
    int i32(const std::string &k, int fb = 0) const {
        double d = num(k, double(fb));
        if (!std::isfinite(d))
            return fb;
        double clamped = std::clamp(d, double(std::numeric_limits<int>::min()),
                                    double(std::numeric_limits<int>::max()));
        return int(std::llround(clamped));
    }
    std::uint32_t u32(const std::string &k, std::uint32_t fb = 0) const {
        if (auto *p = get(k); p && std::holds_alternative<std::uint64_t>(p->v)) {
            std::uint64_t val = std::get<std::uint64_t>(p->v);
            return std::uint32_t(
                std::min<std::uint64_t>(val, std::numeric_limits<std::uint32_t>::max()));
        }
        double d = num(k, double(fb));
        if (!std::isfinite(d))
            return fb;
        double clamped = std::clamp(d, 0.0, double(std::numeric_limits<std::uint32_t>::max()));
        return std::uint32_t(std::llround(clamped));
    }
    std::uint64_t u64(const std::string &k, std::uint64_t fb = 0) const {
        if (auto *p = get(k)) {
            if (std::holds_alternative<std::uint64_t>(p->v))
                return std::get<std::uint64_t>(p->v);
            if (std::holds_alternative<double>(p->v)) {
                double d = std::get<double>(p->v);
                if (!std::isfinite(d) || d < 0.0)
                    return fb;
                constexpr double maxSafe = 9007199254740991.0; // 2^53 - 1
                double clamped = std::min(d, maxSafe);
                return std::uint64_t(std::llround(clamped));
            }
        }
        return fb;
    }
    bool flag(const std::string &k, bool fb = false) const {
        if (auto *p = get(k); p && p->isBool())
            return std::get<bool>(p->v);
        return fb;
    }
    std::string str(const std::string &k, std::string fb = {}) const {
        if (auto *p = get(k); p && p->isStr())
            return std::get<std::string>(p->v);
        return fb;
    }
    Vec3 vec3(const std::string &k, Vec3 fb = {}) const {
        if (auto *p = get(k); p && p->isArr()) {
            const auto &a = std::get<Arr>(p->v);
            if (a.size() >= 3 && a[0].isNum() && a[1].isNum() && a[2].isNum())
                return {a[0].asDouble(), a[1].asDouble(), a[2].asDouble()};
        }
        return fb;
    }
    std::optional<Quat> optQuat(const std::string &k) const {
        if (auto *p = get(k); p && p->isArr()) {
            const auto &a = std::get<Arr>(p->v);
            if (a.size() >= 4 && a[0].isNum() && a[1].isNum() && a[2].isNum() && a[3].isNum())
                return glm::normalize(Quat{float(a[3].asDouble()), float(a[0].asDouble()),
                                           float(a[1].asDouble()), float(a[2].asDouble())});
        }
        return {};
    }
};

class JsonParser {
    std::string_view src;

    static JsonVal convert(const nlohmann::json &j) {
        JsonVal out;
        if (j.is_object()) {
            JsonVal::Obj obj;
            for (auto it = j.begin(); it != j.end(); ++it)
                obj.emplace(it.key(), convert(it.value()));
            out.v = std::move(obj);
        } else if (j.is_array()) {
            JsonVal::Arr arr;
            arr.reserve(j.size());
            for (const auto &el : j)
                arr.push_back(convert(el));
            out.v = std::move(arr);
        } else if (j.is_string()) {
            out.v = j.get<std::string>();
        } else if (j.is_boolean()) {
            out.v = j.get<bool>();
        } else if (j.is_number_unsigned()) {
            out.v = j.get<std::uint64_t>();
        } else if (j.is_number()) {
            out.v = j.get<double>();
        }
        return out;
    }

  public:
    explicit JsonParser(std::string_view s) : src(s) {}

    bool parseValue(JsonVal &out) {
        if (src.size() >= 3 && static_cast<unsigned char>(src[0]) == 0xEF &&
            static_cast<unsigned char>(src[1]) == 0xBB &&
            static_cast<unsigned char>(src[2]) == 0xBF) {
            src.remove_prefix(3);
        }
        try {
            auto j = nlohmann::json::parse(src);
            out = convert(j);
            return true;
        } catch (...) {
            return false;
        }
    }

    bool atEnd() const { return true; }
};

// --- Indented JSON writer helpers ---
void writeEscaped(std::ostringstream &out, std::string_view s) {
    out << '"';
    for (char c : s) {
        switch (c) {
        case '"': out << "\\\""; break;
        case '\\': out << "\\\\"; break;
        case '\n': out << "\\n"; break;
        case '\r': out << "\\r"; break;
        case '\t': out << "\\t"; break;
        default: out << c; break;
        }
    }
    out << '"';
}

void writeVec3(std::ostringstream &out, Vec3 v) {
    out << "[" << v.x << ", " << v.y << ", " << v.z << "]";
}

void writeQuat(std::ostringstream &out, Quat q) {
    out << "[" << q.x << ", " << q.y << ", " << q.z << ", " << q.w << "]";
}

std::string toRelativeAssetPath(std::string_view rawPath, std::string_view assetRoot) {
    if (rawPath.empty())
        return {};
    std::string normalized(rawPath);
    std::replace(normalized.begin(), normalized.end(), '\\', '/');
    if (assetRoot.empty())
        return normalized;
    std::error_code ec;
    auto p = AssetPaths::utf8ToPath(normalized);
    auto r = AssetPaths::utf8ToPath(std::string(assetRoot));
    if (p.is_absolute()) {
        auto rel = std::filesystem::relative(p, r, ec);
        if (!ec && !rel.empty()) {
            std::string rs = AssetPaths::pathToUtf8(rel);
            std::replace(rs.begin(), rs.end(), '\\', '/');
            if (rs.rfind("..", 0) != 0)
                return rs;
        }
    }
    return normalized;
}

std::filesystem::path resolveAssetFilePath(std::string_view relOrAbs,
                                           const SceneSerializeOptions &opt) {
    auto p = AssetPaths::utf8ToPath(std::string(relOrAbs));
    if (p.is_absolute() || opt.assetRoot.empty())
        return p;
    return AssetPaths::utf8ToPath(opt.assetRoot) / p;
}

TextureImagePtr loadTextureAsset(std::string_view pathStr, bool srgb,
                                 const SceneSerializeOptions &opt) {
    if (pathStr.empty())
        return {};
    auto full = resolveAssetFilePath(pathStr, opt);
    auto res = opt.assets ? opt.assets->texture(full, srgb, true)
                          : (srgb ? TextureLoader::loadAlbedo(full, true)
                                  : TextureLoader::loadLinear(full, true));
    if (res && res.value) {
        auto mut = std::const_pointer_cast<TextureImage>(res.value);
        mut->sourcePath = toRelativeAssetPath(pathStr, opt.assetRoot);
        return res.value;
    }
    return {};
}

AudioClipPtr loadAudioAsset(std::string_view pathStr, const SceneSerializeOptions &opt) {
    if (pathStr.empty())
        return {};
    auto full = resolveAssetFilePath(pathStr, opt);
    auto res = opt.assets ? opt.assets->sound(full) : AudioLoader::load(full);
    if (res && res.value) {
        auto mut = std::const_pointer_cast<AudioClip>(res.value);
        mut->sourcePath = toRelativeAssetPath(pathStr, opt.assetRoot);
        return res.value;
    }
    return {};
}

bool readTextFile(const std::string &path, std::string &outText, std::string &outErr) {
    if (path.empty()) {
        outErr = "Empty file path";
        return false;
    }
    auto fsPath = AssetPaths::utf8ToPath(path);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(fsPath, ec) || ec) {
        outErr = "Could not open file: " + path;
        return false;
    }
    auto fsz = std::filesystem::file_size(fsPath, ec);
    constexpr std::uintmax_t kMaxSceneBytes = 64ull * 1024ull * 1024ull;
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
        std::uint8_t(outText[1]) == 0xBB && std::uint8_t(outText[2]) == 0xBF)
        outText.erase(0, 3);
    return true;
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
    if (mc.asset == PrimitiveFactory::createCube()) return "cube";
    if (mc.asset == PrimitiveFactory::createSphere()) return "sphere";
    if (mc.asset == PrimitiveFactory::createPlane()) return "plane";
    if (mc.asset == PrimitiveFactory::createCylinder()) return "cylinder";
    return {};
}

MeshAsset resolvePrimitiveTag(std::string_view tag) {
    if (tag == "cube") return PrimitiveFactory::createCube();
    if (tag == "sphere") return PrimitiveFactory::createSphere();
    if (tag == "plane") return PrimitiveFactory::createPlane();
    if (tag == "cylinder") return PrimitiveFactory::createCylinder();
    return {};
}

void writeMaterialFields(std::ostringstream &out, const MaterialAsset &mat,
                         std::string_view assetRoot, std::string_view indent) {
    out << indent << "\"baseColor\": "; writeVec3(out, mat.baseColor); out << ",\n";
    out << indent << "\"roughness\": " << mat.roughness << ",\n";
    out << indent << "\"metallic\": " << mat.metallic << ",\n";
    out << indent << "\"emission\": " << mat.emission << ",\n";
    out << indent << "\"emissiveColor\": "; writeVec3(out, mat.emissiveColor); out << ",\n";
    out << indent << "\"uvScale\": " << mat.uvScale << ",\n";
    out << indent << "\"texture\": " << int(mat.texture) << ",\n";
    out << indent << "\"proceduralRelief\": " << (mat.proceduralRelief ? "true" : "false") << ",\n";
    out << indent << "\"normalStrength\": " << mat.normalStrength << ",\n";
    out << indent << "\"heightScale\": " << mat.heightScale << ",\n";
    out << indent << "\"aoStrength\": " << mat.aoStrength << ",\n";
    out << indent << "\"metallicRoughnessPacked\": "
        << (mat.metallicRoughnessPacked ? "true" : "false") << ",\n";
    out << indent << "\"triplanar\": " << (mat.triplanar ? "true" : "false") << ",\n";
    out << indent << "\"planarReflection\": " << (mat.planarReflection ? "true" : "false") << ",\n";
    out << indent << "\"doubleSided\": " << (mat.doubleSided ? "true" : "false") << ",\n";
    out << indent << "\"alphaMode\": " << int(mat.alphaMode) << ",\n";
    out << indent << "\"blendStyle\": " << int(mat.blendStyle) << ",\n";
    out << indent << "\"opacity\": " << mat.opacity << ",\n";
    out << indent << "\"alphaCutoff\": " << mat.alphaCutoff << ",\n";
    out << indent << "\"shadingModel\": " << int(mat.shadingModel) << ",\n";
    out << indent << "\"clearCoat\": " << mat.clearCoat << ",\n";
    out << indent << "\"clearCoatRoughness\": " << mat.clearCoatRoughness << ",\n";
    out << indent << "\"reflectance\": " << mat.reflectance << ",\n";
    out << indent << "\"subsurface\": " << mat.subsurface << ",\n";
    out << indent << "\"subsurfaceColor\": "; writeVec3(out, mat.subsurfaceColor); out << ",\n";
    out << indent << "\"toonSteps\": " << mat.toonSteps << ",\n";
    out << indent << "\"toonSmoothness\": " << mat.toonSmoothness << ",\n";
    out << indent << "\"shadowTint\": "; writeVec3(out, mat.shadowTint); out << ",\n";
    out << indent << "\"rimColor\": "; writeVec3(out, mat.rimColor); out << ",\n";
    out << indent << "\"rimStrength\": " << mat.rimStrength << ",\n";
    out << indent << "\"rimPower\": " << mat.rimPower;
    if (!mat.sourcePath.empty()) {
        out << ",\n" << indent << "\"sourcePath\": ";
        writeEscaped(out, toRelativeAssetPath(mat.sourcePath, assetRoot));
    }
    auto writeTex = [&](const char *key, const TextureImagePtr &tex) {
        if (tex && !tex->sourcePath.empty()) {
            out << ",\n" << indent << "\"" << key << "\": ";
            writeEscaped(out, toRelativeAssetPath(tex->sourcePath, assetRoot));
        }
    };
    writeTex("albedoPath", mat.customAlbedo);
    writeTex("normalPath", mat.customNormal);
    writeTex("heightPath", mat.customHeight);
    writeTex("roughnessPath", mat.customRoughness);
    writeTex("aoPath", mat.customAo);
    writeTex("emissivePath", mat.customEmissive);
    out << "\n";
}

std::shared_ptr<MaterialAsset> parseMaterialObject(const JsonVal &matj,
                                                   const SceneSerializeOptions &opt,
                                                   const MaterialPtr &fallbackPrev = {}) {
    auto mat = std::make_shared<MaterialAsset>();
    mat->baseColor = matj.vec3("baseColor", mat->baseColor);
    mat->roughness = matj.flt("roughness", mat->roughness);
    mat->metallic = matj.flt("metallic", mat->metallic);
    mat->emission = matj.flt("emission", mat->emission);
    mat->emissiveColor = matj.vec3("emissiveColor", mat->emissiveColor);
    mat->uvScale = matj.flt("uvScale", mat->uvScale);
    mat->texture = ProceduralTexture(std::clamp(matj.i32("texture", 0), 0, 7));
    mat->proceduralRelief = matj.flag("proceduralRelief", false);
    mat->normalStrength = matj.flt("normalStrength", 1.f);
    mat->heightScale = matj.flt("heightScale", 0.f);
    mat->aoStrength = matj.flt("aoStrength", 1.f);
    mat->metallicRoughnessPacked = matj.flag("metallicRoughnessPacked", false);
    mat->triplanar = matj.flag("triplanar", false);
    mat->planarReflection = matj.flag("planarReflection", false);
    mat->doubleSided = matj.flag("doubleSided", false);
    mat->alphaMode = AlphaMode(std::clamp(matj.i32("alphaMode", 0), 0, 2));
    mat->blendStyle = BlendStyle(std::clamp(matj.i32("blendStyle", 0), 0, 1));
    mat->opacity = matj.flt("opacity", 1.f);
    mat->alphaCutoff = matj.flt("alphaCutoff", 0.5f);
    mat->shadingModel = ShadingModel(std::clamp(matj.i32("shadingModel", 0), 0, 2));
    mat->clearCoat = matj.flt("clearCoat", 0.f);
    mat->clearCoatRoughness = matj.flt("clearCoatRoughness", 0.1f);
    mat->reflectance = matj.flt("reflectance", 0.5f);
    mat->subsurface = matj.flt("subsurface", 0.f);
    mat->subsurfaceColor = matj.vec3("subsurfaceColor", mat->subsurfaceColor);
    mat->toonSteps = matj.i32("toonSteps", 3);
    mat->toonSmoothness = matj.flt("toonSmoothness", 0.08f);
    mat->shadowTint = matj.vec3("shadowTint", mat->shadowTint);
    mat->rimColor = matj.vec3("rimColor", mat->rimColor);
    mat->rimStrength = matj.flt("rimStrength", 0.f);
    mat->rimPower = matj.flt("rimPower", 3.0f);
    mat->sourcePath = matj.str("sourcePath");

    auto loadSlot = [&](const char *key, bool srgb, const TextureImagePtr &prevTex) -> TextureImagePtr {
        std::string p = matj.str(key);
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

void writeEntityJson(std::ostringstream &out, const Entity &e, std::string_view assetRoot = {}) {
    out << "    {\n";
    out << "      \"id\": " << e.uuid() << ",\n";
    out << "      \"parentId\": " << e.parentId() << ",\n";
    out << "      \"name\": "; writeEscaped(out, e.name()); out << ",\n";
    const auto &tr = e.transform();
    out << "      \"transform\": {\n";
    out << "        \"position\": "; writeVec3(out, tr.position); out << ",\n";
    out << "        \"rotation\": "; writeVec3(out, tr.rotation); out << ",\n";
    out << "        \"scale\": "; writeVec3(out, tr.scale);
    if (tr.orientation) {
        out << ",\n        \"orientation\": ";
        writeQuat(out, *tr.orientation);
    }
    out << "\n      }";

    if (const auto *mp = e.tryGet<MeshComponent>()) {
        const auto &m = *mp;
        out << ",\n      \"mesh\": {\n";
        out << "        \"source\": "; writeEscaped(out, detectPrimitiveTag(m, assetRoot)); out << ",\n";
        out << "        \"tint\": "; writeVec3(out, m.tint); out << ",\n";
        out << "        \"emission\": " << m.emission << ",\n";
        out << "        \"visible\": " << (m.visible ? "true" : "false") << ",\n";
        out << "        \"castsShadow\": " << (m.castsShadow ? "true" : "false") << ",\n";
        out << "        \"doubleSided\": " << (m.doubleSided ? "true" : "false") << ",\n";
        out << "        \"maxDrawDistance\": " << m.maxDrawDistance << ",\n";
        out << "        \"shadowMaxDistance\": " << m.shadowMaxDistance;
        if (m.material) {
            out << ",\n        \"material\": {\n";
            writeMaterialFields(out, *m.material, assetRoot, "          ");
            out << "        }";
        }
        out << "\n      }";
    }

    if (const auto *cp = e.tryGet<ColliderComponent>()) {
        const auto &c = *cp;
        out << ",\n      \"collider\": {\n";
        out << "        \"shape\": " << int(c.shape) << ",\n";
        out << "        \"half\": "; writeVec3(out, c.half); out << ",\n";
        out << "        \"offset\": "; writeVec3(out, c.offset); out << ",\n";
        out << "        \"radius\": " << c.radius << ",\n";
        out << "        \"segment\": " << c.segment << ",\n";
        out << "        \"isTrigger\": " << (c.isTrigger ? "true" : "false") << ",\n";
        out << "        \"layer\": " << c.layer << ",\n";
        out << "        \"mask\": " << c.mask << "\n";
        out << "      }";
    }

    if (const auto *bp = e.tryGet<RigidBodyComponent>()) {
        const auto &b = *bp;
        out << ",\n      \"body\": {\n";
        out << "        \"motion\": " << int(b.motion) << ",\n";
        out << "        \"velocity\": "; writeVec3(out, b.velocity); out << ",\n";
        out << "        \"inverseMass\": " << b.inverseMass << ",\n";
        out << "        \"mass\": " << b.mass << ",\n";
        out << "        \"gravity\": " << b.gravity << ",\n";
        out << "        \"friction\": " << b.friction << ",\n";
        out << "        \"restitution\": " << b.restitution << ",\n";
        out << "        \"linearDamping\": " << b.linearDamping << ",\n";
        out << "        \"angularDamping\": " << b.angularDamping << ",\n";
        out << "        \"lockRotationX\": " << (b.lockRotationX ? "true" : "false") << ",\n";
        out << "        \"lockRotationY\": " << (b.lockRotationY ? "true" : "false") << ",\n";
        out << "        \"lockRotationZ\": " << (b.lockRotationZ ? "true" : "false") << "\n";
        out << "      }";
    }

    if (const auto *ccp = e.tryGet<CharacterControllerComponent>()) {
        const auto &cc = *ccp;
        out << ",\n      \"characterController\": {\n";
        out << "        \"radius\": " << cc.radius << ",\n";
        out << "        \"height\": " << cc.height << ",\n";
        out << "        \"maxSlopeAngleDeg\": " << cc.maxSlopeAngleDeg << ",\n";
        out << "        \"stepUpHeight\": " << cc.stepUpHeight << ",\n";
        out << "        \"walkSpeed\": " << cc.walkSpeed << ",\n";
        out << "        \"jumpSpeed\": " << cc.jumpSpeed << ",\n";
        out << "        \"gravityScale\": " << cc.gravityScale << "\n";
        out << "      }";
    }

    if (const auto *plp = e.tryGet<PointLightComponent>()) {
        const auto &pl = *plp;
        out << ",\n      \"pointLight\": {\n";
        out << "        \"color\": "; writeVec3(out, pl.color); out << ",\n";
        out << "        \"intensity\": " << pl.intensity << ",\n";
        out << "        \"range\": " << pl.range << ",\n";
        out << "        \"direction\": "; writeVec3(out, pl.direction); out << ",\n";
        out << "        \"innerConeCos\": " << pl.innerConeCos << ",\n";
        out << "        \"outerConeCos\": " << pl.outerConeCos << ",\n";
        out << "        \"castsShadow\": " << (pl.castsShadow ? "true" : "false") << "\n";
        out << "      }";
    }

    if (const auto *gmp = e.tryGet<GltfModelComponent>()) {
        out << ",\n      \"gltfModel\": {\n";
        out << "        \"path\": "; writeEscaped(out, toRelativeAssetPath(gmp->path, assetRoot)); out << ",\n";
        out << "        \"activeClip\": " << gmp->activeClip << ",\n";
        out << "        \"playing\": " << (gmp->playing ? "true" : "false") << ",\n";
        out << "        \"loop\": " << (gmp->loop ? "true" : "false") << ",\n";
        out << "        \"speed\": " << gmp->speed << "\n";
        out << "      }";
    }

    if (const auto *rpp = e.tryGet<ReflectionProbeComponent>()) {
        const auto &rp = *rpp;
        out << ",\n      \"reflectionProbe\": {\n";
        out << "        \"radius\": " << rp.radius << ",\n";
        out << "        \"intensity\": " << rp.intensity << "\n";
        out << "      }";
    }

    if (const auto *ptp = e.tryGet<ParticleEmitterComponent>()) {
        const auto &pt = *ptp;
        out << ",\n      \"particles\": {\n";
        out << "        \"shape\": " << int(pt.shape) << ",\n";
        out << "        \"sprite\": " << int(pt.sprite) << ",\n";
        out << "        \"blend\": " << int(pt.blend) << ",\n";
        out << "        \"playing\": " << (pt.playing ? "true" : "false") << ",\n";
        out << "        \"worldSpace\": " << (pt.worldSpace ? "true" : "false") << ",\n";
        out << "        \"stretchWithVelocity\": " << (pt.stretchWithVelocity ? "true" : "false") << ",\n";
        out << "        \"stretchFactor\": " << pt.stretchFactor << ",\n";
        out << "        \"rotationSpeedMin\": " << pt.rotationSpeedMin << ",\n";
        out << "        \"rotationSpeedMax\": " << pt.rotationSpeedMax << ",\n";
        out << "        \"localOffset\": "; writeVec3(out, pt.localOffset); out << ",\n";
        out << "        \"rate\": " << pt.rate << ",\n";
        out << "        \"maxParticles\": " << pt.maxParticles << ",\n";
        out << "        \"shapeExtents\": "; writeVec3(out, pt.shapeExtents); out << ",\n";
        out << "        \"direction\": "; writeVec3(out, pt.direction); out << ",\n";
        out << "        \"lifetimeMin\": " << pt.lifetimeMin << ",\n";
        out << "        \"lifetimeMax\": " << pt.lifetimeMax << ",\n";
        out << "        \"speedMin\": " << pt.speedMin << ",\n";
        out << "        \"speedMax\": " << pt.speedMax << ",\n";
        out << "        \"spread\": " << pt.spread << ",\n";
        out << "        \"gravity\": "; writeVec3(out, pt.gravity); out << ",\n";
        out << "        \"drag\": " << pt.drag << ",\n";
        out << "        \"sizeStart\": " << pt.sizeStart << ",\n";
        out << "        \"sizeEnd\": " << pt.sizeEnd << ",\n";
        out << "        \"colorStart\": "; writeVec3(out, pt.colorStart); out << ",\n";
        out << "        \"colorEnd\": "; writeVec3(out, pt.colorEnd); out << ",\n";
        out << "        \"opacityStart\": " << pt.opacityStart << ",\n";
        out << "        \"opacityEnd\": " << pt.opacityEnd << ",\n";
        out << "        \"emissionStart\": " << pt.emissionStart << ",\n";
        out << "        \"emissionEnd\": " << pt.emissionEnd << ",\n";
        out << "        \"bounceFloor\": " << (pt.bounceFloor ? "true" : "false") << ",\n";
        out << "        \"floorY\": " << pt.floorY << ",\n";
        out << "        \"restitution\": " << pt.restitution << ",\n";
        out << "        \"seed\": " << pt.seed;
        if (pt.customSprite && !pt.customSprite->sourcePath.empty()) {
            out << ",\n        \"customSpritePath\": ";
            writeEscaped(out, toRelativeAssetPath(pt.customSprite->sourcePath, assetRoot));
        }
        out << "\n      }";
    }

    if (const auto *trp = e.tryGet<TrailComponent>()) {
        const auto &tr = *trp;
        out << ",\n      \"trail\": {\n";
        out << "        \"emitting\": " << (tr.emitting ? "true" : "false") << ",\n";
        out << "        \"lifetime\": " << tr.lifetime << ",\n";
        out << "        \"minVertexDistance\": " << tr.minVertexDistance << ",\n";
        out << "        \"maxPoints\": " << tr.maxPoints << ",\n";
        out << "        \"widthStart\": " << tr.widthStart << ",\n";
        out << "        \"widthEnd\": " << tr.widthEnd << ",\n";
        out << "        \"colorStart\": "; writeVec3(out, tr.colorStart); out << ",\n";
        out << "        \"colorEnd\": "; writeVec3(out, tr.colorEnd); out << ",\n";
        out << "        \"opacityStart\": " << tr.opacityStart << ",\n";
        out << "        \"opacityEnd\": " << tr.opacityEnd << ",\n";
        out << "        \"emission\": " << tr.emission << ",\n";
        out << "        \"blend\": " << int(tr.blend) << "\n";
        out << "      }";
    }

    if (const auto *asp = e.tryGet<AudioSourceComponent>()) {
        const auto &as = *asp;
        std::string cPath = !as.clipPath.empty() ? as.clipPath
                                                 : (as.clip ? as.clip->sourcePath : std::string{});
        out << ",\n      \"audioSource\": {\n";
        out << "        \"clipPath\": "; writeEscaped(out, toRelativeAssetPath(cPath, assetRoot)); out << ",\n";
        out << "        \"bus\": " << int(as.bus) << ",\n";
        out << "        \"volume\": " << as.volume << ",\n";
        out << "        \"pitch\": " << as.pitch << ",\n";
        out << "        \"loop\": " << (as.loop ? "true" : "false") << ",\n";
        out << "        \"playOnStart\": " << (as.playOnStart ? "true" : "false") << ",\n";
        out << "        \"spatial\": " << (as.spatial ? "true" : "false") << ",\n";
        out << "        \"minDistance\": " << as.minDistance << ",\n";
        out << "        \"maxDistance\": " << as.maxDistance << ",\n";
        out << "        \"rolloff\": " << as.rolloff << ",\n";
        out << "        \"attenuation\": " << int(as.attenuation) << ",\n";
        out << "        \"dopplerFactor\": " << as.dopplerFactor << ",\n";
        out << "        \"reverbSend\": " << as.reverbSend << ",\n";
        out << "        \"lowPassCutoff\": " << as.lowPassCutoff << "\n";
        out << "      }";
    }

    if (const auto *tp = e.tryGet<TerrainComponent>(); tp && tp->asset && tp->asset->valid()) {
        const auto &tc = *tp;
        const auto &ta = *tc.asset;
        std::string tPath = !tc.terrainPath.empty() ? tc.terrainPath : ta.sourcePath;
        if (!tPath.empty() && !assetRoot.empty()) {
            auto full = AssetPaths::utf8ToPath(std::string(assetRoot)) /
                        AssetPaths::utf8ToPath(toRelativeAssetPath(tPath, assetRoot));
            ta.saveBinary(AssetPaths::pathToUtf8(full));
        }
        out << ",\n      \"terrain\": {\n";
        out << "        \"terrainPath\": "; writeEscaped(out, toRelativeAssetPath(tPath, assetRoot)); out << ",\n";
        out << "        \"width\": " << ta.width << ",\n";
        out << "        \"height\": " << ta.height << ",\n";
        out << "        \"cellSize\": " << ta.cellSize << ",\n";
        out << "        \"visible\": " << (tc.visible ? "true" : "false") << ",\n";
        out << "        \"castsShadow\": " << (tc.castsShadow ? "true" : "false") << ",\n";
        out << "        \"layer\": " << tc.layer << ",\n";
        out << "        \"mask\": " << tc.mask << ",\n";
        out << "        \"layers\": [\n";
        for (int li = 0; li < 4; ++li) {
            const auto &ly = ta.layers[std::size_t(li)];
            out << "          {\"name\": "; writeEscaped(out, ly.name);
            out << ", \"texture\": " << int(ly.texture);
            out << ", \"uvScale\": " << ly.uvScale;
            out << ", \"roughness\": " << ly.roughness;
            out << ", \"metallic\": " << ly.metallic;
            out << ", \"normalStrength\": " << ly.normalStrength;
            out << ", \"tint\": "; writeVec3(out, ly.tint);
            if (ly.customAlbedo && !ly.customAlbedo->sourcePath.empty()) {
                out << ", \"albedoPath\": ";
                writeEscaped(out, toRelativeAssetPath(ly.customAlbedo->sourcePath, assetRoot));
            }
            if (ly.customNormal && !ly.customNormal->sourcePath.empty()) {
                out << ", \"normalPath\": ";
                writeEscaped(out, toRelativeAssetPath(ly.customNormal->sourcePath, assetRoot));
            }
            out << "}" << (li < 3 ? ",\n" : "\n");
        }
        out << "        ]\n      }";
    }

    if (const auto *scp = e.tryGet<ScriptComponent>()) {
        const auto &sc = *scp;
        out << ",\n      \"script\": {\n";
        out << "        \"enabled\": " << (sc.enabled ? "true" : "false") << ",\n";
        out << "        \"behaviorId\": "; writeEscaped(out, sc.behaviorId); out << ",\n";
        out << "        \"properties\": {";
        bool firstProp = true;
        for (const auto &[pk, pv] : sc.properties) {
            if (!firstProp)
                out << ", ";
            firstProp = false;
            writeEscaped(out, pk);
            out << ": ";
            writeEscaped(out, pv);
        }
        out << "},\n";
        out << "        \"rules\": [\n";
        for (std::size_t ri = 0; ri < sc.rules.size(); ++ri) {
            const auto &r = sc.rules[ri];
            out << "          {\"enabled\": " << (r.enabled ? "true" : "false")
                << ", \"trigger\": " << int(r.trigger)
                << ", \"action\": " << int(r.action)
                << ", \"interval\": " << r.interval
                << ", \"keyName\": ";
            writeEscaped(out, r.keyName);
            out << ", \"vecParam\": ";
            writeVec3(out, r.vecParam);
            out << ", \"floatParam\": " << r.floatParam
                << ", \"stringParam\": ";
            writeEscaped(out, r.stringParam);
            out << "}";
            if (ri + 1 < sc.rules.size())
                out << ",";
            out << "\n";
        }
        out << "        ]\n      }";
    }

    out << "\n    }";
}

void applyEntityComponents(const JsonVal &item, Entity &e, const SceneSerializeOptions &opt = {}) {
    e.name() = item.str("name", e.name());
    if (const auto *tj = item.get("transform"); tj && tj->isObj()) {
        auto &tr = e.transform();
        tr.position = tj->vec3("position", {});
        tr.rotation = tj->vec3("rotation", {});
        tr.scale = tj->vec3("scale", {1, 1, 1});
        tr.orientation = tj->optQuat("orientation");
        tr.hasPrevious = false;
        tr.dirty = true;
    }

    if (const auto *mj = item.get("mesh"); mj && mj->isObj()) {
        std::string srcTag = mj->str("source");
        MeshComponent mc;
        mc.sourceTag = srcTag;
        mc.asset = resolvePrimitiveTag(srcTag);
        if (!mc.asset && srcTag.rfind("asset:", 0) == 0) {
            auto hashPos = srcTag.rfind('#');
            std::string relPath =
                hashPos != std::string::npos ? srcTag.substr(6, hashPos - 6) : srcTag.substr(6);
            std::size_t smIdx = 0;
            if (hashPos != std::string::npos) {
                try {
                    smIdx = std::stoull(srcTag.substr(hashPos + 1));
                } catch (...) {
                    smIdx = 0;
                }
            }
            auto full = resolveAssetFilePath(relPath, opt);
            auto mres = opt.assets ? opt.assets->model(full) : ModelLoader::load(full);
            if (mres && mres.value && smIdx < mres.value->subMeshes.size()) {
                const auto &sm = mres.value->subMeshes[smIdx];
                mc.asset = sm.mesh;
                mc.uvs = sm.uvs;
                mc.skin = sm.skin;
                mc.material = sm.material;
            }
        }
        const auto *prevMesh = e.tryGet<MeshComponent>();
        if (!mc.asset && prevMesh && prevMesh->asset) {
            mc.asset = prevMesh->asset;
            mc.uvs = prevMesh->uvs;
            mc.skin = prevMesh->skin;
        }
        mc.tint = mj->vec3("tint", {1, 1, 1});
        mc.emission = mj->flt("emission", 0.f);
        mc.visible = mj->flag("visible", true);
        mc.castsShadow = mj->flag("castsShadow", true);
        mc.doubleSided = mj->flag("doubleSided", false);
        mc.maxDrawDistance = std::max(0.f, mj->flt("maxDrawDistance", 0.f));
        mc.shadowMaxDistance = std::max(0.f, mj->flt("shadowMaxDistance", 0.f));
        if (const auto *matj = mj->get("material"); matj && matj->isObj()) {
            MaterialPtr prevMat = prevMesh ? prevMesh->material : MaterialPtr{};
            if (!prevMat)
                prevMat = mc.material;
            mc.material = parseMaterialObject(*matj, opt, prevMat);
        }
        e.emplace<MeshComponent>(std::move(mc));
    } else {
        e.remove<MeshComponent>();
    }

    if (const auto *colj = item.get("collider"); colj && colj->isObj()) {
        ColliderComponent c;
        c.shape = Shape(std::clamp(colj->i32("shape", int(Shape::Box)), 0, 4));
        c.half = colj->vec3("half", {.5f, .5f, .5f});
        c.offset = colj->vec3("offset", {0.f, 0.f, 0.f});
        c.radius = colj->num("radius", .5);
        c.segment = colj->num("segment", 0.0);
        c.isTrigger = colj->flag("isTrigger", false);
        c.layer = colj->u32("layer", PhysicsLayer::Default);
        c.mask = colj->u32("mask", PhysicsLayer::All);
        e.emplace<ColliderComponent>(c);
    } else {
        e.remove<ColliderComponent>();
    }

    if (const auto *bj = item.get("body"); bj && bj->isObj()) {
        RigidBodyComponent b;
        b.motion = MotionType(std::clamp(bj->i32("motion", int(MotionType::Dynamic)), 0, 2));
        b.velocity = bj->vec3("velocity", {});
        b.inverseMass = bj->num("inverseMass", 1.0);
        b.mass = bj->flt("mass", 1.0f);
        b.gravity = bj->num("gravity", 1.0);
        b.friction = bj->num("friction", .55);
        b.restitution = bj->num("restitution", 0.0);
        b.linearDamping = bj->flt("linearDamping", 0.05f);
        b.angularDamping = bj->flt("angularDamping", 0.05f);
        b.lockRotationX = bj->flag("lockRotationX", false);
        b.lockRotationY = bj->flag("lockRotationY", false);
        b.lockRotationZ = bj->flag("lockRotationZ", false);
        e.emplace<RigidBodyComponent>(b);
    } else {
        e.remove<RigidBodyComponent>();
    }

    if (const auto *ccj = item.get("characterController"); ccj && ccj->isObj()) {
        CharacterControllerComponent cc;
        cc.radius = ccj->flt("radius", 0.4f);
        cc.height = ccj->flt("height", 1.8f);
        cc.maxSlopeAngleDeg = ccj->flt("maxSlopeAngleDeg", 45.0f);
        cc.stepUpHeight = ccj->flt("stepUpHeight", 0.35f);
        cc.walkSpeed = ccj->flt("walkSpeed", 6.0f);
        cc.jumpSpeed = ccj->flt("jumpSpeed", 7.5f);
        cc.gravityScale = ccj->flt("gravityScale", 1.0f);
        e.emplace<CharacterControllerComponent>(cc);
    } else {
        e.remove<CharacterControllerComponent>();
    }

    if (const auto *plj = item.get("pointLight"); plj && plj->isObj()) {
        PointLightComponent pl;
        pl.color = plj->vec3("color", {1, 1, 1});
        pl.intensity = plj->flt("intensity", 1.f);
        pl.range = plj->flt("range", plj->flt("radius", 8.f));
        pl.direction = plj->vec3("direction", {0, -1, 0});
        pl.innerConeCos = plj->flt("innerConeCos", -2.f);
        pl.outerConeCos = plj->flt("outerConeCos", -2.f);
        pl.castsShadow = plj->flag("castsShadow", false);
        e.emplace<PointLightComponent>(pl);
    } else {
        e.remove<PointLightComponent>();
    }

    if (const auto *gmj = item.get("gltfModel"); gmj && gmj->isObj()) {
        GltfModelComponent gm;
        gm.path = AssetPaths::pathToUtf8(resolveAssetFilePath(gmj->str("path"), opt));
        gm.activeClip = gmj->i32("activeClip", 0);
        gm.playing = gmj->flag("playing", true);
        gm.loop = gmj->flag("loop", true);
        gm.speed = gmj->flt("speed", 1.0f);
        e.emplace<GltfModelComponent>(std::move(gm));
    } else {
        e.remove<GltfModelComponent>();
    }

    if (const auto *rpj = item.get("reflectionProbe"); rpj && rpj->isObj()) {
        ReflectionProbeComponent rp;
        rp.radius = rpj->flt("radius", 12.f);
        rp.intensity = rpj->flt("intensity", 1.f);
        rp.dirty = true;
        e.emplace<ReflectionProbeComponent>(rp);
    } else {
        e.remove<ReflectionProbeComponent>();
    }

    if (const auto *ptj = item.get("particles"); ptj && ptj->isObj()) {
        ParticleEmitterComponent pt;
        pt.shape = EmitterShape(std::clamp(ptj->i32("shape", 0), 0, 3));
        pt.sprite = ParticleSprite(std::clamp(ptj->i32("sprite", 0), 0, 3));
        pt.blend = BlendStyle(std::clamp(ptj->i32("blend", 1), 0, 1));
        pt.playing = ptj->flag("playing", true);
        pt.worldSpace = ptj->flag("worldSpace", true);
        pt.stretchWithVelocity = ptj->flag("stretchWithVelocity", false);
        pt.stretchFactor = ptj->flt("stretchFactor", pt.stretchFactor);
        pt.rotationSpeedMin = ptj->flt("rotationSpeedMin", pt.rotationSpeedMin);
        pt.rotationSpeedMax = ptj->flt("rotationSpeedMax", pt.rotationSpeedMax);
        pt.localOffset = ptj->vec3("localOffset", pt.localOffset);
        pt.rate = std::clamp(ptj->flt("rate", 35.f), 0.f, 50000.f);
        pt.maxParticles = std::clamp(ptj->u32("maxParticles", 256), 1u, 100000u);
        pt.shapeExtents = ptj->vec3("shapeExtents", pt.shapeExtents);
        pt.direction = ptj->vec3("direction", pt.direction);
        pt.lifetimeMin = ptj->flt("lifetimeMin", pt.lifetimeMin);
        pt.lifetimeMax = ptj->flt("lifetimeMax", pt.lifetimeMax);
        pt.speedMin = ptj->flt("speedMin", pt.speedMin);
        pt.speedMax = ptj->flt("speedMax", pt.speedMax);
        pt.spread = ptj->flt("spread", pt.spread);
        pt.gravity = ptj->vec3("gravity", pt.gravity);
        pt.drag = ptj->flt("drag", pt.drag);
        pt.sizeStart = ptj->flt("sizeStart", pt.sizeStart);
        pt.sizeEnd = ptj->flt("sizeEnd", pt.sizeEnd);
        pt.colorStart = ptj->vec3("colorStart", pt.colorStart);
        pt.colorEnd = ptj->vec3("colorEnd", pt.colorEnd);
        pt.opacityStart = ptj->flt("opacityStart", pt.opacityStart);
        pt.opacityEnd = ptj->flt("opacityEnd", pt.opacityEnd);
        pt.emissionStart = ptj->flt("emissionStart", pt.emissionStart);
        pt.emissionEnd = ptj->flt("emissionEnd", pt.emissionEnd);
        pt.bounceFloor = ptj->flag("bounceFloor", false);
        pt.floorY = ptj->num("floorY", 0.0);
        pt.restitution = ptj->flt("restitution", pt.restitution);
        pt.seed = ptj->u64("seed", 1);
        const auto *prevPt = e.tryGet<ParticleEmitterComponent>();
        if (std::string sp = ptj->str("customSpritePath"); !sp.empty())
            pt.customSprite = loadTextureAsset(sp, true, opt);
        else if (prevPt && prevPt->customSprite && prevPt->customSprite->sourcePath.empty())
            pt.customSprite = prevPt->customSprite;
        e.emplace<ParticleEmitterComponent>(std::move(pt));
    } else {
        e.remove<ParticleEmitterComponent>();
    }

    if (const auto *trj = item.get("trail"); trj && trj->isObj()) {
        TrailComponent tr;
        tr.emitting = trj->flag("emitting", true);
        tr.lifetime = std::clamp(trj->flt("lifetime", tr.lifetime), 0.01f, 3600.f);
        tr.minVertexDistance =
            std::clamp(trj->flt("minVertexDistance", tr.minVertexDistance), 0.001f, 1000.f);
        tr.maxPoints = std::clamp(trj->u32("maxPoints", tr.maxPoints), 2u, 4096u);
        tr.widthStart = trj->flt("widthStart", tr.widthStart);
        tr.widthEnd = trj->flt("widthEnd", tr.widthEnd);
        tr.colorStart = trj->vec3("colorStart", tr.colorStart);
        tr.colorEnd = trj->vec3("colorEnd", tr.colorEnd);
        tr.opacityStart = trj->flt("opacityStart", tr.opacityStart);
        tr.opacityEnd = trj->flt("opacityEnd", tr.opacityEnd);
        tr.emission = trj->flt("emission", tr.emission);
        tr.blend = BlendStyle(std::clamp(trj->i32("blend", 1), 0, 1));
        e.emplace<TrailComponent>(std::move(tr));
    } else {
        e.remove<TrailComponent>();
    }

    if (const auto *asj = item.get("audioSource"); asj && asj->isObj()) {
        AudioSourceComponent as;
        as.clipPath = asj->str("clipPath");
        const auto *prevAs = e.tryGet<AudioSourceComponent>();
        if (!as.clipPath.empty())
            as.clip = loadAudioAsset(as.clipPath, opt);
        else if (prevAs && prevAs->clip)
            as.clip = prevAs->clip;
        as.bus = AudioBus(std::clamp(asj->i32("bus", int(AudioBus::Sfx)), 0, int(audioBusCount) - 1));
        as.volume = std::clamp(asj->flt("volume", 1.f), 0.f, 4.f);
        as.pitch = std::clamp(asj->flt("pitch", 1.f), 0.1f, 4.f);
        as.loop = asj->flag("loop", false);
        as.playOnStart = asj->flag("playOnStart", false);
        as.spatial = asj->flag("spatial", true);
        as.minDistance = std::max(0.1f, asj->flt("minDistance", 2.f));
        as.maxDistance = std::max(as.minDistance + 0.1f, asj->flt("maxDistance", 36.f));
        as.rolloff = std::clamp(asj->flt("rolloff", 1.f), 0.f, 8.f);
        as.attenuation = AttenuationModel(std::clamp(asj->i32("attenuation", 0), 0, 2));
        as.dopplerFactor = std::clamp(asj->flt("dopplerFactor", 0.f), 0.f, 4.f);
        as.reverbSend = std::clamp(asj->flt("reverbSend", 0.25f), 0.f, 1.f);
        as.lowPassCutoff = std::clamp(asj->flt("lowPassCutoff", 0.f), 0.f, 22000.f);
        e.emplace<AudioSourceComponent>(std::move(as));
    } else {
        e.remove<AudioSourceComponent>();
    }

    if (const auto *tj = item.get("terrain"); tj && tj->isObj()) {
        TerrainComponent tc;
        tc.terrainPath = tj->str("terrainPath");
        tc.visible = tj->flag("visible", true);
        tc.castsShadow = tj->flag("castsShadow", false);
        tc.layer = tj->u32("layer", PhysicsLayer::World);
        tc.mask = tj->u32("mask", PhysicsLayer::All);
        int tw = std::clamp(tj->i32("width", 129), 2, 1025);
        int th = std::clamp(tj->i32("height", 129), 2, 1025);
        float tcs = std::clamp(tj->flt("cellSize", 1.f), 0.1f, 64.f);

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
        if (!tc.terrainPath.empty()) {
            auto full = resolveAssetFilePath(tc.terrainPath, opt);
            asset->loadBinary(AssetPaths::pathToUtf8(full));
            asset->sourcePath = tc.terrainPath;
        }
        if (const auto *larr = tj->get("layers"); larr && larr->isArr()) {
            const auto &arr = std::get<JsonVal::Arr>(larr->v);
            for (std::size_t li = 0; li < std::min<std::size_t>(4, arr.size()); ++li) {
                if (!arr[li].isObj())
                    continue;
                auto &ly = asset->layers[li];
                ly.name = arr[li].str("name", ly.name);
                ly.texture = ProceduralTexture(std::clamp(arr[li].i32("texture", int(ly.texture)), 0, 7));
                ly.uvScale = std::clamp(arr[li].flt("uvScale", ly.uvScale), 0.01f, 32.f);
                ly.roughness = std::clamp(arr[li].flt("roughness", ly.roughness), 0.04f, 1.f);
                ly.metallic = std::clamp(arr[li].flt("metallic", ly.metallic), 0.f, 1.f);
                ly.normalStrength = std::clamp(arr[li].flt("normalStrength", ly.normalStrength), 0.f, 3.f);
                ly.tint = arr[li].vec3("tint", ly.tint);
                if (std::string ap = arr[li].str("albedoPath"); !ap.empty())
                    ly.customAlbedo = loadTextureAsset(ap, true, opt);
                if (std::string np = arr[li].str("normalPath"); !np.empty())
                    ly.customNormal = loadTextureAsset(np, false, opt);
            }
        }
        tc.asset = std::move(asset);
        e.emplace<TerrainComponent>(std::move(tc));
    } else {
        e.remove<TerrainComponent>();
    }

    if (const auto *scj = item.get("script"); scj && scj->isObj()) {
        ScriptComponent sc;
        sc.enabled = scj->flag("enabled", true);
        sc.behaviorId = scj->str("behaviorId", "ScriptRules");
        if (const auto *pj = scj->get("properties"); pj && pj->isObj()) {
            const auto &obj = std::get<JsonVal::Obj>(pj->v);
            for (const auto &[pk, pv] : obj) {
                if (const auto *s = std::get_if<std::string>(&pv.v))
                    sc.properties[pk] = *s;
            }
        }
        if (const auto *rj = scj->get("rules"); rj && rj->isArr()) {
            const auto &arr = std::get<JsonVal::Arr>(rj->v);
            for (const auto &rv : arr) {
                if (!rv.isObj())
                    continue;
                ScriptRule r;
                r.enabled = rv.flag("enabled", true);
                r.trigger = ScriptTrigger(std::clamp(rv.i32("trigger", 1), 0, 5));
                r.action = ScriptAction(std::clamp(rv.i32("action", 0), 0, 10));
                r.interval = std::clamp(rv.flt("interval", 1.f), 0.01f, 3600.f);
                r.keyName = rv.str("keyName", "Space");
                r.vecParam = rv.vec3("vecParam", {0.0f, 1.0f, 0.0f});
                r.floatParam = rv.flt("floatParam", 1.f);
                r.stringParam = rv.str("stringParam");
                sc.rules.push_back(std::move(r));
            }
        }
        sc.runtimeAttached = false;
        e.emplace<ScriptComponent>(std::move(sc));
    } else {
        e.remove<ScriptComponent>();
    }
}

} // namespace

std::string serialize(const Scene &scene) { return serialize(scene, {}); }

std::string serialize(const Scene &scene, std::string_view assetRoot) {
    std::ostringstream out;
    out << std::setprecision(9);
    out << "{\n";
    out << "  \"version\": 2,\n";
    out << "  \"nextEntityId\": " << scene.nextEntityId() << ",\n";

    // --- Lighting & PostSettings ---
    const auto &l = scene.lighting;
    out << "  \"lighting\": {\n";
    out << "    \"sunDirection\": "; writeVec3(out, l.sunDirection); out << ",\n";
    out << "    \"sunColor\": "; writeVec3(out, l.sunColor); out << ",\n";
    out << "    \"sunIntensity\": " << l.sunIntensity << ",\n";
    out << "    \"ambient\": "; writeVec3(out, l.ambient); out << ",\n";
    out << "    \"groundFill\": "; writeVec3(out, l.groundFill); out << ",\n";
    out << "    \"horizonColor\": "; writeVec3(out, l.horizonColor); out << ",\n";
    out << "    \"zenithColor\": "; writeVec3(out, l.zenithColor); out << ",\n";
    out << "    \"shadows\": " << (l.shadows ? "true" : "false") << ",\n";
    out << "    \"shadowRange\": " << l.shadowRange << ",\n";
    out << "    \"shadowResolution\": " << l.shadowResolution << ",\n";
    out << "    \"shadowCascades\": " << l.shadowCascades << ",\n";
    out << "    \"shadowNearRange\": " << l.shadowNearRange << ",\n";
    out << "    \"shadowFar\": " << l.shadowFar << ",\n";
    out << "    \"contactShadows\": " << (l.contactShadows ? "true" : "false") << ",\n";
    out << "    \"planarReflectionInterval\": " << l.planarReflectionInterval << ",\n";
    out << "    \"hdriPath\": "; writeEscaped(out, l.hdriPath); out << ",\n";
    out << "    \"iblIntensity\": " << l.iblIntensity << ",\n";
    out << "    \"iblRotationDeg\": " << l.iblRotationDeg << ",\n";
    out << "    \"environmentReflections\": " << l.environmentReflections << ",\n";
    out << "    \"fogDistanceScale\": " << l.fogDistanceScale << ",\n";
    out << "    \"heightFogDensity\": " << l.heightFogDensity << ",\n";
    out << "    \"heightFogBase\": " << l.heightFogBase << ",\n";
    out << "    \"heightFogFalloff\": " << l.heightFogFalloff << ",\n";
    out << "    \"heightFogColor\": "; writeVec3(out, l.heightFogColor); out << ",\n";
    out << "    \"heightFogSunInscatter\": " << l.heightFogSunInscatter << ",\n";
    out << "    \"cloudCoverage\": " << l.cloudCoverage << ",\n";
    out << "    \"cloudSpeed\": " << l.cloudSpeed << ",\n";
    out << "    \"nightStars\": " << (l.nightStars ? "true" : "false") << ",\n";
    out << "    \"post\": {\n";
    out << "      \"exposure\": " << l.post.exposure << ",\n";
    out << "      \"toneMap\": " << int(l.post.toneMap) << ",\n";
    out << "      \"bloom\": " << (l.post.bloom ? "true" : "false") << ",\n";
    out << "      \"bloomThreshold\": " << l.post.bloomThreshold << ",\n";
    out << "      \"bloomIntensity\": " << l.post.bloomIntensity << ",\n";
    out << "      \"ambientOcclusion\": " << (l.post.ambientOcclusion ? "true" : "false") << ",\n";
    out << "      \"aoRadius\": " << l.post.aoRadius << ",\n";
    out << "      \"aoIntensity\": " << l.post.aoIntensity << ",\n";
    out << "      \"saturation\": " << l.post.saturation << ",\n";
    out << "      \"contrast\": " << l.post.contrast << ",\n";
    out << "      \"vibrance\": " << l.post.vibrance << ",\n";
    out << "      \"temperature\": " << l.post.temperature << ",\n";
    out << "      \"tint\": " << l.post.tint << ",\n";
    out << "      \"colorGain\": "; writeVec3(out, l.post.colorGain); out << ",\n";
    out << "      \"colorLift\": "; writeVec3(out, l.post.colorLift); out << ",\n";
    out << "      \"dofEnabled\": " << (l.post.dofEnabled ? "true" : "false") << ",\n";
    out << "      \"dofFocusDistance\": " << l.post.dofFocusDistance << ",\n";
    out << "      \"dofBlurScale\": " << l.post.dofBlurScale << ",\n";
    out << "      \"vignetteEnabled\": " << (l.post.vignetteEnabled ? "true" : "false") << ",\n";
    out << "      \"vignetteStrength\": " << l.post.vignetteStrength << ",\n";
    out << "      \"ssrEnabled\": " << (l.post.ssrEnabled ? "true" : "false") << ",\n";
    out << "      \"taaEnabled\": " << (l.post.taaEnabled ? "true" : "false") << "\n";
    out << "    }\n";
    out << "  },\n";

    // --- CameraRig ---
    const auto &rig = scene.rig;
    out << "  \"camera\": {\n";
    out << "    \"mode\": " << int(rig.mode) << ",\n";
    out << "    \"position\": "; writeVec3(out, rig.camera.position); out << ",\n";
    out << "    \"yaw\": " << rig.camera.yaw << ",\n";
    out << "    \"pitch\": " << rig.camera.pitch << ",\n";
    out << "    \"followOffset\": "; writeVec3(out, rig.followOffset); out << ",\n";
    out << "    \"overheadOffset\": "; writeVec3(out, rig.overheadOffset); out << ",\n";
    out << "    \"eyeHeight\": " << rig.eyeHeight << ",\n";
    out << "    \"pivotOffset\": "; writeVec3(out, rig.pivotOffset); out << ",\n";
    out << "    \"avoidCollisions\": " << (rig.avoidCollisions ? "true" : "false") << ",\n";
    out << "    \"collisionRadius\": " << rig.collisionRadius << ",\n";
    out << "    \"minFollowDistance\": " << rig.minFollowDistance << ",\n";
    out << "    \"pullInSpeed\": " << rig.pullInSpeed << ",\n";
    out << "    \"recoverSpeed\": " << rig.recoverSpeed << ",\n";
    out << "    \"collisionMask\": " << rig.collisionMask << ",\n";
    out << "    \"projection\": {\n";
    out << "      \"focal\": " << rig.projection.focal << ",\n";
    out << "      \"nearPlane\": " << rig.projection.nearPlane << ",\n";
    out << "      \"farPlane\": " << rig.projection.farPlane << "\n";
    out << "    },\n";
    out << "    \"cameraTarget\": " << scene.cameraTarget << "\n";
    out << "  },\n";

    // --- SceneAudio ---
    out << "  \"audio\": {\n";
    out << "    \"reverb\": " << int(scene.audio.reverb()) << ",\n";
    out << "    \"busVolumes\": [";
    for (std::size_t i = 0; i < audioBusCount; ++i) {
        if (i > 0) out << ", ";
        out << scene.audio.busVolume(AudioBus(i));
    }
    out << "],\n    \"busMuted\": [";
    for (std::size_t i = 0; i < audioBusCount; ++i) {
        if (i > 0) out << ", ";
        out << (scene.audio.busMuted(AudioBus(i)) ? "true" : "false");
    }
    out << "]\n  },\n";

    // --- Entities ---
    out << "  \"entities\": [\n";
    bool firstEnt = true;
    for (const auto &ep : scene.entities()) {
        if (!ep.active())
            continue;
        if (!firstEnt)
            out << ",\n";
        firstEnt = false;
        writeEntityJson(out, ep, assetRoot);
    }
    out << "\n  ]\n";
    out << "}\n";
    return out.str();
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
    const bool preserveIds = opt.preserveIds;
    JsonParser parser(json);
    JsonVal root;
    if (!parser.parseValue(root) || !parser.atEnd() || !root.isObj())
        return {false, 0, "Invalid JSON scene snapshot"};

    if (clearExisting)
        scene.clear();

    std::uint64_t savedCamTarget = 0;
    if (clearExisting) {
        if (const auto *lj = root.get("lighting"); lj && lj->isObj()) {
            auto &l = scene.lighting;
            l.sunDirection = lj->vec3("sunDirection", l.sunDirection);
            l.sunColor = lj->vec3("sunColor", l.sunColor);
            l.sunIntensity = lj->flt("sunIntensity", l.sunIntensity);
            l.ambient = lj->vec3("ambient", l.ambient);
            l.groundFill = lj->vec3("groundFill", l.groundFill);
            l.horizonColor = lj->vec3("horizonColor", l.horizonColor);
            l.zenithColor = lj->vec3("zenithColor", l.zenithColor);
            l.shadows = lj->flag("shadows", l.shadows);
            l.shadowRange = lj->flt("shadowRange", l.shadowRange);
            l.shadowResolution = lj->u32("shadowResolution", l.shadowResolution);
            l.shadowCascades = lj->i32("shadowCascades", l.shadowCascades);
            l.shadowNearRange = lj->flt("shadowNearRange", l.shadowNearRange);
            l.shadowFar = lj->flt("shadowFar", l.shadowFar);
            l.contactShadows = lj->flag("contactShadows", l.contactShadows);
            l.planarReflectionInterval =
                std::max(1u, lj->u32("planarReflectionInterval", l.planarReflectionInterval));
            l.hdriPath = lj->str("hdriPath");
            l.iblIntensity = lj->flt("iblIntensity", l.iblIntensity);
            l.iblRotationDeg = lj->flt("iblRotationDeg", l.iblRotationDeg);
            l.environmentReflections = lj->flt("environmentReflections", l.environmentReflections);
            l.fogDistanceScale = lj->flt("fogDistanceScale", l.fogDistanceScale);
            l.heightFogDensity = lj->flt("heightFogDensity", l.heightFogDensity);
            l.heightFogBase = lj->flt("heightFogBase", l.heightFogBase);
            l.heightFogFalloff = lj->flt("heightFogFalloff", l.heightFogFalloff);
            l.heightFogColor = lj->vec3("heightFogColor", l.heightFogColor);
            l.heightFogSunInscatter = lj->flt("heightFogSunInscatter", l.heightFogSunInscatter);
            l.cloudCoverage = lj->flt("cloudCoverage", l.cloudCoverage);
            l.cloudSpeed = lj->flt("cloudSpeed", l.cloudSpeed);
            l.nightStars = lj->flag("nightStars", l.nightStars);
            if (const auto *pj = lj->get("post"); pj && pj->isObj()) {
                l.post.exposure = pj->flt("exposure", l.post.exposure);
                l.post.toneMap = ToneMap(std::clamp(pj->i32("toneMap", int(l.post.toneMap)), 0, 3));
                l.post.bloom = pj->flag("bloom", l.post.bloom);
                l.post.bloomThreshold = pj->flt("bloomThreshold", l.post.bloomThreshold);
                l.post.bloomIntensity = pj->flt("bloomIntensity", l.post.bloomIntensity);
                l.post.ambientOcclusion = pj->flag("ambientOcclusion", l.post.ambientOcclusion);
                l.post.aoRadius = pj->flt("aoRadius", l.post.aoRadius);
                l.post.aoIntensity = pj->flt("aoIntensity", l.post.aoIntensity);
                l.post.saturation = pj->flt("saturation", l.post.saturation);
                l.post.contrast = pj->flt("contrast", l.post.contrast);
                l.post.vibrance = pj->flt("vibrance", l.post.vibrance);
                l.post.temperature = pj->flt("temperature", l.post.temperature);
                l.post.tint = pj->flt("tint", l.post.tint);
                l.post.colorGain = pj->vec3("colorGain", l.post.colorGain);
                l.post.colorLift = pj->vec3("colorLift", l.post.colorLift);
                l.post.dofEnabled = pj->flag("dofEnabled", l.post.dofEnabled);
                l.post.dofFocusDistance = pj->flt("dofFocusDistance", l.post.dofFocusDistance);
                l.post.dofBlurScale = pj->flt("dofBlurScale", l.post.dofBlurScale);
                l.post.vignetteEnabled = pj->flag("vignetteEnabled", l.post.vignetteEnabled);
                l.post.vignetteStrength = pj->flt("vignetteStrength", l.post.vignetteStrength);
                l.post.ssrEnabled = pj->flag("ssrEnabled", l.post.ssrEnabled);
                l.post.taaEnabled = pj->flag("taaEnabled", l.post.taaEnabled);
            }
        }

        if (const auto *cj = root.get("camera"); cj && cj->isObj()) {
            auto &rig = scene.rig;
            rig.mode = CameraMode(std::clamp(cj->i32("mode", int(rig.mode)), 0, 2));
            rig.camera.position = cj->vec3("position", rig.camera.position);
            rig.camera.yaw = cj->num("yaw", rig.camera.yaw);
            rig.camera.pitch = cj->num("pitch", rig.camera.pitch);
            rig.followOffset = cj->vec3("followOffset", rig.followOffset);
            rig.overheadOffset = cj->vec3("overheadOffset", rig.overheadOffset);
            rig.eyeHeight = cj->num("eyeHeight", rig.eyeHeight);
            rig.pivotOffset = cj->vec3("pivotOffset", rig.pivotOffset);
            rig.avoidCollisions = cj->flag("avoidCollisions", rig.avoidCollisions);
            rig.collisionRadius = cj->num("collisionRadius", rig.collisionRadius);
            rig.minFollowDistance = cj->num("minFollowDistance", rig.minFollowDistance);
            rig.pullInSpeed = cj->num("pullInSpeed", rig.pullInSpeed);
            rig.recoverSpeed = cj->num("recoverSpeed", rig.recoverSpeed);
            rig.collisionMask = cj->u32("collisionMask", rig.collisionMask);
            if (const auto *prj = cj->get("projection"); prj && prj->isObj()) {
                double focal = std::clamp(prj->num("focal", rig.projection.focal), 0.2, 20.0);
                double nearP = std::clamp(prj->num("nearPlane", rig.projection.nearPlane), 0.005, 50.0);
                double farP = std::clamp(prj->num("farPlane", rig.projection.farPlane), nearP + 1.0, 100000.0);
                rig.projection = Projection::perspective(focal, nearP, farP);
            }
            savedCamTarget = cj->u64("cameraTarget", 0);
        }

        if (const auto *aj = root.get("audio"); aj && aj->isObj()) {
            scene.audio.setReverb(ReverbPreset(std::clamp(aj->i32("reverb", 0), 0, 4)));
            if (const auto *bv = aj->get("busVolumes"); bv && bv->isArr()) {
                const auto &arr = std::get<JsonVal::Arr>(bv->v);
                for (std::size_t i = 0; i < std::min(arr.size(), audioBusCount); ++i)
                    if (arr[i].isNum())
                        scene.audio.setBusVolume(AudioBus(i), float(arr[i].asDouble()));
            }
            if (const auto *bm = aj->get("busMuted"); bm && bm->isArr()) {
                const auto &arr = std::get<JsonVal::Arr>(bm->v);
                for (std::size_t i = 0; i < std::min(arr.size(), audioBusCount); ++i)
                    if (arr[i].isBool())
                        scene.audio.setBusMuted(AudioBus(i), std::get<bool>(arr[i].v));
            }
        }
    }

    std::unordered_map<std::uint64_t, std::uint64_t> idRemap;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> pendingParents;
    std::size_t loaded = 0;

    if (const auto *ej = root.get("entities"); ej && ej->isArr()) {
        for (const auto &item : std::get<JsonVal::Arr>(ej->v)) {
            if (!item.isObj())
                continue;
            std::uint64_t oldId = item.u64("id", 0);
            std::uint64_t oldParent = item.u64("parentId", 0);
            Entity e = (preserveIds && oldId != 0 && !scene.find(oldId))
                           ? scene.spawnWithId(oldId, item.str("name", "Entity"))
                           : scene.spawn(item.str("name", "Entity"));
            if (oldId != 0)
                idRemap[oldId] = e.uuid();
            if (oldParent != 0)
                pendingParents.emplace_back(e.uuid(), oldParent);

            applyEntityComponents(item, e, opt);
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
    if (clearExisting && savedCamTarget != 0) {
        if (auto it = idRemap.find(savedCamTarget); it != idRemap.end())
            scene.cameraTarget = it->second;
    }
    if (preserveIds) {
        std::uint64_t savedNext = root.u64("nextEntityId", 0);
        if (savedNext > 0)
            scene.setNextEntityId(savedNext);
    }

    return {true, loaded, {}};
}

std::string serializeEntity(const Entity &entity, std::string_view assetRoot) {
    std::ostringstream out;
    out << std::setprecision(9);
    writeEntityJson(out, entity, assetRoot);
    out << "\n";
    return out.str();
}

bool applyEntitySnapshot(std::string_view json, Entity &entity, const SceneSerializeOptions &opt) {
    JsonParser parser(json);
    JsonVal val;
    if (!parser.parseValue(val) || !parser.atEnd() || !val.isObj())
        return false;
    applyEntityComponents(val, entity, opt);
    return true;
}

std::string serializeEntitySubtree(const Scene &scene, std::uint64_t rootId,
                                   std::string_view assetRoot) {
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
    std::ostringstream out;
    out << std::setprecision(9);
    out << "{\n";
    out << "  \"version\": 2,\n";
    out << "  \"rootId\": " << rootId << ",\n";
    out << "  \"entities\": [\n";
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        if (i > 0)
            out << ",\n";
        writeEntityJson(out, ordered[i], assetRoot);
    }
    out << "\n  ]\n";
    out << "}\n";
    return out.str();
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
    const bool preserveIds = opt.preserveIds;
    JsonParser parser(json);
    JsonVal root;
    if (!parser.parseValue(root) || !parser.atEnd() || !root.isObj())
        return 0;
    const auto *ej = root.get("entities");
    if (!ej || !ej->isArr())
        return 0;
    const auto &arr = std::get<JsonVal::Arr>(ej->v);
    if (arr.empty())
        return 0;

    std::uint64_t savedRootId = root.u64("rootId", 0);
    std::unordered_map<std::uint64_t, std::uint64_t> idRemap;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> pendingParents;
    std::uint64_t spawnedRootId = 0;

    for (const auto &item : arr) {
        if (!item.isObj())
            continue;
        std::uint64_t oldId = item.u64("id", 0);
        std::uint64_t oldParent = item.u64("parentId", 0);
        Entity e = (preserveIds && oldId != 0 && !scene.find(oldId))
                       ? scene.spawnWithId(oldId, item.str("name", "Entity"))
                       : scene.spawn(item.str("name", "Entity"));
        if (oldId != 0)
            idRemap[oldId] = e.uuid();
        if (spawnedRootId == 0 || (savedRootId != 0 && oldId == savedRootId))
            spawnedRootId = e.uuid();
        if (oldParent != 0)
            pendingParents.emplace_back(e.uuid(), oldParent);
        applyEntityComponents(item, e, opt);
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
    return spawnedRootId;
}

bool savePrefabFile(const std::string &path, const Scene &scene, std::uint64_t rootId,
                    std::string_view assetRoot) {
    if (path.empty())
        return false;
    std::string body = serializeEntitySubtree(scene, rootId, assetRoot);
    if (body.empty())
        return false;
    auto fsPath = AssetPaths::utf8ToPath(path);
    std::error_code ec;
    if (fsPath.has_parent_path())
        std::filesystem::create_directories(fsPath.parent_path(), ec);
    std::ofstream out(fsPath, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out << body;
    return bool(out);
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
    std::ostringstream out;
    out << std::setprecision(9);
    out << "{\n";
    out << "  \"version\": 1,\n";
    writeMaterialFields(out, mat, assetRoot, "  ");
    out << "}\n";
    return out.str();
}

std::shared_ptr<MaterialAsset> deserializeMaterial(std::string_view json,
                                                   const SceneSerializeOptions &opt) {
    JsonParser parser(json);
    JsonVal root;
    if (!parser.parseValue(root) || !parser.atEnd() || !root.isObj())
        return {};
    return parseMaterialObject(root, opt);
}

bool saveMaterialFile(const std::string &path, const MaterialAsset &mat,
                      std::string_view assetRoot) {
    if (path.empty())
        return false;
    auto fsPath = AssetPaths::utf8ToPath(path);
    std::error_code ec;
    if (fsPath.has_parent_path())
        std::filesystem::create_directories(fsPath.parent_path(), ec);
    std::ofstream out(fsPath, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out << serializeMaterial(mat, assetRoot);
    return bool(out);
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
    auto fsPath = AssetPaths::utf8ToPath(path);
    std::error_code ec;
    if (fsPath.has_parent_path())
        std::filesystem::create_directories(fsPath.parent_path(), ec);
    std::ofstream out(fsPath, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out << serialize(scene, assetRoot);
    return bool(out);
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
