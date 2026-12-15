#pragma once
#include <string>
namespace sos::shaders {

inline constexpr auto vertex = R"(#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec3 color;
layout(location=3) in vec2 uv;
layout(location=4) in vec4 instCol0;        // xyz = world col0, w = relOffset.x
layout(location=5) in vec4 instCol1;        // xyz = world col1, w = relOffset.y
layout(location=6) in vec4 instCol2;        // xyz = world col2, w = relOffset.z
layout(location=7) in vec4 instTintEm;      // rgb = combined tint, a = emission
layout(location=8) in vec4 instOriginProbe; // xyz = worldOriginMod, w = localProbeBlend
layout(location=9) in vec4 aJoints;         // 4 bone indices (0..127)
layout(location=10) in vec4 aWeights;       // 4 normalized bone weights

layout(std140) uniform FrameBlock {
    vec4 forwardAspect;
    vec4 rightFocal;
    vec4 projParams;
    vec4 sunDirTime;
    vec4 sunlightHorizon;
    vec4 ambientEnv;
    vec4 groundFillFlags;
    vec4 fogShadowFlags;
    vec4 clipPlane;
    vec4 lightX0SnapX;
    vec4 lightY0SnapY;
    vec4 lightZ0SnapZ;
    vec4 lightX1SnapX;
    vec4 lightY1SnapY;
    vec4 lightZ1SnapZ;
    vec4 lampPosRange[8];
    vec4 lampColInner[8];
    vec4 lampDirOuter[8];
    vec4 lightMeta;
    vec4 heightFogParams;   // x = density, y = baseY, z = falloff, w = camWorldY
    vec4 heightFogColorSun; // rgb = heightFogColor, w = sunInscatter
    vec4 skyMeta;           // x = cloudCoverage, y = cloudSpeed, z = starIntensity, w = unused
};

layout(std140) uniform BoneBlock {
    mat4 bones[128];
};

uniform vec3 offset, col0, col1, col2, worldOriginMod, tint;
uniform float emission, localProbeBlend;
uniform int depthPass, instanced, skinned;

out vec3 p, surfaceNormal, localNormal, localPos, worldTexPos, albedo, vTint, shadowClip0, shadowClip1;
out vec2 fragUv;
out float depth, vEmission, vProbeBlend;

void main() {
    vec3 c0, c1, c2, off, originMod;
    if (instanced != 0) {
        c0 = instCol0.xyz;
        c1 = instCol1.xyz;
        c2 = instCol2.xyz;
        off = vec3(instCol0.w, instCol1.w, instCol2.w);
        vTint = instTintEm.rgb;
        vEmission = instTintEm.a;
        originMod = instOriginProbe.xyz;
        vProbeBlend = instOriginProbe.w;
    } else {
        c0 = col0;
        c1 = col1;
        c2 = col2;
        off = offset;
        vTint = tint;
        vEmission = emission;
        originMod = worldOriginMod;
        vProbeBlend = localProbeBlend;
    }

    vec3 pos = position;
    vec3 nrm = normal;
    if (skinned != 0) {
        ivec4 j = clamp(ivec4(aJoints + 0.5), ivec4(0), ivec4(127));
        mat4 skinMat = bones[j.x] * aWeights.x
                     + bones[j.y] * aWeights.y
                     + bones[j.z] * aWeights.z
                     + bones[j.w] * aWeights.w;
        pos = (skinMat * vec4(position, 1.0)).xyz;
        nrm = mat3(skinMat) * normal;
    }

    fragUv = uv;
    vec3 rotated = c0 * pos.x + c1 * pos.y + c2 * pos.z;
    p = rotated + off;
    gl_ClipDistance[0] = dot(vec4(p, 1.), clipPlane);

    vec3 snap0 = vec3(lightX0SnapX.w, lightY0SnapY.w, lightZ0SnapZ.w);
    shadowClip0 = vec3(dot(p, lightX0SnapX.xyz), dot(p, lightY0SnapY.xyz), dot(p, lightZ0SnapZ.xyz)) + snap0;
    if (depthPass == 1) {
        gl_Position = vec4(shadowClip0, 1.);
        return;
    }

    vec3 forward = forwardAspect.xyz;
    float aspect = forwardAspect.w;
    vec3 right = rightFocal.xyz;
    float focal = rightFocal.w;
    depth = dot(p, forward);
    gl_Position = vec4(dot(p, right) * focal / aspect, dot(p, cross(right, forward)) * focal,
                       projParams.x * depth + projParams.y, depth);
    if (depthPass == 2) {
        return;
    }

    vec3 snap1 = vec3(lightX1SnapX.w, lightY1SnapY.w, lightZ1SnapZ.w);
    shadowClip1 = vec3(dot(p, lightX1SnapX.xyz), dot(p, lightY1SnapY.xyz), dot(p, lightZ1SnapZ.xyz)) + snap1;

    // Exact cofactor normal matrix handles arbitrary nested rotations, non-uniform and negative scales.
    vec3 adj0 = cross(c1, c2);
    vec3 adj1 = cross(c2, c0);
    vec3 adj2 = cross(c0, c1);
    float det = dot(c0, adj0);
    float invDet = det < 0. ? -1. / max(-det, 1e-12) : 1. / max(det, 1e-12);
    surfaceNormal = (adj0 * nrm.x + adj1 * nrm.y + adj2 * nrm.z) * invDet;

    localNormal = nrm;
    localPos = pos * vec3(length(c0), length(c1), length(c2));
    worldTexPos = rotated + originMod;
    albedo = color;
})";

