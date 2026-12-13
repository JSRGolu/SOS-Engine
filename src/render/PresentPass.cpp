#include "render/PresentPass.hpp"
#include <algorithm>
#include <stdexcept>
namespace sos {
namespace {
constexpr auto quadVS = R"(#version 330 core
layout(location=0) in vec3 position;
out vec2 uv;
void main() {
    uv = position.xy * .5 + .5;
    gl_Position = vec4(position.xy, 0., 1.);
})";

constexpr auto compositeFS = R"(#version 330 core
in vec2 uv;
out vec4 pixel;
uniform sampler2D sceneColor, bloomTex, aoTex;
uniform float exposure, bloomIntensity, saturation;
uniform int toneMapMode, bloomEnabled, aoEnabled, writeLumaAlpha;
uniform vec3 colorGain, colorLift;

// Khronos PBR Neutral tone mapper: preserves linear mid-tones faithfully while compressing HDR.
vec3 neutralToneMap(vec3 color) {
    const float startCompression = 0.8 - 0.04;
    const float desaturation = 0.15;
    float x = min(color.r, min(color.g, color.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    color -= offset;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression) return color;
    float d = 1. - startCompression;
    float newPeak = 1. - d * d / (peak + d - startCompression);
    color *= newPeak / peak;
    float g = 1. - 1. / (desaturation * (peak - newPeak) + 1.);
    return mix(color, vec3(newPeak), g);
}
vec3 acesToneMap(vec3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0., 1.);
}
vec3 toDisplay(vec3 c) {
    c = clamp(c, vec3(0.), vec3(1.));
    return mix(c * 12.92, 1.055 * pow(max(c, vec3(1e-7)), vec3(1. / 2.4)) - .055,
               step(vec3(.0031308), c));
}
void main() {
    vec3 linear = max(texture(sceneColor, uv).rgb, vec3(0.));
    if (aoEnabled != 0)
        linear *= texture(aoTex, uv).r;
    if (bloomEnabled != 0)
        linear += max(texture(bloomTex, uv).rgb, vec3(0.)) * bloomIntensity;
    linear *= exposure;
    vec3 mapped = toneMapMode == 1 ? neutralToneMap(linear)
                : toneMapMode == 2 ? acesToneMap(linear)
                                   : clamp(linear, 0., 1.);
    // Optional post-tonemap grading (neutral when saturation=1, gain=1, lift=0).
    float lum = dot(mapped, vec3(0.2126, 0.7152, 0.0722));
    mapped = mix(vec3(lum), mapped, saturation) * colorGain + colorLift;
    vec3 srgb = toDisplay(mapped);
    float luma = dot(srgb, vec3(0.299, 0.587, 0.114));
    pixel = vec4(srgb, writeLumaAlpha != 0 ? luma : 1.0);
})";

constexpr auto fxaaFS = R"(#version 330 core
in vec2 uv;
out vec4 pixel;
uniform sampler2D sourceTex;
uniform vec2 invSize;
void main() {
    vec4 center = texture(sourceTex, uv);
    float lM = center.a;
    float lNW = texture(sourceTex, uv + vec2(-1., -1.) * invSize).a;
    float lNE = texture(sourceTex, uv + vec2( 1., -1.) * invSize).a;
    float lSW = texture(sourceTex, uv + vec2(-1.,  1.) * invSize).a;
    float lSE = texture(sourceTex, uv + vec2( 1.,  1.) * invSize).a;
    float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
    float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
    float range = lMax - lMin;
    if (range < max(0.0312, lMax * 0.125)) {
        pixel = vec4(center.rgb, 1.);
        return;
    }
    vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));
    float dirReduce = max((lNW + lNE + lSW + lSE) * 0.03125, 1. / 128.);
    float rcpDirMin = 1. / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, vec2(-8.), vec2(8.)) * invSize;
    vec3 rgbA = 0.5 * (texture(sourceTex, uv + dir * (1. / 3. - 0.5)).rgb +
                       texture(sourceTex, uv + dir * (2. / 3. - 0.5)).rgb);
    vec3 rgbB = rgbA * 0.5 + 0.25 * (texture(sourceTex, uv + dir * -0.5).rgb +
                                     texture(sourceTex, uv + dir *  0.5).rgb);
    float lB = dot(rgbB, vec3(0.299, 0.587, 0.114));
    vec3 result = (lB < lMin || lB > lMax) ? rgbA : rgbB;
    pixel = vec4(result, 1.);
})";

constexpr auto bloomExtractFS = R"(#version 330 core
in vec2 uv;
out vec4 pixel;
uniform sampler2D sceneColor;
uniform float threshold;
void main() {
    vec3 c = max(texture(sceneColor, uv).rgb, vec3(0.));
    float brightness = max(c.r, max(c.g, c.b));
    float knee = max(threshold * 0.35, 0.05);
    float soft = clamp(brightness - threshold + knee, 0., 2. * knee);
    soft = (soft * soft) / (4. * knee + 1e-5);
    float contrib = max(soft, brightness - threshold) / max(brightness, 1e-4);
    pixel = vec4(c * max(contrib, 0.), 1.);
})";

