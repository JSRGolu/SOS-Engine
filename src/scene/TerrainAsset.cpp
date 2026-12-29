#include "scene/TerrainAsset.hpp"
#include "assets/AssetPaths.hpp"
#include "core/Log.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>

namespace sos {
namespace {

std::optional<double> intersectTriangle(Vec3 o, Vec3 d, Vec3 a, Vec3 b, Vec3 c, double limit) {
    Vec3 e1 = b - a;
    Vec3 e2 = c - a;
    Vec3 p = cross(d, e2);
    double det = dot(e1, p);
    if (std::abs(det) < 1e-12)
        return std::nullopt;
    double invDet = 1.0 / det;
    Vec3 tvec = o - a;
    double u = dot(tvec, p) * invDet;
    if (u < -1e-6 || u > 1.0 + 1e-6)
        return std::nullopt;
    Vec3 q = cross(tvec, e1);
    double v = dot(d, q) * invDet;
    if (v < -1e-6 || u + v > 1.0 + 1e-6)
        return std::nullopt;
    double t = dot(e2, q) * invDet;
    if (t < 0.0 || t > limit)
        return std::nullopt;
    return t;
}

bool rayHitsAabb(Ray r, Vec3 lo, Vec3 hi, double limit, double &outTMin) {
    double tmin = 0.0, tmax = limit;
    auto slab = [&](double o, double d, double mn, double mx) {
        if (std::abs(d) < 1e-12)
            return o >= mn && o <= mx;
        double inv = 1.0 / d;
        double t0 = (mn - o) * inv;
        double t1 = (mx - o) * inv;
        if (t0 > t1)
            std::swap(t0, t1);
        tmin = std::max(tmin, t0);
        tmax = std::min(tmax, t1);
        return tmin <= tmax;
    };
    if (!slab(r.origin.x, r.direction.x, lo.x, hi.x) ||
        !slab(r.origin.y, r.direction.y, lo.y, hi.y) ||
        !slab(r.origin.z, r.direction.z, lo.z, hi.z))
        return false;
    outTMin = tmin;
    return true;
}

} // namespace

TerrainAsset::TerrainAsset() { reset(128, 128, 1.0f); }

void TerrainAsset::reset(int newWidth, int newHeight, float newCellSize) {
    width = std::clamp(newWidth, 2, 1025);
    height = std::clamp(newHeight, 2, 1025);
    cellSize = std::clamp(newCellSize, 0.1f, 64.f);

    const std::size_t vCount = std::size_t(width) * std::size_t(height);
    const std::size_t cCount = std::size_t(width - 1) * std::size_t(height - 1);
    heights.assign(vCount, 0.f);
    splats.assign(vCount * 4u, 0u);
    for (std::size_t i = 0; i < vCount; ++i)
        splats[i * 4u] = 255u; // Layer 0 = 100%
    holes.assign(cCount, 0u);

    layers[0] = {"Grass", ProceduralTexture::Grass, {}, {}, 0.20f, 0.90f, 0.f, 1.0f, {0.95, 1.0, 0.92}};
    layers[1] = {"Dirt Road", ProceduralTexture::DirtRoad, {}, {}, 0.22f, 0.92f, 0.f, 1.0f, {1.0, 0.96, 0.90}};
    layers[2] = {"Cliff Rock", ProceduralTexture::CliffRock, {}, {}, 0.16f, 0.86f, 0.f, 1.15f, {0.94, 0.95, 0.97}};
    layers[3] = {"Stone", ProceduralTexture::Stone, {}, {}, 0.25f, 0.80f, 0.05f, 1.0f, {0.92, 0.92, 0.94}};

    ++layoutVersion;
    ++splatVersion;
    physicsDirtyRect = {0, 0, width - 1, height - 1, true};
    rebuildPatchTable();
}

std::shared_ptr<TerrainAsset> TerrainAsset::createFlat(int gridSize, float cs) {
    auto t = std::make_shared<TerrainAsset>();
    t->reset(gridSize, gridSize, cs);
    return t;
}

float TerrainAsset::heightAt(int x, int z) const {
    if (heights.empty())
        return 0.f;
    x = std::clamp(x, 0, width - 1);
    z = std::clamp(z, 0, height - 1);
    float v = heights[std::size_t(z) * std::size_t(width) + std::size_t(x)];
    return (v > 1e30f || !std::isfinite(v)) ? 0.f : v;
}

void TerrainAsset::setHeightAt(int x, int z, float y) {
    if (x < 0 || z < 0 || x >= width || z >= height)
        return;
    heights[std::size_t(z) * std::size_t(width) + std::size_t(x)] = std::isfinite(y) ? y : 0.f;
}

bool TerrainAsset::isHoleSample(int x, int z) const {
    if (x < 0 || z < 0 || x >= width || z >= height)
        return true;
    return heights[std::size_t(z) * std::size_t(width) + std::size_t(x)] > 1e30f;
}

bool TerrainAsset::isCellHole(int cx, int cz) const {
    if (cx < 0 || cz < 0 || cx >= width - 1 || cz >= height - 1)
        return true;
    if (holes[std::size_t(cz) * std::size_t(width - 1) + std::size_t(cx)] != 0)
        return true;
    return isHoleSample(cx, cz);
}

void TerrainAsset::setCellHole(int cx, int cz, bool hole) {
    if (cx < 0 || cz < 0 || cx >= width - 1 || cz >= height - 1)
        return;
    holes[std::size_t(cz) * std::size_t(width - 1) + std::size_t(cx)] = hole ? 1u : 0u;
    std::size_t idx = std::size_t(cz) * std::size_t(width) + std::size_t(cx);
    if (!hole && idx < heights.size() && heights[idx] > 1e30f)
        heights[idx] = 0.f;
}

std::array<std::uint8_t, 4> TerrainAsset::splatAt(int x, int z) const {
    if (splats.empty())
        return {255, 0, 0, 0};
    x = std::clamp(x, 0, width - 1);
    z = std::clamp(z, 0, height - 1);
    std::size_t idx = (std::size_t(z) * std::size_t(width) + std::size_t(x)) * 4u;
    return {splats[idx], splats[idx + 1], splats[idx + 2], splats[idx + 3]};
}

void TerrainAsset::setSplatAt(int x, int z, std::array<std::uint8_t, 4> w) {
    if (x < 0 || z < 0 || x >= width || z >= height)
        return;
    std::size_t idx = (std::size_t(z) * std::size_t(width) + std::size_t(x)) * 4u;
    splats[idx] = w[0];
    splats[idx + 1] = w[1];
    splats[idx + 2] = w[2];
    splats[idx + 3] = w[3];
}

bool TerrainAsset::inLocalBounds(double localX, double localZ) const {
    const double hw = double(halfWidth());
    const double hd = double(halfDepth());
    return localX >= -hw && localX <= hw && localZ >= -hd && localZ <= hd;
}

bool TerrainAsset::isHoleAt(double localX, double localZ) const {
    if (!inLocalBounds(localX, localZ))
        return true;
    double gx = 0.0, gz = 0.0;
    localToGrid(localX, localZ, gx, gz);
    int cx = std::clamp(int(std::floor(gx)), 0, width - 2);
    int cz = std::clamp(int(std::floor(gz)), 0, height - 2);
    return isCellHole(cx, cz);
}

double TerrainAsset::sampleHeight(double localX, double localZ) const {
    if (!valid())
        return 0.0;
    double gx = 0.0, gz = 0.0;
    localToGrid(localX, localZ, gx, gz);
    gx = std::clamp(gx, 0.0, double(width - 1));
    gz = std::clamp(gz, 0.0, double(height - 1));
    int x0 = std::min(int(std::floor(gx)), width - 2);
    int z0 = std::min(int(std::floor(gz)), height - 2);
    double fx = gx - double(x0);
    double fz = gz - double(z0);

    double h00 = double(heightAt(x0, z0));
    double h10 = double(heightAt(x0 + 1, z0));
    double h01 = double(heightAt(x0, z0 + 1));
    double h11 = double(heightAt(x0 + 1, z0 + 1));

    // Matches patch triangle split: (0,0)-(0,1)-(1,1) and (0,0)-(1,1)-(1,0)
    if (fx <= fz)
        return h00 + (h11 - h01) * fx + (h01 - h00) * fz;
    return h00 + (h10 - h00) * fx + (h11 - h10) * fz;
}

Vec3 TerrainAsset::sampleNormal(double localX, double localZ) const {
    if (!valid())
        return {0, 1, 0};
    double gx = 0.0, gz = 0.0;
    localToGrid(localX, localZ, gx, gz);
    gx = std::clamp(gx, 0.0, double(width - 1));
    gz = std::clamp(gz, 0.0, double(height - 1));
    int x0 = std::min(int(std::floor(gx)), width - 2);
    int z0 = std::min(int(std::floor(gz)), height - 2);
    double fx = gx - double(x0);
    double fz = gz - double(z0);

    Vec3 p00 = gridToLocal(x0, z0);
    Vec3 p10 = gridToLocal(x0 + 1, z0);
    Vec3 p01 = gridToLocal(x0, z0 + 1);
    Vec3 p11 = gridToLocal(x0 + 1, z0 + 1);

    Vec3 n = (fx <= fz) ? cross(p01 - p00, p11 - p00) : cross(p11 - p00, p10 - p00);
    if (n.y < 0.0f)
        n = n * -1.0f;
    return unit(n, {0, 1, 0});
}

std::optional<TerrainRayHit> TerrainAsset::raycastLocal(Ray localRay, double maxDistance) const {
    if (!valid() || maxDistance <= 0.0)
        return std::nullopt;

    double bestT = maxDistance + 1.0;
    Vec3 bestNormal{0, 1, 0};
    bool hitAny = false;

    const double hw = double(halfWidth());
    const double hd = double(halfDepth());
    const double cs = double(cellSize);

    // Collect candidate patches sorted front-to-back by AABB entry distance
    struct PatchCand {
        int idx;
        double tMin;
    };
    std::vector<PatchCand> cands;
    cands.reserve(patches.size());
    for (int i = 0; i < int(patches.size()); ++i) {
        const auto &p = patches[std::size_t(i)];
        Vec3 lo{double(p.x0) * cs - hw, double(p.minY) - 0.01, double(p.z0) * cs - hd};
        Vec3 hi{double(p.x1) * cs - hw, double(p.maxY) + 0.01, double(p.z1) * cs - hd};
        double tMin = 0.0;
        if (rayHitsAabb(localRay, lo, hi, maxDistance, tMin))
            cands.push_back({i, tMin});
    }
    std::sort(cands.begin(), cands.end(),
              [](const PatchCand &a, const PatchCand &b) { return a.tMin < b.tMin; });

    for (const auto &cand : cands) {
        if (cand.tMin > bestT)
            break;
        const auto &p = patches[std::size_t(cand.idx)];
        for (int cz = p.z0; cz < p.z1; ++cz) {
            for (int cx = p.x0; cx < p.x1; ++cx) {
                if (isCellHole(cx, cz))
                    continue;
                Vec3 p00 = gridToLocal(cx, cz);
                Vec3 p10 = gridToLocal(cx + 1, cz);
                Vec3 p01 = gridToLocal(cx, cz + 1);
                Vec3 p11 = gridToLocal(cx + 1, cz + 1);

                double cellMinY = std::min({p00.y, p10.y, p01.y, p11.y}) - 0.005;
                double cellMaxY = std::max({p00.y, p10.y, p01.y, p11.y}) + 0.005;
                double dummyT = 0.0;
                if (!rayHitsAabb(localRay, {p00.x, cellMinY, p00.z}, {p11.x, cellMaxY, p11.z},
                                 std::min(maxDistance, bestT), dummyT))
                    continue;

                if (auto t = intersectTriangle(localRay.origin, localRay.direction, p00, p01, p11,
                                               std::min(maxDistance, bestT))) {
                    bestT = *t;
                    Vec3 n = cross(p01 - p00, p11 - p00);
                    bestNormal = unit(n.y >= 0.0f ? n : n * -1.0f, {0, 1, 0});
                    hitAny = true;
                }
                if (auto t = intersectTriangle(localRay.origin, localRay.direction, p00, p11, p10,
                                               std::min(maxDistance, bestT))) {
                    bestT = *t;
                    Vec3 n = cross(p11 - p00, p10 - p00);
                    bestNormal = unit(n.y >= 0.0f ? n : n * -1.0f, {0, 1, 0});
                    hitAny = true;
                }
            }
        }
    }

    if (!hitAny)
        return std::nullopt;
    return TerrainRayHit{bestT, localRay.origin + localRay.direction * float(bestT), bestNormal};
}

void TerrainAsset::rebuildPatchTable() {
    const int cellsX = std::max(1, width - 1);
    const int cellsZ = std::max(1, height - 1);
    patchCols = (cellsX + kPatchCells - 1) / kPatchCells;
    patchRows = (cellsZ + kPatchCells - 1) / kPatchCells;
    patches.clear();
    patches.reserve(std::size_t(patchCols) * std::size_t(patchRows));
    for (int pz = 0; pz < patchRows; ++pz) {
        for (int px = 0; px < patchCols; ++px) {
            TerrainPatch p;
            p.x0 = px * kPatchCells;
            p.z0 = pz * kPatchCells;
            p.x1 = std::min(cellsX, p.x0 + kPatchCells);
            p.z1 = std::min(cellsZ, p.z0 + kPatchCells);
            float mn = std::numeric_limits<float>::max();
            float mx = std::numeric_limits<float>::lowest();
            for (int vz = p.z0; vz <= p.z1; ++vz) {
                for (int vx = p.x0; vx <= p.x1; ++vx) {
                    float h = heightAt(vx, vz);
                    mn = std::min(mn, h);
                    mx = std::max(mx, h);
                }
            }
            p.minY = mn <= mx ? mn : 0.f;
            p.maxY = mn <= mx ? mx : 0.f;
            p.version = 1;
            patches.push_back(p);
        }
    }
}

void TerrainAsset::markDirtyRect(int x0, int z0, int x1, int z1, bool splatChanged) {
    if (splatChanged)
        ++splatVersion;
    if (patches.empty()) {
        rebuildPatchTable();
        return;
    }
    // Expand by 1 vertex so normals on patch borders also stay seamless
    int gx0 = std::clamp(x0 - 1, 0, width - 1);
    int gz0 = std::clamp(z0 - 1, 0, height - 1);
    int gx1 = std::clamp(x1 + 1, 0, width - 1);
    int gz1 = std::clamp(z1 + 1, 0, height - 1);

    if (!physicsDirtyRect.dirty) {
        physicsDirtyRect = {gx0, gz0, gx1, gz1, true};
    } else {
        physicsDirtyRect.minX = std::min(physicsDirtyRect.minX, gx0);
        physicsDirtyRect.minZ = std::min(physicsDirtyRect.minZ, gz0);
        physicsDirtyRect.maxX = std::max(physicsDirtyRect.maxX, gx1);
        physicsDirtyRect.maxZ = std::max(physicsDirtyRect.maxZ, gz1);
    }

    for (auto &p : patches) {
        if (p.x1 < gx0 || p.x0 > gx1 || p.z1 < gz0 || p.z0 > gz1)
            continue;
        float mn = std::numeric_limits<float>::max();
        float mx = std::numeric_limits<float>::lowest();
        for (int vz = p.z0; vz <= p.z1; ++vz) {
            for (int vx = p.x0; vx <= p.x1; ++vx) {
                float h = heightAt(vx, vz);
                mn = std::min(mn, h);
                mx = std::max(mx, h);
            }
        }
        p.minY = mn <= mx ? mn : 0.f;
        p.maxY = mn <= mx ? mx : 0.f;
        ++p.version;
    }
}

bool TerrainAsset::saveBinary(const std::string &path) const {
    if (path.empty() || !valid())
        return false;
    auto fsPath = AssetPaths::utf8ToPath(path);
    std::error_code ec;
    if (fsPath.has_parent_path())
        std::filesystem::create_directories(fsPath.parent_path(), ec);
    std::ofstream out(fsPath, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;

    const char magic[4] = {'S', 'O', 'S', 'T'};
    std::uint32_t ver = 2u;
    std::uint32_t w = std::uint32_t(width);
    std::uint32_t h = std::uint32_t(height);
    float cs = cellSize;
    out.write(magic, 4);
    out.write(reinterpret_cast<const char *>(&ver), sizeof(ver));
    out.write(reinterpret_cast<const char *>(&w), sizeof(w));
    out.write(reinterpret_cast<const char *>(&h), sizeof(h));
    out.write(reinterpret_cast<const char *>(&cs), sizeof(cs));
    out.write(reinterpret_cast<const char *>(heights.data()),
              std::streamsize(heights.size() * sizeof(float)));
    out.write(reinterpret_cast<const char *>(splats.data()), std::streamsize(splats.size()));
    out.write(reinterpret_cast<const char *>(holes.data()), std::streamsize(holes.size()));
    return bool(out);
}

bool TerrainAsset::loadBinary(const std::string &path) {
    if (path.empty())
        return false;
    auto fsPath = AssetPaths::utf8ToPath(path);
    std::ifstream in(fsPath, std::ios::binary);
    if (!in)
        return false;

    char magic[4]{};
    std::uint32_t ver = 0, w = 0, h = 0;
    float cs = 1.f;
    in.read(magic, 4);
    in.read(reinterpret_cast<char *>(&ver), sizeof(ver));
    in.read(reinterpret_cast<char *>(&w), sizeof(w));
    in.read(reinterpret_cast<char *>(&h), sizeof(h));
    in.read(reinterpret_cast<char *>(&cs), sizeof(cs));
    if (!in || std::memcmp(magic, "SOST", 4) != 0 || ver != 2u || w < 2u || h < 2u || w > 1025u ||
        h > 1025u || !std::isfinite(cs) || cs <= 1e-4f) {
        if (in && std::memcmp(magic, "SOST", 4) == 0 && ver != 2u) {
            Log::warn("TerrainAsset: unsupported .sosterrain version " + std::to_string(ver) +
                      " (expected v2)");
        }
        return false;
    }

    const std::size_t vCount = std::size_t(w) * std::size_t(h);
    const std::size_t cCount = std::size_t(w - 1u) * std::size_t(h - 1u);
    std::vector<float> newH(vCount);
    std::vector<std::uint8_t> newS(vCount * 4u);
    std::vector<std::uint8_t> newHoles(cCount);

    in.read(reinterpret_cast<char *>(newH.data()), std::streamsize(newH.size() * sizeof(float)));
    in.read(reinterpret_cast<char *>(newS.data()), std::streamsize(newS.size()));
    in.read(reinterpret_cast<char *>(newHoles.data()), std::streamsize(newHoles.size()));
    if (!in)
        return false;

    for (std::size_t z = 0; z < std::size_t(h); ++z) {
        for (std::size_t x = 0; x < std::size_t(w); ++x) {
            const std::size_t idx = z * std::size_t(w) + x;
            const float v = newH[idx];
            if (!std::isfinite(v)) {
                newH[idx] = 0.f;
            } else if (v > 1e30f) {
                if (x + 1u < std::size_t(w) && z + 1u < std::size_t(h))
                    newHoles[z * std::size_t(w - 1u) + x] = 1u;
                newH[idx] = 0.f;
            } else {
                newH[idx] = std::clamp(v, -1e6f, 1e6f);
            }
        }
    }
    for (auto &holeFlag : newHoles)
        holeFlag = holeFlag ? 1u : 0u;

    width = int(w);
    height = int(h);
    cellSize = std::clamp(cs, 0.1f, 64.f);
    heights = std::move(newH);
    splats = std::move(newS);
    holes = std::move(newHoles);
    ++layoutVersion;
    ++splatVersion;
    physicsDirtyRect = {0, 0, width - 1, height - 1, true};
    rebuildPatchTable();
    return true;
}

} // namespace sos
