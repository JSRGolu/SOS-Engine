#include "assets/AssetPaths.hpp"
#include "assets/ModelLoader.hpp"
#include "assets/TextureLoader.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <new>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
namespace sos {
namespace {

constexpr std::size_t kMaxObjFileBytes = 256ull * 1024ull * 1024ull;
constexpr std::size_t kMaxObjVertices = 16'000'000;

float clampFinite(float v, float lo, float hi, float def) {
    if (!std::isfinite(v))
        return def;
    return std::clamp(v, lo, hi);
}

std::string_view stripUtf8Bom(std::string_view s) {
    if (s.size() >= 3 && std::uint8_t(s[0]) == 0xEF && std::uint8_t(s[1]) == 0xBB &&
        std::uint8_t(s[2]) == 0xBF)
        s.remove_prefix(3);
    return s;
}

std::string trim(std::string_view sv) {
    std::size_t s = 0, e = sv.size();
    while (s < e && std::isspace(static_cast<unsigned char>(sv[s])))
        ++s;
    while (e > s && std::isspace(static_cast<unsigned char>(sv[e - 1])))
        --e;
    return std::string(sv.substr(s, e - s));
}

std::string toLower(std::string s) {
    for (char &c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool readFileText(const std::filesystem::path &path, std::string &out) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec) || ec)
        return false;
    auto fsz = std::filesystem::file_size(path, ec);
    if (ec || fsz == 0 || fsz > kMaxObjFileBytes)
        return false;
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    try {
        out.resize(static_cast<std::size_t>(fsz));
    } catch (const std::bad_alloc &) {
        return false;
    }
    return bool(in.read(out.data(), static_cast<std::streamsize>(fsz)));
}

inline void skipSpaces(const char *&p, const char *end) {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r'))
        ++p;
}

inline bool parseDoubleFast(const char *&p, const char *end, double &out) {
    skipSpaces(p, end);
    if (p >= end)
        return false;
    const char *start = p;
    bool neg = false;
    if (*p == '-') {
        neg = true;
        ++p;
    } else if (*p == '+') {
        ++p;
    }
    if (p >= end || ((*p < '0' || *p > '9') && *p != '.')) {
        p = start;
        return false;
    }
    bool anyDigit = false;
    double val = 0.;
    while (p < end && *p >= '0' && *p <= '9') {
        val = val * 10. + double(*p - '0');
        anyDigit = true;
        ++p;
    }
    if (p < end && *p == '.') {
        ++p;
        double scale = 0.1;
        while (p < end && *p >= '0' && *p <= '9') {
            val += double(*p - '0') * scale;
            scale *= 0.1;
            anyDigit = true;
            ++p;
        }
    }
    if (!anyDigit) {
        p = start;
        return false;
    }
    if (p < end && (*p == 'e' || *p == 'E')) {
        ++p;
        int expSign = 1;
        if (p < end && *p == '-') {
            expSign = -1;
            ++p;
        } else if (p < end && *p == '+') {
            ++p;
        }
        int expVal = 0;
        while (p < end && *p >= '0' && *p <= '9') {
            if (expVal < 10000)
                expVal = expVal * 10 + (*p - '0');
            ++p;
        }
        if (val != 0.)
            val *= std::pow(10.0, expSign * expVal);
    }
    double signedVal = neg ? -val : val;
    if (!std::isfinite(signedVal)) {
        p = start;
        return false;
    }
    out = signedVal;
    return true;
}

inline int parseIntFast(const char *&p, const char *end, bool &ok) {
    ok = false;
    if (p >= end)
        return 0;
    bool neg = false;
    if (*p == '-') {
        neg = true;
        ++p;
    } else if (*p == '+') {
        ++p;
    }
    std::int64_t v = 0;
    bool overflow = false;
    while (p < end && *p >= '0' && *p <= '9') {
        if (!overflow) {
            v = v * 10 + (*p - '0');
            if (v > std::int64_t(INT_MAX) + 1)
                overflow = true;
        }
        ++p;
        ok = true;
    }
    if (!ok || overflow) {
        ok = false;
        return 0;
    }
    std::int64_t signedV = neg ? -v : v;
    if (signedV < std::int64_t(INT_MIN) || signedV > std::int64_t(INT_MAX)) {
        ok = false;
        return 0;
    }
    return int(signedV);
}

struct MtlTexArg {
    std::string filename;
    float bumpMultiplier = 1.f;
};

MtlTexArg parseMtlTextureLine(std::string_view rest) {
    MtlTexArg out;
    std::istringstream ss{std::string(rest)};
    std::string tok;
    std::vector<std::string> tokens;
    while (ss >> tok)
        tokens.push_back(tok);
    for (std::size_t i = 0; i < tokens.size();) {
        const std::string &t = tokens[i];
        if (t == "-bm" && i + 1 < tokens.size()) {
            out.bumpMultiplier = std::strtof(tokens[i + 1].c_str(), nullptr);
            i += 2;
        } else if ((t == "-o" || t == "-s" || t == "-t") && i + 1 < tokens.size()) {
            ++i;
            int consumed = 0;
            while (i < tokens.size() && consumed < 3 && !tokens[i].empty() &&
                   (std::isdigit(static_cast<unsigned char>(tokens[i][0])) || tokens[i][0] == '-' ||
                    tokens[i][0] == '.')) {
                ++i;
                ++consumed;
            }
        } else if ((t == "-blendu" || t == "-blendv" || t == "-clamp" || t == "-imfchan" ||
                    t == "-texres") &&
                   i + 1 < tokens.size()) {
            i += 2;
        } else if (t == "-mm" && i + 2 < tokens.size()) {
            i += 3;
        } else {
            for (std::size_t j = i; j < tokens.size(); ++j) {
                if (!out.filename.empty())
                    out.filename += ' ';
                out.filename += tokens[j];
            }
            break;
        }
    }
    return out;
}

void parseMtlText(std::string_view mtlText, const std::filesystem::path &baseDir,
                  std::unordered_map<std::string, std::shared_ptr<MaterialAsset>> &mats,
                  std::unordered_map<std::string, TextureImagePtr> &texMemo) {
    auto loadTex = [&](const std::string &rel, bool srgb) -> TextureImagePtr {
        if (rel.empty())
            return {};
        std::string key = rel + (srgb ? "|s" : "|l");
        if (auto it = texMemo.find(key); it != texMemo.end())
            return it->second;
        auto safePath = AssetPaths::resolveWithin(baseDir, rel, false);
        if (!safePath)
            return {};
        auto r = srgb ? TextureLoader::loadAlbedo(*safePath, true)
                      : TextureLoader::loadLinear(*safePath, true);
        if (r) {
            texMemo[key] = r.value;
            return r.value;
        }
        return {};
    };

    auto invertShininessToRoughness = [](const TextureImagePtr &src) -> TextureImagePtr {
        if (!src || !src->valid())
            return {};
        auto out = std::make_shared<TextureImage>();
        out->width = src->width;
        out->height = src->height;
        out->srgb = false;
        out->topDown = src->topDown;
        out->sourcePath = src->sourcePath;
        out->pixels.resize(src->pixels.size());
        for (std::size_t i = 0; i < src->pixels.size(); i += 4) {
            const float gloss =
                (0.299f * float(src->pixels[i + 0]) + 0.587f * float(src->pixels[i + 1]) +
                 0.114f * float(src->pixels[i + 2])) /
                255.0f;
            const auto rough = static_cast<std::uint8_t>(
                std::clamp(std::lround((1.0f - gloss) * 255.0f), 0l, 255l));
            out->pixels[i + 0] = rough;
            out->pixels[i + 1] = rough;
            out->pixels[i + 2] = rough;
            out->pixels[i + 3] = src->pixels[i + 3];
        }
        return out;
    };

    auto bumpHeightToNormalMap = [](const TextureImagePtr &src,
                                    float bumpMultiplier) -> TextureImagePtr {
        if (!src || !src->valid())
            return {};
        // Preserve authored RGB tangent-space normal maps if image is not grayscale.
        bool isGrayscale = true;
        for (std::size_t i = 0; i < src->pixels.size(); i += 4) {
            const int r = src->pixels[i + 0];
            const int g = src->pixels[i + 1];
            const int b = src->pixels[i + 2];
            if (std::abs(r - g) > 4 || std::abs(g - b) > 4) {
                isGrayscale = false;
                break;
            }
        }
        if (!isGrayscale)
            return src;

        const int w = int(src->width);
        const int h = int(src->height);
        auto sampleH = [&](int x, int y) -> float {
            const int cx = std::clamp(x, 0, w - 1);
            const int cy = std::clamp(y, 0, h - 1);
            const std::size_t off = (std::size_t(cy) * std::size_t(w) + std::size_t(cx)) * 4;
            return (0.299f * float(src->pixels[off + 0]) + 0.587f * float(src->pixels[off + 1]) +
                    0.114f * float(src->pixels[off + 2])) /
                   255.0f;
        };

        auto out = std::make_shared<TextureImage>();
        out->width = src->width;
        out->height = src->height;
        out->srgb = false;
        out->topDown = src->topDown;
        out->sourcePath = src->sourcePath;
        out->pixels.resize(src->pixels.size());

        const float mul = std::isfinite(bumpMultiplier) ? std::clamp(bumpMultiplier, 0.1f, 4.0f)
                                                        : 1.0f;
        const float scale = 0.25f * mul;
        auto encode = [](float v) -> std::uint8_t {
            return static_cast<std::uint8_t>(
                std::clamp(std::lround((v * 0.5f + 0.5f) * 255.0f), 0l, 255l));
        };

        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const float hTL = sampleH(x - 1, y - 1);
                const float hT = sampleH(x, y - 1);
                const float hTR = sampleH(x + 1, y - 1);
                const float hL = sampleH(x - 1, y);
                const float hR = sampleH(x + 1, y);
                const float hBL = sampleH(x - 1, y + 1);
                const float hB = sampleH(x, y + 1);
                const float hBR = sampleH(x + 1, y + 1);

                const float dX = (hTR + 2.0f * hR + hBR) - (hTL + 2.0f * hL + hBL);
                const float dY = (hBL + 2.0f * hB + hBR) - (hTL + 2.0f * hT + hTR);

                float nx = -dX * scale;
                float ny = (src->topDown ? dY : -dY) * scale;
                float nz = 1.0f;
                const float invLen = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
                nx *= invLen;
                ny *= invLen;
                nz *= invLen;

                const std::size_t off = (std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4;
                out->pixels[off + 0] = encode(nx);
                out->pixels[off + 1] = encode(ny);
                out->pixels[off + 2] = encode(nz);
                out->pixels[off + 3] = 255;
            }
        }
        return out;
    };

