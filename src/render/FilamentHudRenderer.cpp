#include "render/FilamentHudRenderer.hpp"
#include "core/Profile.hpp"
#include <filament/Box.h>
#include <filament/Engine.h>
#include <filament/IndexBuffer.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderableManager.h>
#include <filament/Scene.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <filament/VertexBuffer.h>
#include <filament/View.h>
#include <utils/Entity.h>
#include <utils/EntityManager.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace sos {
namespace {

constexpr unsigned char kFont5x8[103][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x5f, 0x00, 0x00},
    {0x00, 0x07, 0x00, 0x07, 0x00}, {0x14, 0x7f, 0x14, 0x7f, 0x14},
    {0x24, 0x2a, 0x7f, 0x2a, 0x12}, {0x23, 0x13, 0x08, 0x64, 0x62},
    {0x36, 0x49, 0x55, 0x22, 0x50}, {0x00, 0x05, 0x03, 0x00, 0x00},
    {0x00, 0x1c, 0x22, 0x41, 0x00}, {0x00, 0x41, 0x22, 0x1c, 0x00},
    {0x14, 0x08, 0x3e, 0x08, 0x14}, {0x08, 0x08, 0x3e, 0x08, 0x08},
    {0x00, 0x80, 0x60, 0x00, 0x00}, {0x08, 0x08, 0x08, 0x08, 0x08},
    {0x00, 0x60, 0x60, 0x00, 0x00}, {0x40, 0x30, 0x08, 0x06, 0x01},
    {0x3e, 0x51, 0x49, 0x45, 0x3e}, {0x00, 0x42, 0x7f, 0x40, 0x00},
    {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4b, 0x31},
    {0x18, 0x14, 0x12, 0x7f, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39},
    {0x3c, 0x4a, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03},
    {0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1e},
    {0x00, 0x36, 0x36, 0x00, 0x00}, {0x00, 0x80, 0x6c, 0x00, 0x00},
    {0x08, 0x14, 0x22, 0x41, 0x00}, {0x14, 0x14, 0x14, 0x14, 0x14},
    {0x00, 0x41, 0x22, 0x14, 0x08}, {0x02, 0x01, 0x51, 0x09, 0x06},
    {0x3e, 0x41, 0x5d, 0x55, 0x1e}, {0x7e, 0x11, 0x11, 0x11, 0x7e},
    {0x7f, 0x49, 0x49, 0x49, 0x36}, {0x3e, 0x41, 0x41, 0x41, 0x22},
    {0x7f, 0x41, 0x41, 0x22, 0x1c}, {0x7f, 0x49, 0x49, 0x49, 0x41},
    {0x7f, 0x09, 0x09, 0x09, 0x01}, {0x3e, 0x41, 0x49, 0x49, 0x7a},
    {0x7f, 0x08, 0x08, 0x08, 0x7f}, {0x00, 0x41, 0x7f, 0x41, 0x00},
    {0x20, 0x40, 0x41, 0x3f, 0x01}, {0x7f, 0x08, 0x14, 0x22, 0x41},
    {0x7f, 0x40, 0x40, 0x40, 0x40}, {0x7f, 0x02, 0x0c, 0x02, 0x7f},
    {0x7f, 0x04, 0x08, 0x10, 0x7f}, {0x3e, 0x41, 0x41, 0x41, 0x3e},
    {0x7f, 0x09, 0x09, 0x09, 0x06}, {0x3e, 0x41, 0x51, 0x21, 0x5e},
    {0x7f, 0x09, 0x19, 0x29, 0x46}, {0x46, 0x49, 0x49, 0x49, 0x31},
    {0x01, 0x01, 0x7f, 0x01, 0x01}, {0x3f, 0x40, 0x40, 0x40, 0x3f},
    {0x1f, 0x20, 0x40, 0x20, 0x1f}, {0x7f, 0x20, 0x18, 0x20, 0x7f},
    {0x63, 0x14, 0x08, 0x14, 0x63}, {0x07, 0x08, 0x70, 0x08, 0x07},
    {0x61, 0x51, 0x49, 0x45, 0x43}, {0x00, 0x7f, 0x41, 0x41, 0x00},
    {0x02, 0x04, 0x08, 0x10, 0x20}, {0x00, 0x41, 0x41, 0x7f, 0x00},
    {0x04, 0x02, 0x01, 0x02, 0x04}, {0x40, 0x40, 0x40, 0x40, 0x40},
    {0x00, 0x01, 0x02, 0x04, 0x00}, {0x20, 0x54, 0x54, 0x54, 0x78},
    {0x7f, 0x48, 0x44, 0x44, 0x38}, {0x38, 0x44, 0x44, 0x44, 0x20},
    {0x38, 0x44, 0x44, 0x48, 0x7f}, {0x38, 0x54, 0x54, 0x54, 0x18},
    {0x08, 0x7e, 0x09, 0x01, 0x02}, {0x18, 0xa4, 0xa4, 0xa4, 0x7c},
    {0x7f, 0x08, 0x04, 0x04, 0x78}, {0x00, 0x44, 0x7d, 0x40, 0x00},
    {0x40, 0x80, 0x84, 0x7d, 0x00}, {0x7f, 0x10, 0x28, 0x44, 0x00},
    {0x00, 0x41, 0x7f, 0x40, 0x00}, {0x7c, 0x04, 0x18, 0x04, 0x78},
    {0x7c, 0x08, 0x04, 0x04, 0x78}, {0x38, 0x44, 0x44, 0x44, 0x38},
    {0xfc, 0x24, 0x24, 0x24, 0x18}, {0x18, 0x24, 0x24, 0x24, 0xfc},
    {0x7c, 0x08, 0x04, 0x04, 0x08}, {0x48, 0x54, 0x54, 0x54, 0x20},
    {0x04, 0x3f, 0x44, 0x40, 0x20}, {0x3c, 0x40, 0x40, 0x20, 0x7c},
    {0x1c, 0x20, 0x40, 0x20, 0x1c}, {0x3c, 0x40, 0x30, 0x40, 0x3c},
    {0x44, 0x28, 0x10, 0x28, 0x44}, {0x1c, 0xa0, 0xa0, 0xa0, 0x7c},
    {0x44, 0x64, 0x54, 0x4c, 0x44}, {0x00, 0x08, 0x36, 0x41, 0x00},
    {0x00, 0x00, 0x7f, 0x00, 0x00}, {0x00, 0x41, 0x36, 0x08, 0x00},
    {0x08, 0x04, 0x08, 0x10, 0x08}, {0x10, 0x20, 0x40, 0x20, 0x1e},
    {0x22, 0x14, 0x08, 0x14, 0x22}, {0x00, 0x08, 0x1c, 0x36, 0x22},
    {0x22, 0x36, 0x1c, 0x08, 0x00}, {0x10, 0x18, 0x1c, 0x18, 0x10},
    {0x08, 0x18, 0x38, 0x18, 0x08}, {0x1c, 0x1c, 0x3e, 0x7f, 0x00},
    {0x2a, 0x1c, 0x36, 0x1c, 0x2a},
};