inline constexpr auto depthFragment = R"(#version 330 core
in vec2 fragUv;
uniform sampler2D albedoMap;
uniform float uvScale, alphaCutoff;
uniform int alphaTest;
void main() {
    if (alphaTest != 0) {
        if (texture(albedoMap, fragUv * uvScale).a < alphaCutoff)
            discard;
    }
})";

inline const std::string fragment = std::string(R"(#version 330 core
layout(std140) uniform FrameBlock {
    vec4 forwardAspect;
    vec4 rightFocal;
    vec4 projParams;
    vec4 sunDirTime;
    vec4 sunlightHorizon;
    vec4 ambientEnv;
    vec4 groundFillFlags;
    vec4 fogShadowFlags;
    vec4 clipPlane;
    vec4 lightX0SnapX;
    vec4 lightY0SnapY;
    vec4 lightZ0SnapZ;
    vec4 lightX1SnapX;
    vec4 lightY1SnapY;
    vec4 lightZ1SnapZ;
    vec4 lampPosRange[8];
    vec4 lampColInner[8];
    vec4 lampDirOuter[8];
    vec4 lightMeta;
    vec4 heightFogParams;
    vec4 heightFogColorSun;
    vec4 skyMeta;
};

in vec3 p, surfaceNormal, localNormal, localPos, worldTexPos, albedo, vTint, shadowClip0, shadowClip1;
in vec2 fragUv;
in float depth, vEmission, vProbeBlend;

uniform sampler2D sunDepth0, sunDepth1;
uniform sampler2D albedoMap, roughnessMap, detailMap, planarTex;
uniform sampler2D normalMap, heightMap, emissiveMap, aoMap;
uniform samplerCube skyEnv, localEnv;
uniform float roughness, metallic, uvScale, normalStrength, heightScale, aoStrength;
uniform float opacity, alphaCutoff;
uniform vec3 emissiveColor;
uniform int pbrEnabled, terrainMode, useTriplanar, hasAlbedoMap, hasRoughnessMap, hasUv, planarWater;
uniform int hasNormalMap, hasHeightMap, hasEmissiveMap, hasAoMap, packedMr, alphaMode;
out vec4 pixel;

const float PI = 3.14159265359;

vec3 srgbToLinear(vec3 c) {
    return mix(c / 12.92, pow((c + .055) / 1.055, vec3(2.4)), step(vec3(.04045), c));
}
vec3 toDisplay(vec3 c) {
    c = max(c, vec3(0.));
    return mix(c * 12.92, 1.055 * pow(max(c, vec3(1e-7)), vec3(1. / 2.4)) - .055,
               step(vec3(.0031308), c));
}
vec4 sampleTriplanar4(sampler2D tex, vec3 pos, vec3 n, float scale) {
    vec3 w = pow(abs(n), vec3(4.));
    w /= max(w.x + w.y + w.z, 1e-4);
    vec4 x = texture(tex, pos.zy * scale);
    vec4 y = texture(tex, pos.xz * scale);
    vec4 z = texture(tex, pos.xy * scale);
    return x * w.x + y * w.y + z * w.z;
}
vec3 sampleTriplanar(sampler2D tex, vec3 pos, vec3 n, float scale) {
    return sampleTriplanar4(tex, pos, n, scale).rgb;
}
vec3 sampleTriplanarNormal(sampler2D tex, vec3 pos, vec3 n, float scale, float strength) {
    vec3 w = pow(abs(n), vec3(4.));
    w /= max(w.x + w.y + w.z, 1e-4);
    vec3 tnX = texture(tex, pos.zy * scale).xyz * 2. - 1.;
    vec3 tnY = texture(tex, pos.xz * scale).xyz * 2. - 1.;
    vec3 tnZ = texture(tex, pos.xy * scale).xyz * 2. - 1.;
    tnX.xy *= strength;
    tnY.xy *= strength;
    tnZ.xy *= strength;
    vec3 nX = vec3(n.x, tnX.y + n.y, tnX.x + n.z);
    vec3 nY = vec3(tnY.x + n.x, n.y, tnY.y + n.z);
    vec3 nZ = vec3(tnZ.x + n.x, tnZ.y + n.y, n.z);
    return normalize(nX * w.x + nY * w.y + nZ * w.z);
}
bool buildCotangentFrame(vec3 N, vec3 pos, vec2 uv, out mat3 TBN) {
    vec3 dp1 = dFdx(pos);
    vec3 dp2 = dFdy(pos);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float maxLen2 = max(dot(T, T), dot(B, B));
    if (maxLen2 < 1e-10) {
        TBN = mat3(1.0);
        return false;
    }
    float invmax = inversesqrt(maxLen2);
    TBN = mat3(T * invmax, B * invmax, N);
    return true;
}
vec2 parallaxUv(vec2 uv, vec3 viewDirTs, float scale) {
    vec2 uvDx = dFdx(uv);
    vec2 uvDy = dFdy(uv);
    const float numLayers = 8.0;
    float layerDepth = 1.0 / numLayers;
    float currentLayerDepth = 0.0;
    vec2 P = viewDirTs.xy / max(viewDirTs.z, 0.25) * scale;
    vec2 deltaUv = P / numLayers;
    vec2 currentUv = uv;
    float currentDepthMap = 1.0 - textureGrad(heightMap, currentUv, uvDx, uvDy).r;
    for (int i = 0; i < 8; ++i) {
        if (currentLayerDepth >= currentDepthMap) break;
        currentUv -= deltaUv;
        currentDepthMap = 1.0 - textureGrad(heightMap, currentUv, uvDx, uvDy).r;
        currentLayerDepth += layerDepth;
    }
    vec2 prevUv = currentUv + deltaUv;
    float afterDepth = currentDepthMap - currentLayerDepth;
    float beforeDepth =
        (1.0 - textureGrad(heightMap, prevUv, uvDx, uvDy).r) - (currentLayerDepth - layerDepth);
    float denom = afterDepth - beforeDepth;
    float weight = abs(denom) > 1e-5 ? clamp(afterDepth / denom, 0.0, 1.0) : 0.0;
    return mix(currentUv, prevUv, weight);
}
float sampleCascade(sampler2D map, vec3 clip, vec3 dx, vec3 dy) {
    if (any(greaterThanEqual(abs(clip), vec3(1.)))) return 1.;
    vec3 coord = clip * .5 + .5;
    ivec2 size = textureSize(map, 0);
    vec2 texel = 1. / vec2(size);
    float det = dx.x * dy.y - dx.y * dy.x;
    vec2 slope = abs(det) > 1.e-14 ? vec2(dx.z * dy.y - dy.z * dx.y,
                                          dx.x * dy.z - dy.x * dx.z) / det : vec2(0.);
    ivec2 center = ivec2(floor(coord.xy * vec2(size)));
    vec2 f = fract(coord.xy * vec2(size)) - .5;
    vec2 weights[3] = vec2[3](.5 * (.5 - f) * (.5 - f), .75 - f * f, .5 * (.5 + f) * (.5 + f));
    float lit = 0.;
    for (int x = -1; x <= 1; ++x) for (int y = -1; y <= 1; ++y) {
        ivec2 tap = clamp(center + ivec2(x, y), ivec2(0), size - 1);
        vec2 delta = (vec2(tap) + .5) * texel - coord.xy;
        float receiver = coord.z + dot(slope, delta);
        lit += weights[x + 1].x * weights[y + 1].y * step(receiver - .00005, texelFetch(map, tap, 0).r);
    }
    return lit;
}
float visibility(int shadowEnabled, int cascadeCount, vec3 dx0, vec3 dy0, vec3 dx1, vec3 dy1) {
    if (shadowEnabled == 0) return 1.;
    float edge0 = max(abs(shadowClip0.x), abs(shadowClip0.y));
    if (cascadeCount <= 1) {
        float v0 = sampleCascade(sunDepth0, shadowClip0, dx0, dy0);
        return mix(v0, 1., smoothstep(.90, 1., edge0));
    }
    float edge1 = max(abs(shadowClip1.x), abs(shadowClip1.y));
    float v1 = mix(sampleCascade(sunDepth1, shadowClip1, dx1, dy1), 1., smoothstep(.90, 1., edge1));
    if (edge0 >= 1.) return v1;
    float v0 = sampleCascade(sunDepth0, shadowClip0, dx0, dy0);
    return mix(v0, v1, smoothstep(.82, .98, edge0));
}
vec3 evalBrdf(vec3 baseColor, vec3 N, vec3 V, vec3 L, float r, float m) {
    float NdotL = max(dot(N, L), 0.);
    if (NdotL <= 0.) return vec3(0.);
    vec3 H = normalize(V + L);
    float NdotV = max(dot(N, V), 1e-4);
    float NdotH = max(dot(N, H), 0.);
    float HdotV = max(dot(H, V), 0.);
    float a = r * r;
    float a2 = a * a;
    float denom = NdotH * NdotH * (a2 - 1.) + 1.;
    float D = a2 / max(PI * denom * denom, 1e-5);
    float k = (r + 1.) * (r + 1.) / 8.;
    float G = (NdotV / (NdotV * (1. - k) + k)) * (NdotL / (NdotL * (1. - k) + k));
    vec3 F0 = mix(vec3(.04), baseColor, m);
    vec3 F = F0 + (1. - F0) * pow(clamp(1. - HdotV, 0., 1.), 5.);
    vec3 spec = (D * G * F) / max(4. * NdotV * NdotL, 1e-4);
    vec3 kD = (1. - F) * (1. - m);
    return (kD * baseColor + spec) * NdotL;
}
vec3 applyAtmosphericFog(vec3 col, vec3 relPos, float d, float horizon, vec3 distFogCol,
                         vec3 sunDir, vec3 sunlight) {
    vec3 outCol = mix(col, distFogCol, smoothstep(.13 * horizon, horizon, max(d, 0.)));
    float hDensity = heightFogParams.x;
    if (hDensity > 1e-5) {
        float baseY = heightFogParams.y;
        float falloff = max(heightFogParams.z, 1e-3);
        float camY = heightFogParams.w;
        float rayLen = length(relPos);
        float dy = relPos.y;
        float y0 = camY - baseY;
        float integral = abs(dy) > 1e-3
            ? (exp(-clamp(falloff * y0, -10., 40.)) * (1. - exp(-clamp(falloff * dy, -40., 40.))) / (falloff * dy))
            : exp(-clamp(falloff * y0, -10., 40.));
        float hFog = clamp(1. - exp(-hDensity * rayLen * max(integral, 0.)), 0., .96);
        vec3 viewDir = relPos / max(rayLen, 1e-4);
        float sunAmt = pow(max(dot(viewDir, sunDir), 0.), 6.);
        vec3 mistCol = heightFogColorSun.rgb + sunlight * (sunAmt * heightFogColorSun.w);
        outCol = mix(outCol, mistCol, hFog);
    }
    return outCol;
}
void main() {
    vec3 n = normalize(surfaceNormal);
    if (!gl_FrontFacing)
        n = -n;
    vec3 V = normalize(-p);
    vec3 dx0 = dFdx(shadowClip0), dy0 = dFdy(shadowClip0);
    vec3 dx1 = dFdx(shadowClip1), dy1 = dFdy(shadowClip1);

    vec3 sunDirection = sunDirTime.xyz;
    float timeSec = sunDirTime.w;
    vec3 sunlight = sunlightHorizon.xyz;
    float horizon = sunlightHorizon.w;
    vec3 ambient = ambientEnv.xyz;
    float envIntensity = ambientEnv.w;
    vec3 groundFill = groundFillFlags.xyz;
    int linearOutput = int(groundFillFlags.w + .5);
    vec3 fogColor = fogShadowFlags.xyz;
    int sFlags = int(fogShadowFlags.w + .5);
    int shadowEnabled = sFlags & 1;
    int cascadeCount = sFlags >> 1;
    int lightCount = int(lightMeta.x + .5);
    vec2 invViewport = projParams.zw;

    vec3 baseLinear = srgbToLinear(albedo) * srgbToLinear(vTint);
    float effRoughness = clamp(roughness, .04, 1.);
    float effMetallic = clamp(metallic, 0., 1.);
    float matAo = 1.;
    float texAlpha = 1.;
    vec3 emissiveTerm = vec3(0.);

    if (terrainMode == 2) {
        vec4 splat = texture(aoMap, fragUv);
        float sumW = max(0.001, splat.r + splat.g + splat.b + splat.a);
        splat /= sumW;
        vec3 l0 = sampleTriplanar(albedoMap, worldTexPos, n, uvScale);
        vec3 l1 = sampleTriplanar(detailMap, worldTexPos, n, uvScale * 1.05);
        vec3 l2 = sampleTriplanar(roughnessMap, worldTexPos, n, uvScale * .78);
        vec3 l3 = sampleTriplanar(emissiveMap, worldTexPos, n, uvScale * 1.12);
        vec3 surface = l0 * splat.r + l1 * splat.g + l2 * splat.b + l3 * splat.a;
        baseLinear = surface * srgbToLinear(albedo) * srgbToLinear(vTint);
        effRoughness = clamp(roughness, .04, 1.);
    } else if (terrainMode != 0) {
        vec3 grassCol = sampleTriplanar(albedoMap, worldTexPos, n, uvScale);
        vec3 cliffCol = sampleTriplanar(roughnessMap, worldTexPos, n, uvScale * .75);
        vec3 dirtCol = sampleTriplanar(detailMap, worldTexPos, n, uvScale * 1.05);
        float cliffW = 1. - smoothstep(.56, .85, n.y);
        float dryW = smoothstep(.02, .24, albedo.r - albedo.g * .88);
        vec3 surface = mix(mix(grassCol, dirtCol, dryW), cliffCol, cliffW);
        float macro = .90 + .16 * sin(worldTexPos.x * .11) * cos(worldTexPos.z * .11);
        baseLinear *= mix(vec3(1.), surface * 1.45 * macro, .78);
        effRoughness = mix(.88, .82, cliffW);
    } else if (hasAlbedoMap != 0 || hasRoughnessMap != 0 || hasNormalMap != 0 ||
               hasHeightMap != 0 || hasEmissiveMap != 0 || hasAoMap != 0) {
        if (useTriplanar != 0) {
            vec3 geomN = n;
            if (hasAlbedoMap != 0) {
                vec4 aS = sampleTriplanar4(albedoMap, worldTexPos, geomN, uvScale);
                baseLinear *= aS.rgb;
                texAlpha = aS.a;
            }
            if (hasRoughnessMap != 0) {
                vec3 rm = sampleTriplanar(roughnessMap, worldTexPos, geomN, uvScale);
                effRoughness = clamp(effRoughness * rm.r, .04, 1.);
                if (packedMr != 0)
                    effMetallic = clamp(effMetallic * rm.g, 0., 1.);
            }
            if (hasAoMap != 0) {
                float aoSample = sampleTriplanar(aoMap, worldTexPos, geomN, uvScale).r;
                matAo = mix(1., aoSample, aoStrength);
            }
            if (hasEmissiveMap != 0)
                emissiveTerm = sampleTriplanar(emissiveMap, worldTexPos, geomN, uvScale) * emissiveColor;
            if (hasNormalMap != 0 && normalStrength > .0001)
                n = sampleTriplanarNormal(normalMap, worldTexPos, geomN, uvScale, normalStrength);
        } else {
            vec2 boxUv = abs(localNormal.y) > .5 ? localPos.xz
                       : abs(localNormal.x) > .5 ? localPos.zy : localPos.xy;
            vec2 tc = (hasUv != 0 ? fragUv : boxUv) * uvScale;
            mat3 TBN;
            bool hasTbn = (hasHeightMap != 0 || hasNormalMap != 0)
                              ? buildCotangentFrame(n, p, tc, TBN)
                              : false;
            if (hasHeightMap != 0 && heightScale > .0001 && hasTbn) {
                vec3 viewTs = normalize(vec3(dot(V, TBN[0]), dot(V, TBN[1]), dot(V, TBN[2])));
                tc = parallaxUv(tc, viewTs, heightScale);
            }
            if (hasAlbedoMap != 0) {
                vec4 aS = texture(albedoMap, tc);
                baseLinear *= aS.rgb;
                texAlpha = aS.a;
            }
            if (hasRoughnessMap != 0) {
                vec4 rm = texture(roughnessMap, tc);
                effRoughness = clamp(effRoughness * rm.r, .04, 1.);
                if (packedMr != 0)
                    effMetallic = clamp(effMetallic * rm.g, 0., 1.);
            }
            if (hasAoMap != 0)
                matAo = mix(1., texture(aoMap, tc).r, aoStrength);
            if (hasEmissiveMap != 0)
                emissiveTerm = texture(emissiveMap, tc).rgb * emissiveColor;
            if (hasNormalMap != 0 && normalStrength > .0001 && hasTbn) {
                vec3 tn = texture(normalMap, tc).xyz * 2. - 1.;
                tn.xy *= normalStrength;
                n = normalize(TBN * tn);
            }
        }
    }

    float effAlpha = clamp(texAlpha * opacity, 0., 1.);
    if (alphaMode == 1 && effAlpha < alphaCutoff)
        discard;

    vec3 fill = mix(groundFill, ambient, clamp(.5 + .5 * n.y, 0., 1.));
    float sunVis = visibility(shadowEnabled, cascadeCount, dx0, dy0, dx1, dy1);
    vec3 lit;
    float outAlpha = 1.;
    if (pbrEnabled == 0) {
        float incidence = max(dot(n, sunDirection), 0.);
        vec3 lighting = fill * matAo + sunlight * (incidence * sunVis);
        for (int i = 0; i < lightCount; ++i) {
            vec3 delta = lampPosRange[i].xyz - p;
            float d = length(delta);
            vec3 L = delta / max(d, .0001);
            float fade = max(1. - d / lampPosRange[i].w, 0.);
            float outerCos = lampDirOuter[i].w;
            float innerCos = lampColInner[i].w;
            float spot = outerCos > -.99 ? smoothstep(outerCos, innerCos, dot(-L, lampDirOuter[i].xyz)) : 1.;
            lighting += lampColInner[i].xyz * max(dot(n, L), 0.) * fade * fade * spot;
        }
        lit = baseLinear * (lighting + vEmission) + emissiveTerm;
        outAlpha = alphaMode == 2 ? effAlpha : 1.;
    } else {
        float NdotV = clamp(dot(n, V), 1e-4, 1.);
        float oneMinusNV = 1. - NdotV;
        float f2 = oneMinusNV * oneMinusNV;
        float f5 = f2 * f2 * oneMinusNV;
        vec3 F0 = mix(vec3(.04), baseLinear, effMetallic);
        vec3 Fenv = F0 + (max(vec3(1. - effRoughness), F0) - F0) * f5;
        vec3 diffuseAmbient = (1. - Fenv) * (1. - effMetallic) * baseLinear * fill * matAo;
        vec3 direct = evalBrdf(baseLinear, n, V, sunDirection, effRoughness, effMetallic) * sunlight * sunVis;
        for (int i = 0; i < lightCount; ++i) {
            vec3 delta = lampPosRange[i].xyz - p;
            float d = length(delta);
            vec3 L = delta / max(d, .0001);
            float fade = max(1. - d / lampPosRange[i].w, 0.);
            float outerCos = lampDirOuter[i].w;
            float innerCos = lampColInner[i].w;
            float spot = outerCos > -.99 ? smoothstep(outerCos, innerCos, dot(-L, lampDirOuter[i].xyz)) : 1.;
            direct += evalBrdf(baseLinear, n, V, L, effRoughness, effMetallic) * lampColInner[i].xyz * fade * fade * spot;
        }
        vec3 R = reflect(-V, n);
        float mip = effRoughness * 6.;
        vec3 env = textureLod(skyEnv, R, mip).rgb;
        if (vProbeBlend > .001)
            env = mix(env, textureLod(localEnv, R, mip).rgb, vProbeBlend);
        float gloss = (1. - effRoughness) * (1. - effRoughness);
        vec3 envSpec = env * Fenv * envIntensity * mix(.12, 1., gloss) * matAo;
        lit = diffuseAmbient + direct + envSpec + baseLinear * vEmission + emissiveTerm;
)") + R"(
        if (alphaMode == 2) {
            // Fresnel boosts grazing reflection opacity on clear glass while keeping straight-on clear.
            float fresnelAlpha = max(Fenv.r, max(Fenv.g, Fenv.b)) * gloss * .85;
            outAlpha = clamp(effAlpha + fresnelAlpha * (1. - effAlpha), 0., 1.);
        }

        if (planarWater != 0) {
            vec2 screenUv = gl_FragCoord.xy * invViewport;
            vec2 ripple = vec2(sin(worldTexPos.x * 2.4 + timeSec * 1.9),
                               cos(worldTexPos.z * 2.6 - timeSec * 1.5)) * .0035;
            vec2 refUv = clamp(vec2(screenUv.x, 1. - screenUv.y) + ripple, vec2(.002), vec2(.998));
            vec3 waterRef = texture(planarTex, refUv).rgb;
            float fresnel = .04 + .96 * f5;
            lit = mix(lit, waterRef, clamp(fresnel * .92, .08, .92));
        }
    }

    vec3 outLinear = applyAtmosphericFog(lit, p, depth, horizon, fogColor, sunDirection, sunlight);
    pixel = vec4(linearOutput != 0 ? outLinear : toDisplay(outLinear), outAlpha);
})";