    std::shared_ptr<MaterialAsset> cur;
    std::istringstream in{std::string(stripUtf8Bom(mtlText))};
    std::string line;
    while (std::getline(in, line)) {
        if (auto hash = line.find('#'); hash != std::string::npos)
            line.resize(hash);
        line = trim(line);
        if (line.empty())
            continue;
        std::istringstream ls(line);
        std::string cmd;
        ls >> cmd;
        std::string cmdLow = toLower(cmd);
        std::string rest;
        std::getline(ls, rest);
        rest = trim(rest);

        if (cmdLow == "newmtl") {
            cur = std::make_shared<MaterialAsset>();
            cur->roughness = .75f;
            mats[rest] = cur;
            continue;
        }
        if (!cur)
            continue;
        if (cmdLow == "kd") {
            std::istringstream vs(rest);
            double r = 1, g = 1, b = 1;
            if (vs >> r >> g >> b)
                cur->baseColor = {r, g, b};
        } else if (cmdLow == "ke") {
            std::istringstream vs(rest);
            double r = 0, g = 0, b = 0;
            if (vs >> r >> g >> b) {
                double m = std::max({r, g, b});
                if (m > 1e-4) {
                    cur->emissiveColor = {r, g, b};
                    cur->emission = float(m);
                }
            }
        } else if (cmdLow == "pr") {
            cur->roughness = clampFinite(std::strtof(rest.c_str(), nullptr), .04f, 1.f, .82f);
        } else if (cmdLow == "ns") {
            float ns = clampFinite(std::strtof(rest.c_str(), nullptr), 0.f, 1e6f, 0.f);
            cur->roughness = clampFinite(std::sqrt(2.f / (ns + 2.f)), .04f, 1.f, .82f);
        } else if (cmdLow == "pm") {
            cur->metallic = clampFinite(std::strtof(rest.c_str(), nullptr), 0.f, 1.f, 0.f);
        } else if (cmdLow == "d") {
            cur->opacity = clampFinite(std::strtof(rest.c_str(), nullptr), 0.f, 1.f, 1.f);
            if (cur->opacity < 0.999f)
                cur->alphaMode = AlphaMode::Blend;
        } else if (cmdLow == "tr") {
            float tr = clampFinite(std::strtof(rest.c_str(), nullptr), 0.f, 1.f, 0.f);
            cur->opacity = 1.f - tr;
            if (cur->opacity < 0.999f)
                cur->alphaMode = AlphaMode::Blend;
        } else if (cmdLow == "map_kd") {
            auto arg = parseMtlTextureLine(rest);
            if (auto img = loadTex(arg.filename, true))
                cur->customAlbedo = img;
        } else if (cmdLow == "map_pr") {
            auto arg = parseMtlTextureLine(rest);
            if (auto img = loadTex(arg.filename, false))
                cur->customRoughness = img;
        } else if (cmdLow == "map_ns") {
            auto arg = parseMtlTextureLine(rest);
            if (!arg.filename.empty()) {
                const std::string invKey = arg.filename + "|ns_inv";
                if (auto it = texMemo.find(invKey); it != texMemo.end()) {
                    cur->customRoughness = it->second;
                } else if (auto img = loadTex(arg.filename, false)) {
                    auto converted = invertShininessToRoughness(img);
                    if (converted) {
                        texMemo[invKey] = converted;
                        cur->customRoughness = converted;
                    }
                }
            }
        } else if (cmdLow == "map_bump" || cmdLow == "bump") {
            auto arg = parseMtlTextureLine(rest);
            if (!arg.filename.empty()) {
                const std::string bumpKey =
                    arg.filename + "|bump|" +
                    std::to_string(int(std::lround(arg.bumpMultiplier * 100.0f)));
                if (auto it = texMemo.find(bumpKey); it != texMemo.end()) {
                    cur->customNormal = it->second;
                    cur->normalStrength = arg.bumpMultiplier;
                } else if (auto img = loadTex(arg.filename, false)) {
                    auto converted = bumpHeightToNormalMap(img, arg.bumpMultiplier);
                    if (converted) {
                        texMemo[bumpKey] = converted;
                        cur->customNormal = converted;
                        cur->normalStrength = arg.bumpMultiplier;
                    }
                }
            }
        } else if (cmdLow == "norm") {
            auto arg = parseMtlTextureLine(rest);
            if (auto img = loadTex(arg.filename, false)) {
                cur->customNormal = img;
                cur->normalStrength = arg.bumpMultiplier;
            }
        } else if (cmdLow == "disp") {
            auto arg = parseMtlTextureLine(rest);
            if (auto img = loadTex(arg.filename, false)) {
                cur->customHeight = img;
                if (cur->heightScale <= 0.f)
                    cur->heightScale = .03f;
            }
        } else if (cmdLow == "map_ke") {
            auto arg = parseMtlTextureLine(rest);
            if (auto img = loadTex(arg.filename, true)) {
                cur->customEmissive = img;
                if (cur->emissiveColor.x + cur->emissiveColor.y + cur->emissiveColor.z < 1e-4)
                    cur->emissiveColor = {1, 1, 1};
            }
        } else if (cmdLow == "map_ka" || cmdLow == "map_ao") {
            auto arg = parseMtlTextureLine(rest);
            if (auto img = loadTex(arg.filename, false))
                cur->customAo = img;
        }
    }
}

