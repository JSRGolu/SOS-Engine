#include "render/HudOverlay.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <sstream>

namespace sos {
namespace {

constexpr auto kUiVS = R"(#version 330 core
layout(location=0) in vec2 aPos;
layout(location=1) in vec2 aUv;
layout(location=2) in vec4 aFill;
layout(location=3) in vec4 aParams;
layout(location=4) in vec4 aBorder;
layout(location=5) in vec4 aExtra;
uniform vec2 viewport;
out vec2 vUv;
out vec4 vFill;
out vec4 vParams;
out vec4 vBorder;
out vec4 vExtra;
void main() {
    vUv = aUv;
    vFill = aFill;
    vParams = aParams;
    vBorder = aBorder;
    vExtra = aExtra;
    vec2 ndc = vec2(aPos.x / viewport.x * 2.0 - 1.0, 1.0 - aPos.y / viewport.y * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
})";

constexpr auto kUiFS = R"(#version 330 core
in vec2 vUv;
in vec4 vFill;
in vec4 vParams;
in vec4 vBorder;
in vec4 vExtra;
uniform sampler2D uiTex;
uniform float contentScale;
out vec4 pixel;

float sdRoundBox(vec2 p, vec2 halfSz, float r) {
    vec2 q = abs(p) - (halfSz - vec2(r));
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main() {
    int mode = int(vExtra.z + 0.5);
    float aa = 1.0 / max(contentScale, 1.0);

    // Mode 0: built-in crisp 5x8 bitmap font/icon atlas
    if (mode == 0) {
        float mask = texture(uiTex, vUv).r;
        if (mask < 0.5) discard;
        pixel = vFill;
        return;
    }

    // Mode 1: smooth antialiased TrueType FontAsset R8 atlas
    if (mode == 1) {
        float mask = texture(uiTex, vUv).r;
        if (mask <= 0.002) discard;
        pixel = vec4(vFill.rgb, vFill.a * mask);
        return;
    }

    // Mode 2: textured image / 9-slice with optional SDF rounded-corner clip
    if (mode == 2) {
        vec4 tex = texture(uiTex, vUv);
        if (vExtra.w > 0.5) {
            tex.rgb = pow(max(tex.rgb, vec3(0.0)), vec3(1.0 / 2.2));
        }
        vec4 col = tex * vFill;
        if (vParams.z > 0.0) {
            float d = sdRoundBox(vExtra.xy, vParams.xy, vParams.z);
            float outerA = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, d);
            if (outerA <= 0.001) discard;
            col.a *= outerA;
        }
        if (col.a <= 0.001) discard;
        pixel = col;
        return;
    }

    // Mode 4: soft analytical SDF drop shadow
    if (mode == 4) {
        float d = sdRoundBox(vExtra.xy, vParams.xy, vParams.z);
        float blur = max(vParams.w, 1.0);
        float f = 1.0 - smoothstep(-blur * 0.2, blur, d);
        float a = vFill.a * f * f;
        if (a <= 0.001) discard;
        pixel = vec4(vFill.rgb, a);
        return;
    }

    // Mode 5: analytical SDF radial arc / circular gauge (0 rad = 12 o'clock, clockwise)
    if (mode == 5) {
        float outerR = vParams.x;
        float innerR = vParams.y;
        float startA = vParams.z;
        float sweepA = vParams.w;
        float dist = length(vExtra.xy);
        float midR = 0.5 * (outerR + innerR);
        float halfT = 0.5 * (outerR - innerR);
        float dRad = abs(dist - midR) - halfT;
        float radMask = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, dRad);
        if (radMask <= 0.001) discard;

        const float TWO_PI = 6.28318530718;
        float absSweep = abs(sweepA);
        float angMask = 1.0;
        if (absSweep < TWO_PI - 0.002) {
            float theta = atan(vExtra.x, -vExtra.y); // [-pi, pi], 0 = top, + = CW
            float rel = sweepA >= 0.0 ? mod(theta - startA, TWO_PI)
                                      : mod(startA - theta, TWO_PI);
            float angAa = aa / max(dist, 1.0);
            float m0 = smoothstep(-angAa, angAa, rel);
            float m1 = 1.0 - smoothstep(absSweep - angAa, absSweep + angAa, rel);
            // Smooth seam near 0 when rel wraps near TWO_PI
            float wrapDist = TWO_PI - rel;
            float mWrap = 1.0 - smoothstep(-angAa, angAa, wrapDist);
            angMask = clamp(max(m0 * m1, mWrap), 0.0, 1.0);
        }
        float outA = vFill.a * radMask * angMask;
        if (outA <= 0.001) discard;
        pixel = vec4(vFill.rgb, outA);
        return;
    }

    // Mode 3: flat rect, SDF rounded rect, circle, or gradient rect with optional border
    if (vParams.z <= 0.0 && vParams.w <= 0.0) {
        pixel = vFill;
        return;
    }
    float d = sdRoundBox(vExtra.xy, vParams.xy, vParams.z);
    float outerA = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, d);
    if (outerA <= 0.001) discard;
    vec4 col = vFill;
    float bw = vParams.w;
    if (bw > 0.0 && vBorder.a > 0.0) {
        float innerMask = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, d + bw);
        float borderWeight = clamp(1.0 - innerMask, 0.0, 1.0);
        col.rgb = mix(vFill.rgb, vBorder.rgb, borderWeight * vBorder.a);
        col.a = mix(vFill.a, max(vFill.a, vBorder.a), borderWeight);
    }
    pixel = vec4(col.rgb, col.a * outerA);
})";