// ---------------------------------------------------------------------------
// Dynamic Rayleigh/Mie Atmospheric Sky Shader (Clouds + Sunset + Stars + Moon)
// ---------------------------------------------------------------------------
inline constexpr auto skyVertex = R"(#version 330 core
layout(location=0) in vec3 position;
out vec2 uv;
void main() {
    uv = position.xy;
    gl_Position = vec4(uv, 1., 1.);
})";

inline constexpr auto skyFragment = R"(#version 330 core
in vec2 uv;
out vec4 pixel;
uniform vec3 forward, right, sunDirection, sunlight, horizonColor, zenithColor, heightFogColor;
uniform float aspect, focal, timeSec, cloudCoverage, cloudSpeed, heightFogDensity;
uniform int linearOutput, nightStars;

float hash21(vec2 p) {
    p = fract(p * vec2(234.34, 435.345));
    p += dot(p, p + 34.23);
    return fract(p.x * p.y);
}
float vnoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3. - 2. * f);
    float a = hash21(i), b = hash21(i + vec2(1, 0));
    float c = hash21(i + vec2(0, 1)), d = hash21(i + vec2(1, 1));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}
float cloudFbm(vec2 p) {
    float s = 0., a = .5;
    for (int i = 0; i < 4; ++i) {
        s += a * vnoise(p);
        p = p * 2.04 + vec2(13.1, 7.7);
        a *= .5;
    }
    return s;
}
void main() {
    vec3 ray = normalize(forward + right * uv.x * aspect / focal + cross(right, forward) * uv.y / focal);
    float elev = clamp(ray.y, 0., 1.);
    vec3 sky = mix(horizonColor, zenithColor, pow(max(smoothstep(0., .82, elev), 1e-7), .82));

    // Warm Mie sunset/horizon scattering when sun is low
    float sunElev = (sunDirection.y - .08) / .18;
    float sunsetBand = exp(-(sunElev * sunElev)) * (1. - smoothstep(0., .42, elev));
    float alignment = max(dot(ray, sunDirection), 0.);
    vec3 sunsetGlow = vec3(1.0, .42, .12) * sunsetBand * (.08 + .22 * pow(alignment, 4.));
    float disc = smoothstep(.99991, .99997, alignment);
    vec3 linear = sky + sunsetGlow * clamp(length(sunlight) * .55, 0., 1.) +
                  sunlight * (.15 * pow(alignment, 60.) + 2. * disc);

    // Optional scrolling sky-dome clouds
    if (cloudCoverage > .005 && ray.y > .02) {
        vec2 cloudUv = ray.xz / (ray.y + .18) * 1.15 + vec2(timeSec * cloudSpeed, timeSec * cloudSpeed * .35);
        float c = cloudFbm(cloudUv);
        float density = smoothstep(1. - cloudCoverage, 1. - cloudCoverage * .25 + .12, c);
        density *= smoothstep(.02, .22, ray.y);
        float sunLit = .55 + .45 * pow(alignment, 4.);
        vec3 cloudCol = mix(horizonColor * 1.15, vec3(1.0, .96, .90) * max(length(sunlight) * .8, .25),
                            sunLit * .65) + sunsetGlow * .8;
        linear = mix(linear, cloudCol, clamp(density * .82, 0., .85));
    }

    // Optional twilight/night starfield & moon opposite the sun
    if (nightStars != 0 && ray.y > 0.) {
        float nightVis = 1. - smoothstep(-.08, .12, sunDirection.y);
        if (nightVis > .01) {
            vec2 starUv = ray.xz / (ray.y + .35) * 95.;
            vec2 cell = floor(starUv);
            vec2 local = fract(starUv) - .5;
            float h = hash21(cell);
            if (h > .965) {
                float d = length(local);
                float twinkle = .72 + .28 * sin(timeSec * (2.5 + h * 9.) + h * 100.);
                float star = smoothstep(.18, .02, d) * ((h - .965) / .035) * twinkle;
                linear += vec3(.85, .92, 1.0) * (star * nightVis * 1.6 * smoothstep(0., .25, ray.y));
            }
            vec3 moonDir = normalize(-sunDirection + vec3(.12, .08, 0.));
            float mAlign = max(dot(ray, moonDir), 0.);
            float moonDisc = smoothstep(.9993, .99965, mAlign);
            float moonHalo = pow(mAlign, 45.) * .16;
            linear += vec3(.72, .82, 1.0) * ((moonDisc * 1.2 + moonHalo) * nightVis);
        }
    }

    // Seamless blend into exponential height fog along the horizon
    if (heightFogDensity > 1e-5) {
        float horizFog = 1. - smoothstep(-.02, .16, ray.y);
        float sunAmt = pow(alignment, 6.);
        vec3 mistCol = heightFogColor + sunlight * (sunAmt * .35);
        linear = mix(linear, mistCol, horizFog * clamp(heightFogDensity * 38., 0., .92));
    }

    if (linearOutput != 0) {
        pixel = vec4(linear, 1.);
        return;
    }
    vec3 clampedLin = max(linear, vec3(0.));
    pixel = vec4(mix(12.92 * clampedLin,
                     1.055 * pow(max(clampedLin, vec3(1e-7)), vec3(1. / 2.4)) - .055,
                     step(vec3(.0031308), clampedLin)),
                 1.);
})";