int asciiSlot(char ch) {
    unsigned char uc = static_cast<unsigned char>(ch);
    if (uc >= 0x20 && uc <= 0x7E)
        return int(uc - 0x20);
    return -1;
}

std::vector<std::uint8_t> readBinaryFile(const std::string &path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in)
        throw std::runtime_error("Failed to open Filament material: " + path);
    auto sz = in.tellg();
    if (sz <= 0)
        throw std::runtime_error("Empty Filament material: " + path);
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
    in.seekg(0);
    in.read(reinterpret_cast<char *>(buf.data()), sz);
    return buf;
}

struct UiVertex {
    float x, y;
    float u, v;
    float r, g, b, a;
    float p0, p1, p2, p3;
    float br, bg, bb, ba;
    float lx, ly, mode, flag;
};

struct ClipRect {
    float x = 0, y = 0, w = 0, h = 0;
};

struct Batch {
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    filament::Texture *texture = nullptr;
    bool linearFilter = true;
};

} // namespace

struct FilamentHudRenderer::Impl {
    struct CachedImage {
        filament::Texture *tex = nullptr;
        std::weak_ptr<const TextureImage> ref;
        unsigned width = 0;
        unsigned height = 0;
        bool srgb = true;
    };
    struct CachedFont {
        filament::Texture *tex = nullptr;
        std::weak_ptr<const FontAsset> ref;
    };

    struct DrawSlot {
        filament::VertexBuffer *vb = nullptr;
        filament::IndexBuffer *ib = nullptr;
        std::size_t vbCapacity = 0;
        std::size_t ibCapacity = 0;
        utils::Entity entity;
        filament::Scene *attachedScene = nullptr;
        std::vector<filament::MaterialInstance *> instancePool;
        std::uint8_t priority = 6;
    };

    filament::Engine &engine;
    filament::Material *material = nullptr;
    filament::Texture *fontAtlas = nullptr;
    DrawSlot mainSlot{};
    DrawSlot previewSlot{};

    std::unordered_map<std::uintptr_t, CachedImage> imageCache;
    std::unordered_map<std::uint64_t, CachedFont> fontCache;
    std::unordered_map<std::uint32_t, filament::Texture *> externalTextures;

    std::vector<UiVertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<Batch> batches;
    std::vector<ClipRect> clipStack;
    filament::Texture *activeTex = nullptr;
    bool activeLinear = false;

    explicit Impl(filament::Engine &eng, const std::string &matPath) : engine(eng) {
        auto bytes = readBinaryFile(matPath);
        material = filament::Material::Builder()
                       .package(bytes.data(), bytes.size())
                       .build(engine);
        if (!material)
            throw std::runtime_error("Failed to build sos_ui_sdf Filament material");
        buildBitmapFontAtlas();
        mainSlot.entity = utils::EntityManager::get().create();
        mainSlot.priority = 6;
        previewSlot.entity = utils::EntityManager::get().create();
        previewSlot.priority = 7;
    }

    ~Impl() { clear(); }

    void destroySlot(DrawSlot &slot) {
        if (slot.attachedScene) {
            slot.attachedScene->remove(slot.entity);
            slot.attachedScene = nullptr;
        }
        if (!slot.entity.isNull()) {
            engine.destroy(slot.entity);
            utils::EntityManager::get().destroy(slot.entity);
            slot.entity = utils::Entity{};
        }
        for (auto *mi : slot.instancePool)
            engine.destroy(mi);
        slot.instancePool.clear();
        if (slot.vb) {
            engine.destroy(slot.vb);
            slot.vb = nullptr;
            slot.vbCapacity = 0;
        }
        if (slot.ib) {
            engine.destroy(slot.ib);
            slot.ib = nullptr;
            slot.ibCapacity = 0;
        }
    }

    void hideSlot(DrawSlot &slot) {
        if (slot.entity.isNull())
            return;
        if (auto ri = engine.getRenderableManager().getInstance(slot.entity); ri.isValid())
            engine.getRenderableManager().setLayerMask(ri, 0xFF, 0x00);
    }