// Full printable ASCII (0x20..0x7E, 95 glyphs) + 8 UI icons (slots 95..102).
constexpr unsigned char kFont5x8[103][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, // ' '
    {0x00, 0x00, 0x5f, 0x00, 0x00}, // '!'
    {0x00, 0x07, 0x00, 0x07, 0x00}, // '"'
    {0x14, 0x7f, 0x14, 0x7f, 0x14}, // '#'
    {0x24, 0x2a, 0x7f, 0x2a, 0x12}, // '$'
    {0x23, 0x13, 0x08, 0x64, 0x62}, // '%'
    {0x36, 0x49, 0x55, 0x22, 0x50}, // '&'
    {0x00, 0x05, 0x03, 0x00, 0x00}, // '''
    {0x00, 0x1c, 0x22, 0x41, 0x00}, // '('
    {0x00, 0x41, 0x22, 0x1c, 0x00}, // ')'
    {0x14, 0x08, 0x3e, 0x08, 0x14}, // '*'
    {0x08, 0x08, 0x3e, 0x08, 0x08}, // '+'
    {0x00, 0x80, 0x60, 0x00, 0x00}, // ','
    {0x08, 0x08, 0x08, 0x08, 0x08}, // '-'
    {0x00, 0x60, 0x60, 0x00, 0x00}, // '.'
    {0x40, 0x30, 0x08, 0x06, 0x01}, // '/'
    {0x3e, 0x51, 0x49, 0x45, 0x3e}, // '0'
    {0x00, 0x42, 0x7f, 0x40, 0x00}, // '1'
    {0x42, 0x61, 0x51, 0x49, 0x46}, // '2'
    {0x21, 0x41, 0x45, 0x4b, 0x31}, // '3'
    {0x18, 0x14, 0x12, 0x7f, 0x10}, // '4'
    {0x27, 0x45, 0x45, 0x45, 0x39}, // '5'
    {0x3c, 0x4a, 0x49, 0x49, 0x30}, // '6'
    {0x01, 0x71, 0x09, 0x05, 0x03}, // '7'
    {0x36, 0x49, 0x49, 0x49, 0x36}, // '8'
    {0x06, 0x49, 0x49, 0x29, 0x1e}, // '9'
    {0x00, 0x36, 0x36, 0x00, 0x00}, // ':'
    {0x00, 0x80, 0x6c, 0x00, 0x00}, // ';'
    {0x08, 0x14, 0x22, 0x41, 0x00}, // '<'
    {0x14, 0x14, 0x14, 0x14, 0x14}, // '='
    {0x00, 0x41, 0x22, 0x14, 0x08}, // '>'
    {0x02, 0x01, 0x51, 0x09, 0x06}, // '?'
    {0x3e, 0x41, 0x5d, 0x55, 0x1e}, // '@'
    {0x7e, 0x11, 0x11, 0x11, 0x7e}, // 'A'
    {0x7f, 0x49, 0x49, 0x49, 0x36}, // 'B'
    {0x3e, 0x41, 0x41, 0x41, 0x22}, // 'C'
    {0x7f, 0x41, 0x41, 0x22, 0x1c}, // 'D'
    {0x7f, 0x49, 0x49, 0x49, 0x41}, // 'E'
    {0x7f, 0x09, 0x09, 0x09, 0x01}, // 'F'
    {0x3e, 0x41, 0x49, 0x49, 0x7a}, // 'G'
    {0x7f, 0x08, 0x08, 0x08, 0x7f}, // 'H'
    {0x00, 0x41, 0x7f, 0x41, 0x00}, // 'I'
    {0x20, 0x40, 0x41, 0x3f, 0x01}, // 'J'
    {0x7f, 0x08, 0x14, 0x22, 0x41}, // 'K'
    {0x7f, 0x40, 0x40, 0x40, 0x40}, // 'L'
    {0x7f, 0x02, 0x0c, 0x02, 0x7f}, // 'M'
    {0x7f, 0x04, 0x08, 0x10, 0x7f}, // 'N'
    {0x3e, 0x41, 0x41, 0x41, 0x3e}, // 'O'
    {0x7f, 0x09, 0x09, 0x09, 0x06}, // 'P'
    {0x3e, 0x41, 0x51, 0x21, 0x5e}, // 'Q'
    {0x7f, 0x09, 0x19, 0x29, 0x46}, // 'R'
    {0x46, 0x49, 0x49, 0x49, 0x31}, // 'S'
    {0x01, 0x01, 0x7f, 0x01, 0x01}, // 'T'
    {0x3f, 0x40, 0x40, 0x40, 0x3f}, // 'U'
    {0x1f, 0x20, 0x40, 0x20, 0x1f}, // 'V'
    {0x7f, 0x20, 0x18, 0x20, 0x7f}, // 'W'
    {0x63, 0x14, 0x08, 0x14, 0x63}, // 'X'
    {0x07, 0x08, 0x70, 0x08, 0x07}, // 'Y'
    {0x61, 0x51, 0x49, 0x45, 0x43}, // 'Z'
    {0x00, 0x7f, 0x41, 0x41, 0x00}, // '['
    {0x02, 0x04, 0x08, 0x10, 0x20}, // '\'
    {0x00, 0x41, 0x41, 0x7f, 0x00}, // ']'
    {0x04, 0x02, 0x01, 0x02, 0x04}, // '^'
    {0x40, 0x40, 0x40, 0x40, 0x40}, // '_'
    {0x00, 0x01, 0x02, 0x04, 0x00}, // '`'
    {0x20, 0x54, 0x54, 0x54, 0x78}, // 'a'
    {0x7f, 0x48, 0x44, 0x44, 0x38}, // 'b'
    {0x38, 0x44, 0x44, 0x44, 0x20}, // 'c'
    {0x38, 0x44, 0x44, 0x48, 0x7f}, // 'd'
    {0x38, 0x54, 0x54, 0x54, 0x18}, // 'e'
    {0x08, 0x7e, 0x09, 0x01, 0x02}, // 'f'
    {0x18, 0xa4, 0xa4, 0xa4, 0x7c}, // 'g'
    {0x7f, 0x08, 0x04, 0x04, 0x78}, // 'h'
    {0x00, 0x44, 0x7d, 0x40, 0x00}, // 'i'
    {0x40, 0x80, 0x84, 0x7d, 0x00}, // 'j'
    {0x7f, 0x10, 0x28, 0x44, 0x00}, // 'k'
    {0x00, 0x41, 0x7f, 0x40, 0x00}, // 'l'
    {0x7c, 0x04, 0x18, 0x04, 0x78}, // 'm'
    {0x7c, 0x08, 0x04, 0x04, 0x78}, // 'n'
    {0x38, 0x44, 0x44, 0x44, 0x38}, // 'o'
    {0xfc, 0x24, 0x24, 0x24, 0x18}, // 'p'
    {0x18, 0x24, 0x24, 0x24, 0xfc}, // 'q'
    {0x7c, 0x08, 0x04, 0x04, 0x08}, // 'r'
    {0x48, 0x54, 0x54, 0x54, 0x20}, // 's'
    {0x04, 0x3f, 0x44, 0x40, 0x20}, // 't'
    {0x3c, 0x40, 0x40, 0x20, 0x7c}, // 'u'
    {0x1c, 0x20, 0x40, 0x20, 0x1c}, // 'v'
    {0x3c, 0x40, 0x30, 0x40, 0x3c}, // 'w'
    {0x44, 0x28, 0x10, 0x28, 0x44}, // 'x'
    {0x1c, 0xa0, 0xa0, 0xa0, 0x7c}, // 'y'
    {0x44, 0x64, 0x54, 0x4c, 0x44}, // 'z'
    {0x00, 0x08, 0x36, 0x41, 0x00}, // '{'
    {0x00, 0x00, 0x7f, 0x00, 0x00}, // '|'
    {0x00, 0x41, 0x36, 0x08, 0x00}, // '}'
    {0x08, 0x04, 0x08, 0x10, 0x08}, // '~'
    {0x10, 0x20, 0x40, 0x20, 0x1e}, // 95: Check
    {0x22, 0x14, 0x08, 0x14, 0x22}, // 96: Cross
    {0x00, 0x08, 0x1c, 0x36, 0x22}, // 97: ChevronLeft
    {0x22, 0x36, 0x1c, 0x08, 0x00}, // 98: ChevronRight
    {0x10, 0x18, 0x1c, 0x18, 0x10}, // 99: ChevronUp
    {0x08, 0x18, 0x38, 0x18, 0x08}, // 100: ChevronDown
    {0x1c, 0x1c, 0x3e, 0x7f, 0x00}, // 101: Speaker
    {0x2a, 0x1c, 0x36, 0x1c, 0x2a}, // 102: Gear
};

