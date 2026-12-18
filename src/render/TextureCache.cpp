#include "render/TextureCache.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
namespace sos {
namespace {
std::uint64_t mix64(std::uint64_t x) {
    x += 0x9e3779b97f4a7c15ull;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
    return x ^ (x >> 31);
}
double cellHash(int x, int y, int period, std::uint64_t seed) {
    int wx = ((x % period) + period) % period;
    int wy = ((y % period) + period) % period;
    auto h = mix64(seed ^ (std::uint64_t(wx) * 0x517cc1b727220a95ull) ^
                   (std::uint64_t(wy) * 0x2545f4914f6cdd1dull));
    return double(h >> 11) * (1.0 / 9007199254740992.0);
}
double tileNoise(double u, double v, int period, std::uint64_t seed) {
    double fx = u * period, fy = v * period;
    int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
    double tx = fx - x0, ty = fy - y0;
    tx = tx * tx * (3. - 2. * tx);
    ty = ty * ty * (3. - 2. * ty);
    double a = cellHash(x0, y0, period, seed);
    double b = cellHash(x0 + 1, y0, period, seed);
    double c = cellHash(x0, y0 + 1, period, seed);
    double d = cellHash(x0 + 1, y0 + 1, period, seed);
    return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}
double tileFbm(double u, double v, int basePeriod, int octaves, std::uint64_t seed) {
    double sum = 0, amp = .5, norm = 0;
    int p = basePeriod;
    for (int i = 0; i < octaves; ++i) {
        sum += tileNoise(u, v, p, seed + std::uint64_t(i) * 1013ull) * amp;
        norm += amp;
        amp *= .5;
        p *= 2;
    }
    return sum / norm;
}
std::uint8_t toByte(double v) {
    return std::uint8_t(std::lround(std::clamp(v, 0., 1.) * 255.));
}
bool hasExtension(GlFunctions &gl, const char *name) {
    GLint count = 0;
    glGetIntegerv(NumExtensions, &count);
    for (GLint i = 0; i < count; ++i) {
        const auto *ext = reinterpret_cast<const char *>(gl.GetStringi(GL_EXTENSIONS, GLuint(i)));
        if (ext && std::strcmp(ext, name) == 0)
            return true;
    }
    return false;
}
double evalProceduralHeight(ProceduralTexture kind, double u, double v, std::uint64_t seed) {
    switch (kind) {
    case ProceduralTexture::None:
        return .5;
    case ProceduralTexture::Stone: {
        int rows = 6, cols = 3;
        double ry = v * rows;
        int row = int(std::floor(ry));
        double rx = u * cols + (row % 2 ? .5 : 0.);
        int colIdx = int(std::floor(rx));
        double fu = rx - colIdx, fv = ry - row;
        double wobble = (tileFbm(u, v, 8, 3, seed + 17) - .5) * .045;
        double edgeX = std::min(fu, 1. - fu) + wobble;
        double edgeY = std::min(fv, 1. - fv) + wobble;
        double bevel = smooth(.02, .075, std::min(edgeX * .65, edgeY));
        double blockLift = .62 + .18 * cellHash(colIdx, row, cols * rows, seed + 3);
        double grain = tileFbm(u, v, 16, 4, seed + 91);
        double fine = tileNoise(u, v, 64, seed + 211);
        return std::clamp(.10 + bevel * (blockLift + .18 * (grain - .5) + .06 * (fine - .5)), 0., 1.);
    }
    case ProceduralTexture::Brick: {
        int rows = 8, cols = 4;
        double ry = v * rows;
        int row = int(std::floor(ry));
        double rx = u * cols + (row % 2 ? .5 : 0.);
        int colIdx = int(std::floor(rx));
        double fu = rx - colIdx, fv = ry - row;
        double bevel =
            smooth(.025, .07, std::min(std::min(fu, 1. - fu) * .7, std::min(fv, 1. - fv)));
        double var = .72 + .14 * cellHash(colIdx, row, 32, seed + 41);
        double grain = tileFbm(u, v, 24, 3, seed + 89);
        return std::clamp(.08 + bevel * (var + .12 * (grain - .5)), 0., 1.);
    }
    case ProceduralTexture::DirtRoad: {
        double base = tileFbm(u, v, 8, 4, seed + 31);
        double tracks = .5 + .5 * std::cos(u * 4 * pi);
        double grit = tileNoise(u, v, 48, seed + 77);
        double pebble = tileNoise(u, v, 32, seed + 149);
        double bump = pebble > .84 ? .22 : 0.;
        return std::clamp(.45 + .26 * (base - .5) - .14 * tracks + .14 * (grit - .5) + bump, 0., 1.);
    }
    case ProceduralTexture::Grass: {
        double macro = tileFbm(u, v, 6, 3, seed + 53);
        double tuft = tileFbm(u, v, 24, 3, seed + 131);
        double blade = tileNoise(u, v, 64, seed + 257);
        return std::clamp(.42 + .24 * (macro - .5) + .26 * (tuft - .5) + .24 * (blade - .5), 0., 1.);
    }
    case ProceduralTexture::CliffRock: {
        double warp = tileFbm(u, v, 6, 3, seed + 67) * .16;
        double strata = .5 + .5 * std::sin((v + warp) * 14 * pi);
        double cracks = tileFbm(u, v, 16, 4, seed + 193);
        double detail = tileNoise(u, v, 48, seed + 307);
        double crevice = smooth(.18, .38, cracks);
        return std::clamp((.22 + .48 * strata + .18 * detail) * (.35 + .65 * crevice), 0., 1.);
    }
    case ProceduralTexture::Metal: {
        double streak = tileNoise(u, v * .25, 32, seed + 113);
        double fine = tileNoise(u, v, 64, seed + 229);
        return std::clamp(.5 + .10 * (streak - .5) + .06 * (fine - .5), 0., 1.);
    }
    case ProceduralTexture::Checker: {
        int cx = int(std::floor(u * 8)), cy = int(std::floor(v * 8));
        double fx = u * 8 - cx, fy = v * 8 - cy;
        double edge = smooth(.02, .08, std::min({fx, 1. - fx, fy, 1. - fy}));
        return ((cx + cy) & 1) ? (.45 + .45 * edge) : (.15 + .25 * edge);
    }
    }
    return .5;
}
} // namespace

TextureCache::TextureCache(GlFunctions &api) : gl(api) {
    if (hasExtension(gl, "GL_EXT_texture_filter_anisotropic")) {
        GLfloat maxAniso = 1.f;
        glGetFloatv(MaxTextureMaxAnisotropyExt, &maxAniso);
        maxAnisotropy = std::clamp(float(maxAniso), 1.f, 8.f);
    }
    auto makeSolid = [&](std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
        TextureImage one;
        one.width = one.height = 1;
        one.srgb = false;
        one.pixels = {r, g, b, a};
        return upload(one);
    };
    white = makeSolid(255, 255, 255, 255);
    flatNormal = makeSolid(128, 128, 255, 255);
    black = makeSolid(0, 0, 0, 255);
}
TextureCache::~TextureCache() {
    for (auto &[_, id] : procedural)
        glDeleteTextures(1, &id);
    for (auto &[_, id] : proceduralNormal)
        glDeleteTextures(1, &id);
    for (auto &[_, id] : proceduralHeight)
        glDeleteTextures(1, &id);
    for (auto &[_, id] : particleSprites)
        glDeleteTextures(1, &id);
    for (auto &[_, id] : custom)
        glDeleteTextures(1, &id);
    if (white)
        glDeleteTextures(1, &white);
    if (flatNormal)
        glDeleteTextures(1, &flatNormal);
    if (black)
        glDeleteTextures(1, &black);
}
GLuint TextureCache::upload(const TextureImage &img, bool clampEdges) {
    GLint bound = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    const GLenum internalFormat = img.srgb ? Srgb8Alpha8 : GL_RGBA8;
    glTexImage2D(GL_TEXTURE_2D, 0, GLint(internalFormat), GLsizei(img.width), GLsizei(img.height),
                 0, GL_RGBA, GL_UNSIGNED_BYTE, img.pixels.data());
    gl.GenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    GLint wrap = clampEdges ? GLint(ClampToEdge) : GL_REPEAT;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    if (maxAnisotropy > 1.f)
        glTexParameterf(GL_TEXTURE_2D, TextureMaxAnisotropyExt, maxAnisotropy);
    glBindTexture(GL_TEXTURE_2D, GLuint(bound));
    return id;
}
TextureImage TextureCache::generate(ProceduralTexture kind, std::uint64_t seed, unsigned size) {
    TextureImage img;
    img.width = img.height = std::max(16u, size);
    img.srgb = true;
    img.pixels.resize(std::size_t(img.width) * img.height * 4);
    auto write = [&](unsigned x, unsigned y, Vec3 c) {
        auto idx = (std::size_t(y) * img.width + x) * 4;
        img.pixels[idx] = toByte(c.x);
        img.pixels[idx + 1] = toByte(c.y);
        img.pixels[idx + 2] = toByte(c.z);
        img.pixels[idx + 3] = 255;
    };
    const double inv = 1.0 / double(img.width);
    for (unsigned y = 0; y < img.height; ++y) {
        for (unsigned x = 0; x < img.width; ++x) {
            double u = (x + .5) * inv, v = (y + .5) * inv;
            Vec3 col{1, 1, 1};
            switch (kind) {
            case ProceduralTexture::None:
                col = {1, 1, 1};
                break;
            case ProceduralTexture::Stone: {
                int rows = 6, cols = 3;
                double ry = v * rows;
                int row = int(std::floor(ry));
                double rx = u * cols + (row % 2 ? .5 : 0.);
                int colIdx = int(std::floor(rx));
                double fu = rx - colIdx, fv = ry - row;
                double wobble = (tileFbm(u, v, 8, 3, seed + 17) - .5) * .045;
                double edgeX = std::min(fu, 1. - fu) + wobble;
                double edgeY = std::min(fv, 1. - fv) + wobble;
                double mortar = 1. - smooth(.02, .055, std::min(edgeX * .65, edgeY));
                double blockTone = .82 + .24 * cellHash(colIdx, row, cols * rows, seed + 3);
                double grain = tileFbm(u, v, 16, 4, seed + 91);
                double fine = tileNoise(u, v, 64, seed + 211);
                double shade = blockTone * (.80 + .28 * grain + .08 * (fine - .5));
                Vec3 stone{shade * .96, shade * .94, shade * .90};
                Vec3 seam{.42, .41, .39};
                col = stone * float(1.0 - mortar) + seam * float(mortar);
                break;
            }
            case ProceduralTexture::DirtRoad: {
                double base = tileFbm(u, v, 8, 4, seed + 31);
                double tracks = .5 + .5 * std::cos(u * 4 * pi);
                double grit = tileNoise(u, v, 48, seed + 77);
                double pebble = tileNoise(u, v, 32, seed + 149);
                double speck = pebble > .84 ? .16 : 0.;
                double shade = .72 + .26 * base - .08 * tracks + .10 * (grit - .5) + speck;
                col = {shade * .98, shade * .84, shade * .68};
                break;
            }
            case ProceduralTexture::Grass: {
                double macro = tileFbm(u, v, 6, 3, seed + 53);
                double tuft = tileFbm(u, v, 24, 3, seed + 131);
                double blade = tileNoise(u, v, 64, seed + 257);
                double lush = .68 + .32 * macro + .18 * (tuft - .5) + .14 * (blade - .5);
                col = {lush * .66, lush * .94, lush * .54};
                break;
            }
            case ProceduralTexture::CliffRock: {
                double warp = tileFbm(u, v, 6, 3, seed + 67) * .16;
                double strata = .5 + .5 * std::sin((v + warp) * 14 * pi);
                double cracks = tileFbm(u, v, 16, 4, seed + 193);
                double detail = tileNoise(u, v, 48, seed + 307);
                double crevice = smooth(.18, .35, cracks);
                double shade = (.55 + .30 * strata + .15 * detail) * (.68 + .32 * crevice);
                col = {shade * .92, shade * .88, shade * .84};
                break;
            }
            case ProceduralTexture::Brick: {
                int rows = 8, cols = 4;
                double ry = v * rows;
                int row = int(std::floor(ry));
                double rx = u * cols + (row % 2 ? .5 : 0.);
                int colIdx = int(std::floor(rx));
                double fu = rx - colIdx, fv = ry - row;
                double mortar = 1. - smooth(.025, .055,
                                            std::min(std::min(fu, 1. - fu) * .7,
                                                     std::min(fv, 1. - fv)));
                double var = .85 + .22 * cellHash(colIdx, row, 32, seed + 41);
                double grain = tileFbm(u, v, 24, 3, seed + 89);
                Vec3 brick{var * (.88 + .16 * grain), var * (.48 + .10 * grain),
                           var * (.36 + .08 * grain)};
                Vec3 seam{.72, .70, .65};
                col = brick * float(1.0 - mortar) + seam * float(mortar);
                break;
            }
            case ProceduralTexture::Metal: {
                double streak = tileNoise(u, v * .25, 32, seed + 113);
                double fine = tileNoise(u, v, 64, seed + 229);
                double vShade = .84 + .12 * streak + .05 * (fine - .5);
                col = {vShade, vShade, vShade * 1.02};
                break;
            }
            case ProceduralTexture::Checker: {
                int cx = int(std::floor(u * 8)), cy = int(std::floor(v * 8));
                double s = ((cx + cy) & 1) ? .88 : .32;
                col = {s, s, s};
                break;
            }
            }
            write(x, y, col);
        }
    }
    return img;
}
TextureImage TextureCache::generateHeight(ProceduralTexture kind, std::uint64_t seed,
                                          unsigned size) {
    TextureImage img;
    img.width = img.height = std::max(16u, size);
    img.srgb = false;
    img.pixels.resize(std::size_t(img.width) * img.height * 4);
    const double inv = 1.0 / double(img.width);
    for (unsigned y = 0; y < img.height; ++y) {
        for (unsigned x = 0; x < img.width; ++x) {
            double h = evalProceduralHeight(kind, (x + .5) * inv, (y + .5) * inv, seed);
            std::uint8_t b = toByte(h);
            auto idx = (std::size_t(y) * img.width + x) * 4;
            img.pixels[idx] = img.pixels[idx + 1] = img.pixels[idx + 2] = b;
            img.pixels[idx + 3] = 255;
        }
    }
    return img;
}
TextureImage TextureCache::generateNormal(ProceduralTexture kind, std::uint64_t seed, unsigned size,
                                          float strength) {
    TextureImage hImg = generateHeight(kind, seed, size);
    TextureImage out;
    out.width = hImg.width;
    out.height = hImg.height;
    out.srgb = false;
    out.pixels.resize(hImg.pixels.size());
    const int w = int(out.width), h = int(out.height);
    auto sampleH = [&](int x, int y) {
        int wx = ((x % w) + w) % w;
        int wy = ((y % h) + h) % h;
        return double(hImg.pixels[(std::size_t(wy) * w + wx) * 4]) / 255.0;
    };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            double tl = sampleH(x - 1, y + 1), tc = sampleH(x, y + 1), tr = sampleH(x + 1, y + 1);
            double ml = sampleH(x - 1, y), mr = sampleH(x + 1, y);
            double bl = sampleH(x - 1, y - 1), bc = sampleH(x, y - 1), br = sampleH(x + 1, y - 1);
            double dx = (tr + 2. * mr + br) - (tl + 2. * ml + bl);
            double dy = (tl + 2. * tc + tr) - (bl + 2. * bc + br);
            Vec3 n = unit({-dx * double(strength), -dy * double(strength), 1.0});
            auto idx = (std::size_t(y) * w + x) * 4;
            out.pixels[idx] = toByte(n.x * .5 + .5);
            out.pixels[idx + 1] = toByte(n.y * .5 + .5);
            out.pixels[idx + 2] = toByte(n.z * .5 + .5);
            out.pixels[idx + 3] = 255;
        }
    }
    return out;
}
GLuint TextureCache::get(ProceduralTexture kind, std::uint64_t seed) {
    if (kind == ProceduralTexture::None)
        return white;
    auto key = std::make_pair(kind, seed);
    if (auto it = procedural.find(key); it != procedural.end())
        return it->second;
    auto id = upload(generate(kind, seed, 256));
    procedural.emplace(key, id);
    return id;
}
GLuint TextureCache::getNormal(ProceduralTexture kind, std::uint64_t seed) {
    if (kind == ProceduralTexture::None)
        return flatNormal;
    auto key = std::make_pair(kind, seed);
    if (auto it = proceduralNormal.find(key); it != proceduralNormal.end())
        return it->second;
    auto id = upload(generateNormal(kind, seed, 256));
    proceduralNormal.emplace(key, id);
    return id;
}
GLuint TextureCache::getHeight(ProceduralTexture kind, std::uint64_t seed) {
    if (kind == ProceduralTexture::None)
        return white;
    auto key = std::make_pair(kind, seed);
    if (auto it = proceduralHeight.find(key); it != proceduralHeight.end())
        return it->second;
    auto id = upload(generateHeight(kind, seed, 256));
    proceduralHeight.emplace(key, id);
    return id;
}
TextureImage TextureCache::generateParticleSprite(ParticleSprite kind, unsigned size) {
    TextureImage img;
    img.width = img.height = std::max(16u, size);
    img.srgb = false;
    img.pixels.resize(std::size_t(img.width) * img.height * 4);
    const double inv = 1.0 / double(img.width);
    for (unsigned y = 0; y < img.height; ++y) {
        for (unsigned x = 0; x < img.width; ++x) {
            double u = (x + .5) * inv, v = (y + .5) * inv;
            double dx = u * 2. - 1., dy = v * 2. - 1.;
            double r = std::sqrt(dx * dx + dy * dy);
            double a = 0., shade = 1.;
            switch (kind) {
            case ParticleSprite::SoftGlow: {
                double edge = 1. - smooth(.72, 1.0, r);
                a = std::exp(-r * r * 3.8) * edge;
                break;
            }
            case ParticleSprite::SmokePuff: {
                double n = tileFbm(u, v, 4, 4, 31337ull);
                double edge = 1. - smooth(.25, .96, r + (n - .5) * .35);
                a = std::clamp(edge * edge * (.75 + .45 * n), 0., 1.);
                shade = .78 + .22 * n;
                break;
            }
            case ParticleSprite::Spark: {
                double sx = dx * 3.4, sy = dy * 1.15;
                double d2 = sx * sx + sy * sy;
                double edge = 1. - smooth(.75, 1.0, r);
                a = std::exp(-d2 * 2.8) * edge;
                break;
            }
            case ParticleSprite::Ring: {
                double band = std::abs(r - .72);
                a = (1. - smooth(.02, .22, band)) * (1. - smooth(.88, 1.0, r));
                break;
            }
            }
            auto idx = (std::size_t(y) * img.width + x) * 4;
            std::uint8_t c = toByte(shade);
            img.pixels[idx] = img.pixels[idx + 1] = img.pixels[idx + 2] = c;
            img.pixels[idx + 3] = toByte(a);
        }
    }
    return img;
}
GLuint TextureCache::getParticleSprite(ParticleSprite kind) {
    if (auto it = particleSprites.find(kind); it != particleSprites.end())
        return it->second;
    auto id = upload(generateParticleSprite(kind, 64), true);
    particleSprites.emplace(kind, id);
    return id;
}
GLuint TextureCache::get(const TextureImagePtr &image) {
    if (!image || !image->valid())
        return white;
    std::weak_ptr<const TextureImage> key = image;
    if (auto it = custom.find(key); it != custom.end())
        return it->second;
    auto id = upload(*image);
    custom.emplace(std::move(key), id);
    return id;
}
void TextureCache::prune() {
    for (auto it = custom.begin(); it != custom.end();) {
        if (it->first.expired()) {
            glDeleteTextures(1, &it->second);
            it = custom.erase(it);
        } else {
            ++it;
        }
    }
}
void TextureCache::evictProceduralExcept(std::uint64_t activeSeed) {
    auto evict = [&](auto &cache) {
        for (auto it = cache.begin(); it != cache.end();) {
            if (it->first.second != activeSeed) {
                glDeleteTextures(1, &it->second);
                it = cache.erase(it);
            } else {
                ++it;
            }
        }
    };
    evict(procedural);
    evict(proceduralNormal);
    evict(proceduralHeight);
}
} // namespace sos