constexpr auto bloomBlurFS = R"(#version 330 core
in vec2 uv;
out vec4 pixel;
uniform sampler2D sourceTex;
uniform vec2 stepDir;
void main() {
    const float w[5] = float[5](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    vec3 sum = texture(sourceTex, uv).rgb * w[0];
    for (int i = 1; i < 5; ++i) {
        vec2 off = stepDir * float(i);
        sum += (texture(sourceTex, uv + off).rgb + texture(sourceTex, uv - off).rgb) * w[i];
    }
    pixel = vec4(sum, 1.);
})";

constexpr auto aoFS = R"(#version 330 core
in vec2 uv;
out vec4 pixel;
uniform sampler2D depthTex;
uniform float focal, aspect, depthScale, depthBias, aoRadius, aoIntensity;
uniform vec2 invSize;

vec3 viewPos(vec2 tc) {
    float z = texture(depthTex, tc).r;
    float ndcZ = z * 2. - 1.;
    float viewZ = depthBias / min(ndcZ - depthScale, -1e-6);
    vec2 ndc = tc * 2. - 1.;
    return vec3(ndc.x * aspect / focal * viewZ, ndc.y / focal * viewZ, viewZ);
}
void main() {
    float z = texture(depthTex, uv).r;
    if (z >= 0.99995) {
        pixel = vec4(1., 1e4, 0., 1.);
        return;
    }
    vec3 p = viewPos(uv);
    vec3 px = viewPos(min(uv + vec2(invSize.x, 0.), vec2(1. - invSize.x * 0.5)));
    vec3 py = viewPos(min(uv + vec2(0., invSize.y), vec2(1. - invSize.y * 0.5)));
    vec3 cr = cross(px - p, py - p);
    float crLen2 = dot(cr, cr);
    vec3 n = crLen2 > 1e-12 ? cr * inversesqrt(crLen2) : vec3(0., 0., -1.);
    if (n.z > 0.) n = -n;
    // Deterministic screen-space rotation from integer pixel coordinates.
    float angle = fract(sin(dot(floor(gl_FragCoord.xy), vec2(12.9898, 78.233))) * 43758.5453) * 6.2831853;
    float radiusUv = clamp(aoRadius * focal / max(p.z, 0.25), 2. * max(invSize.x, invSize.y), 0.08);
    float occ = 0.;
    const int taps = 12;
    for (int i = 0; i < taps; ++i) {
        float t = (float(i) + 0.5) / float(taps);
        float a = angle + float(i) * 2.3999632;
        vec2 dir = vec2(cos(a), sin(a)) * (t * radiusUv);
        vec2 tc = clamp(uv + vec2(dir.x / aspect, dir.y), vec2(0.001), vec2(0.999));
        vec3 q = viewPos(tc);
        vec3 v = q - p;
        float d = length(v);
        if (d > 1e-4 && d < aoRadius * 1.8) {
            float ndot = max(dot(n, v / d) - 0.08, 0.);
            float rangeFalloff = smoothstep(aoRadius * 1.8, aoRadius * 0.25, d);
            occ += ndot * rangeFalloff;
        }
    }
    float ao = clamp(1. - (occ / float(taps)) * aoIntensity * 2.2, 0.2, 1.);
    pixel = vec4(ao, p.z, 0., 1.);
})";

constexpr auto aoBlurFS = R"(#version 330 core
in vec2 uv;
out vec4 pixel;
uniform sampler2D aoTex;
uniform vec2 invSize;
void main() {
    vec2 center = texture(aoTex, uv).rg;
    float sum = center.r, weight = 1.;
    float depthThresh = max(0.05, 0.04 * abs(center.g));
    for (int x = -2; x <= 2; ++x) {
        for (int y = -2; y <= 2; ++y) {
            if (x == 0 && y == 0) continue;
            vec2 s = texture(aoTex, uv + vec2(float(x), float(y)) * invSize).rg;
            float dz = abs(s.g - center.g);
            float w = exp(-float(x * x + y * y) * 0.25) * step(dz, depthThresh);
            sum += s.r * w;
            weight += w;
        }
    }
    pixel = vec4(sum / weight, center.g, 0., 1.);
})";
} // namespace