int asciiSlot(char ch) {
    unsigned char uc = static_cast<unsigned char>(ch);
    if (uc >= 0x20 && uc <= 0x7E)
        return int(uc - 0x20);
    return -1;
}

} // namespace

HudOverlay::HudOverlay(GlFunctions &api) : gl(api), program(api, kUiVS, kUiFS) {
    gl.GenVertexArrays(1, &vao);
    gl.GenBuffers(1, &vbo);
    gl.BindVertexArray(vao);
    gl.BindBuffer(ArrayBuffer, vbo);
    constexpr GLsizei stride = GLsizei(sizeof(UiVertex));
    gl.EnableVertexAttribArray(0);
    gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride,
                           reinterpret_cast<const void *>(offsetof(UiVertex, x)));
    gl.EnableVertexAttribArray(1);
    gl.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride,
                           reinterpret_cast<const void *>(offsetof(UiVertex, u)));
    gl.EnableVertexAttribArray(2);
    gl.VertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride,
                           reinterpret_cast<const void *>(offsetof(UiVertex, r)));
    gl.EnableVertexAttribArray(3);
    gl.VertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride,
                           reinterpret_cast<const void *>(offsetof(UiVertex, p0)));
    gl.EnableVertexAttribArray(4);
    gl.VertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, stride,
                           reinterpret_cast<const void *>(offsetof(UiVertex, br)));
    gl.EnableVertexAttribArray(5);
    gl.VertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, stride,
                           reinterpret_cast<const void *>(offsetof(UiVertex, lx)));
    gl.BindVertexArray(0);
    buildFontAtlas();
}

HudOverlay::~HudOverlay() {
    for (const auto &[_, entry] : imageCache) {
        if (entry.handle)
            glDeleteTextures(1, &entry.handle);
    }
    imageCache.clear();
    for (const auto &[_, entry] : fontCache) {
        if (entry.handle)
            glDeleteTextures(1, &entry.handle);
    }
    fontCache.clear();
    if (fontAtlas)
        glDeleteTextures(1, &fontAtlas);
    if (vbo)
        gl.DeleteBuffers(1, &vbo);
    if (vao)
        gl.DeleteVertexArrays(1, &vao);
}