    void clear() {
        destroySlot(mainSlot);
        destroySlot(previewSlot);
        for (auto &[_, ci] : imageCache)
            if (ci.tex)
                engine.destroy(ci.tex);
        imageCache.clear();
        for (auto &[_, cf] : fontCache)
            if (cf.tex)
                engine.destroy(cf.tex);
        fontCache.clear();
        if (fontAtlas) {
            engine.destroy(fontAtlas);
            fontAtlas = nullptr;
        }
        if (material) {
            engine.destroy(material);
            material = nullptr;
        }
        externalTextures.clear();
    }

    void buildBitmapFontAtlas() {
        constexpr std::size_t W = 128, H = 64;
        std::vector<std::uint8_t> pixels(W * H, 0);
        for (int slot = 0; slot < 103; ++slot) {
            int cx = (slot % 16) * 8;
            int cy = (slot / 16) * 8;
            for (int col = 0; col < 5; ++col) {
                unsigned char bits = kFont5x8[slot][col];
                for (int row = 0; row < 8; ++row) {
                    if (bits & (1u << row))
                        pixels[std::size_t(cy + row) * W + std::size_t(cx + col)] = 255;
                }
            }
        }
        fontAtlas = filament::Texture::Builder()
                        .width(W)
                        .height(H)
                        .levels(1)
                        .format(filament::Texture::InternalFormat::R8)
                        .sampler(filament::Texture::Sampler::SAMPLER_2D)
                        .build(engine);
        auto *copy = new std::vector<std::uint8_t>(std::move(pixels));
        filament::Texture::PixelBufferDescriptor pbd(
            copy->data(), copy->size(), filament::Texture::Format::R,
            filament::Texture::Type::UBYTE,
            [](void *, size_t, void *user) {
                delete static_cast<std::vector<std::uint8_t> *>(user);
            },
            copy);
        fontAtlas->setImage(engine, 0, std::move(pbd));
    }

    void pruneCaches() {
        for (auto it = imageCache.begin(); it != imageCache.end();) {
            if (it->second.ref.expired()) {
                if (it->second.tex)
                    engine.destroy(it->second.tex);
                it = imageCache.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = fontCache.begin(); it != fontCache.end();) {
            if (it->second.ref.expired()) {
                if (it->second.tex)
                    engine.destroy(it->second.tex);
                it = fontCache.erase(it);
            } else {
                ++it;
            }
        }
    }

    filament::Texture *resolveImageTexture(const TextureImagePtr &tex) {
        if (!tex || !tex->valid())
            return fontAtlas;
        const std::uintptr_t key = reinterpret_cast<std::uintptr_t>(tex.get());
        auto it = imageCache.find(key);
        if (it != imageCache.end()) {
            if (auto locked = it->second.ref.lock();
                locked && locked.get() == tex.get() && it->second.width == tex->width &&
                it->second.height == tex->height && it->second.srgb == tex->srgb) {
                return it->second.tex;
            }
            if (it->second.tex)
                engine.destroy(it->second.tex);
            imageCache.erase(it);
        }
        auto *ft = filament::Texture::Builder()
                       .width(tex->width)
                       .height(tex->height)
                       .levels(1)
                       .format(tex->srgb ? filament::Texture::InternalFormat::SRGB8_A8
                                         : filament::Texture::InternalFormat::RGBA8)
                       .sampler(filament::Texture::Sampler::SAMPLER_2D)
                       .build(engine);
        auto *copy = new std::vector<std::uint8_t>(tex->pixels);
        filament::Texture::PixelBufferDescriptor pbd(
            copy->data(), copy->size(), filament::Texture::Format::RGBA,
            filament::Texture::Type::UBYTE,
            [](void *, size_t, void *user) {
                delete static_cast<std::vector<std::uint8_t> *>(user);
            },
            copy);
        ft->setImage(engine, 0, std::move(pbd));
        imageCache[key] = {ft, tex, tex->width, tex->height, tex->srgb};
        return ft;
    }

    filament::Texture *resolveFontTexture(const FontAssetPtr &font) {
        if (!font || !font->valid())
            return nullptr;
        auto it = fontCache.find(font->cacheId);
        if (it != fontCache.end() && !it->second.ref.expired())
            return it->second.tex;
        auto *ft = filament::Texture::Builder()
                       .width(font->atlasWidth)
                       .height(font->atlasHeight)
                       .levels(1)
                       .format(filament::Texture::InternalFormat::R8)
                       .sampler(filament::Texture::Sampler::SAMPLER_2D)
                       .build(engine);
        auto *copy = new std::vector<std::uint8_t>(font->atlasAlpha);
        filament::Texture::PixelBufferDescriptor pbd(
            copy->data(), copy->size(), filament::Texture::Format::R,
            filament::Texture::Type::UBYTE,
            [](void *, size_t, void *user) {
                delete static_cast<std::vector<std::uint8_t> *>(user);
            },
            copy);
        ft->setImage(engine, 0, std::move(pbd));
        fontCache[font->cacheId] = {ft, font};
        return ft;
    }

    void useTexture(filament::Texture *tex, bool linear) {
        if (!tex)
            tex = fontAtlas;
        if (batches.empty() || activeTex != tex || activeLinear != linear) {
            activeTex = tex;
            activeLinear = linear;
            batches.push_back({std::uint32_t(indices.size()), 0u, tex, linear});
        }
    }

    void pushQuad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
                  float lx0, float ly0, float lx1, float ly1, Vec3 color, float alpha, float p0,
                  float p1, float p2, float p3, float mode, float flag = 0.f,
                  Vec3 borderColor = {}, float borderAlpha = 0.f) {
        if (x1 <= x0 || y1 <= y0 || (alpha <= 0.f && (borderAlpha <= 0.f || p3 <= 0.f)))
            return;
        if (!clipStack.empty()) {
            const auto &c = clipStack.back();
            float cx0 = std::max(x0, c.x);
            float cy0 = std::max(y0, c.y);
            float cx1 = std::min(x1, c.x + c.w);
            float cy1 = std::min(y1, c.y + c.h);
            if (cx1 <= cx0 || cy1 <= cy0)
                return;
            float invW = 1.f / (x1 - x0);
            float invH = 1.f / (y1 - y0);
            float tx0 = (cx0 - x0) * invW, tx1 = (cx1 - x0) * invW;
            float ty0 = (cy0 - y0) * invH, ty1 = (cy1 - y0) * invH;
            float nu0 = u0 + (u1 - u0) * tx0, nu1 = u0 + (u1 - u0) * tx1;
            float nv0 = v0 + (v1 - v0) * ty0, nv1 = v0 + (v1 - v0) * ty1;
            float nlx0 = lx0 + (lx1 - lx0) * tx0, nlx1 = lx0 + (lx1 - lx0) * tx1;
            float nly0 = ly0 + (ly1 - ly0) * ty0, nly1 = ly0 + (ly1 - ly0) * ty1;
            x0 = cx0; y0 = cy0; x1 = cx1; y1 = cy1;
            u0 = nu0; v0 = nv0; u1 = nu1; v1 = nv1;
            lx0 = nlx0; ly0 = nly0; lx1 = nlx1; ly1 = nly1;
        }
        if (batches.empty())
            useTexture(fontAtlas, false);

        std::uint32_t base = std::uint32_t(vertices.size());
        auto mk = [&](float px, float py, float uu, float vv, float lx, float ly) {
            return UiVertex{px,
                            py,
                            uu,
                            vv,
                            float(color.x),
                            float(color.y),
                            float(color.z),
                            alpha,
                            p0,
                            p1,
                            p2,
                            p3,
                            float(borderColor.x),
                            float(borderColor.y),
                            float(borderColor.z),
                            borderAlpha,
                            lx,
                            ly,
                            mode,
                            flag};
        };
        vertices.push_back(mk(x0, y0, u0, v0, lx0, ly0));
        vertices.push_back(mk(x1, y0, u1, v0, lx1, ly0));
        vertices.push_back(mk(x1, y1, u1, v1, lx1, ly1));
        vertices.push_back(mk(x0, y1, u0, v1, lx0, ly1));

        indices.push_back(base + 0);
        indices.push_back(base + 1);
        indices.push_back(base + 2);
        indices.push_back(base + 0);
        indices.push_back(base + 2);
        indices.push_back(base + 3);
        batches.back().indexCount += 6;
    }