// ---------------------------------------------------------------------------
// GPU-Instanced HDR Particle Billboard Shader (Camera-facing & Velocity-Stretched)
// ---------------------------------------------------------------------------
inline constexpr auto particleVertex = R"(#version 330 core
layout(location=0) in vec2 corner;        // [-0.5, +0.5] quad corner
layout(location=1) in vec4 pPosSize;      // xyz = camera-rel world pos, w = size
layout(location=2) in vec4 pColorAlpha;   // rgb = linear HDR color, a = alpha
layout(location=3) in vec4 pVelRot;       // xyz = velocity (if stretch > 0), w = rot or -stretch

layout(std140) uniform FrameBlock {
    vec4 forwardAspect;
    vec4 rightFocal;
    vec4 projParams;
    vec4 sunDirTime;
    vec4 sunlightHorizon;
    vec4 ambientEnv;
    vec4 groundFillFlags;
    vec4 fogShadowFlags;
    vec4 clipPlane;
    vec4 lightX0SnapX;
    vec4 lightY0SnapY;
    vec4 lightZ0SnapZ;
    vec4 lightX1SnapX;
    vec4 lightY1SnapY;
    vec4 lightZ1SnapZ;
    vec4 lampPosRange[8];
    vec4 lampColInner[8];
    vec4 lampDirOuter[8];
    vec4 lightMeta;
    vec4 heightFogParams;
    vec4 heightFogColorSun;
    vec4 skyMeta;
};