void HudOverlay::buildFontAtlas() {
    constexpr int kW = 128, kH = 64;
    std::vector<std::uint8_t> pixels(kW * kH, 0);
    for (int slot = 0; slot < 103; ++slot) {
        int gx = (slot % 16) * 8;
        int gy = (slot / 16) * 8;
        for (int col = 0; col < 5; ++col) {
            unsigned char bits = kFont5x8[slot][col];
            for (int row = 0; row < 8; ++row) {
                if (bits & (1u << row))
                    pixels[std::size_t((gy + row) * kW + (gx + col))] = 255u;
            }
        }
    }
    GLint prevTex = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    glGenTextures(1, &fontAtlas);
    glBindTexture(GL_TEXTURE_2D, fontAtlas);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GLint(R8), kW, kH, 0, GL_RED, GL_UNSIGNED_BYTE, pixels.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, ClampToEdge);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, ClampToEdge);
    glBindTexture(GL_TEXTURE_2D, GLuint(prevTex));
}

void HudOverlay::pruneCaches() {
    for (auto it = imageCache.begin(); it != imageCache.end();) {
        if (it->second.ref.expired()) {
            if (it->second.handle)
                glDeleteTextures(1, &it->second.handle);
            it = imageCache.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = fontCache.begin(); it != fontCache.end();) {
        if (it->second.ref.expired()) {
            if (it->second.handle)
                glDeleteTextures(1, &it->second.handle);
            it = fontCache.erase(it);
        } else {
            ++it;
        }
    }
}

GLuint HudOverlay::resolveImageTexture(const TextureImagePtr &tex) {
    if (!tex || !tex->valid())
        return 0;
    const TextureImage *key = tex.get();
    if (auto it = imageCache.find(key); it != imageCache.end()) {
        if (it->second.ref.lock() == tex)
            return it->second.handle;
        if (it->second.handle)
            glDeleteTextures(1, &it->second.handle);
        imageCache.erase(it);
    }
    GLint prevTex = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    GLuint handle = 0;
    glGenTextures(1, &handle);
    glBindTexture(GL_TEXTURE_2D, handle);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    // Upload sRGB UI images as GL_RGBA8 passthrough (HudOverlay writes display sRGB directly).
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GLsizei(tex->width), GLsizei(tex->height), 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, tex->pixels.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, ClampToEdge);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, ClampToEdge);
    glBindTexture(GL_TEXTURE_2D, GLuint(prevTex));
    imageCache[key] = {handle, tex};
    return handle;
}

GLuint HudOverlay::resolveFontTexture(const FontAssetPtr &font) {
    if (!font || !font->valid())
        return 0;
    if (auto it = fontCache.find(font->cacheId); it != fontCache.end()) {
        if (it->second.ref.lock() == font)
            return it->second.handle;
        if (it->second.handle)
            glDeleteTextures(1, &it->second.handle);
        fontCache.erase(it);
    }
    GLint prevTex = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    GLuint handle = 0;
    glGenTextures(1, &handle);
    glBindTexture(GL_TEXTURE_2D, handle);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GLint(R8), GLsizei(font->atlasWidth), GLsizei(font->atlasHeight),
                 0, GL_RED, GL_UNSIGNED_BYTE, font->atlasAlpha.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, ClampToEdge);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, ClampToEdge);
    glBindTexture(GL_TEXTURE_2D, GLuint(prevTex));
    fontCache[font->cacheId] = {handle, font};
    return handle;
}

void HudOverlay::useTexture(GLuint tex) {
    if (tex == 0)
        tex = fontAtlas;
    if (batches.empty() || activeTex != tex) {
        activeTex = tex;
        beginBatch();
    }
}

void HudOverlay::beginBatch() {
    Batch b;
    b.first = GLint(vertices.size());
    b.count = 0;
    b.clipped = !clipStack.empty();
    if (b.clipped)
        b.clip = clipStack.back();
    b.texture = activeTex ? activeTex : fontAtlas;
    if (!batches.empty() && batches.back().count == 0)
        batches.back() = b;
    else
        batches.push_back(b);
}

void HudOverlay::pushQuad(float x0, float y0, float x1, float y1, float u0, float v0, float u1,
                          float v1, float lx0, float ly0, float lx1, float ly1, Vec3 color,
                          float alpha, float p0, float p1, float p2, float p3, float mode,
                          float flag, Vec3 borderColor, float borderAlpha) {
    if (batches.empty())
        beginBatch();
    UiVertex a{x0, y0, u0, v0, float(color.x), float(color.y), float(color.z), alpha,
               p0, p1, p2, p3, float(borderColor.x), float(borderColor.y), float(borderColor.z),
               borderAlpha, lx0, ly0, mode, flag};
    UiVertex b = a;
    b.x = x1;
    b.u = u1;
    b.lx = lx1;
    UiVertex c = b;
    c.y = y1;
    c.v = v1;
    c.ly = ly1;
    UiVertex d = a;
    d.y = y1;
    d.v = v1;
    d.ly = ly1;
    vertices.push_back(a);
    vertices.push_back(b);
    vertices.push_back(c);
    vertices.push_back(a);
    vertices.push_back(c);
    vertices.push_back(d);
    batches.back().count += 6;
}

void HudOverlay::rect(float x, float y, float w, float h, Vec3 color, float alpha) {
    if (w <= 0.f || h <= 0.f || alpha <= 0.f)
        return;
    pushQuad(x, y, x + w, y + h, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, color, alpha, w * 0.5f,
             h * 0.5f, 0.f, 0.f, 3.f);
}

