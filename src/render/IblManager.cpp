#include "render/IblManager.hpp"
#include "assets/AssetPaths.hpp"
#include "assets/TextureLoader.hpp"
#include "core/Log.hpp"
#include <filament/Engine.h>
#include <filament/IndirectLight.h>
#include <filament/Scene.h>
#include <filament/Skybox.h>
#include <filament/Texture.h>
#include <filament-iblprefilter/IBLPrefilterContext.h>
#include <math/mat3.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace sos {

void IblManager::init(filament::Engine *engine) {
    engine_ = engine;
}

void IblManager::clear() {
    destroyResources();
    cachedHdriPath_.clear();
    cachedIntensity_ = -1.0f;
    engine_ = nullptr;
}

void IblManager::destroyResources() {
    if (!engine_)
        return;
    if (indirectLight_) {
        engine_->destroy(indirectLight_);
        indirectLight_ = nullptr;
    }
    if (skybox_) {
        engine_->destroy(skybox_);
        skybox_ = nullptr;
    }
    if (iblCube_) {
        engine_->destroy(iblCube_);
        iblCube_ = nullptr;
    }
    if (skyboxCube_) {
        engine_->destroy(skyboxCube_);
        skyboxCube_ = nullptr;
    }
    if (equirectTex_) {
        engine_->destroy(equirectTex_);
        equirectTex_ = nullptr;
    }
}

void IblManager::buildFromEquirect(const float *rgb32f, unsigned width, unsigned height,
                                   float intensity, float rotationDeg) {
    if (!engine_ || !rgb32f || width == 0 || height == 0)
        return;
    destroyResources();

    const std::size_t pxCount = std::size_t(width) * std::size_t(height);
    const std::size_t byteCount = pxCount * 4 * sizeof(float);
    auto *copyBuf = new float[pxCount * 4];
    for (std::size_t i = 0; i < pxCount; ++i) {
        copyBuf[i * 4 + 0] = rgb32f[i * 3 + 0];
        copyBuf[i * 4 + 1] = rgb32f[i * 3 + 1];
        copyBuf[i * 4 + 2] = rgb32f[i * 3 + 2];
        copyBuf[i * 4 + 3] = 1.0f;
    }

    const auto fmt = filament::Texture::InternalFormat::RGBA16F;
    const bool mipmappable = filament::Texture::isTextureFormatMipmappable(*engine_, fmt);
    equirectTex_ = filament::Texture::Builder()
                       .width(width)
                       .height(height)
                       .levels(mipmappable ? 0xff : 1)
                       .usage(mipmappable ? (filament::Texture::Usage::DEFAULT |
                                             filament::Texture::Usage::GEN_MIPMAPPABLE)
                                          : filament::Texture::Usage::DEFAULT)
                       .format(fmt)
                       .sampler(filament::Texture::Sampler::SAMPLER_2D)
                       .build(*engine_);

    filament::Texture::PixelBufferDescriptor pbd(
        copyBuf, byteCount, filament::Texture::Format::RGBA, filament::Texture::Type::FLOAT,
        [](void *buf, std::size_t, void *) { delete[] static_cast<float *>(buf); });
    equirectTex_->setImage(*engine_, 0, std::move(pbd));
    if (mipmappable)
        equirectTex_->generateMipmaps(*engine_);

    IBLPrefilterContext ctx(*engine_);
    IBLPrefilterContext::EquirectangularToCubemap eqToCube(ctx);
    IBLPrefilterContext::SpecularFilter specFilter(ctx);

    skyboxCube_ = eqToCube(equirectTex_);
    iblCube_ = specFilter(skyboxCube_);

    const float rad = rotationDeg * float(pi / 180.0);
    const filament::math::mat3f rot = filament::math::mat3f::rotation(rad, filament::math::float3{0, 1, 0});

    indirectLight_ = filament::IndirectLight::Builder()
                         .reflections(iblCube_)
                         .intensity(std::max(0.0f, intensity) * 30000.0f)
                         .rotation(rot)
                         .build(*engine_);

    skybox_ = filament::Skybox::Builder()
                  .environment(skyboxCube_)
                  .showSun(true)
                  .intensity(std::max(0.0f, intensity) * 30000.0f)
                  .build(*engine_);
}