out vec2 vUv;
out vec4 vColor;
out vec3 vRelPos;
out float vDepth;

void main() {
    vec3 fwd = forwardAspect.xyz;
    float aspect = forwardAspect.w;
    vec3 rgt = rightFocal.xyz;
    float focal = rightFocal.w;
    vec3 up = cross(rgt, fwd);

    float sz = pPosSize.w;
    vec3 axisX, axisY;
    if (pVelRot.w < -1e-4) {
        // Velocity-stretched billboard: align axisY along velocity projected onto view plane
        float stretch = -pVelRot.w;
        vec3 vProj = pVelRot.xyz - fwd * dot(pVelRot.xyz, fwd);
        float vLen = length(vProj);
        vec3 dir = vLen > 1e-3 ? (vProj / vLen) : up;
        vec3 side = normalize(cross(dir, fwd));
        axisX = side * sz;
        axisY = dir * max(sz, sz + vLen * stretch);
    } else {
        float c = cos(pVelRot.w), s = sin(pVelRot.w);
        axisX = (rgt * c + up * s) * sz;
        axisY = (-rgt * s + up * c) * sz;
    }

    vec3 rel = pPosSize.xyz + axisX * corner.x + axisY * corner.y;
    vRelPos = rel;
    vDepth = dot(rel, fwd);
    gl_Position = vec4(dot(rel, rgt) * focal / aspect, dot(rel, up) * focal,
                       projParams.x * vDepth + projParams.y, vDepth);
    gl_ClipDistance[0] = dot(vec4(rel, 1.0), clipPlane);
    vUv = corner + 0.5;
    vColor = pColorAlpha;
})";