void HudOverlay::roundedRect(float x, float y, float w, float h, Vec3 color, float alpha,
                             float radius, float borderWidth, Vec3 borderColor, float borderAlpha) {
    if (w <= 0.f || h <= 0.f || (alpha <= 0.f && borderAlpha <= 0.f))
        return;
    float hw = w * 0.5f, hh = h * 0.5f;
    float r = std::clamp(radius, 0.f, std::min(hw, hh));
    pushQuad(x, y, x + w, y + h, 0.f, 0.f, 0.f, 0.f, -hw, -hh, hw, hh, color, alpha, hw, hh, r,
             borderWidth, 3.f, 0.f, borderColor, borderAlpha);
}

void HudOverlay::gradientRect(float x, float y, float w, float h, Vec3 colorA, float alphaA,
                              Vec3 colorB, float alphaB, bool horizontal, float radius) {
    if (w <= 0.f || h <= 0.f || (alphaA <= 0.f && alphaB <= 0.f))
        return;
    if (batches.empty())
        beginBatch();
    float hw = w * 0.5f, hh = h * 0.5f;
    float r = std::clamp(radius, 0.f, std::min(hw, hh));
    auto mk = [&](float px, float py, float lx, float ly, Vec3 c, float al) {
        return UiVertex{px, py, 0.f, 0.f, float(c.x), float(c.y), float(c.z), al,
                        hw, hh, r,   0.f, 0.f,        0.f,        0.f,        0.f,
                        lx, ly, 3.f, 0.f};
    };
    UiVertex a = mk(x, y, -hw, -hh, colorA, alphaA);
    UiVertex b = mk(x + w, y, hw, -hh, horizontal ? colorB : colorA, horizontal ? alphaB : alphaA);
    UiVertex c = mk(x + w, y + h, hw, hh, colorB, alphaB);
    UiVertex d = mk(x, y + h, -hw, hh, horizontal ? colorA : colorB, horizontal ? alphaA : alphaB);
    vertices.push_back(a);
    vertices.push_back(b);
    vertices.push_back(c);
    vertices.push_back(a);
    vertices.push_back(c);
    vertices.push_back(d);
    batches.back().count += 6;
}

void HudOverlay::shadowRect(float x, float y, float w, float h, float radius, float blur,
                            float alpha, Vec3 color) {
    if (w <= 0.f || h <= 0.f || alpha <= 0.f)
        return;
    float hw = w * 0.5f, hh = h * 0.5f;
    float r = std::clamp(radius, 0.f, std::min(hw, hh));
    float b = std::max(1.f, blur);
    pushQuad(x - b, y - b, x + w + b, y + h + b, 0.f, 0.f, 0.f, 0.f, -(hw + b), -(hh + b), hw + b,
             hh + b, color, alpha, hw, hh, r, b, 4.f);
}

void HudOverlay::radialArc(float cx, float cy, float outerR, float innerR, float startAngle,
                           float sweepAngle, Vec3 color, float alpha) {
    if (outerR <= 0.f || alpha <= 0.f || std::abs(sweepAngle) <= 1e-4f)
        return;
    float pad = outerR + 2.f;
    pushQuad(cx - pad, cy - pad, cx + pad, cy + pad, 0.f, 0.f, 0.f, 0.f, -pad, -pad, pad, pad,
             color, alpha, outerR, std::clamp(innerR, 0.f, outerR), startAngle, sweepAngle, 5.f);
}

void HudOverlay::imageQuad(float x, float y, float w, float h, const TextureImagePtr &tex,
                           Vec3 tint, float alpha, float radius, float u0, float v0, float u1,
                           float v1) {
    GLuint handle = resolveImageTexture(tex);
    if (!handle || w <= 0.f || h <= 0.f || alpha <= 0.f)
        return;
    useTexture(handle);
    // Flip V automatically for OpenGL bottom-up TextureImages (topDown == false).
    float tv0 = tex->topDown ? v0 : (1.f - v0);
    float tv1 = tex->topDown ? v1 : (1.f - v1);
    float hw = w * 0.5f, hh = h * 0.5f;
    float r = std::clamp(radius, 0.f, std::min(hw, hh));
    float linearFlag = tex->srgb ? 0.f : 1.f;
    pushQuad(x, y, x + w, y + h, u0, tv0, u1, tv1, -hw, -hh, hw, hh, tint, alpha, hw, hh, r, 0.f,
             2.f, linearFlag);
}

void HudOverlay::line(float x0, float y0, float x1, float y1, float thickness, Vec3 color,
                      float alpha) {
    float dx = x1 - x0, dy = y1 - y0;
    float len = std::hypot(dx, dy);
    if (len < 1e-3f || alpha <= 0.f)
        return;
    float nx = -dy / len * (thickness * 0.5f);
    float ny = dx / len * (thickness * 0.5f);
    if (batches.empty())
        beginBatch();
    auto mk = [&](float px, float py) {
        return UiVertex{px, py, 0, 0, float(color.x), float(color.y), float(color.z), alpha,
                        1.f, 1.f, 0.f, 0.f, 0, 0, 0, 0, 0.f, 0.f, 3.f, 0.f};
    };
    UiVertex a = mk(x0 + nx, y0 + ny);
    UiVertex b = mk(x1 + nx, y1 + ny);
    UiVertex c = mk(x1 - nx, y1 - ny);
    UiVertex d = mk(x0 - nx, y0 - ny);
    vertices.push_back(a);
    vertices.push_back(b);
    vertices.push_back(c);
    vertices.push_back(a);
    vertices.push_back(c);
    vertices.push_back(d);
    batches.back().count += 6;
}