void IblManager::buildProceduralSky(const SceneLighting &lighting, bool studioLookDev) {
    constexpr unsigned kW = 128;
    constexpr unsigned kH = 64;
    std::vector<float> buf(std::size_t(kW) * std::size_t(kH) * 3, 0.0f);

    Vec3 sunDir = unit(lighting.sunDirection, Vec3{-0.5f, 0.8f, 0.3f});
    Vec3 horizon = studioLookDev ? Vec3{0.62f, 0.65f, 0.70f} : lighting.horizonColor;
    Vec3 zenith = studioLookDev ? Vec3{0.24f, 0.32f, 0.44f} : lighting.zenithColor;
    Vec3 ground = studioLookDev ? Vec3{0.18f, 0.17f, 0.16f} : lighting.groundFill;

    for (unsigned y = 0; y < kH; ++y) {
        float v = (float(y) + 0.5f) / float(kH);
        float theta = v * float(pi); // 0 = top (+Y), pi = bottom (-Y)
        float sinT = std::sin(theta);
        float cosT = std::cos(theta);
        for (unsigned x = 0; x < kW; ++x) {
            float u = (float(x) + 0.5f) / float(kW);
            float phi = u * float(2.0 * pi);
            Vec3 dir{sinT * std::cos(phi), cosT, sinT * std::sin(phi)};

            Vec3 col;
            if (dir.y >= 0.0f) {
                float t = std::pow(std::clamp(dir.y, 0.0f, 1.0f), 0.55f);
                col = mix(horizon, zenith, t);
                float sunDot = std::max(0.0f, dot(dir, sunDir));
                float sunDisk = std::pow(sunDot, 256.0f) * 14.0f + std::pow(sunDot, 16.0f) * 0.6f;
                col += lighting.sunColor * sunDisk;
            } else {
                float t = std::pow(std::clamp(-dir.y, 0.0f, 1.0f), 0.5f);
                col = mix(horizon * 0.7f, ground, t);
            }
            std::size_t idx = (std::size_t(y) * kW + x) * 3;
            buf[idx + 0] = col.x;
            buf[idx + 1] = col.y;
            buf[idx + 2] = col.z;
        }
    }

    float intensity = studioLookDev ? 1.1f : (lighting.iblIntensity * std::max(0.1f, lighting.environmentReflections));
    buildFromEquirect(buf.data(), kW, kH, intensity, lighting.iblRotationDeg);
}

void IblManager::sync(filament::Scene *scene, const SceneLighting &lighting, bool studioLookDev) {
    if (!engine_ || !scene)
        return;

    const std::string targetHdri = studioLookDev ? std::string{} : lighting.hdriPath;
    const bool needsRebuild =
        !indirectLight_ || cachedStudio_ != studioLookDev || cachedHdriPath_ != targetHdri ||
        std::abs(cachedIntensity_ - lighting.iblIntensity) > 1e-3f ||
        std::abs(cachedRotationDeg_ - lighting.iblRotationDeg) > 1e-2f ||
        (targetHdri.empty() && !studioLookDev &&
         (length(cachedHorizon_ - lighting.horizonColor) > 1e-3f ||
          length(cachedZenith_ - lighting.zenithColor) > 1e-3f ||
          length(cachedSunDir_ - lighting.sunDirection) > 1e-3f));

    if (needsRebuild) {
        bool loadedHdr = false;
        if (!targetHdri.empty()) {
            auto hdrRes = TextureLoader::loadHdr(AssetPaths::utf8ToPath(targetHdri));
            if (hdrRes && hdrRes.value && hdrRes.value->valid()) {
                buildFromEquirect(hdrRes.value->pixels.data(), hdrRes.value->width,
                                  hdrRes.value->height, lighting.iblIntensity,
                                  lighting.iblRotationDeg);
                loadedHdr = true;
            } else {
                Log::warn("IblManager: failed to load HDR '" + targetHdri + "': " + hdrRes.error);
            }
        }
        if (!loadedHdr) {
            buildProceduralSky(lighting, studioLookDev);
        }
        cachedHdriPath_ = targetHdri;
        cachedStudio_ = studioLookDev;
        cachedHorizon_ = lighting.horizonColor;
        cachedZenith_ = lighting.zenithColor;
        cachedSunDir_ = lighting.sunDirection;
        cachedIntensity_ = lighting.iblIntensity;
        cachedRotationDeg_ = lighting.iblRotationDeg;
    }

    scene->setIndirectLight(indirectLight_);
    scene->setSkybox(skybox_);
}

} // namespace sos