inline constexpr auto particleFragment = R"(#version 330 core
layout(std140) uniform FrameBlock {
    vec4 forwardAspect;
    vec4 rightFocal;
    vec4 projParams;
    vec4 sunDirTime;
    vec4 sunlightHorizon;
    vec4 ambientEnv;
    vec4 groundFillFlags;
    vec4 fogShadowFlags;
    vec4 clipPlane;
    vec4 lightX0SnapX;
    vec4 lightY0SnapY;
    vec4 lightZ0SnapZ;
    vec4 lightX1SnapX;
    vec4 lightY1SnapY;
    vec4 lightZ1SnapZ;
    vec4 lampPosRange[8];
    vec4 lampColInner[8];
    vec4 lampDirOuter[8];
    vec4 lightMeta;
    vec4 heightFogParams;
    vec4 heightFogColorSun;
    vec4 skyMeta;
};

in vec2 vUv;
in vec4 vColor;
in vec3 vRelPos;
in float vDepth;
uniform sampler2D spriteTex;
uniform int isAdditive;
out vec4 pixel;

vec3 toDisplay(vec3 c) {
    c = max(c, vec3(0.));
    return mix(c * 12.92, 1.055 * pow(max(c, vec3(1e-7)), vec3(1. / 2.4)) - .055,
               step(vec3(.0031308), c));
}
void main() {
    vec4 tex = texture(spriteTex, vUv);
    float a = tex.a * vColor.a;
    if (a < .004)
        discard;
    vec3 col = tex.rgb * vColor.rgb;
    float horizon = sunlightHorizon.w;
    float distFade = smoothstep(.13 * horizon, horizon, max(vDepth, 0.));
    if (isAdditive != 0) {
        col *= (1. - distFade);
    } else {
        col = mix(col, fogShadowFlags.xyz, distFade);
    }
    int linearOut = int(groundFillFlags.w + .5);
    pixel = vec4(linearOut != 0 ? col : toDisplay(col), a);
})";