void HudOverlay::glyphQuad(float x, float y, int slot, float scale, Vec3 color, float alpha) {
    if (slot < 0 || slot >= 103 || scale <= 0.f || alpha <= 0.f)
        return;
    useTexture(fontAtlas);
    float gx = float((slot % 16) * 8);
    float gy = float((slot / 16) * 8);
    float u0 = gx / 128.f;
    float v0 = gy / 64.f;
    float u1 = (gx + 5.f) / 128.f;
    float v1 = (gy + 8.f) / 64.f;
    pushQuad(x, y, x + 5.f * scale, y + 8.f * scale, u0, v0, u1, v1, 0.f, 0.f, 0.f, 0.f, color,
             alpha, 0.f, 0.f, 0.f, 0.f, 0.f);
}

void HudOverlay::text(float x, float y, const std::string &s, float scale, Vec3 color, float alpha,
                      const FontAssetPtr &font) {
    if (scale <= 0.f || alpha <= 0.f || s.empty())
        return;
    if (font && font->valid()) {
        GLuint handle = resolveFontTexture(font);
        if (handle) {
            useTexture(handle);
            float penX = x;
            const float baselineY = y + font->ascent * scale;
            for (char ch : s) {
                if (const auto *g = font->glyph(ch)) {
                    if (g->width > 0.f && g->height > 0.f) {
                        float gx = penX + g->xOff * scale;
                        float gy = baselineY + g->yOff * scale;
                        pushQuad(gx, gy, gx + g->width * scale, gy + g->height * scale, g->u0,
                                 g->v0, g->u1, g->v1, 0.f, 0.f, 0.f, 0.f, color, alpha, 0.f, 0.f,
                                 0.f, 0.f, 1.f);
                    }
                    penX += g->advance * scale;
                } else if (const auto *sp = font->glyph(' ')) {
                    penX += sp->advance * scale;
                }
            }
            return;
        }
    }
    for (char ch : s) {
        if (ch != ' ') {
            int slot = asciiSlot(ch);
            if (slot > 0)
                glyphQuad(x, y, slot, scale, color, alpha);
        }
        x += 6.f * scale;
    }
}

void HudOverlay::bindExternalTexture(std::uint32_t slotId, GLuint glHandle) {
    if (slotId == 0)
        return;
    if (glHandle == 0)
        externalTextures.erase(slotId);
    else
        externalTextures[slotId] = glHandle;
}

void HudOverlay::clearExternalTextures() { externalTextures.clear(); }

void HudOverlay::externalTextureQuad(float x, float y, float w, float h, std::uint32_t slotId,
                                     float radius, float u0, float v0, float u1, float v1) {
    if (w <= 0.f || h <= 0.f)
        return;
    auto it = externalTextures.find(slotId);
    if (it == externalTextures.end() || it->second == 0)
        return;
    useTexture(it->second);
    float r = std::clamp(radius, 0.f, std::min(w, h) * 0.5f);
    // OpenGL FBO textures are bottom-up: flip V so top-left canvas maps to top of FBO.
    float vTop = 1.f - v0;
    float vBot = 1.f - v1;
    // flag = 0.0f: display-encoded sRGB passthrough (PresentPass already ran toDisplay()).
    pushQuad(x, y, x + w, y + h, u0, vTop, u1, vBot, -w * 0.5f, -h * 0.5f, w * 0.5f, h * 0.5f,
             {1, 1, 1}, 1.f, w * 0.5f, h * 0.5f, r, 0.f, 2.f, 0.f);
}

void HudOverlay::emitItems(const std::vector<HudCanvas::Item> &list) {
    clipStack.clear();
    beginBatch();
    for (const auto &item : list) {
        switch (item.kind) {
        case HudItemKind::Rect:
            rect(item.x, item.y, item.w, item.h, item.color, item.alpha);
            break;
        case HudItemKind::RoundedRect:
            roundedRect(item.x, item.y, item.w, item.h, item.color, item.alpha, item.radius,
                        item.borderWidth, item.borderColor, item.borderAlpha);
            break;
        case HudItemKind::Text:
            text(item.x, item.y, item.label, item.scale, item.color, item.alpha, item.font);
            break;
        case HudItemKind::Icon:
            glyphQuad(item.x, item.y, 95 + int(item.iconId), item.scale, item.color, item.alpha);
            break;
        case HudItemKind::Line:
            line(item.x, item.y, item.w, item.h, item.scale, item.color, item.alpha);
            break;
        case HudItemKind::Image:
            imageQuad(item.x, item.y, item.w, item.h, item.texture, item.color, item.alpha,
                      item.radius, item.u0, item.v0, item.u1, item.v1);
            break;
        case HudItemKind::Circle:
            roundedRect(item.x, item.y, item.w, item.h, item.color, item.alpha, item.radius,
                        item.borderWidth, item.borderColor, item.borderAlpha);
            break;
        case HudItemKind::RadialArc:
            radialArc(item.x, item.y, item.w, item.h, item.u0, item.u1, item.color, item.alpha);
            break;
        case HudItemKind::GradientRect:
            gradientRect(item.x, item.y, item.w, item.h, item.color, item.alpha, item.color2,
                         item.alpha2, item.horizontal, item.radius);
            break;
        case HudItemKind::ShadowRect:
            shadowRect(item.x, item.y, item.w, item.h, item.radius, item.u0, item.alpha,
                       item.color);
            break;
        case HudItemKind::ExternalTexture:
            externalTextureQuad(item.x, item.y, item.w, item.h, item.externalSlot, item.radius,
                                item.u0, item.v0, item.u1, item.v1);
            break;
        case HudItemKind::PushClip: {
            ClipRect c{item.x, item.y, item.w, item.h};
            if (!clipStack.empty()) {
                const auto &p = clipStack.back();
                float x0 = std::max(c.x, p.x);
                float y0 = std::max(c.y, p.y);
                float x1 = std::min(c.x + c.w, p.x + p.w);
                float y1 = std::min(c.y + c.h, p.y + p.h);
                c = {x0, y0, std::max(0.f, x1 - x0), std::max(0.f, y1 - y0)};
            }
            clipStack.push_back(c);
            beginBatch();
            break;
        }
        case HudItemKind::PopClip:
            if (!clipStack.empty())
                clipStack.pop_back();
            beginBatch();
            break;
        }
    }
    clipStack.clear();
}