PresentPass::PresentPass(GlFunctions &api)
    : gl(api), fullscreen(api), composite(api, quadVS, compositeFS), fxaaProg(api, quadVS, fxaaFS),
      bloomExtract(api, quadVS, bloomExtractFS), bloomBlur(api, quadVS, bloomBlurFS),
      aoProg(api, quadVS, aoFS), aoBlur(api, quadVS, aoBlurFS) {
    fullscreen.upload({{-1, -1, 0, 0, 0, 0, 0, 0, 0},
                       {3, -1, 0, 0, 0, 0, 0, 0, 0},
                       {-1, 3, 0, 0, 0, 0, 0, 0, 0}});
}
PresentPass::~PresentPass() {
    releaseSurface(ldrSurface);
    releaseSurface(displaySurface);
    releaseSurface(bloomA);
    releaseSurface(bloomB);
    releaseSurface(aoA);
    releaseSurface(aoB);
}
void PresentPass::releaseSurface(Surface &s) {
    if (s.fbo)
        gl.DeleteFramebuffers(1, &s.fbo);
    if (s.tex)
        glDeleteTextures(1, &s.tex);
    s = {};
}
void PresentPass::ensureSurface(Surface &s, PixelSize size, bool hdr) {
    if (s.fbo && s.size == size && s.hdr == hdr)
        return;
    releaseSurface(s);
    if (size.empty())
        return;
    GLint draw = 0, read = 0, bound = 0;
    glGetIntegerv(DrawFramebufferBinding, &draw);
    glGetIntegerv(ReadFramebufferBinding, &read);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);

    glGenTextures(1, &s.tex);
    glBindTexture(GL_TEXTURE_2D, s.tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GLint(hdr ? Rgba16F : GL_RGBA8), GLsizei(size.x),
                 GLsizei(size.y), 0, GL_RGBA, hdr ? HalfFloat : GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, ClampToEdge);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, ClampToEdge);

    gl.GenFramebuffers(1, &s.fbo);
    gl.BindFramebuffer(FramebufferTarget, s.fbo);
    gl.FramebufferTexture2D(FramebufferTarget, ColorAttachment0, GL_TEXTURE_2D, s.tex, 0);
    auto status = gl.CheckFramebufferStatus(FramebufferTarget);

    gl.BindFramebuffer(DrawFramebuffer, GLuint(draw));
    gl.BindFramebuffer(ReadFramebuffer, GLuint(read));
    glBindTexture(GL_TEXTURE_2D, GLuint(bound));
    if (status != FramebufferComplete) {
        releaseSurface(s);
        throw std::runtime_error("Post-processing framebuffer incomplete");
    }
    s.size = size;
    s.hdr = hdr;
}
void PresentPass::run(const RenderTarget &source, GLuint destination, const FrameSize &frame,
                      const Projection &projection, const PostSettings &post, bool fxaa) {
    if (!source.colorTexture() || frame.drawable.empty())
        return;
    // Defensively reset fullscreen pipeline state so leaked cull/scissor/blend state from
    // previous passes can never back-face cull post-processing to black.
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glFrontFace(GL_CCW);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    PixelSize half{std::max(1u, source.size().x / 2), std::max(1u, source.size().y / 2)};

    // 1. Optional half-resolution SSAO (16-bit float target preserves linear depth for bilateral blur).
    bool useAo = post.ambientOcclusion && post.aoIntensity > 0.001f && source.depthTexture() != 0;
    if (useAo) {
        ensureSurface(aoA, half, true);
        ensureSurface(aoB, half, true);
        gl.BindFramebuffer(DrawFramebuffer, aoA.fbo);
        glViewport(0, 0, GLsizei(half.x), GLsizei(half.y));
        aoProg.use();
        gl.ActiveTexture(Texture0);
        glBindTexture(GL_TEXTURE_2D, source.depthTexture());
        aoProg.integer("depthTex", 0);
        aoProg.uniform("focal", float(projection.focal));
        aoProg.uniform("aspect", float(frame.aspect));
        aoProg.uniform("depthScale", projection.depthScale);
        aoProg.uniform("depthBias", projection.depthBias);
        aoProg.uniform("aoRadius", std::max(.05f, post.aoRadius));
        aoProg.uniform("aoIntensity", std::clamp(post.aoIntensity, 0.f, 2.f));
        aoProg.uniform("invSize", 1.f / float(half.x), 1.f / float(half.y));
        fullscreen.draw();

        gl.BindFramebuffer(DrawFramebuffer, aoB.fbo);
        aoBlur.use();
        gl.ActiveTexture(Texture0);
        glBindTexture(GL_TEXTURE_2D, aoA.tex);
        aoBlur.integer("aoTex", 0);
        aoBlur.uniform("invSize", 1.f / float(half.x), 1.f / float(half.y));
        fullscreen.draw();
    } else {
        releaseSurface(aoA);
        releaseSurface(aoB);
    }

    // 2. Optional half-resolution bloom.
    bool useBloom = post.bloom && post.bloomIntensity > 0.001f;
    if (useBloom) {
        ensureSurface(bloomA, half, true);
        ensureSurface(bloomB, half, true);
        gl.BindFramebuffer(DrawFramebuffer, bloomA.fbo);
        glViewport(0, 0, GLsizei(half.x), GLsizei(half.y));
        bloomExtract.use();
        gl.ActiveTexture(Texture0);
        glBindTexture(GL_TEXTURE_2D, source.colorTexture());
        bloomExtract.integer("sceneColor", 0);
        bloomExtract.uniform("threshold", std::max(0.f, post.bloomThreshold));
        fullscreen.draw();

        // Two separable 9-tap Gaussian blur iterations at half resolution for a smooth halo.
        bloomBlur.use();
        bloomBlur.integer("sourceTex", 0);
        for (int pass = 0; pass < 2; ++pass) {
            gl.BindFramebuffer(DrawFramebuffer, bloomB.fbo);
            glBindTexture(GL_TEXTURE_2D, bloomA.tex);
            bloomBlur.uniform("stepDir", 1.f / float(half.x), 0.f);
            fullscreen.draw();

            gl.BindFramebuffer(DrawFramebuffer, bloomA.fbo);
            glBindTexture(GL_TEXTURE_2D, bloomB.tex);
            bloomBlur.uniform("stepDir", 0.f, 1.f / float(half.y));
            fullscreen.draw();
        }
    } else {
        releaseSurface(bloomA);
        releaseSurface(bloomB);
    }

    // 3. Tone mapping, grading and single-point sRGB display encoding.
    if (fxaa) {
        ensureSurface(ldrSurface, source.size(), false);
        gl.BindFramebuffer(DrawFramebuffer, ldrSurface.fbo);
        glViewport(0, 0, GLsizei(source.size().x), GLsizei(source.size().y));
    } else {
        releaseSurface(ldrSurface);
        gl.BindFramebuffer(DrawFramebuffer, destination);
        glViewport(0, 0, GLsizei(frame.drawable.x), GLsizei(frame.drawable.y));
    }

    composite.use();
    gl.ActiveTexture(Texture0);
    glBindTexture(GL_TEXTURE_2D, source.colorTexture());
    composite.integer("sceneColor", 0);
    gl.ActiveTexture(Texture0 + 1);
    glBindTexture(GL_TEXTURE_2D, useBloom ? bloomA.tex : source.colorTexture());
    composite.integer("bloomTex", 1);
    gl.ActiveTexture(Texture0 + 2);
    glBindTexture(GL_TEXTURE_2D, useAo ? aoB.tex : source.colorTexture());
    composite.integer("aoTex", 2);
    composite.uniform("exposure", std::max(.01f, post.exposure));
    composite.uniform("bloomIntensity", std::max(0.f, post.bloomIntensity));
    composite.uniform("saturation", std::max(0.f, post.saturation));
    composite.integer("toneMapMode", int(post.toneMap));
    composite.integer("bloomEnabled", useBloom ? 1 : 0);
    composite.integer("aoEnabled", useAo ? 1 : 0);
    composite.integer("writeLumaAlpha", fxaa ? 1 : 0);
    composite.uniform("colorGain", post.colorGain);
    composite.uniform("colorLift", post.colorLift);
    fullscreen.draw();

    // 4. Optional FXAA at scene resolution, upscaled into destination.
    if (fxaa) {
        gl.BindFramebuffer(DrawFramebuffer, destination);
        glViewport(0, 0, GLsizei(frame.drawable.x), GLsizei(frame.drawable.y));
        fxaaProg.use();
        gl.ActiveTexture(Texture0);
        glBindTexture(GL_TEXTURE_2D, ldrSurface.tex);
        fxaaProg.integer("sourceTex", 0);
        fxaaProg.uniform("invSize", 1.f / float(source.size().x), 1.f / float(source.size().y));
        fullscreen.draw();
    }

    gl.ActiveTexture(Texture0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glEnable(GL_DEPTH_TEST);
}
GLuint PresentPass::runToTexture(const RenderTarget &source, const FrameSize &frame,
                                 const Projection &projection, const PostSettings &post,
                                 bool fxaa) {
    if (!source.colorTexture() || frame.drawable.empty())
        return 0;
    ensureSurface(displaySurface, frame.drawable, false);
    run(source, displaySurface.fbo, frame, projection, post, fxaa);
    return displaySurface.tex;
}
void PresentPass::releaseOutput() { releaseSurface(displaySurface); }
std::size_t PresentPass::bytes() const {
    auto sizeOf = [](const Surface &s) {
        return std::size_t(s.size.x) * s.size.y * (s.hdr ? 8 : 4);
    };
    return sizeOf(ldrSurface) + sizeOf(displaySurface) + sizeOf(bloomA) + sizeOf(bloomB) +
           sizeOf(aoA) + sizeOf(aoB);
}
} // namespace sos