struct ObjIndex {
    int v = -1, vt = -1, vn = -1;
};

inline int resolveObjIdx(int raw, std::size_t count) {
    if (raw > 0) {
        std::size_t idx = std::size_t(raw - 1);
        return idx < count && idx <= std::size_t(INT_MAX) ? int(idx) : -1;
    }
    if (raw < 0) {
        std::int64_t idx = std::int64_t(count) + std::int64_t(raw);
        return idx >= 0 && std::size_t(idx) < count && idx <= std::int64_t(INT_MAX) ? int(idx)
                                                                                     : -1;
    }
    return -1;
}

inline ObjIndex parseFaceCornerFast(const char *&p, const char *end, std::size_t nv,
                                    std::size_t nvt, std::size_t nvn) {
    ObjIndex idx;
    bool ok = false;
    int vRaw = parseIntFast(p, end, ok);
    if (!ok)
        return idx;
    idx.v = resolveObjIdx(vRaw, nv);
    if (p < end && *p == '/') {
        ++p;
        if (p < end && *p != '/' && *p != ' ' && *p != '\t' && *p != '\r') {
            int vtRaw = parseIntFast(p, end, ok);
            if (ok)
                idx.vt = resolveObjIdx(vtRaw, nvt);
        }
        if (p < end && *p == '/') {
            ++p;
            if (p < end && *p != ' ' && *p != '\t' && *p != '\r') {
                int vnRaw = parseIntFast(p, end, ok);
                if (ok)
                    idx.vn = resolveObjIdx(vnRaw, nvn);
            }
        }
    }
    while (p < end && *p != ' ' && *p != '\t' && *p != '\r')
        ++p;
    return idx;
}