void HudOverlay::draw(const HudCanvas &canvas, unsigned w, unsigned h) {
    draw(canvas, FrameSize::make({w, h}, {w, h}, 1));
}

void HudOverlay::draw(const HudCanvas &canvas, const FrameSize &frame) {
    pruneCaches();
    vertices.clear();
    batches.clear();
    activeTex = fontAtlas;

    // Emit negative Z-layers first, then layer 0 (`canvas.items`), then positive Z-layers.
    for (const auto &[z, list] : canvas.overlayLayers) {
        if (z < 0)
            emitItems(list);
    }
    emitItems(canvas.items);
    for (const auto &[z, list] : canvas.overlayLayers) {
        if (z > 0)
            emitItems(list);
    }
    flush(frame);
}

void HudOverlay::drawInRect(const HudCanvas &canvas, PixelSize virtualFrame, float dstX, float dstY,
                            float dstW, float dstH, const FrameSize &hostFrame) {
    if (dstW <= 1.f || dstH <= 1.f || virtualFrame.x == 0 || virtualFrame.y == 0 ||
        hostFrame.empty())
        return;
    pruneCaches();
    vertices.clear();
    batches.clear();
    activeTex = fontAtlas;

    for (const auto &[z, list] : canvas.overlayLayers) {
        if (z < 0)
            emitItems(list);
    }
    emitItems(canvas.items);
    for (const auto &[z, list] : canvas.overlayLayers) {
        if (z > 0)
            emitItems(list);
    }
    if (vertices.empty())
        return;

    const float scale = float(hostFrame.contentScale);
    const int vpX = int(std::lround(dstX * scale));
    const int vpW = std::max(1, int(std::lround(dstW * scale)));
    const int vpH = std::max(1, int(std::lround(dstH * scale)));
    const int vpY = int(hostFrame.drawable.y) - int(std::lround((dstY + dstH) * scale));

    glViewport(vpX, vpY, vpW, vpH);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    program.use();
    program.uniform("viewport", float(virtualFrame.x), float(virtualFrame.y));
    program.uniform("contentScale",
                    std::max(0.5f, float(vpW) / float(std::max(1u, virtualFrame.x))));
    program.integer("uiTex", 0);
    gl.ActiveTexture(Texture0);

    gl.BindVertexArray(vao);
    gl.BindBuffer(ArrayBuffer, vbo);
    gl.BufferData(ArrayBuffer, std::ptrdiff_t(vertices.size() * sizeof(UiVertex)), vertices.data(),
                  StreamDraw);

    const float mapX = float(vpW) / float(virtualFrame.x);
    const float mapY = float(vpH) / float(virtualFrame.y);
    GLuint boundTex = 0;
    glEnable(GL_SCISSOR_TEST);
    for (const auto &b : batches) {
        if (b.count <= 0)
            continue;
        GLuint wantTex = b.texture ? b.texture : fontAtlas;
        if (boundTex != wantTex) {
            glBindTexture(GL_TEXTURE_2D, wantTex);
            boundTex = wantTex;
        }
        int sx = vpX, sy = vpY, sw = vpW, sh = vpH;
        if (b.clipped) {
            int cx = vpX + int(std::lround(b.clip.x * mapX));
            int cw = std::max(0, int(std::lround(b.clip.w * mapX)));
            int ch = std::max(0, int(std::lround(b.clip.h * mapY)));
            int cy = (vpY + vpH) - int(std::lround((b.clip.y + b.clip.h) * mapY));
            int x0 = std::max(vpX, cx);
            int y0 = std::max(vpY, cy);
            int x1 = std::min(vpX + vpW, cx + cw);
            int y1 = std::min(vpY + vpH, cy + ch);
            sx = x0;
            sy = y0;
            sw = std::max(0, x1 - x0);
            sh = std::max(0, y1 - y0);
        }
        glScissor(sx, sy, sw, sh);
        glDrawArrays(GL_TRIANGLES, b.first, b.count);
    }

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glBindTexture(GL_TEXTURE_2D, 0);
    gl.BindVertexArray(0);
    glViewport(0, 0, GLsizei(hostFrame.drawable.x), GLsizei(hostFrame.drawable.y));
}

