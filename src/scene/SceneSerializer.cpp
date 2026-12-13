#include "scene/SceneSerializer.hpp"
#include "assets/AssetPaths.hpp"
#include "mesh/PrimitiveFactory.hpp"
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
                return Quat::normalize(
                    {a[0].asDouble(), a[1].asDouble(), a[2].asDouble(), a[3].asDouble()});
        }
        return {};
    }
};

class JsonParser {
    std::string_view src;
    std::size_t pos = 0;

    void skipWs() {
        while (pos < src.size() && std::isspace(static_cast<unsigned char>(src[pos])))
            ++pos;
    }
    bool consume(char c) {
        skipWs();
        if (pos < src.size() && src[pos] == c) {
            ++pos;
            return true;
        }
        return false;
    }
    bool parseString(std::string &out) {
        if (!consume('"'))
            return false;
        out.clear();
        while (pos < src.size()) {
            char c = src[pos++];
            if (c == '"')
                return true;
            if (c == '\\') {
                if (pos >= src.size())
                    return false;
                char e = src[pos++];
                switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }
    bool parseNumber(JsonVal &out) {
        skipWs();
        std::size_t start = pos;
        bool isNeg = false;
        if (pos < src.size() && src[pos] == '-') {
            isNeg = true;
            ++pos;
        }
        bool hasDigit = false;
        while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) {
            ++pos;
            hasDigit = true;
        }
        bool isFloat = false;
        if (pos < src.size() && src[pos] == '.') {
            isFloat = true;
            ++pos;
            while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) {
                ++pos;
                hasDigit = true;
            }
        }
        if (pos < src.size() && (src[pos] == 'e' || src[pos] == 'E')) {
            isFloat = true;
            ++pos;
            if (pos < src.size() && (src[pos] == '+' || src[pos] == '-'))
                ++pos;
            while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos])))
                ++pos;
        }
        if (!hasDigit)
            return false;
        std::string token(src.substr(start, pos - start));
        if (!isNeg && !isFloat) {
            try {
                std::size_t consumed = 0;
                unsigned long long val = std::stoull(token, &consumed, 10);
                if (consumed == token.size()) {
                    out.v = std::uint64_t(val);
                    return true;
                }
            } catch (...) {
                // Fall back to double for huge numbers
            }
        }
        try {
            double d = std::stod(token);
            if (!std::isfinite(d))
                return false;
            out.v = d;
            return true;
        } catch (...) {
            return false;
        }
    }

  public:
    explicit JsonParser(std::string_view s) : src(s) {}

    bool parseValue(JsonVal &out, int depth = 0) {
        if (depth > 32)
            return false;
        skipWs();
        if (pos >= src.size())
            return false;
        char c = src[pos];
        if (c == '{') {
            ++pos;
            JsonVal::Obj obj;
            skipWs();
            if (pos < src.size() && src[pos] == '}') {
                ++pos;
                out.v = std::move(obj);
                return true;
            }
            for (;;) {
                std::string key;
                if (!parseString(key) || !consume(':'))
                    return false;
                JsonVal val;
                if (!parseValue(val, depth + 1))
                    return false;
                obj.emplace(std::move(key), std::move(val));
                if (consume('}')) {
                    out.v = std::move(obj);
                    return true;
                }
                if (!consume(','))
                    return false;
            }
        }
        if (c == '[') {
            ++pos;
            JsonVal::Arr arr;
            skipWs();
            if (pos < src.size() && src[pos] == ']') {
                ++pos;
                out.v = std::move(arr);
                return true;
            }
            for (;;) {
                JsonVal val;
                if (!parseValue(val, depth + 1))
                    return false;
                arr.push_back(std::move(val));
                if (consume(']')) {
                    out.v = std::move(arr);
                    return true;
                }
                if (!consume(','))
                    return false;
            }
        }
        if (c == '"') {
            std::string s;
            if (!parseString(s))
                return false;
            out.v = std::move(s);
            return true;
        }
        if (src.substr(pos, 4) == "true") {
            pos += 4;
            out.v = true;
            return true;
        }
        if (src.substr(pos, 5) == "false") {
            pos += 5;
            out.v = false;
            return true;
        }
        if (src.substr(pos, 4) == "null") {
            pos += 4;
            out.v = nullptr;
            return true;
        }
        return parseNumber(out);
    }

    bool atEnd() {
        skipWs();
        return pos == src.size();
    }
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