    void emitItems(const std::vector<HudCanvas::Item> &list, const ClipRect *rootClip = nullptr) {
        clipStack.clear();
        if (rootClip)
            clipStack.push_back(*rootClip);
        for (const auto &item : list) {
            switch (item.kind) {
            case HudItemKind::Rect:
                pushQuad(item.x, item.y, item.x + item.w, item.y + item.h, 0, 0, 1, 1, 0, 0, 0, 0,
                         item.color, item.alpha, 1.f, 1.f, 0.f, 0.f, 3.f);
                break;
            case HudItemKind::RoundedRect:
            case HudItemKind::Circle: {
                float r = std::clamp(item.radius, 0.f, std::min(item.w, item.h) * 0.5f);
                float hw = item.w * 0.5f, hh = item.h * 0.5f;
                pushQuad(item.x, item.y, item.x + item.w, item.y + item.h, 0, 0, 1, 1, -hw, -hh, hw,
                         hh, item.color, item.alpha, hw, hh, r, item.borderWidth, 3.f, 0.f,
                         item.borderColor, item.borderAlpha);
                break;
            }
            case HudItemKind::GradientRect: {
                if (item.w <= 0.f || item.h <= 0.f)
                    break;
                float x0 = item.x, y0 = item.y, x1 = item.x + item.w, y1 = item.y + item.h;
                float r = std::clamp(item.radius, 0.f, std::min(item.w, item.h) * 0.5f);
                float hw = item.w * 0.5f, hh = item.h * 0.5f;
                float lx0 = -hw, ly0 = -hh, lx1 = hw, ly1 = hh;

                Vec3 cTL = item.color;
                float aTL = item.alpha;
                Vec3 cTR = item.horizontal ? item.color2 : item.color;
                float aTR = item.horizontal ? item.alpha2 : item.alpha;
                Vec3 cBR = item.color2;
                float aBR = item.alpha2;
                Vec3 cBL = item.horizontal ? item.color : item.color2;
                float aBL = item.horizontal ? item.alpha : item.alpha2;

                if (!clipStack.empty()) {
                    const auto &c = clipStack.back();
                    float cx0 = std::max(x0, c.x), cy0 = std::max(y0, c.y);
                    float cx1 = std::min(x1, c.x + c.w), cy1 = std::min(y1, c.y + c.h);
                    if (cx1 <= cx0 || cy1 <= cy0)
                        break;
                    float invW = 1.f / item.w;
                    float invH = 1.f / item.h;
                    float tx0 = (cx0 - x0) * invW, tx1 = (cx1 - x0) * invW;
                    float ty0 = (cy0 - y0) * invH, ty1 = (cy1 - y0) * invH;
                    auto bilerpC = [&](float tx, float ty) {
                        Vec3 top = cTL + (cTR - cTL) * tx;
                        Vec3 bot = cBL + (cBR - cBL) * tx;
                        return top + (bot - top) * ty;
                    };
                    auto bilerpA = [&](float tx, float ty) {
                        float top = aTL + (aTR - aTL) * tx;
                        float bot = aBL + (aBR - aBL) * tx;
                        return top + (bot - top) * ty;
                    };
                    Vec3 ncTL = bilerpC(tx0, ty0), ncTR = bilerpC(tx1, ty0);
                    Vec3 ncBR = bilerpC(tx1, ty1), ncBL = bilerpC(tx0, ty1);
                    float naTL = bilerpA(tx0, ty0), naTR = bilerpA(tx1, ty0);
                    float naBR = bilerpA(tx1, ty1), naBL = bilerpA(tx0, ty1);
                    cTL = ncTL; cTR = ncTR; cBR = ncBR; cBL = ncBL;
                    aTL = naTL; aTR = naTR; aBR = naBR; aBL = naBL;
                    lx0 = -hw + (cx0 - x0);
                    lx1 = -hw + (cx1 - x0);
                    ly0 = -hh + (cy0 - y0);
                    ly1 = -hh + (cy1 - y0);
                    x0 = cx0; y0 = cy0; x1 = cx1; y1 = cy1;
                }

                if (batches.empty())
                    useTexture(fontAtlas, false);
                std::uint32_t base = std::uint32_t(vertices.size());
                auto mk = [&](float px, float py, Vec3 col, float al, float lx, float ly) {
                    return UiVertex{px, py, 0, 0, float(col.x), float(col.y), float(col.z), al,
                                    hw, hh, r, 0.f, 0, 0, 0, 0, lx, ly, 3.f, 0.f};
                };
                vertices.push_back(mk(x0, y0, cTL, aTL, lx0, ly0));
                vertices.push_back(mk(x1, y0, cTR, aTR, lx1, ly0));
                vertices.push_back(mk(x1, y1, cBR, aBR, lx1, ly1));
                vertices.push_back(mk(x0, y1, cBL, aBL, lx0, ly1));
                indices.push_back(base + 0); indices.push_back(base + 1); indices.push_back(base + 2);
                indices.push_back(base + 0); indices.push_back(base + 2); indices.push_back(base + 3);
                batches.back().indexCount += 6;
                break;
            }
            case HudItemKind::ShadowRect: {
                float blur = std::max(1.f, item.u0);
                float hw = item.w * 0.5f, hh = item.h * 0.5f;
                float r = std::clamp(item.radius, 0.f, std::min(item.w, item.h) * 0.5f);
                pushQuad(item.x - blur, item.y - blur, item.x + item.w + blur, item.y + item.h + blur,
                         0, 0, 1, 1, -(hw + blur), -(hh + blur), hw + blur, hh + blur, item.color,
                         item.alpha, hw, hh, r, blur, 4.f);
                break;
            }
            case HudItemKind::RadialArc: {
                float outerR = item.w, innerR = item.h;
                pushQuad(item.x - outerR, item.y - outerR, item.x + outerR, item.y + outerR, 0, 0,
                         1, 1, -outerR, -outerR, outerR, outerR, item.color, item.alpha, outerR,
                         innerR, item.u0, item.u1, 5.f);
                break;
            }
            case HudItemKind::Image: {
                filament::Texture *ft = resolveImageTexture(item.texture);
                useTexture(ft, true);
                float r = std::clamp(item.radius, 0.f, std::min(item.w, item.h) * 0.5f);
                float hw = item.w * 0.5f, hh = item.h * 0.5f;
                float v0 = (item.texture && !item.texture->topDown) ? (1.f - item.v0) : item.v0;
                float v1 = (item.texture && !item.texture->topDown) ? (1.f - item.v1) : item.v1;
                float srgbFlag = (item.texture && item.texture->srgb) ? 1.f : 0.f;
                pushQuad(item.x, item.y, item.x + item.w, item.y + item.h, item.u0, v0, item.u1, v1,
                         -hw, -hh, hw, hh, item.color, item.alpha, hw, hh, r, 0.f, 2.f, srgbFlag);
                break;
            }
            case HudItemKind::ExternalTexture: {
                auto it = externalTextures.find(item.externalSlot);
                if (it == externalTextures.end() || !it->second)
                    break;
                useTexture(it->second, true);
                float r = std::clamp(item.radius, 0.f, std::min(item.w, item.h) * 0.5f);
                float hw = item.w * 0.5f, hh = item.h * 0.5f;
                pushQuad(item.x, item.y, item.x + item.w, item.y + item.h, item.u0, item.v0,
                         item.u1, item.v1, -hw, -hh, hw, hh, {1, 1, 1}, 1.f, hw, hh, r, 0.f, 2.f,
                         2.f);
                break;
            }
            case HudItemKind::Icon: {
                useTexture(fontAtlas, false);
                int slot = 95 + int(item.iconId);
                float gx = float((slot % 16) * 8);
                float gy = float((slot / 16) * 8);
                pushQuad(item.x, item.y, item.x + 5.f * item.scale, item.y + 8.f * item.scale,
                         gx / 128.f, gy / 64.f, (gx + 5.f) / 128.f, (gy + 8.f) / 64.f, 0, 0, 0, 0,
                         item.color, item.alpha, 0, 0, 0, 0, 0.f);
                break;
            }
            case HudItemKind::Text: {
                if (item.label.empty() || item.scale <= 0.f || item.alpha <= 0.f)
                    break;
                if (item.font && item.font->valid()) {
                    if (filament::Texture *ft = resolveFontTexture(item.font)) {
                        useTexture(ft, true);
                        float penX = item.x;
                        const float baselineY = item.y + item.font->ascent * item.scale;
                        char prev = 0;
                        for (char ch : item.label) {
                            if (prev != 0)
                                penX += item.font->kerning(prev, ch) * item.scale;
                            if (const auto *g = item.font->glyph(ch)) {
                                if (g->width > 0.f && g->height > 0.f) {
                                    float gx = std::round(penX + g->xOff * item.scale);
                                    float gy = std::round(baselineY + g->yOff * item.scale);
                                    pushQuad(gx, gy, gx + g->width * item.scale,
                                             gy + g->height * item.scale, g->u0, g->v0, g->u1,
                                             g->v1, 0, 0, 0, 0, item.color, item.alpha, 0, 0, 0, 0,
                                             1.f);
                                }
                                penX += g->advance * item.scale;
                            } else if (const auto *sp = item.font->glyph(' ')) {
                                penX += sp->advance * item.scale;
                            }
                            prev = ch;
                        }
                        break;
                    }
                }
                useTexture(fontAtlas, false);
                float x = item.x;
                for (char ch : item.label) {
                    if (ch != ' ') {
                        int slot = asciiSlot(ch);
                        if (slot > 0) {
                            float gx = float((slot % 16) * 8);
                            float gy = float((slot / 16) * 8);
                            pushQuad(x, item.y, x + 5.f * item.scale, item.y + 8.f * item.scale,
                                     gx / 128.f, gy / 64.f, (gx + 5.f) / 128.f,
                                     (gy + 8.f) / 64.f, 0, 0, 0, 0, item.color, item.alpha, 0, 0, 0,
                                     0, 0.f);
                        }
                    }
                    x += 6.f * item.scale;
                }
                break;
            }
            case HudItemKind::Line: {
                float dx = item.w - item.x, dy = item.h - item.y;
                float len = std::hypot(dx, dy);
                if (len <= 1e-4f || item.alpha <= 0.f)
                    break;
                float halfT = std::max(0.5f, item.scale * 0.5f);
                float nx = -dy / len * halfT, ny = dx / len * halfT;
                struct Pt2 {
                    float x, y;
                };
                std::vector<Pt2> poly = {
                    {item.x + nx, item.y + ny},
                    {item.w + nx, item.h + ny},
                    {item.w - nx, item.h - ny},
                    {item.x - nx, item.y - ny},
                };
                if (!clipStack.empty()) {
                    const auto &c = clipStack.back();
                    const float cx0 = c.x, cy0 = c.y, cx1 = c.x + c.w, cy1 = c.y + c.h;
                    if (cx1 <= cx0 || cy1 <= cy0)
                        break;
                    auto clipEdge = [&](auto insideFn, auto intersectFn) {
                        if (poly.empty())
                            return;
                        std::vector<Pt2> out;
                        out.reserve(poly.size() + 2);
                        Pt2 prev = poly.back();
                        bool prevIn = insideFn(prev);
                        for (const Pt2 &cur : poly) {
                            bool curIn = insideFn(cur);
                            if (curIn != prevIn)
                                out.push_back(intersectFn(prev, cur));
                            if (curIn)
                                out.push_back(cur);
                            prev = cur;
                            prevIn = curIn;
                        }
                        poly.swap(out);
                    };
                    clipEdge([&](const Pt2 &p) { return p.x >= cx0; },
                             [&](const Pt2 &a, const Pt2 &b) -> Pt2 {
                                 float t = (cx0 - a.x) / (b.x - a.x);
                                 return {cx0, a.y + t * (b.y - a.y)};
                             });
                    clipEdge([&](const Pt2 &p) { return p.x <= cx1; },
                             [&](const Pt2 &a, const Pt2 &b) -> Pt2 {
                                 float t = (cx1 - a.x) / (b.x - a.x);
                                 return {cx1, a.y + t * (b.y - a.y)};
                             });
                    clipEdge([&](const Pt2 &p) { return p.y >= cy0; },
                             [&](const Pt2 &a, const Pt2 &b) -> Pt2 {
                                 float t = (cy0 - a.y) / (b.y - a.y);
                                 return {a.x + t * (b.x - a.x), cy0};
                             });
                    clipEdge([&](const Pt2 &p) { return p.y <= cy1; },
                             [&](const Pt2 &a, const Pt2 &b) -> Pt2 {
                                 float t = (cy1 - a.y) / (b.y - a.y);
                                 return {a.x + t * (b.x - a.x), cy1};
                             });
                    if (poly.size() < 3)
                        break;
                }
                if (batches.empty())
                    useTexture(fontAtlas, false);
                std::uint32_t base = std::uint32_t(vertices.size());
                auto mk = [&](float px, float py) {
                    return UiVertex{px, py, 0, 0, float(item.color.x), float(item.color.y),
                                    float(item.color.z), item.alpha, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0,
                                    3.f, 0.f};
                };
                for (const Pt2 &p : poly)
                    vertices.push_back(mk(p.x, p.y));
                for (std::size_t k = 1; k + 1 < poly.size(); ++k) {
                    indices.push_back(base);
                    indices.push_back(base + std::uint32_t(k));
                    indices.push_back(base + std::uint32_t(k + 1));
                    batches.back().indexCount += 3;
                }
                break;
            }
            case HudItemKind::PushClip: {
                ClipRect c{item.x, item.y, item.w, item.h};
                if (!clipStack.empty()) {
                    const auto &p = clipStack.back();
                    float x0 = std::max(c.x, p.x), y0 = std::max(c.y, p.y);
                    float x1 = std::min(c.x + c.w, p.x + p.w), y1 = std::min(c.y + c.h, p.y + p.h);
                    c = {x0, y0, std::max(0.f, x1 - x0), std::max(0.f, y1 - y0)};
                }
                clipStack.push_back(c);
                break;
            }
            case HudItemKind::PopClip:
                if (!clipStack.empty())
                    clipStack.pop_back();
                if (rootClip && clipStack.empty())
                    clipStack.push_back(*rootClip);
                break;
            }
        }
        clipStack.clear();
    }