struct SmoothVertRef {
    std::size_t meshVertexIdx;
    int posIdx;
    std::uint32_t smoothGroup;
};

struct SubBuilder {
    std::string name;
    std::string matName;
    std::shared_ptr<Mesh> mesh = std::make_shared<Mesh>();
    std::shared_ptr<std::vector<float>> uvs = std::make_shared<std::vector<float>>();
    std::vector<SmoothVertRef> smoothRefs;
    bool hasAnyUv = false;
};

} // namespace

LoadResult<ModelAssetPtr> ModelLoader::load(const std::filesystem::path &path) {
    std::string ext = toLower(AssetPaths::pathToUtf8(path.extension()));
    if (ext == ".obj")
        return loadObj(path);
    if (ext == ".glb" || ext == ".gltf")
        return loadGltf(path);
    return LoadResult<ModelAssetPtr>::failure("ModelLoader: unsupported format '" + ext +
                                              "' (supported: .obj, .glb, .gltf)");
}

LoadResult<ModelAssetPtr> ModelLoader::loadObj(const std::filesystem::path &path) {
    std::string text;
    if (!readFileText(path, text))
        return LoadResult<ModelAssetPtr>::failure("ObjLoader: cannot open '" +
                                                  AssetPaths::pathToUtf8(path) + "'");
    auto res = loadObjMemory(text, {}, path.parent_path());
    if (res && res.value) {
        auto mut = std::const_pointer_cast<ModelAsset>(res.value);
        mut->sourcePath = AssetPaths::pathToUtf8(path);
    }
    return res;
}