std::string detectPrimitiveTag(const MeshComponent &mc) {
    if (!mc.sourceTag.empty())
        return mc.sourceTag;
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

void writeEntityJson(std::ostringstream &out, const Entity &e) {
    out << "    {\n";
    out << "      \"id\": " << e.id << ",\n";
    out << "      \"parentId\": " << e.parentId() << ",\n";
    out << "      \"name\": "; writeEscaped(out, e.name); out << ",\n";
    out << "      \"transform\": {\n";
    out << "        \"position\": "; writeVec3(out, e.transform.position); out << ",\n";
    out << "        \"rotation\": "; writeVec3(out, e.transform.rotation); out << ",\n";
    out << "        \"scale\": "; writeVec3(out, e.transform.scale);
    if (e.transform.orientation) {
        out << ",\n        \"orientation\": ";
        writeQuat(out, *e.transform.orientation);
    }
    out << "\n      }";

    if (e.mesh) {
        const auto &m = *e.mesh;
        out << ",\n      \"mesh\": {\n";
        out << "        \"source\": "; writeEscaped(out, detectPrimitiveTag(m)); out << ",\n";
        out << "        \"tint\": "; writeVec3(out, m.tint); out << ",\n";
        out << "        \"emission\": " << m.emission << ",\n";
        out << "        \"visible\": " << (m.visible ? "true" : "false") << ",\n";
        out << "        \"castsShadow\": " << (m.castsShadow ? "true" : "false") << ",\n";
        out << "        \"doubleSided\": " << (m.doubleSided ? "true" : "false") << ",\n";
        out << "        \"maxDrawDistance\": " << m.maxDrawDistance << ",\n";
        out << "        \"shadowMaxDistance\": " << m.shadowMaxDistance;
        if (m.material) {
            const auto &mat = *m.material;
            out << ",\n        \"material\": {\n";
            out << "          \"baseColor\": "; writeVec3(out, mat.baseColor); out << ",\n";
            out << "          \"roughness\": " << mat.roughness << ",\n";
            out << "          \"metallic\": " << mat.metallic << ",\n";
            out << "          \"emission\": " << mat.emission << ",\n";
            out << "          \"emissiveColor\": "; writeVec3(out, mat.emissiveColor); out << ",\n";
            out << "          \"uvScale\": " << mat.uvScale << ",\n";
            out << "          \"texture\": " << int(mat.texture) << ",\n";
            out << "          \"proceduralRelief\": " << (mat.proceduralRelief ? "true" : "false") << ",\n";
            out << "          \"normalStrength\": " << mat.normalStrength << ",\n";
            out << "          \"heightScale\": " << mat.heightScale << ",\n";
            out << "          \"aoStrength\": " << mat.aoStrength << ",\n";
            out << "          \"triplanar\": " << (mat.triplanar ? "true" : "false") << ",\n";
            out << "          \"planarReflection\": " << (mat.planarReflection ? "true" : "false") << ",\n";
            out << "          \"doubleSided\": " << (mat.doubleSided ? "true" : "false") << ",\n";
            out << "          \"alphaMode\": " << int(mat.alphaMode) << ",\n";
            out << "          \"blendStyle\": " << int(mat.blendStyle) << ",\n";
            out << "          \"opacity\": " << mat.opacity << ",\n";
            out << "          \"alphaCutoff\": " << mat.alphaCutoff << "\n";
            out << "        }";
        }
        out << "\n      }";
    }

    if (e.collider) {
        const auto &c = *e.collider;
        out << ",\n      \"collider\": {\n";
        out << "        \"shape\": " << int(c.shape) << ",\n";
        out << "        \"half\": "; writeVec3(out, c.half); out << ",\n";
        out << "        \"radius\": " << c.radius << ",\n";
        out << "        \"segment\": " << c.segment << ",\n";
        out << "        \"isTrigger\": " << (c.isTrigger ? "true" : "false") << ",\n";
        out << "        \"layer\": " << c.layer << ",\n";
        out << "        \"mask\": " << c.mask << "\n";
        out << "      }";
    }

    if (e.body) {
        const auto &b = *e.body;
        out << ",\n      \"body\": {\n";
        out << "        \"velocity\": "; writeVec3(out, b.velocity); out << ",\n";
        out << "        \"inverseMass\": " << b.inverseMass << ",\n";
        out << "        \"gravity\": " << b.gravity << ",\n";
        out << "        \"friction\": " << b.friction << ",\n";
        out << "        \"restitution\": " << b.restitution << "\n";
        out << "      }";
    }

    if (e.pointLight) {
        const auto &pl = *e.pointLight;
        out << ",\n      \"pointLight\": {\n";
        out << "        \"color\": "; writeVec3(out, pl.color); out << ",\n";
        out << "        \"intensity\": " << pl.intensity << ",\n";
        out << "        \"range\": " << pl.range << ",\n";
        out << "        \"direction\": "; writeVec3(out, pl.direction); out << ",\n";
        out << "        \"innerConeCos\": " << pl.innerConeCos << ",\n";
        out << "        \"outerConeCos\": " << pl.outerConeCos << "\n";
        out << "      }";
    }

    if (e.reflectionProbe) {
        const auto &rp = *e.reflectionProbe;
        out << ",\n      \"reflectionProbe\": {\n";
        out << "        \"radius\": " << rp.radius << ",\n";
        out << "        \"intensity\": " << rp.intensity << "\n";
        out << "      }";
    }

    if (e.particles) {
        const auto &pt = *e.particles;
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
        out << "        \"seed\": " << pt.seed << "\n";
        out << "      }";
    }

    if (e.trail) {
        const auto &tr = *e.trail;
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

    out << "\n    }";
}

void applyEntityComponents(const JsonVal &item, Entity &e) {
    e.name = item.str("name", e.name);
    if (const auto *tj = item.get("transform"); tj && tj->isObj()) {
        e.transform.position = tj->vec3("position", {});
        e.transform.rotation = tj->vec3("rotation", {});
        e.transform.scale = tj->vec3("scale", {1, 1, 1});
        e.transform.orientation = tj->optQuat("orientation");
        e.transform.hasPrevious = false;
    }

    if (const auto *mj = item.get("mesh"); mj && mj->isObj()) {
        std::string srcTag = mj->str("source");
        MeshComponent mc;
        mc.sourceTag = srcTag;
        mc.asset = resolvePrimitiveTag(srcTag);
        if (!mc.asset && e.mesh && e.mesh->asset)
            mc.asset = e.mesh->asset;
        mc.tint = mj->vec3("tint", {1, 1, 1});
        mc.emission = mj->flt("emission", 0.f);
        mc.visible = mj->flag("visible", true);
        mc.castsShadow = mj->flag("castsShadow", true);
        mc.doubleSided = mj->flag("doubleSided", false);
        mc.maxDrawDistance = std::max(0.f, mj->flt("maxDrawDistance", 0.f));
        mc.shadowMaxDistance = std::max(0.f, mj->flt("shadowMaxDistance", 0.f));
        if (const auto *matj = mj->get("material"); matj && matj->isObj()) {
            auto mat = std::make_shared<MaterialAsset>();
            mat->baseColor = matj->vec3("baseColor", mat->baseColor);
            mat->roughness = matj->flt("roughness", mat->roughness);
            mat->metallic = matj->flt("metallic", mat->metallic);
            mat->emission = matj->flt("emission", mat->emission);
            mat->emissiveColor = matj->vec3("emissiveColor", mat->emissiveColor);
            mat->uvScale = matj->flt("uvScale", mat->uvScale);
            mat->texture = ProceduralTexture(std::clamp(matj->i32("texture", 0), 0, 7));
            mat->proceduralRelief = matj->flag("proceduralRelief", false);
            mat->normalStrength = matj->flt("normalStrength", 1.f);
            mat->heightScale = matj->flt("heightScale", 0.f);
            mat->aoStrength = matj->flt("aoStrength", 1.f);
            mat->triplanar = matj->flag("triplanar", false);
            mat->planarReflection = matj->flag("planarReflection", false);
            mat->doubleSided = matj->flag("doubleSided", false);
            mat->alphaMode = AlphaMode(std::clamp(matj->i32("alphaMode", 0), 0, 2));
            mat->blendStyle = BlendStyle(std::clamp(matj->i32("blendStyle", 0), 0, 1));
            mat->opacity = matj->flt("opacity", 1.f);
            mat->alphaCutoff = matj->flt("alphaCutoff", 0.5f);
            mc.material = std::move(mat);
        }
        e.mesh = std::move(mc);
    } else {
        e.mesh.reset();
    }

    if (const auto *colj = item.get("collider"); colj && colj->isObj()) {
        ColliderComponent c;
        c.shape = Shape(std::clamp(colj->i32("shape", int(Shape::Box)), 0, 2));
        c.half = colj->vec3("half", {.5, .5, .5});
        c.radius = colj->num("radius", .5);
        c.segment = colj->num("segment", 0.0);
        c.isTrigger = colj->flag("isTrigger", false);
        c.layer = colj->u32("layer", PhysicsLayer::Default);
        c.mask = colj->u32("mask", PhysicsLayer::All);
        e.collider = c;
    } else {
        e.collider.reset();
    }

    if (const auto *bj = item.get("body"); bj && bj->isObj()) {
        RigidBodyComponent b;
        b.velocity = bj->vec3("velocity", {});
        b.inverseMass = bj->num("inverseMass", 1.0);
        b.gravity = bj->num("gravity", 1.0);
        b.friction = bj->num("friction", .55);
        b.restitution = bj->num("restitution", 0.0);
        e.body = b;
    } else {
        e.body.reset();
    }

    if (const auto *plj = item.get("pointLight"); plj && plj->isObj()) {
        PointLightComponent pl;
        pl.color = plj->vec3("color", {1, 1, 1});
        pl.intensity = plj->flt("intensity", 1.f);
        pl.range = plj->flt("range", plj->flt("radius", 8.f));
        pl.direction = plj->vec3("direction", {0, -1, 0});
        pl.innerConeCos = plj->flt("innerConeCos", -2.f);
        pl.outerConeCos = plj->flt("outerConeCos", -2.f);
        e.pointLight = pl;
    } else {
        e.pointLight.reset();
    }

    if (const auto *rpj = item.get("reflectionProbe"); rpj && rpj->isObj()) {
        ReflectionProbeComponent rp;
        rp.radius = rpj->flt("radius", 12.f);
        rp.intensity = rpj->flt("intensity", 1.f);
        rp.dirty = true;
        e.reflectionProbe = rp;
    } else {
        e.reflectionProbe.reset();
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
        e.particles = std::move(pt);
    } else {
        e.particles.reset();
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
        e.trail = std::move(tr);
    } else {
        e.trail.reset();
    }
}

} // namespace

std::string serialize(const Scene &scene) {
    std::ostringstream out;
    out << std::setprecision(9);
    out << "{\n";
    out << "  \"version\": 1,\n";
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
    out << "    \"planarReflectionInterval\": " << l.planarReflectionInterval << ",\n";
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
    out << "      \"colorGain\": "; writeVec3(out, l.post.colorGain); out << ",\n";
    out << "      \"colorLift\": "; writeVec3(out, l.post.colorLift); out << "\n";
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

    // --- Entities ---
    out << "  \"entities\": [\n";
    bool firstEnt = true;
    for (const auto &ep : scene.entities()) {
        if (!ep->active())
            continue;
        if (!firstEnt)
            out << ",\n";
        firstEnt = false;
        writeEntityJson(out, *ep);
    }
    out << "\n  ]\n";
    out << "}\n";
    return out.str();
}

SceneLoadResult deserialize(std::string_view json, Scene &scene, bool clearExisting) {
    return deserialize(json, scene, clearExisting, false);
}

SceneLoadResult deserialize(std::string_view json, Scene &scene, bool clearExisting,
                            bool preserveIds) {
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
            l.planarReflectionInterval =
                std::max(1u, lj->u32("planarReflectionInterval", l.planarReflectionInterval));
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
                l.post.toneMap = ToneMap(std::clamp(pj->i32("toneMap", int(l.post.toneMap)), 0, 2));
                l.post.bloom = pj->flag("bloom", l.post.bloom);
                l.post.bloomThreshold = pj->flt("bloomThreshold", l.post.bloomThreshold);
                l.post.bloomIntensity = pj->flt("bloomIntensity", l.post.bloomIntensity);
                l.post.ambientOcclusion = pj->flag("ambientOcclusion", l.post.ambientOcclusion);
                l.post.aoRadius = pj->flt("aoRadius", l.post.aoRadius);
                l.post.aoIntensity = pj->flt("aoIntensity", l.post.aoIntensity);
                l.post.saturation = pj->flt("saturation", l.post.saturation);
                l.post.colorGain = pj->vec3("colorGain", l.post.colorGain);
                l.post.colorLift = pj->vec3("colorLift", l.post.colorLift);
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
            Entity &e = (preserveIds && oldId != 0 && scene.find(oldId) == nullptr)
                            ? scene.spawnWithId(oldId, item.str("name", "Entity"))
                            : scene.spawn(item.str("name", "Entity"));
            if (oldId != 0)
                idRemap[oldId] = e.id;
            if (oldParent != 0)
                pendingParents.emplace_back(e.id, oldParent);

            applyEntityComponents(item, e);
            ++loaded;
        }
    }

    // Pass 2: Restore parent-child hierarchy & cameraTarget using remapped IDs.
    for (const auto &[childId, oldParentId] : pendingParents) {
        auto it = idRemap.find(oldParentId);
        if (it == idRemap.end())
            continue;
        if (Entity *child = scene.find(childId)) {
            try {
                child->setParent(it->second);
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

std::string serializeEntity(const Entity &entity) {
    std::ostringstream out;
    out << std::setprecision(9);
    writeEntityJson(out, entity);
    out << "\n";
    return out.str();
}

bool applyEntitySnapshot(std::string_view json, Entity &entity) {
    JsonParser parser(json);
    JsonVal val;
    if (!parser.parseValue(val) || !parser.atEnd() || !val.isObj())
        return false;
    applyEntityComponents(val, entity);
    return true;
}

std::string serializeEntitySubtree(const Scene &scene, std::uint64_t rootId) {
    const Entity *root = scene.find(rootId);
    if (!root)
        return {};
    std::vector<const Entity *> ordered;
    std::vector<const Entity *> stack{root};
    while (!stack.empty()) {
        const Entity *cur = stack.back();
        stack.pop_back();
        ordered.push_back(cur);
        auto kids = cur->children();
        for (auto it = kids.rbegin(); it != kids.rend(); ++it) {
            if (const Entity *child = scene.find(*it))
                stack.push_back(child);
        }
    }
    std::ostringstream out;
    out << std::setprecision(9);
    out << "{\n";
    out << "  \"version\": 1,\n";
    out << "  \"rootId\": " << rootId << ",\n";
    out << "  \"entities\": [\n";
    for (std::size_t i = 0; i < ordered.size(); ++i) {
        if (i > 0)
            out << ",\n";
        writeEntityJson(out, *ordered[i]);
    }
    out << "\n  ]\n";
    out << "}\n";
    return out.str();
}

std::uint64_t deserializeEntitySubtree(std::string_view json, Scene &scene,
                                       std::uint64_t overrideParentId, bool preserveIds) {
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
        Entity &e = (preserveIds && oldId != 0 && scene.find(oldId) == nullptr)
                        ? scene.spawnWithId(oldId, item.str("name", "Entity"))
                        : scene.spawn(item.str("name", "Entity"));
        if (oldId != 0)
            idRemap[oldId] = e.id;
        if (spawnedRootId == 0 || (savedRootId != 0 && oldId == savedRootId))
            spawnedRootId = e.id;
        if (oldParent != 0)
            pendingParents.emplace_back(e.id, oldParent);
        applyEntityComponents(item, e);
    }

    for (const auto &[childId, oldParentId] : pendingParents) {
        if (childId == spawnedRootId)
            continue;
        auto it = idRemap.find(oldParentId);
        if (it == idRemap.end())
            continue;
        if (Entity *child = scene.find(childId)) {
            try {
                child->setParent(it->second);
            } catch (...) {
            }
        }
    }
    if (overrideParentId != 0 && spawnedRootId != 0) {
        if (Entity *r = scene.find(spawnedRootId); r && scene.find(overrideParentId)) {
            try {
                r->setParent(overrideParentId);
            } catch (...) {
            }
        }
    }
    return spawnedRootId;
}

bool saveFile(const std::string &path, const Scene &scene) {
    if (path.empty())
        return false;
    auto fsPath = AssetPaths::utf8ToPath(path);
    std::ofstream out(fsPath, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out << serialize(scene);
    return bool(out);
}

SceneLoadResult loadFile(const std::string &path, Scene &scene, bool clearExisting) {
    if (path.empty())
        return {false, 0, "Empty scene path"};
    auto fsPath = AssetPaths::utf8ToPath(path);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(fsPath, ec) || ec)
        return {false, 0, "Could not open scene file: " + path};
    auto fsz = std::filesystem::file_size(fsPath, ec);
    constexpr std::uintmax_t kMaxSceneBytes = 64ull * 1024ull * 1024ull;
    if (ec || fsz > kMaxSceneBytes)
        return {false, 0, "Scene file exceeds size limit: " + path};
    std::ifstream in(fsPath, std::ios::binary);
    if (!in)
        return {false, 0, "Could not open scene file: " + path};
    std::string text(static_cast<std::size_t>(fsz), '\0');
    if (fsz > 0 && !in.read(text.data(), static_cast<std::streamsize>(fsz)))
        return {false, 0, "Could not read scene file: " + path};
    if (text.size() >= 3 && std::uint8_t(text[0]) == 0xEF && std::uint8_t(text[1]) == 0xBB &&
        std::uint8_t(text[2]) == 0xBF)
        text.erase(0, 3);
    return deserialize(text, scene, clearExisting);
}

} // namespace sos::SceneSerializer