    void flush(DrawSlot &slot, filament::View &overlayView, float logicalW, float logicalH,
               float contentScale) {
        auto *scene = overlayView.getScene();
        if (!scene)
            return;
        if (slot.attachedScene != scene) {
            if (slot.attachedScene)
                slot.attachedScene->remove(slot.entity);
            slot.attachedScene = scene;
            slot.attachedScene->addEntity(slot.entity);
        }

        if (vertices.empty() || indices.empty() || batches.empty()) {
            hideSlot(slot);
            return;
        }

        if (vertices.size() > slot.vbCapacity) {
            if (slot.vb)
                engine.destroy(slot.vb);
            slot.vbCapacity = std::max(vertices.size(), std::size_t(4096));
            slot.vb = filament::VertexBuffer::Builder()
                          .vertexCount(std::uint32_t(slot.vbCapacity))
                          .bufferCount(1)
                          .attribute(filament::VertexAttribute::POSITION, 0,
                                     filament::VertexBuffer::AttributeType::FLOAT2,
                                     offsetof(UiVertex, x), sizeof(UiVertex))
                          .attribute(filament::VertexAttribute::UV0, 0,
                                     filament::VertexBuffer::AttributeType::FLOAT2,
                                     offsetof(UiVertex, u), sizeof(UiVertex))
                          .attribute(filament::VertexAttribute::COLOR, 0,
                                     filament::VertexBuffer::AttributeType::FLOAT4,
                                     offsetof(UiVertex, r), sizeof(UiVertex))
                          .attribute(filament::VertexAttribute::CUSTOM0, 0,
                                     filament::VertexBuffer::AttributeType::FLOAT4,
                                     offsetof(UiVertex, p0), sizeof(UiVertex))
                          .attribute(filament::VertexAttribute::CUSTOM1, 0,
                                     filament::VertexBuffer::AttributeType::FLOAT4,
                                     offsetof(UiVertex, br), sizeof(UiVertex))
                          .attribute(filament::VertexAttribute::CUSTOM2, 0,
                                     filament::VertexBuffer::AttributeType::FLOAT4,
                                     offsetof(UiVertex, lx), sizeof(UiVertex))
                          .build(engine);
        }
        if (indices.size() > slot.ibCapacity) {
            if (slot.ib)
                engine.destroy(slot.ib);
            slot.ibCapacity = std::max(indices.size(), std::size_t(6144));
            slot.ib = filament::IndexBuffer::Builder()
                          .indexCount(std::uint32_t(slot.ibCapacity))
                          .bufferType(filament::IndexBuffer::IndexType::UINT)
                          .build(engine);
        }

        auto *vCopy = new std::vector<UiVertex>(vertices);
        slot.vb->setBufferAt(engine, 0,
                             filament::VertexBuffer::BufferDescriptor(
                                 vCopy->data(), vCopy->size() * sizeof(UiVertex),
                                 [](void *, size_t, void *u) {
                                     delete static_cast<std::vector<UiVertex> *>(u);
                                 },
                                 vCopy));

        auto *iCopy = new std::vector<std::uint32_t>(indices);
        slot.ib->setBuffer(engine,
                           filament::IndexBuffer::BufferDescriptor(
                               iCopy->data(), iCopy->size() * sizeof(std::uint32_t),
                               [](void *, size_t, void *u) {
                                   delete static_cast<std::vector<std::uint32_t> *>(u);
                               },
                               iCopy));

        // Filter non-empty batches
        std::vector<Batch> nonEmpty;
        nonEmpty.reserve(batches.size());
        for (const auto &b : batches)
            if (b.indexCount > 0)
                nonEmpty.push_back(b);

        while (slot.instancePool.size() < nonEmpty.size())
            slot.instancePool.push_back(material->createInstance());

        auto &rm = engine.getRenderableManager();
        auto ri = rm.getInstance(slot.entity);
        const bool canReuse = ri.isValid() && rm.getPrimitiveCount(ri) == nonEmpty.size();

        for (std::size_t i = 0; i < nonEmpty.size(); ++i) {
            const auto &b = nonEmpty[i];
            auto *mi = slot.instancePool[i];
            mi->setParameter("viewport", filament::math::float2{logicalW, logicalH});
            mi->setParameter("contentScale", contentScale);
            filament::TextureSampler sampler(
                b.linearFilter ? filament::TextureSampler::MinFilter::LINEAR
                               : filament::TextureSampler::MinFilter::NEAREST,
                b.linearFilter ? filament::TextureSampler::MagFilter::LINEAR
                               : filament::TextureSampler::MagFilter::NEAREST,
                filament::TextureSampler::WrapMode::CLAMP_TO_EDGE);
            mi->setParameter("uiTex", b.texture ? b.texture : fontAtlas, sampler);
            if (canReuse) {
                rm.setGeometryAt(ri, i, filament::RenderableManager::PrimitiveType::TRIANGLES,
                                 slot.vb, slot.ib, b.firstIndex, b.indexCount);
                rm.setMaterialInstanceAt(ri, i, mi);
                rm.setBlendOrderAt(ri, i, std::uint16_t(std::min<std::size_t>(i, 32767)));
            }
        }

        if (!canReuse) {
            filament::RenderableManager::Builder builder(nonEmpty.size());
            builder.boundingBox({{-1e4f, -1e4f, -1.f}, {1e4f, 1e4f, 1.f}})
                .culling(false)
                .castShadows(false)
                .receiveShadows(false)
                .priority(slot.priority);
            for (std::size_t i = 0; i < nonEmpty.size(); ++i) {
                const auto &b = nonEmpty[i];
                builder.geometry(i, filament::RenderableManager::PrimitiveType::TRIANGLES, slot.vb,
                                 slot.ib, b.firstIndex, b.indexCount);
                builder.material(i, slot.instancePool[i]);
                builder.blendOrder(i, std::uint16_t(std::min<std::size_t>(i, 32767)));
            }
            builder.build(engine, slot.entity);
            ri = rm.getInstance(slot.entity);
        }
        if (ri.isValid())
            rm.setLayerMask(ri, 0xFF, 0xFF);
    }
};