LoadResult<ModelAssetPtr> ModelLoader::loadObjMemory(std::string_view objText,
                                                     std::string_view mtlText,
                                                     const std::filesystem::path &baseDir) {
    objText = stripUtf8Bom(objText);
    if (objText.size() > kMaxObjFileBytes)
        return LoadResult<ModelAssetPtr>::failure("ObjLoader: OBJ exceeds maximum allowed size");
    std::size_t totalVerts = 0;
    // Reserve heuristically from byte size to avoid repeated reallocations on huge 50MB+ meshes.
    const std::size_t estVerts = objText.size() / 96 + 64;
    std::vector<Vec3> positions;
    std::vector<Vec3> colors;
    std::vector<Vec3> normals;
    std::vector<std::array<float, 2>> texcoords;
    positions.reserve(estVerts);
    colors.reserve(estVerts);
    texcoords.reserve(estVerts);

    std::unordered_map<std::string, std::shared_ptr<MaterialAsset>> materials;
    std::unordered_map<std::string, TextureImagePtr> texMemo;
    if (!mtlText.empty())
        parseMtlText(mtlText, baseDir, materials, texMemo);

    std::string currentObj = "mesh";
    std::string currentMat;
    std::uint32_t smoothGroup = 0;
    std::unordered_map<std::string, std::size_t> builderIndex;
    std::vector<SubBuilder> builders;
    SubBuilder *activeBuilder = nullptr;

    auto selectBuilder = [&]() -> SubBuilder & {
        std::string key = currentObj + "\x1f" + currentMat;
        if (auto it = builderIndex.find(key); it != builderIndex.end())
            return builders[it->second];
        builderIndex[key] = builders.size();
        SubBuilder sb;
        sb.name = currentObj;
        sb.matName = currentMat;
        builders.push_back(std::move(sb));
        return builders.back();
    };

    // Accumulates area-weighted smooth vertex normals keyed by (smoothGroup << 32 | posIdx).
    std::unordered_map<std::uint64_t, Vec3> smoothNormalAccum;

    std::vector<ObjIndex> poly;
    poly.reserve(16);

    const char *cur = objText.data();
    const char *const endAll = cur + objText.size();

    while (cur < endAll) {
        const char *lineEnd = cur;
        while (lineEnd < endAll && *lineEnd != '\n')
            ++lineEnd;
        const char *p = cur;
        const char *e = lineEnd;
        cur = (lineEnd < endAll) ? (lineEnd + 1) : endAll;

        skipSpaces(p, e);
        if (p >= e || *p == '#')
            continue;

        // Trim inline comments only if '#' appears on the line
        for (const char *c = p; c < e; ++c) {
            if (*c == '#') {
                e = c;
                break;
            }
        }

        const char c0 = *p;
        if (c0 == 'v' && p + 1 < e) {
            const char c1 = p[1];
            if (c1 == ' ' || c1 == '\t') {
                p += 2;
                double x = 0, y = 0, z = 0, r = 1, g = 1, b = 1;
                if (parseDoubleFast(p, e, x) && parseDoubleFast(p, e, y) &&
                    parseDoubleFast(p, e, z)) {
                    positions.push_back({x, y, z});
                    if (parseDoubleFast(p, e, r) && parseDoubleFast(p, e, g) &&
                        parseDoubleFast(p, e, b))
                        colors.push_back({r, g, b});
                    else
                        colors.push_back({1, 1, 1});
                }
                continue;
            }
            if (c1 == 't' && p + 2 < e && (p[2] == ' ' || p[2] == '\t')) {
                p += 3;
                double u = 0, v = 0;
                if (parseDoubleFast(p, e, u) && parseDoubleFast(p, e, v))
                    texcoords.push_back({float(u), float(v)});
                continue;
            }
            if (c1 == 'n' && p + 2 < e && (p[2] == ' ' || p[2] == '\t')) {
                p += 3;
                double x = 0, y = 1, z = 0;
                if (parseDoubleFast(p, e, x) && parseDoubleFast(p, e, y) &&
                    parseDoubleFast(p, e, z))
                    normals.push_back(unit({x, y, z}));
                continue;
            }
        } else if (c0 == 'f' && p + 1 < e && (p[1] == ' ' || p[1] == '\t')) {
            p += 2;
            poly.clear();
            while (p < e) {
                skipSpaces(p, e);
                if (p >= e)
                    break;
                auto idx = parseFaceCornerFast(p, e, positions.size(), texcoords.size(),
                                               normals.size());
                if (idx.v >= 0 && std::size_t(idx.v) < positions.size())
                    poly.push_back(idx);
            }
            if (poly.size() < 3)
                continue;
            if (!activeBuilder)
                activeBuilder = &selectBuilder();
            SubBuilder &sb = *activeBuilder;
            const std::size_t fanVerts = (poly.size() - 2) * 3;
            if (totalVerts + fanVerts > kMaxObjVertices)
                return LoadResult<ModelAssetPtr>::failure("ObjLoader: model exceeds vertex budget");
            totalVerts += fanVerts;
            for (std::size_t i = 1; i + 1 < poly.size(); ++i) {
                ObjIndex tri[3] = {poly[0], poly[i], poly[i + 1]};
                Vec3 p0 = positions[tri[0].v], p1 = positions[tri[1].v], p2 = positions[tri[2].v];
                Vec3 rawCross = cross(p1 - p0, p2 - p0);
                Vec3 faceN = unit(rawCross);
                if (length(faceN) < 1e-6)
                    faceN = {0, 1, 0};
                for (const auto &c : tri) {
                    Vec3 pt = positions[c.v];
                    Vec3 col = colors[c.v];
                    const bool hasExplicitN = (c.vn >= 0 && std::size_t(c.vn) < normals.size());
                    Vec3 n = hasExplicitN ? normals[c.vn] : faceN;
                    std::size_t meshIdx = sb.mesh->size();
                    sb.mesh->push_back(
                        {float(pt.x), float(pt.y), float(pt.z), float(n.x), float(n.y), float(n.z),
                         float(col.x), float(col.y), float(col.z)});
                    if (!hasExplicitN && smoothGroup != 0) {
                        std::uint64_t key =
                            (std::uint64_t(smoothGroup) << 32) | std::uint32_t(c.v);
                        smoothNormalAccum[key] += rawCross;
                        sb.smoothRefs.push_back({meshIdx, c.v, smoothGroup});
                    }
                    if (c.vt >= 0 && std::size_t(c.vt) < texcoords.size()) {
                        sb.uvs->push_back(texcoords[c.vt][0]);
                        sb.uvs->push_back(texcoords[c.vt][1]);
                        sb.hasAnyUv = true;
                    } else {
                        sb.uvs->push_back(0.f);
                        sb.uvs->push_back(0.f);
                    }
                }
            }
            continue;
        } else if (c0 == 's' && p + 1 < e && (p[1] == ' ' || p[1] == '\t')) {
            std::string val = toLower(trim(std::string_view(p + 2, std::size_t(e - (p + 2)))));
            if (val.empty() || val == "off" || val == "0")
                smoothGroup = 0;
            else {
                std::uint32_t parsed = 0;
                auto res = std::from_chars(val.data(), val.data() + val.size(), parsed);
                smoothGroup = (res.ec == std::errc{} && parsed > 0) ? parsed : 1u;
            }
            continue;
        } else if ((c0 == 'o' || c0 == 'g') && p + 1 < e && (p[1] == ' ' || p[1] == '\t')) {
            std::string name = trim(std::string_view(p + 2, std::size_t(e - (p + 2))));
            if (!name.empty()) {
                currentObj = std::move(name);
                activeBuilder = nullptr;
            }
            continue;
        }

        // Less frequent multi-char commands (mtllib, usemtl)
        const char *cmdStart = p;
        while (p < e && *p != ' ' && *p != '\t' && *p != '\r')
            ++p;
        std::string_view cmd(cmdStart, std::size_t(p - cmdStart));
        if (cmd == "mtllib") {
            std::string rest = trim(std::string_view(p, std::size_t(e - p)));
            if (auto safePath = AssetPaths::resolveWithin(baseDir, rest, false)) {
                std::string loaded;
                if (readFileText(*safePath, loaded))
                    parseMtlText(loaded, baseDir, materials, texMemo);
            }
        } else if (cmd == "usemtl") {
            currentMat = trim(std::string_view(p, std::size_t(e - p)));
            activeBuilder = nullptr;
        }
    }

    // Apply accumulated smooth vertex normals for faces under active `s` smoothing groups.
    if (!smoothNormalAccum.empty()) {
        for (auto &[_, acc] : smoothNormalAccum)
            acc = unit(acc, {0, 1, 0});
        for (auto &sb : builders) {
            for (const auto &ref : sb.smoothRefs) {
                std::uint64_t key =
                    (std::uint64_t(ref.smoothGroup) << 32) | std::uint32_t(ref.posIdx);
                if (auto it = smoothNormalAccum.find(key); it != smoothNormalAccum.end()) {
                    Vertex &v = (*sb.mesh)[ref.meshVertexIdx];
                    v.nx = float(it->second.x);
                    v.ny = float(it->second.y);
                    v.nz = float(it->second.z);
                }
            }
        }
    }

    auto model = std::make_shared<ModelAsset>();
    std::unordered_map<std::string, int> objToNode;
    for (auto &sb : builders) {
        if (sb.mesh->empty())
            continue;
        SubMesh sm;
        sm.name = sb.name;
        sm.mesh = sb.mesh;
        if (sb.hasAnyUv)
            sm.uvs = sb.uvs;
        if (auto it = materials.find(sb.matName); it != materials.end())
            sm.material = it->second;
        int subIdx = int(model->subMeshes.size());
        model->subMeshes.push_back(std::move(sm));

        auto it = objToNode.find(sb.name);
        if (it == objToNode.end()) {
            ModelNode node;
            node.name = sb.name;
            node.subMeshes.push_back(subIdx);
            objToNode[sb.name] = int(model->nodes.size());
            model->nodes.push_back(std::move(node));
        } else {
            model->nodes[it->second].subMeshes.push_back(subIdx);
        }
    }

    if (model->subMeshes.empty())
        return LoadResult<ModelAssetPtr>::failure("ObjLoader: no geometry found in OBJ data");
    model->recomputeBounds();
    return LoadResult<ModelAssetPtr>::success(std::move(model));
}
} // namespace sos