// ---------------------------------------------------------------------------
// 3D Ribbon Trail Shader (Reuses standard 9-float Vertex layout via GpuMesh)
// ---------------------------------------------------------------------------
inline constexpr auto trailVertex = R"(#version 330 core
layout(location=0) in vec3 relPos;     // Camera-relative position
layout(location=1) in vec3 alphaUv;    // x = alpha, y = u (along trail), z = v (across width)
layout(location=2) in vec3 hdrColor;   // Linear HDR color

layout(std140) uniform FrameBlock {
    vec4 forwardAspect;
    vec4 rightFocal;
    vec4 projParams;
    vec4 sunDirTime;
    vec4 sunlightHorizon;
    vec4 ambientEnv;
    vec4 groundFillFlags;
    vec4 fogShadowFlags;
    vec4 clipPlane;
    vec4 lightX0SnapX;
    vec4 lightY0SnapY;
    vec4 lightZ0SnapZ;
    vec4 lightX1SnapX;
    vec4 lightY1SnapY;
    vec4 lightZ1SnapZ;
    vec4 lampPosRange[8];
    vec4 lampColInner[8];
    vec4 lampDirOuter[8];
    vec4 lightMeta;
    vec4 heightFogParams;
    vec4 heightFogColorSun;
    vec4 skyMeta;
};