FilamentHudRenderer::FilamentHudRenderer(filament::Engine &engine, const std::string &materialPath)
    : impl_(std::make_unique<Impl>(engine, materialPath)) {}

FilamentHudRenderer::~FilamentHudRenderer() = default;

void FilamentHudRenderer::bindExternalTexture(std::uint32_t slotId, filament::Texture *tex) {
    if (slotId == 0)
        return;
    if (!tex)
        impl_->externalTextures.erase(slotId);
    else
        impl_->externalTextures[slotId] = tex;
}

void FilamentHudRenderer::clearExternalTextures() { impl_->externalTextures.clear(); }

void FilamentHudRenderer::clear() { impl_->clear(); }

void FilamentHudRenderer::draw(filament::View &overlayView, const HudCanvas &canvas,
                               const FrameSize &hostFrame) {
    SOS_PROFILE_SCOPE_N("HudRenderer::render");
    if (hostFrame.empty())
        return;
    impl_->hideSlot(impl_->previewSlot);
    impl_->pruneCaches();
    impl_->vertices.clear();
    impl_->indices.clear();
    impl_->batches.clear();
    impl_->activeTex = nullptr;

    for (const auto &[z, list] : canvas.overlayLayers)
        if (z < 0)
            impl_->emitItems(list);
    impl_->emitItems(canvas.items);
    if (auto it0 = canvas.overlayLayers.find(0); it0 != canvas.overlayLayers.end())
        impl_->emitItems(it0->second);
    for (const auto &[z, list] : canvas.overlayLayers)
        if (z > 0)
            impl_->emitItems(list);

    impl_->flush(impl_->mainSlot, overlayView, float(hostFrame.window.x),
                 float(hostFrame.window.y), float(hostFrame.contentScale));
}