void HudOverlay::flush(const FrameSize &frame) {
    if (vertices.empty() || frame.empty())
        return;

    glViewport(0, 0, GLsizei(frame.drawable.x), GLsizei(frame.drawable.y));
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    program.use();
    program.uniform("viewport", float(frame.window.x), float(frame.window.y));
    program.uniform("contentScale", float(frame.contentScale));
    program.integer("uiTex", 0);
    gl.ActiveTexture(Texture0);

    gl.BindVertexArray(vao);
    gl.BindBuffer(ArrayBuffer, vbo);
    gl.BufferData(ArrayBuffer, std::ptrdiff_t(vertices.size() * sizeof(UiVertex)), vertices.data(),
                  StreamDraw);

    GLuint boundTex = 0;
    for (const auto &b : batches) {
        if (b.count <= 0)
            continue;
        GLuint wantTex = b.texture ? b.texture : fontAtlas;
        if (boundTex != wantTex) {
            glBindTexture(GL_TEXTURE_2D, wantTex);
            boundTex = wantTex;
        }
        if (b.clipped) {
            int sx = std::max(0, int(std::lround(b.clip.x * frame.contentScale)));
            int sw = std::max(0, int(std::lround(b.clip.w * frame.contentScale)));
            int sh = std::max(0, int(std::lround(b.clip.h * frame.contentScale)));
            int sy =
                int(frame.drawable.y) - int(std::lround((b.clip.y + b.clip.h) * frame.contentScale));
            if (sy < 0) {
                sh = std::max(0, sh + sy);
                sy = 0;
            }
            sw = std::min(sw, std::max(0, int(frame.drawable.x) - sx));
            sh = std::min(sh, std::max(0, int(frame.drawable.y) - sy));
            glEnable(GL_SCISSOR_TEST);
            glScissor(sx, sy, sw, sh);
        } else {
            glDisable(GL_SCISSOR_TEST);
        }
        glDrawArrays(GL_TRIANGLES, b.first, b.count);
    }

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glBindTexture(GL_TEXTURE_2D, 0);
    gl.BindVertexArray(0);
}

void HudOverlay::observe(WorldState &world, TemporalEngine &time) {
    seeds = world.router.seeds();
    chunks = int(world.residents().size());
    epoch = time.epoch();
    connections.push_back(world.loaded.observe([this](const OnChunkLoaded &e) {
        if (e.inserted)
            ++chunks;
    }));
    connections.push_back(world.unloaded.observe([this](const OnChunkUnloaded &) { --chunks; }));
    connections.push_back(
        world.regenerated.observe([this](const OnSeedsRegenerated &e) { seeds = e.seeds; }));
    connections.push_back(
        time.changed.observe([this](const OnEpochChanged &e) { epoch = e.epoch; }));
}

void HudOverlay::draw(unsigned w, unsigned h, const Camera &camera, int fps, bool captured,
                      bool flying, const char *biome, const SeedEditor &editor) {
    HudCanvas canvas;
    Vec3 ink{.94, .94, .88}, muted{.68, .73, .66}, amber{.95, .68, .36}, panel{.095, .12, .105};
    canvas.roundedRect(16, 16, 306, 98, panel, 0.88f, 6.f);
    canvas.rect(16, 16, 3, 98, amber, 1.f);
    canvas.text(30, 27, "SOS", 3, ink);
    canvas.text(154, 33, "WORLD ENGINE", 1.5f, amber);
    canvas.text(30, 60,
                std::string(biome) + "   T" + std::to_string(epoch) + "   " +
                    (flying ? "FREE FLY" : "FIRST PERSON"),
                1.35f, ink);
    auto c = locate(camera.position.x, camera.position.z);
    canvas.text(30, 79,
                "CHUNK " + std::to_string(c.x) + " " + std::to_string(c.z) + "    " +
                    std::to_string(chunks) + " LOADED",
                1.25f, muted);
    std::ostringstream seed;
    seed << "SEED " << std::hex << std::uppercase << seeds.world;
    canvas.text(30, 96, seed.str() + "   " + std::to_string(fps) + " FPS", 1, muted);
    std::string hint = captured ? "WASD MOVE   SHIFT SPRINT   SPACE JUMP   F FLY   T EPOCH   B "
                                  "BODY   R RESEED   ESC RELEASE"
                                : "CLICK TO LOOK AROUND   TAB SEEDS";
    float scale = w < 700 ? 1.f : 1.35f;
    canvas.roundedRect(16, float(h) - 40, float(hint.size()) * 6 * scale + 22, 25, panel, 0.86f,
                       5.f);
    canvas.text(27, float(h) - 32, hint, scale, ink);
    if (captured)
        canvas.crosshair(w * .5f, h * .5f, 0.9f);
    if (editor.open()) {
        constexpr std::array names{"WORLD", "BIOME", "TERRAIN", "CAVES", "STRUCTURES", "FLORA"};
        float x = std::max(16.f, float(w) - 322);
        canvas.roundedRect(x, 16, 306, 214, panel, 0.90f, 6.f);
        canvas.text(x + 14, 29, "SEED INSPECTOR", 2, ink);
        for (unsigned i = 0; i < names.size(); ++i) {
            float y = 62 + float(i) * 20.f;
            bool active = i == editor.row();
            if (active)
                canvas.rect(x + 7, y - 4, 292, 17, {.21, .24, .2}, 0.9f);
            std::ostringstream hex;
            hex << std::hex << std::uppercase << (i ? seeds.algorithm[i - 1] : seeds.world);
            canvas.text(x + 14, y, names[i], 1.25f, active ? amber : muted);
            canvas.text(x + 117, y, active && !editor.input().empty() ? editor.input() : hex.str(),
                        1.5f, ink);
        }
        canvas.text(x + 14, 193, "UP DOWN SELECT   TYPE HEX", 1.25f, muted);
        canvas.text(x + 14, 211, "ENTER APPLY   TAB CLOSE", 1.25f, muted);
    }
    draw(canvas, FrameSize::make({w, h}, {w, h}, 1));
}

} // namespace sos