out vec3 vColor;
out vec3 vAlphaUv;
void main() {
    vec3 fwd = forwardAspect.xyz;
    float aspect = forwardAspect.w;
    vec3 rgt = rightFocal.xyz;
    float focal = rightFocal.w;
    float d = dot(relPos, fwd);
    gl_Position = vec4(dot(relPos, rgt) * focal / aspect, dot(relPos, cross(rgt, fwd)) * focal,
                       projParams.x * d + projParams.y, d);
    gl_ClipDistance[0] = dot(vec4(relPos, 1.0), clipPlane);
    vColor = hdrColor;
    vAlphaUv = alphaUv;
})";

inline constexpr auto trailFragment = R"(#version 330 core
layout(std140) uniform FrameBlock {
    vec4 forwardAspect;
    vec4 rightFocal;
    vec4 projParams;
    vec4 sunDirTime;
    vec4 sunlightHorizon;
    vec4 ambientEnv;
    vec4 groundFillFlags;
    vec4 fogShadowFlags;
    vec4 clipPlane;
    vec4 lightX0SnapX;
    vec4 lightY0SnapY;
    vec4 lightZ0SnapZ;
    vec4 lightX1SnapX;
    vec4 lightY1SnapY;
    vec4 lightZ1SnapZ;
    vec4 lampPosRange[8];
    vec4 lampColInner[8];
    vec4 lampDirOuter[8];
    vec4 lightMeta;
    vec4 heightFogParams;
    vec4 heightFogColorSun;
    vec4 skyMeta;
};

in vec3 vColor;
in vec3 vAlphaUv;
out vec4 pixel;
vec3 toDisplay(vec3 c) {
    c = max(c, vec3(0.));
    return mix(c * 12.92, 1.055 * pow(max(c, vec3(1e-7)), vec3(1. / 2.4)) - .055,
               step(vec3(.0031308), c));
}
void main() {
    float edge = smoothstep(0., .28, vAlphaUv.z) * smoothstep(1., .72, vAlphaUv.z);
    float a = vAlphaUv.x * edge;
    if (a < .004)
        discard;
    int linearOut = int(groundFillFlags.w + .5);
    pixel = vec4(linearOut != 0 ? vColor : toDisplay(vColor), a);
})";

} // namespace sos::shaders