void FilamentHudRenderer::drawInRect(filament::View &overlayView, const HudCanvas &canvas,
                                     PixelSize virtualFrame, float dstX, float dstY, float dstW,
                                     float dstH, const FrameSize &hostFrame) {
    SOS_PROFILE_SCOPE_N("HudRenderer::render");
    if (hostFrame.empty() || virtualFrame.x == 0 || virtualFrame.y == 0 || dstW <= 0.f ||
        dstH <= 0.f) {
        impl_->hideSlot(impl_->previewSlot);
        return;
    }
    impl_->pruneCaches();
    impl_->vertices.clear();
    impl_->indices.clear();
    impl_->batches.clear();
    impl_->activeTex = nullptr;

    const ClipRect rootClip{0.f, 0.f, float(virtualFrame.x), float(virtualFrame.y)};
    for (const auto &[z, list] : canvas.overlayLayers)
        if (z < 0)
            impl_->emitItems(list, &rootClip);
    impl_->emitItems(canvas.items, &rootClip);
    if (auto it0 = canvas.overlayLayers.find(0); it0 != canvas.overlayLayers.end())
        impl_->emitItems(it0->second, &rootClip);
    for (const auto &[z, list] : canvas.overlayLayers)
        if (z > 0)
            impl_->emitItems(list, &rootClip);

    const float sx = dstW / float(virtualFrame.x);
    const float sy = dstH / float(virtualFrame.y);
    const float s = 0.5f * (sx + sy);
    for (auto &v : impl_->vertices) {
        v.x = dstX + v.x * sx;
        v.y = dstY + v.y * sy;
        int m = int(v.mode + 0.5f);
        if (m == 2 || m == 3 || m == 4) {
            v.lx *= sx;
            v.ly *= sy;
            v.p0 *= sx;
            v.p1 *= sy;
            v.p2 *= s;
            v.p3 *= s;
        } else if (m == 5) {
            v.lx *= s;
            v.ly *= s;
            v.p0 *= s;
            v.p1 *= s;
        }
    }

    impl_->flush(impl_->previewSlot, overlayView, float(hostFrame.window.x),
                 float(hostFrame.window.y), float(hostFrame.contentScale));
}

} // namespace sos
