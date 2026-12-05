#include "matrix/renderer3d/renderer3d.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Matrix {

namespace {

struct alignas(16) FrameCBData {
    float viewProj[16];
    float lightViewProj[16];
    float cameraPosAndFog[4];
    float sunDirAndShadow[4];
    float sunColorAndInt[4];
    float skyZenithAndAmb[4];
    float skyHorizonAndShadowTexel[4];
    float fogColorAndPointCount[4];
    float pointPosRange[8][4];
    float pointColorInt[8][4];
    float timeAndWeather[4];
    float camForwardAndAspect[4];
    float camRightAndPad[4];
    float camUpAndPad[4];
    float farLightViewProj[16];
    float atmosphereExtras[4]; // x=fogHeightFalloff, y=cloudCoverage, z=starIntensity, w=wetSurface
};

struct alignas(16) ObjectCBData {
    float model[16];
    float normalMat[16];
};

struct alignas(16) MaterialCBData {
    float albedoColor[4];
    float pbrParams[4];        // metallic, roughness, ao, receiveShadows
    float emissiveAndFlags[4]; // rgb=emissive, w=useNormalMap
    float customParams[4];     // x=shadingMode, y=windStrength, z=waterLevel, w=rimIntensity
    float extraParams[4];      // x=alphaCutoff, y=uvScale, z=clearcoat, w=useEmissiveTex
    float maskParams[4];       // x=useOrmAO, y=isAlphaBlend, z=0, w=0
};

struct alignas(16) SkinCBData {
    float skinInfo[4]; // x=1.0 if skinned
    float bones[kMaxSkinBones][16];
};

const std::array<RHI::VertexAttribute, 6>& defaultVertexAttributes() {
    static const std::array<RHI::VertexAttribute, 6> kAttribs = {{
        {"POSITION", 0, RHI::VertexAttribFormat::Float3, static_cast<std::uint32_t>(offsetof(Vertex3D, position))},
        {"NORMAL", 0, RHI::VertexAttribFormat::Float3, static_cast<std::uint32_t>(offsetof(Vertex3D, normal))},
        {"TEXCOORD", 0, RHI::VertexAttribFormat::Float2, static_cast<std::uint32_t>(offsetof(Vertex3D, uv))},
        {"TANGENT", 0, RHI::VertexAttribFormat::Float3, static_cast<std::uint32_t>(offsetof(Vertex3D, tangent))},
        {"BLENDINDICES", 0, RHI::VertexAttribFormat::UShort4, static_cast<std::uint32_t>(offsetof(Vertex3D, joints))},
        {"BLENDWEIGHT", 0, RHI::VertexAttribFormat::Float4, static_cast<std::uint32_t>(offsetof(Vertex3D, weights))},
    }};
    return kAttribs;
}

SkinCBData makeIdentitySkinCB() {
    SkinCBData scb{};
    const Mat4 ident = Mat4::identity();
    for (std::size_t i = 0; i < kMaxSkinBones; ++i) {
        std::memcpy(scb.bones[i], ident.m.data(), sizeof(scb.bones[i]));
    }
    return scb;
}

void fillSkinCBData(const std::vector<Mat4>& skinMatrices, SkinCBData& out) {
    out = SkinCBData{};
    if (skinMatrices.empty()) {
        return;
    }
    out.skinInfo[0] = 1.0f;
    const std::size_t count = std::min<std::size_t>(skinMatrices.size(), kMaxSkinBones);
    for (std::size_t i = 0; i < count; ++i) {
        std::memcpy(out.bones[i], skinMatrices[i].m.data(), sizeof(out.bones[i]));
    }
    if (count < kMaxSkinBones) {
        const Mat4 ident = Mat4::identity();
        for (std::size_t i = count; i < kMaxSkinBones; ++i) {
            std::memcpy(out.bones[i], ident.m.data(), sizeof(out.bones[i]));
        }
    }
}

void bindSkinConstantBuffer(RHI::IRHIDevice& device,
                            RHI::BufferHandle skinCb,
                            RHI::BufferHandle identitySkinCb,
                            const std::vector<Mat4>& skinMatrices) {
    if (skinMatrices.empty()) {
        device.setConstantBuffer(3, identitySkinCb);
        return;
    }
    SkinCBData scb{};
    fillSkinCBData(skinMatrices, scb);
    (void)device.updateBuffer(skinCb, 0, &scb, sizeof(scb));
    device.setConstantBuffer(3, skinCb);
}

constexpr const char* kShadowVertexHlsl = R"(
cbuffer FrameCB : register(b0)
{
    column_major float4x4 uViewProj;
    column_major float4x4 uLightViewProj;
};

cbuffer ObjectCB : register(b1)
{
    column_major float4x4 uModel;
    column_major float4x4 uNormalMat;
};

cbuffer SkinCB : register(b3)
{
    float4 uSkinInfo;
    column_major float4x4 uBones[128];
};

struct VSInput
{
    float3 pos    : POSITION;
    float3 norm   : NORMAL;
    float2 uv     : TEXCOORD0;
    float3 tang   : TANGENT;
    uint4  joints : BLENDINDICES0;
    float4 weights: BLENDWEIGHT0;
};

float4 VSMain(VSInput input) : SV_POSITION
{
    float4 localPos = float4(input.pos, 1.0f);
    if (uSkinInfo.x > 0.5f)
    {
        uint4 j = min(input.joints, uint4(127u, 127u, 127u, 127u));
        float4x4 sm = uBones[j.x] * input.weights.x +
                      uBones[j.y] * input.weights.y +
                      uBones[j.z] * input.weights.z +
                      uBones[j.w] * input.weights.w;
        localPos = mul(sm, localPos);
    }
    float4 worldPos = mul(uModel, localPos);
    return mul(uLightViewProj, worldPos);
}
)";

constexpr const char* kShadowPixelHlsl = R"(
void PSMain() {}
)";

constexpr const char* kPbrVertexHlsl = R"(
cbuffer FrameCB : register(b0)
{
    column_major float4x4 uViewProj;
    column_major float4x4 uLightViewProj;
    float4 uCameraPosAndFog;
    float4 uSunDirAndShadow;
    float4 uSunColorAndInt;
    float4 uSkyZenithAndAmb;
    float4 uSkyHorizonAndTexel;
    float4 uFogColorAndPointCount;
    float4 uPointPosRange[8];
    float4 uPointColorInt[8];
    float4 uTimeAndWeather;
    float4 uCamForwardAndAspect;
    float4 uCamRightAndPad;
    float4 uCamUpAndPad;
    column_major float4x4 uFarLightViewProj;
    float4 uAtmosphereExtras;
};

cbuffer ObjectCB : register(b1)
{
    column_major float4x4 uModel;
    column_major float4x4 uNormalMat;
};

cbuffer MaterialCB : register(b2)
{
    float4 uAlbedoColor;
    float4 uPbrParams;
    float4 uEmissiveAndFlags;
    float4 uCustomParams;
    float4 uExtraParams;
    float4 uMaskParams;
};

cbuffer SkinCB : register(b3)
{
    float4 uSkinInfo;
    column_major float4x4 uBones[128];
};

struct VSInput
{
    float3 pos    : POSITION;
    float3 norm   : NORMAL;
    float2 uv     : TEXCOORD0;
    float3 tang   : TANGENT;
    uint4  joints : BLENDINDICES0;
    float4 weights: BLENDWEIGHT0;
};

struct PSInput
{
    float4 clipPos    : SV_POSITION;
    float3 worldPos   : TEXCOORD0;
    float3 normalW    : TEXCOORD1;
    float2 uv         : TEXCOORD2;
    float3 tangentW   : TEXCOORD3;
    float4 shadowPos  : TEXCOORD4;
    float4 shadowPos1 : TEXCOORD5;
};

PSInput VSMain(VSInput input)
{
    PSInput o;
    float4 localPos = float4(input.pos, 1.0f);
    float3 localNorm = input.norm;
    float3 localTang = input.tang;
    if (uSkinInfo.x > 0.5f)
    {
        uint4 j = min(input.joints, uint4(127u, 127u, 127u, 127u));
        float4x4 sm = uBones[j.x] * input.weights.x +
                      uBones[j.y] * input.weights.y +
                      uBones[j.z] * input.weights.z +
                      uBones[j.w] * input.weights.w;
        localPos = mul(sm, localPos);
        localNorm = mul((float3x3)sm, localNorm);
        localTang = mul((float3x3)sm, localTang);
    }
    float4 wp = mul(uModel, localPos);
    if (uCustomParams.x > 2.5f && uCustomParams.x < 3.5f)
    {
        float windMag = uCustomParams.y * uTimeAndWeather.z;
        float heightWeight = saturate(input.pos.y * 0.5f + 0.5f);
        float phase = uTimeAndWeather.x * 2.4f + wp.x * 0.65f + wp.z * 0.52f;
        wp.x += sin(phase) * 0.08f * windMag * heightWeight;
        wp.z += cos(phase * 0.85f) * 0.06f * windMag * heightWeight;
    }
    o.clipPos = mul(uViewProj, wp);
    o.worldPos = wp.xyz;
    o.normalW = normalize(mul((float3x3)uNormalMat, localNorm));
    o.tangentW = normalize(mul((float3x3)uModel, localTang));
    o.uv = input.uv * max(uExtraParams.y, 1e-4f);
    o.shadowPos = mul(uLightViewProj, wp);
    o.shadowPos1 = mul(uFarLightViewProj, wp);
    return o;
}
)";

constexpr const char* kPbrPixelHlsl = R"(
Texture2D uAlbedoTex   : register(t0);
Texture2D uNormalTex   : register(t1);
Texture2D uMetalRough  : register(t2);
Texture2D uEmissiveTex : register(t3);
Texture2D uShadowMap   : register(t4);

SamplerState uPointSampler  : register(s0);
SamplerState uLinearSampler : register(s1);
SamplerComparisonState uShadowSampler : register(s2);

cbuffer FrameCB : register(b0)
{
    column_major float4x4 uViewProj;
    column_major float4x4 uLightViewProj;
    float4 uCameraPosAndFog;
    float4 uSunDirAndShadow;
    float4 uSunColorAndInt;
    float4 uSkyZenithAndAmb;
    float4 uSkyHorizonAndTexel;
    float4 uFogColorAndPointCount;
    float4 uPointPosRange[8];
    float4 uPointColorInt[8];
    float4 uTimeAndWeather;
    float4 uCamForwardAndAspect;
    float4 uCamRightAndPad;
    float4 uCamUpAndPad;
    column_major float4x4 uFarLightViewProj;
    float4 uAtmosphereExtras;
};

cbuffer MaterialCB : register(b2)
{
    float4 uAlbedoColor;
    float4 uPbrParams;
    float4 uEmissiveAndFlags;
    float4 uCustomParams;
    float4 uExtraParams;
    float4 uMaskParams;
};

struct PSInput
{
    float4 clipPos    : SV_POSITION;
    float3 worldPos   : TEXCOORD0;
    float3 normalW    : TEXCOORD1;
    float2 uv         : TEXCOORD2;
    float3 tangentW   : TEXCOORD3;
    float4 shadowPos  : TEXCOORD4;
    float4 shadowPos1 : TEXCOORD5;
};

static const float PI = 3.14159265359f;

float Hash21(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.x + p3.y) * p3.z);
}

float ValueNoise2D(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    float a = Hash21(i);
    float b = Hash21(i + float2(1.0f, 0.0f));
    float c = Hash21(i + float2(0.0f, 1.0f));
    float d = Hash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float DistributionGGX(float3 N, float3 H, float roughness)
{
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0f);
    float NdotH2 = NdotH * NdotH;
    float denom = (NdotH2 * (a2 - 1.0f) + 1.0f);
    denom = PI * denom * denom;
    return a2 / max(denom, 1e-5f);
}

float GeometrySchlickGGX(float NdotV, float roughness)
{
    float r = roughness + 1.0f;
    float k = (r * r) / 8.0f;
    return NdotV / max(NdotV * (1.0f - k) + k, 1e-5f);
}

float GeometrySmith(float3 N, float3 V, float3 L, float roughness)
{
    return GeometrySchlickGGX(max(dot(N, V), 0.0f), roughness) *
           GeometrySchlickGGX(max(dot(N, L), 0.0f), roughness);
}

float3 FresnelSchlick(float cosTheta, float3 F0)
{
    return F0 + (1.0f - F0) * pow(clamp(1.0f - cosTheta, 0.0f, 1.0f), 5.0f);
}

float SampleShadowAtlasRegion(float2 localUv, float compareDepth, float xMin, float xMax, float bias)
{
    float2 uv = float2(xMin + localUv.x * 0.5f, localUv.y);
    float texelX = uSkyHorizonAndTexel.w * 0.5f;
    float texelY = uSkyHorizonAndTexel.w;
    static const float2 kTaps[5] = {
        float2(0.0f, 0.0f),
        float2(-0.85f, -0.55f),
        float2( 0.85f, -0.55f),
        float2(-0.55f,  0.85f),
        float2( 0.55f,  0.85f),
    };
    float shadow = 0.0f;
    [unroll]
    for (int t = 0; t < 5; ++t)
    {
        float2 sUv = float2(clamp(uv.x + kTaps[t].x * texelX, xMin + 0.0005f, xMax - 0.0005f),
                            clamp(uv.y + kTaps[t].y * texelY, 0.0005f, 0.9995f));
        shadow += uShadowMap.SampleCmpLevelZero(uShadowSampler, sUv, compareDepth - bias);
    }
    return shadow * 0.2f;
}

float SampleShadowPCF(float4 shadowPos0, float4 shadowPos1)
{
    float3 proj0 = shadowPos0.xyz / max(shadowPos0.w, 1e-5f);
    float2 uv0 = float2(proj0.x * 0.5f + 0.5f, -proj0.y * 0.5f + 0.5f);
    bool in0 = (uv0.x >= 0.0f && uv0.x <= 1.0f && uv0.y >= 0.0f && uv0.y <= 1.0f && proj0.z >= 0.0f && proj0.z <= 1.0f);
    if (in0)
    {
        float s0 = SampleShadowAtlasRegion(uv0, proj0.z, 0.0f, 0.5f, 0.0012f);
        float edge = max(abs(proj0.x), abs(proj0.y));
        if (edge < 0.90f)
        {
            return s0;
        }
        float3 proj1 = shadowPos1.xyz / max(shadowPos1.w, 1e-5f);
        float2 uv1 = float2(proj1.x * 0.5f + 0.5f, -proj1.y * 0.5f + 0.5f);
        bool in1 = (uv1.x >= 0.0f && uv1.x <= 1.0f && uv1.y >= 0.0f && uv1.y <= 1.0f && proj1.z >= 0.0f && proj1.z <= 1.0f);
        float s1 = in1 ? uShadowMap.SampleCmpLevelZero(uShadowSampler, float2(0.5f + uv1.x * 0.5f, uv1.y), proj1.z - 0.0022f) : 1.0f;
        return lerp(s0, s1, smoothstep(0.90f, 0.99f, edge));
    }

    float3 proj1 = shadowPos1.xyz / max(shadowPos1.w, 1e-5f);
    float2 uv1 = float2(proj1.x * 0.5f + 0.5f, -proj1.y * 0.5f + 0.5f);
    bool in1 = (uv1.x >= 0.0f && uv1.x <= 1.0f && uv1.y >= 0.0f && uv1.y <= 1.0f && proj1.z >= 0.0f && proj1.z <= 1.0f);
    return in1 ? SampleShadowAtlasRegion(uv1, proj1.z, 0.5f, 1.0f, 0.0022f) : 1.0f;
}

float3 EvalLightBRDF(float3 N, float3 V, float3 L, float3 radiance, float3 albedo, float metallic, float roughness, float3 F0, float clearcoat)
{
    float3 H = normalize(V + L);
    float NDF = DistributionGGX(N, H, roughness);
    float G = GeometrySmith(N, V, L, roughness);
    float3 F = FresnelSchlick(max(dot(H, V), 0.0f), F0);

    float3 numerator = NDF * G * F;
    float denom = 4.0f * max(dot(N, V), 0.0f) * max(dot(N, L), 0.0f) + 0.0001f;
    float3 specular = numerator / denom;

    float3 kS = F;
    float3 kD = (1.0f - kS) * (1.0f - metallic);
    float NdotL = max(dot(N, L), 0.0f);
    float3 lit = (kD * albedo / PI + specular) * radiance * NdotL;

    if (clearcoat > 0.01f)
    {
        float ccD = DistributionGGX(N, H, 0.07f);
        float ccG = GeometrySmith(N, V, L, 0.07f);
        float ccF = FresnelSchlick(max(dot(H, V), 0.0f), float3(0.04f, 0.04f, 0.04f)).r;
        lit += clearcoat * (ccD * ccG * ccF / denom) * radiance * NdotL;
    }
    return lit;
}

float4 PSMain(PSInput input) : SV_TARGET
{
    float4 texCol = uAlbedoTex.Sample(uLinearSampler, input.uv);
    float4 baseCol = texCol * uAlbedoColor;
    float cutoff = max(uExtraParams.x, 0.01f);
    if (baseCol.a < cutoff)
    {
        discard;
    }

    int shadingMode = (int)(uCustomParams.x + 0.5f);
    float3 albedo = pow(max(baseCol.rgb, 0.0f), 2.2f);
    float4 mrSample = uMetalRough.Sample(uLinearSampler, input.uv);
    float metallic = clamp(uPbrParams.x * mrSample.b, 0.0f, 1.0f);
    float roughness = clamp(uPbrParams.y * mrSample.g, 0.045f, 1.0f);
    float ao = clamp(uPbrParams.z, 0.0f, 1.0f);
    if (uMaskParams.x > 0.5f)
    {
        ao *= saturate(mrSample.r);
    }

    float3 N = normalize(input.normalW);
    if (uEmissiveAndFlags.w > 0.5f)
    {
        float3 T = normalize(input.tangentW - N * dot(N, input.tangentW));
        float3 B = cross(N, T);
        float3 nMap = uNormalTex.Sample(uLinearSampler, input.uv).xyz * 2.0f - 1.0f;
        N = normalize(nMap.x * T + nMap.y * B + nMap.z * N);
    }

    // Wet street/ground puddle micro-reflection modulation when wetSurface > 0
    float wet = saturate(uAtmosphereExtras.w);
    float localClearcoat = uExtraParams.z;
    if (wet > 0.01f && N.y > 0.85f && shadingMode == 0)
    {
        float puddleN = ValueNoise2D(input.worldPos.xz * 0.095f) * 0.65f +
                        ValueNoise2D(input.worldPos.xz * 0.27f) * 0.35f;
        float puddle = smoothstep(0.42f, 0.72f, puddleN) * wet;
        albedo *= lerp(1.0f, 0.58f, puddle);
        roughness = lerp(roughness, 0.075f, puddle);
        localClearcoat = max(localClearcoat, puddle * 0.85f);
    }

    if (shadingMode == 1)
    {
        float slope = saturate(N.y);
        float3 grassCol = float3(0.11f, 0.28f, 0.07f);
        float3 rockCol  = float3(0.24f, 0.22f, 0.20f);
        float3 snowCol  = float3(0.86f, 0.89f, 0.94f);
        float3 terrainTint = lerp(rockCol, grassCol, smoothstep(0.55f, 0.85f, slope));
        terrainTint = lerp(terrainTint, snowCol, smoothstep(14.0f, 28.0f, input.worldPos.y) * smoothstep(0.45f, 0.75f, slope));
        albedo *= lerp(float3(1.0f, 1.0f, 1.0f), terrainTint * 2.2f, 0.65f);
        roughness = clamp(lerp(roughness, 0.92f, 0.5f), 0.045f, 1.0f);
    }
    else if (shadingMode == 2)
    {
        float t = uTimeAndWeather.x;
        float w1 = sin(input.worldPos.x * 1.4f + t * 2.1f) * cos(input.worldPos.z * 1.2f - t * 1.7f);
        float w2 = cos(input.worldPos.x * 2.7f - t * 2.9f) * sin(input.worldPos.z * 2.3f + t * 2.4f);
        N = normalize(N + float3(w1 * 0.08f, 0.0f, w2 * 0.08f));
        roughness = clamp(min(roughness, 0.12f), 0.045f, 1.0f);
        float crest = smoothstep(0.35f, 0.95f, abs(w1 + w2) * 0.5f);
        albedo = lerp(albedo, float3(0.85f, 0.93f, 0.98f), crest * 0.25f);
    }

    float3 V = normalize(uCameraPosAndFog.xyz - input.worldPos);
    float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);

    float3 Lo = float3(0.0f, 0.0f, 0.0f);
    float3 Lsun = normalize(-uSunDirAndShadow.xyz);
    float shadowFactor = (uSunDirAndShadow.w > 0.5f && uPbrParams.w > 0.5f) ? SampleShadowPCF(input.shadowPos, input.shadowPos1) : 1.0f;
    float3 sunRad = uSunColorAndInt.rgb * uSunColorAndInt.w * shadowFactor;
    Lo += EvalLightBRDF(N, V, Lsun, sunRad, albedo, metallic, roughness, F0, localClearcoat);

    int pCount = (int)uFogColorAndPointCount.w;
    for (int i = 0; i < 8; ++i)
    {
        if (i >= pCount) break;
        float3 toLight = uPointPosRange[i].xyz - input.worldPos;
        float dist = length(toLight);
        float range = max(uPointPosRange[i].w, 0.01f);
        if (dist < range)
        {
            float3 Lp = toLight / max(dist, 1e-4f);
            float atten = saturate(1.0f - (dist / range));
            atten *= atten;
            float3 rad = uPointColorInt[i].rgb * (uPointColorInt[i].w * atten);
            Lo += EvalLightBRDF(N, V, Lp, rad, albedo, metallic, roughness, F0, localClearcoat);
        }
    }

    float hemi = N.y * 0.5f + 0.5f;
    float3 horizonLin = pow(max(uSkyHorizonAndTexel.rgb, 0.0f), 2.2f);
    float3 zenithLin = pow(max(uSkyZenithAndAmb.rgb, 0.0f), 2.2f);
    float3 skyAmb = lerp(horizonLin * 0.55f, zenithLin, hemi);
    float3 ambient = skyAmb * uSkyZenithAndAmb.w * albedo * ao;

    // Specular sky environment bounce (gives cars/glass/wet streets glossy horizon reflection!)
    float3 R = reflect(-V, N);
    float envH = saturate(R.y * 0.65f + 0.25f);
    float3 envRefl = lerp(horizonLin, zenithLin, envH);
    float3 fres = FresnelSchlick(max(dot(N, V), 0.0f), max(F0, float3(localClearcoat * 0.04f, localClearcoat * 0.04f, localClearcoat * 0.04f)));
    ambient += envRefl * fres * (1.0f - roughness * 0.85f) * (0.45f + localClearcoat * 0.9f + metallic * 0.5f) * ao;

    float3 extra = float3(0.0f, 0.0f, 0.0f);
    if (shadingMode == 3)
    {
        float backLight = pow(saturate(dot(-V, Lsun)), 3.0f);
        extra += albedo * uSunColorAndInt.rgb * (uSunColorAndInt.w * 0.22f * backLight * shadowFactor);
    }
    if (uCustomParams.w > 0.001f)
    {
        float rim = pow(1.0f - saturate(dot(N, V)), 4.0f);
        extra += uSkyHorizonAndTexel.rgb * (rim * uCustomParams.w * 0.35f);
    }

    float3 emissive = uEmissiveAndFlags.rgb;
    if (uExtraParams.w > 0.5f)
    {
        float3 emTex = pow(max(uEmissiveTex.Sample(uLinearSampler, input.uv).rgb, 0.0f), 2.2f);
        emissive *= emTex;
    }

    float3 color = ambient + Lo + extra + emissive;

    // Atmospheric distance + height fog with directional solar in-scattering
    float3 viewVec = input.worldPos - uCameraPosAndFog.xyz;
    float viewDist = length(viewVec);
    float heightFactor = (uAtmosphereExtras.x > 0.0001f) ? exp(-max(0.0f, input.worldPos.y) * uAtmosphereExtras.x) : 1.0f;
    float fogFactor = 1.0f - exp(-pow(viewDist * uCameraPosAndFog.w * (0.55f + 0.45f * heightFactor), 1.65f));
    float3 fogLin = pow(max(uFogColorAndPointCount.rgb, 0.0f), 2.2f);
    float3 viewDir = viewVec / max(viewDist, 1e-4f);
    float inScatter = pow(max(dot(viewDir, Lsun), 0.0f), 6.0f);
    fogLin += uSunColorAndInt.rgb * (uSunColorAndInt.w * 0.14f * inScatter);
    color = lerp(color, fogLin, saturate(fogFactor));

    if (uCamUpAndPad.w < 0.5f)
    {
        // ACES filmic tone map + gamma for LDR swapchain
        color = (color * (2.51f * color + 0.03f)) / (color * (2.43f * color + 0.59f) + 0.14f);
        color = pow(saturate(color), 1.0f / 2.2f);
    }
    return float4(color, baseCol.a);
}
)";

constexpr const char* kDebugLineVertexHlsl = R"(
cbuffer DebugCB : register(b0)
{
    column_major float4x4 uViewProj;
};

struct VSInput
{
    float3 pos : POSITION;
    float4 col : COLOR0;
};

struct PSInput
{
    float4 pos : SV_POSITION;
    float4 col : COLOR0;
};

PSInput VSMain(VSInput input)
{
    PSInput o;
    o.pos = mul(uViewProj, float4(input.pos, 1.0f));
    o.col = input.col;
    return o;
}
)";

constexpr const char* kDebugLinePixelHlsl = R"(
struct PSInput
{
    float4 pos : SV_POSITION;
    float4 col : COLOR0;
};

float4 PSMain(PSInput input) : SV_TARGET
{
    return input.col;
}
)";

constexpr const char* kSkyVertexHlsl = R"(
struct VSOut
{
    float4 clipPos : SV_POSITION;
    float2 ndc     : TEXCOORD0;
};

VSOut VSMain(uint vid : SV_VertexID)
{
    VSOut o;
    float2 pos = float2((vid == 1u) ? 3.0f : -1.0f, (vid == 0u) ? 3.0f : -1.0f);
    o.clipPos = float4(pos, 1.0f, 1.0f);
    o.ndc = pos;
    return o;
}
)";

constexpr const char* kSkyPixelHlsl = R"(
cbuffer FrameCB : register(b0)
{
    column_major float4x4 uViewProj;
    column_major float4x4 uLightViewProj;
    float4 uCameraPosAndFog;
    float4 uSunDirAndShadow;
    float4 uSunColorAndInt;
    float4 uSkyZenithAndAmb;
    float4 uSkyHorizonAndTexel;
    float4 uFogColorAndPointCount;
    float4 uPointPosRange[8];
    float4 uPointColorInt[8];
    float4 uTimeAndWeather;
    float4 uCamForwardAndAspect;
    float4 uCamRightAndPad;
    float4 uCamUpAndPad;
    column_major float4x4 uFarLightViewProj;
    float4 uAtmosphereExtras;
};

struct VSOut
{
    float4 clipPos : SV_POSITION;
    float2 ndc     : TEXCOORD0;
};

float SkyHash(float2 p)
{
    float3 p3 = frac(float3(p.xyx) * 0.1031f);
    p3 += dot(p3, p3.yzx + 33.33f);
    return frac((p3.x + p3.y) * p3.z);
}

float SkyNoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    return lerp(lerp(SkyHash(i), SkyHash(i + float2(1.0f, 0.0f)), f.x),
                lerp(SkyHash(i + float2(0.0f, 1.0f)), SkyHash(i + float2(1.0f, 1.0f)), f.x), f.y);
}

float SkyFbm(float2 p)
{
    float v = 0.0f;
    float a = 0.5f;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        v += a * SkyNoise(p);
        p = p * 2.03f + float2(17.1f, 31.7f);
        a *= 0.5f;
    }
    return v;
}

float4 PSMain(VSOut input) : SV_TARGET
{
    float tanHalfFov = tan(uTimeAndWeather.w * 0.5f);
    float3 dir = normalize(
        uCamForwardAndAspect.xyz +
        uCamRightAndPad.xyz * (input.ndc.x * uCamForwardAndAspect.w * tanHalfFov) +
        uCamUpAndPad.xyz    * (input.ndc.y * tanHalfFov)
    );
    float h = saturate(dir.y * 0.85f + 0.08f);
    float3 zenith = pow(max(uSkyZenithAndAmb.rgb, 0.0f), 2.2f);
    float3 horizon = pow(max(uSkyHorizonAndTexel.rgb, 0.0f), 2.2f);
    float3 sky = lerp(horizon, zenith, pow(h, 0.65f));
    float3 sunDir = normalize(-uSunDirAndShadow.xyz);
    float sunCos = max(dot(dir, sunDir), 0.0f);
    float sunGlow = pow(sunCos, 12.0f) * 0.35f + pow(sunCos, 96.0f) * 1.15f + smoothstep(0.997f, 0.9994f, sunCos) * 4.5f;
    sky += uSunColorAndInt.rgb * sunGlow * max(0.2f, uSunColorAndInt.w * 0.35f);

    if (dir.y > 0.015f && uAtmosphereExtras.y > 0.01f)
    {
        float2 cloudUv = dir.xz / max(dir.y + 0.14f, 0.08f) * 1.45f + float2(uTimeAndWeather.x * 0.008f, uTimeAndWeather.x * 0.003f);
        float cov = SkyFbm(cloudUv) * 0.7f + SkyFbm(cloudUv * 2.3f + 5.2f) * 0.3f;
        float cloudAlpha = smoothstep(0.75f - uAtmosphereExtras.y * 0.45f, 0.92f, cov) * smoothstep(0.015f, 0.22f, dir.y);
        float3 cloudLit = lerp(horizon * 0.85f + zenith * 0.3f, uSunColorAndInt.rgb * 1.25f + horizon * 0.4f, pow(sunCos, 3.0f) * 0.65f + 0.25f);
        sky = lerp(sky, cloudLit, cloudAlpha * 0.68f);
    }

    if (dir.y > 0.05f && uAtmosphereExtras.z > 0.01f)
    {
        float starCell = SkyHash(floor(dir.xz / max(dir.y + 0.3f, 0.2f) * 140.0f));
        float starSpark = smoothstep(0.994f, 0.9995f, starCell) * saturate(dir.y * 2.0f) * uAtmosphereExtras.z;
        sky += float3(0.85f, 0.92f, 1.0f) * starSpark * 1.8f;
    }

    if (uCamUpAndPad.w < 0.5f)
    {
        sky = (sky * (2.51f * sky + 0.03f)) / (sky * (2.43f * sky + 0.59f) + 0.14f);
        sky = pow(saturate(sky), 1.0f / 2.2f);
    }
    return float4(sky, 1.0f);
}
)";

constexpr const char* kShadowVertexGlsl = R"(#version 300 es
precision highp float;
precision highp int;

layout(std140) uniform FrameCB {
    mat4 uViewProj;
    mat4 uLightViewProj;
};

layout(std140) uniform ObjectCB {
    mat4 uModel;
    mat4 uNormalMat;
};

layout(std140) uniform SkinCB {
    vec4 uSkinInfo;
    mat4 uBones[128];
};

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNorm;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec3 aTang;
layout(location = 4) in uvec4 aJoints;
layout(location = 5) in vec4 aWeights;

void main() {
    vec4 localPos = vec4(aPos, 1.0);
    if (uSkinInfo.x > 0.5) {
        uvec4 j = min(aJoints, uvec4(127u));
        mat4 sm = uBones[j.x] * aWeights.x +
                  uBones[j.y] * aWeights.y +
                  uBones[j.z] * aWeights.z +
                  uBones[j.w] * aWeights.w;
        localPos = sm * localPos;
    }
    vec4 worldPos = uModel * localPos;
    vec4 clip = uLightViewProj * worldPos;
    clip.z = clip.z * 2.0 - clip.w;
    gl_Position = clip;
}
)";

constexpr const char* kShadowPixelGlsl = R"(#version 300 es
precision highp float;
void main() {}
)";

constexpr const char* kPbrVertexGlsl = R"(#version 300 es
precision highp float;
precision highp int;

layout(std140) uniform FrameCB {
    mat4 uViewProj;
    mat4 uLightViewProj;
    vec4 uCameraPosAndFog;
    vec4 uSunDirAndShadow;
    vec4 uSunColorAndInt;
    vec4 uSkyZenithAndAmb;
    vec4 uSkyHorizonAndTexel;
    vec4 uFogColorAndPointCount;
    vec4 uPointPosRange[8];
    vec4 uPointColorInt[8];
    vec4 uTimeAndWeather;
    vec4 uCamForwardAndAspect;
    vec4 uCamRightAndPad;
    vec4 uCamUpAndPad;
    mat4 uFarLightViewProj;
    vec4 uAtmosphereExtras;
};

layout(std140) uniform ObjectCB {
    mat4 uModel;
    mat4 uNormalMat;
};

layout(std140) uniform MaterialCB {
    vec4 uAlbedoColor;
    vec4 uPbrParams;
    vec4 uEmissiveAndFlags;
    vec4 uCustomParams;
    vec4 uExtraParams;
    vec4 uMaskParams;
};

layout(std140) uniform SkinCB {
    vec4 uSkinInfo;
    mat4 uBones[128];
};

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNorm;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec3 aTang;
layout(location = 4) in uvec4 aJoints;
layout(location = 5) in vec4 aWeights;

out vec3 vWorldPos;
out vec3 vNormalW;
out vec2 vUv;
out vec3 vTangentW;
out vec4 vShadowPos;
out vec4 vShadowPos1;

void main() {
    vec4 localPos = vec4(aPos, 1.0);
    vec3 localNorm = aNorm;
    vec3 localTang = aTang;
    if (uSkinInfo.x > 0.5) {
        uvec4 j = min(aJoints, uvec4(127u));
        mat4 sm = uBones[j.x] * aWeights.x +
                  uBones[j.y] * aWeights.y +
                  uBones[j.z] * aWeights.z +
                  uBones[j.w] * aWeights.w;
        localPos = sm * localPos;
        localNorm = mat3(sm) * localNorm;
        localTang = mat3(sm) * localTang;
    }
    vec4 wp = uModel * localPos;
    if (uCustomParams.x > 2.5 && uCustomParams.x < 3.5) {
        float windMag = uCustomParams.y * uTimeAndWeather.z;
        float heightWeight = clamp(aPos.y * 0.5 + 0.5, 0.0, 1.0);
        float phase = uTimeAndWeather.x * 2.4 + wp.x * 0.65 + wp.z * 0.52;
        wp.x += sin(phase) * 0.08 * windMag * heightWeight;
        wp.z += cos(phase * 0.85) * 0.06 * windMag * heightWeight;
    }
    vec4 clip = uViewProj * wp;
    clip.z = clip.z * 2.0 - clip.w;
    gl_Position = clip;
    vWorldPos = wp.xyz;
    vNormalW = normalize(mat3(uNormalMat) * localNorm);
    vTangentW = normalize(mat3(uModel) * localTang);
    vUv = aUv * max(uExtraParams.y, 1e-4);
    vShadowPos = uLightViewProj * wp;
    vShadowPos1 = uFarLightViewProj * wp;
}
)";

constexpr const char* kPbrPixelGlsl = R"(#version 300 es
precision highp float;
precision highp int;

uniform sampler2D uAlbedoTex;
uniform sampler2D uNormalTex;
uniform sampler2D uMetalRough;
uniform sampler2D uEmissiveTex;
uniform sampler2D uShadowMap;

layout(std140) uniform FrameCB {
    mat4 uViewProj;
    mat4 uLightViewProj;
    vec4 uCameraPosAndFog;
    vec4 uSunDirAndShadow;
    vec4 uSunColorAndInt;
    vec4 uSkyZenithAndAmb;
    vec4 uSkyHorizonAndTexel;
    vec4 uFogColorAndPointCount;
    vec4 uPointPosRange[8];
    vec4 uPointColorInt[8];
    vec4 uTimeAndWeather;
    vec4 uCamForwardAndAspect;
    vec4 uCamRightAndPad;
    vec4 uCamUpAndPad;
    mat4 uFarLightViewProj;
    vec4 uAtmosphereExtras;
};

layout(std140) uniform MaterialCB {
    vec4 uAlbedoColor;
    vec4 uPbrParams;
    vec4 uEmissiveAndFlags;
    vec4 uCustomParams;
    vec4 uExtraParams;
    vec4 uMaskParams;
};

in vec3 vWorldPos;
in vec3 vNormalW;
in vec2 vUv;
in vec3 vTangentW;
in vec4 vShadowPos;
in vec4 vShadowPos1;

out vec4 oColor;

const float PI = 3.14159265359;

float hash21(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float valueNoise2D(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + vec2(1.0, 0.0));
    float c = hash21(i + vec2(0.0, 1.0));
    float d = hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float distributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;
    float denom = (NdotH2 * (a2 - 1.0) + 1.0);
    denom = PI * denom * denom;
    return a2 / max(denom, 1e-5);
}

float geometrySchlickGGX(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
}

float geometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    return geometrySchlickGGX(max(dot(N, V), 0.0), roughness) *
           geometrySchlickGGX(max(dot(N, L), 0.0), roughness);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (vec3(1.0) - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

float sampleShadowAtlasRegion(vec2 localUv, float compareDepth, float xMin, float xMax, float bias) {
    vec2 uv = vec2(xMin + localUv.x * 0.5, localUv.y);
    float texelX = uSkyHorizonAndTexel.w * 0.5;
    float texelY = uSkyHorizonAndTexel.w;
    vec2 kTaps[5];
    kTaps[0] = vec2(0.0, 0.0);
    kTaps[1] = vec2(-0.85, -0.55);
    kTaps[2] = vec2(0.85, -0.55);
    kTaps[3] = vec2(-0.55, 0.85);
    kTaps[4] = vec2(0.55, 0.85);
    float shadow = 0.0;
    for (int t = 0; t < 5; ++t) {
        vec2 sUv = vec2(clamp(uv.x + kTaps[t].x * texelX, xMin + 0.0005, xMax - 0.0005),
                        clamp(uv.y + kTaps[t].y * texelY, 0.0005, 0.9995));
        float d = texture(uShadowMap, sUv).r;
        shadow += (d >= (compareDepth - bias)) ? 1.0 : 0.0;
    }
    return shadow * 0.2;
}

float sampleShadowPCF(vec4 shadowPos0, vec4 shadowPos1) {
    vec3 proj0 = shadowPos0.xyz / max(shadowPos0.w, 1e-5);
    vec2 uv0 = vec2(proj0.x * 0.5 + 0.5, proj0.y * 0.5 + 0.5);
    bool in0 = (uv0.x >= 0.0 && uv0.x <= 1.0 && uv0.y >= 0.0 && uv0.y <= 1.0 && proj0.z >= 0.0 && proj0.z <= 1.0);
    if (in0) {
        float s0 = sampleShadowAtlasRegion(uv0, proj0.z, 0.0, 0.5, 0.0018);
        float edge = max(abs(proj0.x), abs(proj0.y));
        if (edge < 0.90) {
            return s0;
        }
        vec3 proj1 = shadowPos1.xyz / max(shadowPos1.w, 1e-5);
        vec2 uv1 = vec2(proj1.x * 0.5 + 0.5, proj1.y * 0.5 + 0.5);
        bool in1 = (uv1.x >= 0.0 && uv1.x <= 1.0 && uv1.y >= 0.0 && uv1.y <= 1.0 && proj1.z >= 0.0 && proj1.z <= 1.0);
        float s1 = in1 ? ((texture(uShadowMap, vec2(0.5 + uv1.x * 0.5, uv1.y)).r >= (proj1.z - 0.0028)) ? 1.0 : 0.0) : 1.0;
        return mix(s0, s1, smoothstep(0.90, 0.99, edge));
    }

    vec3 proj1 = shadowPos1.xyz / max(shadowPos1.w, 1e-5);
    vec2 uv1 = vec2(proj1.x * 0.5 + 0.5, proj1.y * 0.5 + 0.5);
    bool in1 = (uv1.x >= 0.0 && uv1.x <= 1.0 && uv1.y >= 0.0 && uv1.y <= 1.0 && proj1.z >= 0.0 && proj1.z <= 1.0);
    return in1 ? sampleShadowAtlasRegion(uv1, proj1.z, 0.5, 1.0, 0.0028) : 1.0;
}

vec3 evalLightBRDF(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float metallic, float roughness, vec3 F0, float clearcoat) {
    vec3 H = normalize(V + L);
    float NDF = distributionGGX(N, H, roughness);
    float G = geometrySmith(N, V, L, roughness);
    vec3 F = fresnelSchlick(max(dot(H, V), 0.0), F0);

    vec3 numerator = NDF * G * F;
    float denom = 4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0) + 0.0001;
    vec3 specular = numerator / denom;

    vec3 kS = F;
    vec3 kD = (vec3(1.0) - kS) * (1.0 - metallic);
    float NdotL = max(dot(N, L), 0.0);
    vec3 lit = (kD * albedo / PI + specular) * radiance * NdotL;

    if (clearcoat > 0.01) {
        float ccD = distributionGGX(N, H, 0.07);
        float ccG = geometrySmith(N, V, L, 0.07);
        float ccF = fresnelSchlick(max(dot(H, V), 0.0), vec3(0.04)).r;
        lit += clearcoat * (ccD * ccG * ccF / denom) * radiance * NdotL;
    }
    return lit;
}

void main() {
    vec4 texCol = texture(uAlbedoTex, vUv);
    vec4 baseCol = texCol * uAlbedoColor;
    float cutoff = max(uExtraParams.x, 0.01);
    if (baseCol.a < cutoff) {
        discard;
    }

    int shadingMode = int(uCustomParams.x + 0.5);
    vec3 albedo = pow(max(baseCol.rgb, vec3(0.0)), vec3(2.2));
    vec4 mrSample = texture(uMetalRough, vUv);
    float metallic = clamp(uPbrParams.x * mrSample.b, 0.0, 1.0);
    float roughness = clamp(uPbrParams.y * mrSample.g, 0.045, 1.0);
    float ao = clamp(uPbrParams.z, 0.0, 1.0);
    if (uMaskParams.x > 0.5) {
        ao *= clamp(mrSample.r, 0.0, 1.0);
    }

    vec3 N = normalize(vNormalW);
    if (uEmissiveAndFlags.w > 0.5) {
        vec3 T = normalize(vTangentW - N * dot(N, vTangentW));
        vec3 B = cross(N, T);
        vec3 nMap = texture(uNormalTex, vUv).xyz * 2.0 - 1.0;
        N = normalize(nMap.x * T + nMap.y * B + nMap.z * N);
    }

    float wet = clamp(uAtmosphereExtras.w, 0.0, 1.0);
    float localClearcoat = uExtraParams.z;
    if (wet > 0.01 && N.y > 0.85 && shadingMode == 0) {
        float puddleN = valueNoise2D(vWorldPos.xz * 0.095) * 0.65 +
                        valueNoise2D(vWorldPos.xz * 0.27) * 0.35;
        float puddle = smoothstep(0.42, 0.72, puddleN) * wet;
        albedo *= mix(1.0, 0.58, puddle);
        roughness = mix(roughness, 0.075, puddle);
        localClearcoat = max(localClearcoat, puddle * 0.85);
    }

    if (shadingMode == 1) {
        float slope = clamp(N.y, 0.0, 1.0);
        vec3 grassCol = vec3(0.11, 0.28, 0.07);
        vec3 rockCol  = vec3(0.24, 0.22, 0.20);
        vec3 snowCol  = vec3(0.86, 0.89, 0.94);
        vec3 terrainTint = mix(rockCol, grassCol, smoothstep(0.55, 0.85, slope));
        terrainTint = mix(terrainTint, snowCol, smoothstep(14.0, 28.0, vWorldPos.y) * smoothstep(0.45, 0.75, slope));
        albedo *= mix(vec3(1.0), terrainTint * 2.2, 0.65);
        roughness = clamp(mix(roughness, 0.92, 0.5), 0.045, 1.0);
    } else if (shadingMode == 2) {
        float t = uTimeAndWeather.x;
        float w1 = sin(vWorldPos.x * 1.4 + t * 2.1) * cos(vWorldPos.z * 1.2 - t * 1.7);
        float w2 = cos(vWorldPos.x * 2.7 - t * 2.9) * sin(vWorldPos.z * 2.3 + t * 2.4);
        N = normalize(N + vec3(w1 * 0.08, 0.0, w2 * 0.08));
        roughness = clamp(min(roughness, 0.12), 0.045, 1.0);
        float crest = smoothstep(0.35, 0.95, abs(w1 + w2) * 0.5);
        albedo = mix(albedo, vec3(0.85, 0.93, 0.98), crest * 0.25);
    }

    vec3 V = normalize(uCameraPosAndFog.xyz - vWorldPos);
    vec3 F0 = mix(vec3(0.04), albedo, metallic);

    vec3 Lo = vec3(0.0);
    vec3 Lsun = normalize(-uSunDirAndShadow.xyz);
    float shadowFactor = (uSunDirAndShadow.w > 0.5 && uPbrParams.w > 0.5) ? sampleShadowPCF(vShadowPos, vShadowPos1) : 1.0;
    vec3 sunRad = uSunColorAndInt.rgb * uSunColorAndInt.w * shadowFactor;
    Lo += evalLightBRDF(N, V, Lsun, sunRad, albedo, metallic, roughness, F0, localClearcoat);

    int pCount = int(uFogColorAndPointCount.w);
    for (int i = 0; i < 8; ++i) {
        if (i >= pCount) break;
        vec3 toLight = uPointPosRange[i].xyz - vWorldPos;
        float dist = length(toLight);
        float range = max(uPointPosRange[i].w, 0.01);
        if (dist < range) {
            vec3 Lp = toLight / max(dist, 1e-4);
            float atten = clamp(1.0 - (dist / range), 0.0, 1.0);
            atten *= atten;
            vec3 rad = uPointColorInt[i].rgb * (uPointColorInt[i].w * atten);
            Lo += evalLightBRDF(N, V, Lp, rad, albedo, metallic, roughness, F0, localClearcoat);
        }
    }

    float hemi = N.y * 0.5 + 0.5;
    vec3 horizonLin = pow(max(uSkyHorizonAndTexel.rgb, vec3(0.0)), vec3(2.2));
    vec3 zenithLin = pow(max(uSkyZenithAndAmb.rgb, vec3(0.0)), vec3(2.2));
    vec3 skyAmb = mix(horizonLin * 0.55, zenithLin, hemi);
    vec3 ambient = skyAmb * uSkyZenithAndAmb.w * albedo * ao;

    vec3 R = reflect(-V, N);
    float envH = clamp(R.y * 0.65 + 0.25, 0.0, 1.0);
    vec3 envRefl = mix(horizonLin, zenithLin, envH);
    vec3 fres = fresnelSchlick(max(dot(N, V), 0.0), max(F0, vec3(localClearcoat * 0.04)));
    ambient += envRefl * fres * (1.0 - roughness * 0.85) * (0.45 + localClearcoat * 0.9 + metallic * 0.5) * ao;

    vec3 extra = vec3(0.0);
    if (shadingMode == 3) {
        float backLight = pow(clamp(dot(-V, Lsun), 0.0, 1.0), 3.0);
        extra += albedo * uSunColorAndInt.rgb * (uSunColorAndInt.w * 0.22 * backLight * shadowFactor);
    }
    if (uCustomParams.w > 0.001) {
        float rim = pow(1.0 - clamp(dot(N, V), 0.0, 1.0), 4.0);
        extra += uSkyHorizonAndTexel.rgb * (rim * uCustomParams.w * 0.35);
    }

    vec3 emissive = uEmissiveAndFlags.rgb;
    if (uExtraParams.w > 0.5) {
        vec3 emTex = pow(max(texture(uEmissiveTex, vUv).rgb, vec3(0.0)), vec3(2.2));
        emissive *= emTex;
    }

    vec3 color = ambient + Lo + extra + emissive;

    vec3 viewVec = vWorldPos - uCameraPosAndFog.xyz;
    float viewDist = length(viewVec);
    float heightFactor = (uAtmosphereExtras.x > 0.0001) ? exp(-max(0.0, vWorldPos.y) * uAtmosphereExtras.x) : 1.0;
    float fogFactor = 1.0 - exp(-pow(viewDist * uCameraPosAndFog.w * (0.55 + 0.45 * heightFactor), 1.65));
    vec3 fogLin = pow(max(uFogColorAndPointCount.rgb, vec3(0.0)), vec3(2.2));
    vec3 viewDir = viewVec / max(viewDist, 1e-4);
    float inScatter = pow(max(dot(viewDir, Lsun), 0.0), 6.0);
    fogLin += uSunColorAndInt.rgb * (uSunColorAndInt.w * 0.14 * inScatter);
    color = mix(color, fogLin, clamp(fogFactor, 0.0, 1.0));

    if (uCamUpAndPad.w < 0.5) {
        color = (color * (2.51 * color + 0.03)) / (color * (2.43 * color + 0.59) + 0.14);
        color = pow(clamp(color, vec3(0.0), vec3(1.0)), vec3(1.0 / 2.2));
    }
    oColor = vec4(color, baseCol.a);
}
)";

constexpr const char* kDebugLineVertexGlsl = R"(#version 300 es
precision highp float;

layout(std140) uniform DebugCB {
    mat4 uViewProj;
};

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec4 aCol;

out vec4 vCol;

void main() {
    vec4 pos = uViewProj * vec4(aPos, 1.0);
    pos.z = pos.z * 2.0 - pos.w;
    gl_Position = pos;
    vCol = aCol;
}
)";

constexpr const char* kDebugLinePixelGlsl = R"(#version 300 es
precision highp float;
in vec4 vCol;
out vec4 oColor;
void main() {
    oColor = vCol;
}
)";

constexpr const char* kSkyVertexGlsl = R"(#version 300 es
precision highp float;
out vec2 vNdc;
void main() {
    vec2 pos = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 0) ? 3.0 : -1.0);
    gl_Position = vec4(pos, 1.0, 1.0);
    vNdc = pos;
}
)";

constexpr const char* kSkyPixelGlsl = R"(#version 300 es
precision highp float;

layout(std140) uniform FrameCB {
    mat4 uViewProj;
    mat4 uLightViewProj;
    vec4 uCameraPosAndFog;
    vec4 uSunDirAndShadow;
    vec4 uSunColorAndInt;
    vec4 uSkyZenithAndAmb;
    vec4 uSkyHorizonAndTexel;
    vec4 uFogColorAndPointCount;
    vec4 uPointPosRange[8];
    vec4 uPointColorInt[8];
    vec4 uTimeAndWeather;
    vec4 uCamForwardAndAspect;
    vec4 uCamRightAndPad;
    vec4 uCamUpAndPad;
    mat4 uFarLightViewProj;
    vec4 uAtmosphereExtras;
};

in vec2 vNdc;
out vec4 oColor;

float skyHash(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float skyNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(skyHash(i), skyHash(i + vec2(1.0, 0.0)), f.x),
               mix(skyHash(i + vec2(0.0, 1.0)), skyHash(i + vec2(1.0, 1.0)), f.x), f.y);
}

float skyFbm(vec2 p) {
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; ++i) {
        v += a * skyNoise(p);
        p = p * 2.03 + vec2(17.1, 31.7);
        a *= 0.5;
    }
    return v;
}

void main() {
    float tanHalfFov = tan(uTimeAndWeather.w * 0.5);
    vec3 dir = normalize(
        uCamForwardAndAspect.xyz +
        uCamRightAndPad.xyz * (vNdc.x * uCamForwardAndAspect.w * tanHalfFov) +
        uCamUpAndPad.xyz    * (vNdc.y * tanHalfFov)
    );
    float h = clamp(dir.y * 0.85 + 0.08, 0.0, 1.0);
    vec3 zenith = pow(max(uSkyZenithAndAmb.rgb, vec3(0.0)), vec3(2.2));
    vec3 horizon = pow(max(uSkyHorizonAndTexel.rgb, vec3(0.0)), vec3(2.2));
    vec3 sky = mix(horizon, zenith, pow(h, 0.65));
    vec3 sunDir = normalize(-uSunDirAndShadow.xyz);
    float sunCos = max(dot(dir, sunDir), 0.0);
    float sunGlow = pow(sunCos, 12.0) * 0.35 + pow(sunCos, 96.0) * 1.15 + smoothstep(0.997, 0.9994, sunCos) * 4.5;
    sky += uSunColorAndInt.rgb * sunGlow * max(0.2, uSunColorAndInt.w * 0.35);

    if (dir.y > 0.015 && uAtmosphereExtras.y > 0.01) {
        vec2 cloudUv = dir.xz / max(dir.y + 0.14, 0.08) * 1.45 + vec2(uTimeAndWeather.x * 0.008, uTimeAndWeather.x * 0.003);
        float cov = skyFbm(cloudUv) * 0.7 + skyFbm(cloudUv * 2.3 + 5.2) * 0.3;
        float cloudAlpha = smoothstep(0.75 - uAtmosphereExtras.y * 0.45, 0.92, cov) * smoothstep(0.015, 0.22, dir.y);
        vec3 cloudLit = mix(horizon * 0.85 + zenith * 0.3, uSunColorAndInt.rgb * 1.25 + horizon * 0.4, pow(sunCos, 3.0) * 0.65 + 0.25);
        sky = mix(sky, cloudLit, cloudAlpha * 0.68);
    }

    if (dir.y > 0.05 && uAtmosphereExtras.z > 0.01) {
        float starCell = skyHash(floor(dir.xz / max(dir.y + 0.3, 0.2) * 140.0));
        float starSpark = smoothstep(0.994, 0.9995, starCell) * clamp(dir.y * 2.0, 0.0, 1.0) * uAtmosphereExtras.z;
        sky += vec3(0.85, 0.92, 1.0) * starSpark * 1.8;
    }

    if (uCamUpAndPad.w < 0.5) {
        sky = (sky * (2.51 * sky + 0.03)) / (sky * (2.43 * sky + 0.59) + 0.14);
        sky = pow(clamp(sky, vec3(0.0), vec3(1.0)), vec3(1.0 / 2.2));
    }
    oColor = vec4(sky, 1.0);
}
)";

} // namespace

Renderer3D::Renderer3D(RHI::IRHIDevice& device) noexcept : device_(device) {}

Renderer3D::~Renderer3D() {
    shutdown();
    if (aliveToken_) {
        *aliveToken_ = false;
    }
}

Result<void> Renderer3D::initialize() {
    if (initialized_) {
        return Result<void>::ok();
    }

    auto pbrSh = device_.createShader({kPbrVertexHlsl, kPbrPixelHlsl, "VSMain", "PSMain",
                                      kPbrVertexGlsl, kPbrPixelGlsl});
    if (!pbrSh) return Result<void>::err(pbrSh.error());
    pbrShader_ = pbrSh.value();

    auto shadSh = device_.createShader({kShadowVertexHlsl, kShadowPixelHlsl, "VSMain", "PSMain",
                                       kShadowVertexGlsl, kShadowPixelGlsl});
    if (!shadSh) { shutdown(); return Result<void>::err(shadSh.error()); }
    shadowShader_ = shadSh.value();

    auto dbgSh = device_.createShader({kDebugLineVertexHlsl, kDebugLinePixelHlsl, "VSMain", "PSMain",
                                      kDebugLineVertexGlsl, kDebugLinePixelGlsl});
    if (!dbgSh) { shutdown(); return Result<void>::err(dbgSh.error()); }
    debugLineShader_ = dbgSh.value();

    const auto& vertAttribs = defaultVertexAttributes();

    RHI::PipelineDesc pbrDesc;
    pbrDesc.shader = pbrShader_;
    pbrDesc.attributes = vertAttribs.data();
    pbrDesc.attributeCount = static_cast<std::uint32_t>(vertAttribs.size());
    pbrDesc.vertexStride = sizeof(Vertex3D);
    pbrDesc.blendMode = RHI::BlendMode::Opaque;
    pbrDesc.cullMode = RHI::CullMode::Back;
    pbrDesc.depthTest = true;
    pbrDesc.depthWrite = true;
    pbrDesc.colorFormat = colorTargetFormat_;
    auto pBack = device_.createPipeline(pbrDesc);
    if (!pBack) { shutdown(); return Result<void>::err(pBack.error()); }
    pbrCullBackPipeline_ = pBack.value();

    pbrDesc.cullMode = RHI::CullMode::None;
    auto pNone = device_.createPipeline(pbrDesc);
    if (!pNone) { shutdown(); return Result<void>::err(pNone.error()); }
    pbrDoubleSidedPipeline_ = pNone.value();

    RHI::PipelineDesc alphaDesc = pbrDesc;
    alphaDesc.blendMode = RHI::BlendMode::AlphaBlend;
    alphaDesc.cullMode = RHI::CullMode::Back;
    alphaDesc.depthWrite = false;
    auto pAlphaBack = device_.createPipeline(alphaDesc);
    if (!pAlphaBack) { shutdown(); return Result<void>::err(pAlphaBack.error()); }
    pbrAlphaCullBackPipeline_ = pAlphaBack.value();

    alphaDesc.cullMode = RHI::CullMode::None;
    auto pAlphaNone = device_.createPipeline(alphaDesc);
    if (!pAlphaNone) { shutdown(); return Result<void>::err(pAlphaNone.error()); }
    pbrAlphaDoubleSidedPipeline_ = pAlphaNone.value();

    RHI::PipelineDesc shadDesc;
    shadDesc.shader = shadowShader_;
    shadDesc.attributes = vertAttribs.data();
    shadDesc.attributeCount = static_cast<std::uint32_t>(vertAttribs.size());
    shadDesc.vertexStride = sizeof(Vertex3D);
    shadDesc.cullMode = RHI::CullMode::Back;
    shadDesc.depthTest = true;
    shadDesc.depthWrite = true;
    shadDesc.depthOnly = true;
    auto sPso = device_.createPipeline(shadDesc);
    if (!sPso) { shutdown(); return Result<void>::err(sPso.error()); }
    shadowPipeline_ = sPso.value();

    const RHI::VertexAttribute lineAttribs[] = {
        {"POSITION", 0, RHI::VertexAttribFormat::Float3, static_cast<std::uint32_t>(offsetof(DebugLineVertex, pos))},
        {"COLOR", 0, RHI::VertexAttribFormat::UByte4Norm, static_cast<std::uint32_t>(offsetof(DebugLineVertex, colorRgba))},
    };
    RHI::PipelineDesc lineDesc;
    lineDesc.shader = debugLineShader_;
    lineDesc.attributes = lineAttribs;
    lineDesc.attributeCount = 2;
    lineDesc.vertexStride = sizeof(DebugLineVertex);
    lineDesc.blendMode = RHI::BlendMode::AlphaBlend;
    lineDesc.cullMode = RHI::CullMode::None;
    lineDesc.depthTest = true;
    lineDesc.depthWrite = false;
    lineDesc.topology = RHI::PrimitiveTopology::LineList;
    lineDesc.colorFormat = colorTargetFormat_;
    auto lPso = device_.createPipeline(lineDesc);
    if (!lPso) { shutdown(); return Result<void>::err(lPso.error()); }
    debugLinePipeline_ = lPso.value();

    auto skySh = device_.createShader({kSkyVertexHlsl, kSkyPixelHlsl, "VSMain", "PSMain",
                                      kSkyVertexGlsl, kSkyPixelGlsl});
    if (!skySh) { shutdown(); return Result<void>::err(skySh.error()); }
    skyShader_ = skySh.value();

    RHI::PipelineDesc skyDesc;
    skyDesc.shader = skyShader_;
    skyDesc.attributes = nullptr;
    skyDesc.attributeCount = 0;
    skyDesc.vertexStride = 0;
    skyDesc.blendMode = RHI::BlendMode::Opaque;
    skyDesc.cullMode = RHI::CullMode::None;
    skyDesc.depthTest = true;
    skyDesc.depthWrite = false;
    skyDesc.depthCompare = RHI::DepthCompare::LessEqual;
    skyDesc.colorFormat = colorTargetFormat_;
    auto skPso = device_.createPipeline(skyDesc);
    if (!skPso) { shutdown(); return Result<void>::err(skPso.error()); }
    skyPipeline_ = skPso.value();

    auto makeCb = [&](std::size_t bytes, RHI::BufferHandle& out) -> Result<void> {
        auto res = device_.createBuffer({RHI::BufferUsage::Constant, bytes, true, nullptr});
        if (!res) return Result<void>::err(res.error());
        out = res.value();
        return Result<void>::ok();
    };
    if (auto r = makeCb(sizeof(FrameCBData), frameCBuffer_); !r) { shutdown(); return r; }
    if (auto r = makeCb(sizeof(FrameCBData), shadowFarFrameCBuffer_); !r) { shutdown(); return r; }
    if (auto r = makeCb(sizeof(ObjectCBData), objectCBuffer_); !r) { shutdown(); return r; }
    if (auto r = makeCb(sizeof(MaterialCBData), materialCBuffer_); !r) { shutdown(); return r; }
    if (auto r = makeCb(sizeof(SkinCBData), skinCBuffer_); !r) { shutdown(); return r; }
    if (auto r = makeCb(sizeof(Mat4), debugLineCBuffer_); !r) { shutdown(); return r; }
    {
        const SkinCBData identSkin = makeIdentitySkinCB();
        auto idCb = device_.createBuffer({RHI::BufferUsage::Constant, sizeof(SkinCBData), false, &identSkin});
        if (!idCb) { shutdown(); return Result<void>::err(idCb.error()); }
        identitySkinCBuffer_ = idCb.value();
    }

    auto dbgVb = device_.createBuffer({
        RHI::BufferUsage::Vertex,
        static_cast<std::size_t>(kMaxDebugLineVertices) * sizeof(DebugLineVertex),
        true,
        nullptr,
    });
    if (!dbgVb) { shutdown(); return Result<void>::err(dbgVb.error()); }
    debugLineVBuffer_ = dbgVb.value();

    const std::uint8_t whitePx[4] = {255, 255, 255, 255};
    auto wRes = createTextureFromRgba(1, 1, whitePx, RHI::FilterMode::Nearest);
    if (!wRes) { shutdown(); return Result<void>::err(wRes.error()); }
    whiteTexture_ = wRes.value();

    const std::uint8_t flatNorm[4] = {128, 128, 255, 255};
    auto nRes = createTextureFromRgba(1, 1, flatNorm, RHI::FilterMode::Linear);
    if (!nRes) { shutdown(); return Result<void>::err(nRes.error()); }
    flatNormalTexture_ = nRes.value();

    auto smRes = device_.createTexture({
        kShadowMapSize * 2u,
        kShadowMapSize,
        RHI::TextureFormat::Depth32F,
        RHI::FilterMode::Linear,
        RHI::WrapMode::ClampToEdge,
        false,
        nullptr,
    });
    if (!smRes) { shutdown(); return Result<void>::err(smRes.error()); }
    shadowMapTex_ = smRes.value();

    if (auto r = createMesh(MeshBuilder::createCube(1.0f)); !r) { shutdown(); return Result<void>::err(r.error()); } else { cubeMesh_ = r.value(); }
    if (auto r = createMesh(MeshBuilder::createSphere(0.5f, 24, 16)); !r) { shutdown(); return Result<void>::err(r.error()); } else { sphereMesh_ = r.value(); }
    if (auto r = createMesh(MeshBuilder::createPlane(10.0f, 10.0f, 1)); !r) { shutdown(); return Result<void>::err(r.error()); } else { planeMesh_ = r.value(); }
    if (auto r = createMesh(MeshBuilder::createCapsule(0.4f, 0.5f, 20, 6)); !r) { shutdown(); return Result<void>::err(r.error()); } else { capsuleMesh_ = r.value(); }
    if (auto r = createMesh(MeshBuilder::createCylinder(0.5f, 1.0f, 24)); !r) { shutdown(); return Result<void>::err(r.error()); } else { cylinderMesh_ = r.value(); }

    initialized_ = true;
    return Result<void>::ok();
}

void Renderer3D::shutdown() noexcept {
    device_.waitIdle();
    destroyMesh(cubeMesh_);
    destroyMesh(sphereMesh_);
    destroyMesh(planeMesh_);
    destroyMesh(capsuleMesh_);
    destroyMesh(cylinderMesh_);
    destroyTexture(whiteTexture_);
    destroyTexture(flatNormalTexture_);
    if (shadowMapTex_.isValid()) {
        device_.destroyTexture(shadowMapTex_);
        shadowMapTex_ = {};
    }
    auto destroyBuf = [&](RHI::BufferHandle& b) {
        if (b.isValid()) { device_.destroyBuffer(b); b = {}; }
    };
    destroyBuf(debugLineVBuffer_);
    destroyBuf(debugLineCBuffer_);
    destroyBuf(identitySkinCBuffer_);
    destroyBuf(skinCBuffer_);
    destroyBuf(materialCBuffer_);
    destroyBuf(objectCBuffer_);
    destroyBuf(shadowFarFrameCBuffer_);
    destroyBuf(frameCBuffer_);
    auto destroyPso = [&](RHI::PipelineHandle& p) {
        if (p.isValid()) { device_.destroyPipeline(p); p = {}; }
    };
    destroyPso(skyPipeline_);
    destroyPso(debugLinePipeline_);
    destroyPso(shadowPipeline_);
    destroyPso(pbrAlphaDoubleSidedPipeline_);
    destroyPso(pbrAlphaCullBackPipeline_);
    destroyPso(pbrDoubleSidedPipeline_);
    destroyPso(pbrCullBackPipeline_);
    auto destroySh = [&](RHI::ShaderHandle& s) {
        if (s.isValid()) { device_.destroyShader(s); s = {}; }
    };
    destroySh(skyShader_);
    destroySh(debugLineShader_);
    destroySh(shadowShader_);
    destroySh(pbrShader_);
    initialized_ = false;
}

Result<void> Renderer3D::setCustomSurfaceShader(const std::string& vertexHlsl,
                                                const std::string& pixelHlsl) {
    if (!initialized_) {
        return Result<void>::err(ErrorCode::InvalidState, "Renderer3D is not initialized");
    }
    auto shRes = device_.createShader({vertexHlsl, pixelHlsl, "VSMain", "PSMain"});
    if (!shRes) {
        return Result<void>::err(shRes.error());
    }
    const auto& vertAttribs = defaultVertexAttributes();
    RHI::PipelineDesc desc;
    desc.shader = shRes.value();
    desc.attributes = vertAttribs.data();
    desc.attributeCount = static_cast<std::uint32_t>(vertAttribs.size());
    desc.vertexStride = sizeof(Vertex3D);
    desc.blendMode = RHI::BlendMode::Opaque;
    desc.cullMode = RHI::CullMode::Back;
    desc.depthTest = true;
    desc.depthWrite = true;
    desc.colorFormat = colorTargetFormat_;
    auto pBack = device_.createPipeline(desc);
    if (!pBack) {
        device_.destroyShader(shRes.value());
        return Result<void>::err(pBack.error());
    }
    desc.cullMode = RHI::CullMode::None;
    auto pNone = device_.createPipeline(desc);
    if (!pNone) {
        device_.destroyPipeline(pBack.value());
        device_.destroyShader(shRes.value());
        return Result<void>::err(pNone.error());
    }
    RHI::PipelineDesc aDesc = desc;
    aDesc.blendMode = RHI::BlendMode::AlphaBlend;
    aDesc.cullMode = RHI::CullMode::Back;
    aDesc.depthWrite = false;
    auto pABack = device_.createPipeline(aDesc);
    if (!pABack) {
        device_.destroyPipeline(pNone.value());
        device_.destroyPipeline(pBack.value());
        device_.destroyShader(shRes.value());
        return Result<void>::err(pABack.error());
    }
    aDesc.cullMode = RHI::CullMode::None;
    auto pANone = device_.createPipeline(aDesc);
    if (!pANone) {
        device_.destroyPipeline(pABack.value());
        device_.destroyPipeline(pNone.value());
        device_.destroyPipeline(pBack.value());
        device_.destroyShader(shRes.value());
        return Result<void>::err(pANone.error());
    }
    device_.waitIdle();
    if (pbrCullBackPipeline_.isValid()) device_.destroyPipeline(pbrCullBackPipeline_);
    if (pbrDoubleSidedPipeline_.isValid()) device_.destroyPipeline(pbrDoubleSidedPipeline_);
    if (pbrAlphaCullBackPipeline_.isValid()) device_.destroyPipeline(pbrAlphaCullBackPipeline_);
    if (pbrAlphaDoubleSidedPipeline_.isValid()) device_.destroyPipeline(pbrAlphaDoubleSidedPipeline_);
    if (pbrShader_.isValid()) device_.destroyShader(pbrShader_);
    pbrShader_ = shRes.value();
    pbrCullBackPipeline_ = pBack.value();
    pbrDoubleSidedPipeline_ = pNone.value();
    pbrAlphaCullBackPipeline_ = pABack.value();
    pbrAlphaDoubleSidedPipeline_ = pANone.value();
    return Result<void>::ok();
}

Result<void> Renderer3D::setCustomSkyShader(const std::string& vertexHlsl,
                                            const std::string& pixelHlsl) {
    if (!initialized_) {
        return Result<void>::err(ErrorCode::InvalidState, "Renderer3D is not initialized");
    }
    auto shRes = device_.createShader({vertexHlsl, pixelHlsl, "VSMain", "PSMain"});
    if (!shRes) {
        return Result<void>::err(shRes.error());
    }
    RHI::PipelineDesc skyDesc;
    skyDesc.shader = shRes.value();
    skyDesc.attributes = nullptr;
    skyDesc.attributeCount = 0;
    skyDesc.vertexStride = 0;
    skyDesc.blendMode = RHI::BlendMode::Opaque;
    skyDesc.cullMode = RHI::CullMode::None;
    skyDesc.depthTest = true;
    skyDesc.depthWrite = false;
    skyDesc.depthCompare = RHI::DepthCompare::LessEqual;
    skyDesc.colorFormat = colorTargetFormat_;
    auto psoRes = device_.createPipeline(skyDesc);
    if (!psoRes) {
        device_.destroyShader(shRes.value());
        return Result<void>::err(psoRes.error());
    }
    device_.waitIdle();
    if (skyPipeline_.isValid()) device_.destroyPipeline(skyPipeline_);
    if (skyShader_.isValid()) device_.destroyShader(skyShader_);
    skyShader_ = shRes.value();
    skyPipeline_ = psoRes.value();
    return Result<void>::ok();
}

Result<void> Renderer3D::setColorTargetFormat(RHI::TextureFormat format) {
    if (!initialized_) {
        colorTargetFormat_ = format;
        return Result<void>::ok();
    }
    if (colorTargetFormat_ == format) {
        return Result<void>::ok();
    }
    colorTargetFormat_ = format;

    const auto& vertAttribs = defaultVertexAttributes();
    RHI::PipelineDesc pbrDesc;
    pbrDesc.shader = pbrShader_;
    pbrDesc.attributes = vertAttribs.data();
    pbrDesc.attributeCount = static_cast<std::uint32_t>(vertAttribs.size());
    pbrDesc.vertexStride = sizeof(Vertex3D);
    pbrDesc.blendMode = RHI::BlendMode::Opaque;
    pbrDesc.cullMode = RHI::CullMode::Back;
    pbrDesc.depthTest = true;
    pbrDesc.depthWrite = true;
    pbrDesc.colorFormat = colorTargetFormat_;
    auto pBack = device_.createPipeline(pbrDesc);
    if (!pBack) return Result<void>::err(pBack.error());
    pbrDesc.cullMode = RHI::CullMode::None;
    auto pNone = device_.createPipeline(pbrDesc);
    if (!pNone) { device_.destroyPipeline(pBack.value()); return Result<void>::err(pNone.error()); }
    RHI::PipelineDesc aDesc = pbrDesc;
    aDesc.blendMode = RHI::BlendMode::AlphaBlend;
    aDesc.cullMode = RHI::CullMode::Back;
    aDesc.depthWrite = false;
    auto pABack = device_.createPipeline(aDesc);
    if (!pABack) { device_.destroyPipeline(pBack.value()); device_.destroyPipeline(pNone.value()); return Result<void>::err(pABack.error()); }
    aDesc.cullMode = RHI::CullMode::None;
    auto pANone = device_.createPipeline(aDesc);
    if (!pANone) {
        device_.destroyPipeline(pABack.value());
        device_.destroyPipeline(pBack.value());
        device_.destroyPipeline(pNone.value());
        return Result<void>::err(pANone.error());
    }

    const RHI::VertexAttribute lineAttribs[] = {
        {"POSITION", 0, RHI::VertexAttribFormat::Float3, static_cast<std::uint32_t>(offsetof(DebugLineVertex, pos))},
        {"COLOR", 0, RHI::VertexAttribFormat::UByte4Norm, static_cast<std::uint32_t>(offsetof(DebugLineVertex, colorRgba))},
    };
    RHI::PipelineDesc lineDesc;
    lineDesc.shader = debugLineShader_;
    lineDesc.attributes = lineAttribs;
    lineDesc.attributeCount = 2;
    lineDesc.vertexStride = sizeof(DebugLineVertex);
    lineDesc.blendMode = RHI::BlendMode::AlphaBlend;
    lineDesc.cullMode = RHI::CullMode::None;
    lineDesc.depthTest = true;
    lineDesc.depthWrite = false;
    lineDesc.topology = RHI::PrimitiveTopology::LineList;
    lineDesc.colorFormat = colorTargetFormat_;
    auto pLine = device_.createPipeline(lineDesc);
    if (!pLine) {
        device_.destroyPipeline(pBack.value());
        device_.destroyPipeline(pNone.value());
        return Result<void>::err(pLine.error());
    }

    RHI::PipelineDesc skyDesc;
    skyDesc.shader = skyShader_;
    skyDesc.attributes = nullptr;
    skyDesc.attributeCount = 0;
    skyDesc.vertexStride = 0;
    skyDesc.blendMode = RHI::BlendMode::Opaque;
    skyDesc.cullMode = RHI::CullMode::None;
    skyDesc.depthTest = true;
    skyDesc.depthWrite = false;
    skyDesc.depthCompare = RHI::DepthCompare::LessEqual;
    skyDesc.colorFormat = colorTargetFormat_;
    auto pSky = device_.createPipeline(skyDesc);
    if (!pSky) {
        device_.destroyPipeline(pABack.value());
        device_.destroyPipeline(pANone.value());
        device_.destroyPipeline(pBack.value());
        device_.destroyPipeline(pNone.value());
        device_.destroyPipeline(pLine.value());
        return Result<void>::err(pSky.error());
    }

    device_.waitIdle();
    if (pbrCullBackPipeline_.isValid()) device_.destroyPipeline(pbrCullBackPipeline_);
    if (pbrDoubleSidedPipeline_.isValid()) device_.destroyPipeline(pbrDoubleSidedPipeline_);
    if (pbrAlphaCullBackPipeline_.isValid()) device_.destroyPipeline(pbrAlphaCullBackPipeline_);
    if (pbrAlphaDoubleSidedPipeline_.isValid()) device_.destroyPipeline(pbrAlphaDoubleSidedPipeline_);
    if (debugLinePipeline_.isValid()) device_.destroyPipeline(debugLinePipeline_);
    if (skyPipeline_.isValid()) device_.destroyPipeline(skyPipeline_);
    pbrCullBackPipeline_ = pBack.value();
    pbrDoubleSidedPipeline_ = pNone.value();
    pbrAlphaCullBackPipeline_ = pABack.value();
    pbrAlphaDoubleSidedPipeline_ = pANone.value();
    debugLinePipeline_ = pLine.value();
    skyPipeline_ = pSky.value();
    return Result<void>::ok();
}

Result<Mesh3D> Renderer3D::createMesh(const Mesh3DData& data) {
    if (data.vertices.empty() || data.indices.empty()) {
        return Result<Mesh3D>::err(ErrorCode::InvalidArgument, "Mesh must contain vertices and indices");
    }
    auto vbRes = device_.createBuffer({
        RHI::BufferUsage::Vertex,
        data.vertices.size() * sizeof(Vertex3D),
        false,
        data.vertices.data(),
    });
    if (!vbRes) {
        return Result<Mesh3D>::err(vbRes.error());
    }
    auto ibRes = device_.createBuffer({
        RHI::BufferUsage::Index,
        data.indices.size() * sizeof(std::uint32_t),
        false,
        data.indices.data(),
    });
    if (!ibRes) {
        device_.destroyBuffer(vbRes.value());
        return Result<Mesh3D>::err(ibRes.error());
    }
    Mesh3D mesh;
    mesh.vertexBuffer = vbRes.value();
    mesh.indexBuffer = ibRes.value();
    mesh.indexCount = static_cast<std::uint32_t>(data.indices.size());
    mesh.bounds = data.bounds;
    return Result<Mesh3D>::ok(mesh);
}

void Renderer3D::destroyMesh(Mesh3D& mesh) noexcept {
    if (mesh.vertexBuffer.isValid()) {
        device_.destroyBuffer(mesh.vertexBuffer);
    }
    if (mesh.indexBuffer.isValid()) {
        device_.destroyBuffer(mesh.indexBuffer);
    }
    mesh = {};
}

Result<Texture2D> Renderer3D::createTextureFromRgba(std::uint32_t width,
                                                    std::uint32_t height,
                                                    const std::uint8_t* rgbaPixels,
                                                    RHI::FilterMode filter) {
    RHI::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = RHI::TextureFormat::RGBA8Unorm;
    desc.filter = filter;
    desc.wrap = RHI::WrapMode::Repeat;
    desc.initialData = rgbaPixels;
    auto res = device_.createTexture(desc);
    if (!res) {
        return Result<Texture2D>::err(res.error());
    }
    return Result<Texture2D>::ok(Texture2D{res.value(), width, height, filter});
}

Result<Texture2D> Renderer3D::loadTextureFromFile(const std::string& path, RHI::FilterMode filter) {
    auto imgRes = ImageLoader::loadFromFile(path);
    if (!imgRes) {
        return Result<Texture2D>::err(imgRes.error());
    }
    const auto& img = imgRes.value();
    return createTextureFromRgba(img.width, img.height, img.rgbaPixels.data(), filter);
}

void Renderer3D::destroyTexture(Texture2D& texture) noexcept {
    if (texture.isValid()) {
        device_.destroyTexture(texture.handle);
        texture = {};
    }
}

void Renderer3D::addPointLight(const PointLight3D& light) {
    if (pointLights_.size() < kMaxPointLights) {
        pointLights_.push_back(light);
    }
}

void Renderer3D::beginScene(const Camera3D& camera, const RHI::RenderPassDesc& passDesc) {
    beginPass(camera, passDesc);
    manageDeviceFrame_ = true;
}

void Renderer3D::beginPass(const Camera3D& camera, const RHI::RenderPassDesc& passDesc) {
    manageDeviceFrame_ = false;
    activeCamera_ = camera;
    activePassDesc_ = passDesc;
    activePassDesc_.enableDepth = true;
    activePassDesc_.clearDepth = true;
    activePassDesc_.depthClearValue = 1.0f;
    if (passDesc.clear) {
        activePassDesc_.clearColor[0] = env_.skyHorizonColor.r * 0.45f;
        activePassDesc_.clearColor[1] = env_.skyHorizonColor.g * 0.50f;
        activePassDesc_.clearColor[2] = env_.skyHorizonColor.b * 0.62f;
        activePassDesc_.clearColor[3] = 1.0f;
    }
    queue_.clear();
    debugLineVerts_.clear();
    stats_ = Renderer3DStats{};
}

void Renderer3D::submitMesh(const MeshDrawDesc& draw) {
    if (!draw.mesh.isValid()) {
        return;
    }
    queue_.push_back(draw);
}

void Renderer3D::drawLine3D(Vec3 a, Vec3 b, Color color) {
    if (debugLineVerts_.size() + 2u > kMaxDebugLineVertices) {
        return;
    }
    const std::uint32_t packed = color.toPackedRgba8();
    debugLineVerts_.push_back({{a.x, a.y, a.z}, packed});
    debugLineVerts_.push_back({{b.x, b.y, b.z}, packed});
}

void Renderer3D::drawWireBox3D(Vec3 center, Vec3 halfExtents, Quat rotation, Color color) {
    const Vec3 hx = rotation.rotate({halfExtents.x, 0.0f, 0.0f});
    const Vec3 hy = rotation.rotate({0.0f, halfExtents.y, 0.0f});
    const Vec3 hz = rotation.rotate({0.0f, 0.0f, halfExtents.z});
    const Vec3 c[8] = {
        center - hx - hy - hz,
        center + hx - hy - hz,
        center + hx + hy - hz,
        center - hx + hy - hz,
        center - hx - hy + hz,
        center + hx - hy + hz,
        center + hx + hy + hz,
        center - hx + hy + hz,
    };
    const int edges[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0},
        {4, 5}, {5, 6}, {6, 7}, {7, 4},
        {0, 4}, {1, 5}, {2, 6}, {3, 7},
    };
    for (const auto& e : edges) {
        drawLine3D(c[e[0]], c[e[1]], color);
    }
}

void Renderer3D::drawWireSphere3D(Vec3 center, float radius, Color color, std::uint32_t segments) {
    const std::uint32_t seg = std::max(8u, segments);
    constexpr float kTwoPi = 6.28318530718f;
    for (std::uint32_t i = 0; i < seg; ++i) {
        const float a0 = (static_cast<float>(i) / static_cast<float>(seg)) * kTwoPi;
        const float a1 = (static_cast<float>(i + 1u) / static_cast<float>(seg)) * kTwoPi;
        const float c0 = std::cos(a0) * radius, s0 = std::sin(a0) * radius;
        const float c1 = std::cos(a1) * radius, s1 = std::sin(a1) * radius;
        drawLine3D(center + Vec3{c0, 0, s0}, center + Vec3{c1, 0, s1}, color);
        drawLine3D(center + Vec3{c0, s0, 0}, center + Vec3{c1, s1, 0}, color);
        drawLine3D(center + Vec3{0, c0, s0}, center + Vec3{0, c1, s1}, color);
    }
}

Result<void> Renderer3D::endPass() {
    if (!initialized_) {
        return Result<void>::err(ErrorCode::InvalidState, "Renderer3D is not initialized");
    }

    if (manageDeviceFrame_) {
        auto bf = device_.beginFrame();
        if (!bf) {
            return bf;
        }
    }

    const Mat4 vp = activeCamera_.viewProjectionMatrix();
    const Frustum3D frustum = activeCamera_.frustum();
    const Vec3 sunDir = sunLight_.direction.normalized({-0.4f, -0.8f, 0.4f});
    const Vec3 upHint = (std::abs(sunDir.y) > 0.95f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
    const Vec3 lightRight = Vec3::cross(upHint, sunDir).normalized({1.0f, 0.0f, 0.0f});
    const Vec3 lightUp = Vec3::cross(sunDir, lightRight).normalized({0.0f, 1.0f, 0.0f});

    auto buildSnappedCascade = [&](Vec3 rawFocus, float radius, float pullBack, float zFar, Vec3& outSnappedCenter) {
        const float texelWorld = (2.0f * radius) / static_cast<float>(kShadowMapSize);
        const float rx = std::floor(Vec3::dot(rawFocus, lightRight) / texelWorld) * texelWorld;
        const float ry = std::floor(Vec3::dot(rawFocus, lightUp) / texelWorld) * texelWorld;
        const float rz = Vec3::dot(rawFocus, sunDir);
        outSnappedCenter = lightRight * rx + lightUp * ry + sunDir * rz;
        const Vec3 eye = outSnappedCenter - sunDir * pullBack;
        const Mat4 lView = Math3D::lookAtLH(eye, outSnappedCenter, upHint);
        const Mat4 lProj = Mat4::ortho(-radius, radius, -radius, radius, 0.5f, zFar);
        return lProj * lView;
    };

    const float baseR = std::max(5.0f, sunLight_.shadowOrthoRadius);
    const float nearR = std::min(baseR, 24.0f);
    const float farR = std::max(baseR, 120.0f);
    Vec3 nearCenter{}, farCenter{};
    const Mat4 lightVpNear = buildSnappedCascade(activeCamera_.position + activeCamera_.forward() * 12.0f, nearR, 80.0f, 220.0f, nearCenter);
    const Mat4 lightVpFar = buildSnappedCascade(activeCamera_.position + activeCamera_.forward() * 52.0f, farR, 150.0f, 340.0f, farCenter);

    FrameCBData fcb{};
    std::memcpy(fcb.viewProj, vp.m.data(), sizeof(fcb.viewProj));
    std::memcpy(fcb.lightViewProj, lightVpNear.m.data(), sizeof(fcb.lightViewProj));
    std::memcpy(fcb.farLightViewProj, lightVpFar.m.data(), sizeof(fcb.farLightViewProj));
    fcb.cameraPosAndFog[0] = activeCamera_.position.x;
    fcb.cameraPosAndFog[1] = activeCamera_.position.y;
    fcb.cameraPosAndFog[2] = activeCamera_.position.z;
    fcb.cameraPosAndFog[3] = env_.fogDensity;
    fcb.sunDirAndShadow[0] = sunDir.x;
    fcb.sunDirAndShadow[1] = sunDir.y;
    fcb.sunDirAndShadow[2] = sunDir.z;
    fcb.sunDirAndShadow[3] = sunLight_.castShadows ? 1.0f : 0.0f;
    fcb.sunColorAndInt[0] = sunLight_.color.r;
    fcb.sunColorAndInt[1] = sunLight_.color.g;
    fcb.sunColorAndInt[2] = sunLight_.color.b;
    fcb.sunColorAndInt[3] = sunLight_.intensity;
    fcb.skyZenithAndAmb[0] = env_.skyZenithColor.r;
    fcb.skyZenithAndAmb[1] = env_.skyZenithColor.g;
    fcb.skyZenithAndAmb[2] = env_.skyZenithColor.b;
    fcb.skyZenithAndAmb[3] = env_.ambientIntensity;
    fcb.skyHorizonAndShadowTexel[0] = env_.skyHorizonColor.r;
    fcb.skyHorizonAndShadowTexel[1] = env_.skyHorizonColor.g;
    fcb.skyHorizonAndShadowTexel[2] = env_.skyHorizonColor.b;
    fcb.skyHorizonAndShadowTexel[3] = 1.0f / static_cast<float>(kShadowMapSize);
    fcb.fogColorAndPointCount[0] = env_.fogColor.r;
    fcb.fogColorAndPointCount[1] = env_.fogColor.g;
    fcb.fogColorAndPointCount[2] = env_.fogColor.b;
    fcb.fogColorAndPointCount[3] = static_cast<float>(std::min<std::size_t>(pointLights_.size(), kMaxPointLights));
    for (std::size_t i = 0; i < std::min<std::size_t>(pointLights_.size(), kMaxPointLights); ++i) {
        const auto& pl = pointLights_[i];
        fcb.pointPosRange[i][0] = pl.position.x;
        fcb.pointPosRange[i][1] = pl.position.y;
        fcb.pointPosRange[i][2] = pl.position.z;
        fcb.pointPosRange[i][3] = pl.range;
        fcb.pointColorInt[i][0] = pl.color.r;
        fcb.pointColorInt[i][1] = pl.color.g;
        fcb.pointColorInt[i][2] = pl.color.b;
        fcb.pointColorInt[i][3] = pl.intensity;
    }
    constexpr float kDegToRad = 3.14159265359f / 180.0f;
    const Vec3 fwd = activeCamera_.forward();
    const Vec3 rgt = activeCamera_.right();
    const Vec3 upv = activeCamera_.up();
    fcb.timeAndWeather[0] = env_.timeSeconds;
    fcb.timeAndWeather[1] = env_.waterLevel;
    fcb.timeAndWeather[2] = env_.windStrength;
    fcb.timeAndWeather[3] = activeCamera_.fovDegrees * kDegToRad;
    fcb.camForwardAndAspect[0] = fwd.x;
    fcb.camForwardAndAspect[1] = fwd.y;
    fcb.camForwardAndAspect[2] = fwd.z;
    fcb.camForwardAndAspect[3] = activeCamera_.aspectRatio();
    fcb.camRightAndPad[0] = rgt.x;
    fcb.camRightAndPad[1] = rgt.y;
    fcb.camRightAndPad[2] = rgt.z;
    fcb.camRightAndPad[3] = 1.0f;
    fcb.camUpAndPad[0] = upv.x;
    fcb.camUpAndPad[1] = upv.y;
    fcb.camUpAndPad[2] = upv.z;
    fcb.camUpAndPad[3] = env_.hdrLinearOutput ? 1.0f : 0.0f;
    fcb.atmosphereExtras[0] = env_.fogHeightFalloff;
    fcb.atmosphereExtras[1] = env_.cloudCoverage;
    fcb.atmosphereExtras[2] = env_.starIntensity;
    fcb.atmosphereExtras[3] = env_.wetSurface;

    (void)device_.updateBuffer(frameCBuffer_, 0, &fcb, sizeof(fcb));

    FrameCBData fcbFar = fcb;
    std::memcpy(fcbFar.lightViewProj, lightVpFar.m.data(), sizeof(fcbFar.lightViewProj));
    (void)device_.updateBuffer(shadowFarFrameCBuffer_, 0, &fcbFar, sizeof(fcbFar));

    // Precompute transformed world bounds once in preallocated scratch storage
    worldBoundsScratch_.resize(queue_.size());
    for (std::size_t qi = 0; qi < queue_.size(); ++qi) {
        worldBoundsScratch_[qi] = queue_[qi].mesh.bounds.transformed(queue_[qi].model);
    }

    // Pass 1: Dual-Cascade Directional Shadow Map Atlas (left: near 2048, right: far 2048)
    if (sunLight_.castShadows && !queue_.empty()) {
        RHI::RenderPassDesc shadPass;
        shadPass.depthTarget = shadowMapTex_;
        shadPass.clear = false;
        shadPass.enableDepth = true;
        shadPass.clearDepth = true;
        shadPass.depthClearValue = 1.0f;
        if (auto sr = device_.beginRenderPass(shadPass); sr.isOk()) {
            auto renderCascade = [&](float vpX, Vec3 casCenter, float casRadius, float minBoundR, RHI::BufferHandle cb) {
                device_.setViewport(vpX, 0.0f, static_cast<float>(kShadowMapSize), static_cast<float>(kShadowMapSize));
                device_.setScissor(static_cast<std::int32_t>(vpX), 0, kShadowMapSize, kShadowMapSize);
                device_.setPipeline(shadowPipeline_);
                device_.setConstantBuffer(0, cb);
                for (std::size_t qi = 0; qi < queue_.size(); ++qi) {
                    const auto& cmd = queue_[qi];
                    if (!cmd.castShadows) continue;
                    const Aabb3D& wb = worldBoundsScratch_[qi];
                    const Vec3 c = (wb.min + wb.max) * 0.5f;
                    const float boundR = ((wb.max - wb.min) * 0.5f).length();
                    if (boundR < minBoundR) continue;
                    const Vec3 rel = c - casCenter;
                    if (std::abs(Vec3::dot(rel, lightRight)) > casRadius + boundR ||
                        std::abs(Vec3::dot(rel, lightUp)) > casRadius + boundR) {
                        continue;
                    }
                    ObjectCBData ocb{};
                    std::memcpy(ocb.model, cmd.model.m.data(), sizeof(ocb.model));
                    std::memcpy(ocb.normalMat, cmd.model.m.data(), sizeof(ocb.normalMat));
                    (void)device_.updateBuffer(objectCBuffer_, 0, &ocb, sizeof(ocb));
                    device_.setConstantBuffer(1, objectCBuffer_);
                    bindSkinConstantBuffer(device_, skinCBuffer_, identitySkinCBuffer_, cmd.skinMatrices);
                    device_.setVertexBuffer(cmd.mesh.vertexBuffer, sizeof(Vertex3D));
                    device_.setIndexBuffer(cmd.mesh.indexBuffer);
                    device_.drawIndexed(cmd.mesh.indexCount, 0, 0);
                    ++stats_.shadowDrawCalls;
                }
            };
            renderCascade(0.0f, nearCenter, nearR, 0.0f, frameCBuffer_);
            renderCascade(static_cast<float>(kShadowMapSize), farCenter, farR, 1.5f, shadowFarFrameCBuffer_);
            device_.endRenderPass();
        }
    }

    // Pass 2: Forward PBR + Shadows + Sky + AlphaBlend + Debug Wireframes
    auto bp = device_.beginRenderPass(activePassDesc_);
    if (!bp) {
        if (manageDeviceFrame_) (void)device_.endFrame();
        return bp;
    }

    const float vpW = static_cast<float>(activeCamera_.viewportWidth());
    const float vpH = static_cast<float>(activeCamera_.viewportHeight());
    device_.setViewport(0.0f, 0.0f, vpW, vpH);
    device_.setScissor(0, 0, activeCamera_.viewportWidth(), activeCamera_.viewportHeight());
    device_.setConstantBuffer(0, frameCBuffer_);
    device_.bindTexture(4, shadowMapTex_);

    visibleOpaqueScratch_.clear();
    visibleAlphaScratch_.clear();
    visibleOpaqueScratch_.reserve(queue_.size());
    for (std::size_t qi = 0; qi < queue_.size(); ++qi) {
        const auto& cmd = queue_[qi];
        ++stats_.meshesSubmitted;
        const Aabb3D& worldBox = worldBoundsScratch_[qi];
        if (!frustum.intersectsAabb(worldBox)) {
            ++stats_.meshesCulled;
            continue;
        }
        if (cmd.material.alphaBlend) {
            const Vec3 c = (worldBox.min + worldBox.max) * 0.5f;
            const Vec3 d = c - activeCamera_.position;
            visibleAlphaScratch_.push_back({&cmd, d.lengthSq()});
        } else {
            visibleOpaqueScratch_.push_back(&cmd);
        }
    }
    auto& visibleOpaque = visibleOpaqueScratch_;
    auto& visibleAlpha = visibleAlphaScratch_;

    std::sort(visibleOpaque.begin(), visibleOpaque.end(), [](const MeshDrawDesc* a, const MeshDrawDesc* b) {
        if (a->material.doubleSided != b->material.doubleSided) {
            return !a->material.doubleSided;
        }
        return a->material.albedoTexture.handle.id < b->material.albedoTexture.handle.id;
    });
    std::sort(visibleAlpha.begin(), visibleAlpha.end(), [](const AlphaVisibleItem& a, const AlphaVisibleItem& b) {
        return a.distSq > b.distSq;
    });

    auto submitSingleDraw = [&](const MeshDrawDesc* cmd) {
        ObjectCBData ocb{};
        std::memcpy(ocb.model, cmd->model.m.data(), sizeof(ocb.model));
        // Compute inverse-transpose of upper-left 3x3 for non-uniform scale normal correctness
        const float* m = cmd->model.m.data();
        const float c00 = m[5] * m[10] - m[9] * m[6];
        const float c01 = -(m[1] * m[10] - m[9] * m[2]);
        const float c02 = m[1] * m[6] - m[5] * m[2];
        const float c10 = -(m[4] * m[10] - m[8] * m[6]);
        const float c11 = m[0] * m[10] - m[8] * m[2];
        const float c12 = -(m[0] * m[6] - m[4] * m[2]);
        const float c20 = m[4] * m[9] - m[8] * m[5];
        const float c21 = -(m[0] * m[9] - m[8] * m[1]);
        const float c22 = m[0] * m[5] - m[4] * m[1];
        const float det = m[0] * c00 + m[4] * c01 + m[8] * c02;
        if (std::abs(det) > 1e-8f) {
            const float invDet = 1.0f / det;
            ocb.normalMat[0] = c00 * invDet;  ocb.normalMat[4] = c01 * invDet;  ocb.normalMat[8]  = c02 * invDet;
            ocb.normalMat[1] = c10 * invDet;  ocb.normalMat[5] = c11 * invDet;  ocb.normalMat[9]  = c12 * invDet;
            ocb.normalMat[2] = c20 * invDet;  ocb.normalMat[6] = c21 * invDet;  ocb.normalMat[10] = c22 * invDet;
            ocb.normalMat[15] = 1.0f;
        } else {
            std::memcpy(ocb.normalMat, cmd->model.m.data(), sizeof(ocb.normalMat));
        }
        (void)device_.updateBuffer(objectCBuffer_, 0, &ocb, sizeof(ocb));

        MaterialCBData mcb{};
        mcb.albedoColor[0] = cmd->material.albedoColor.r;
        mcb.albedoColor[1] = cmd->material.albedoColor.g;
        mcb.albedoColor[2] = cmd->material.albedoColor.b;
        mcb.albedoColor[3] = cmd->material.albedoColor.a;
        mcb.pbrParams[0] = cmd->material.metallic;
        mcb.pbrParams[1] = cmd->material.roughness;
        mcb.pbrParams[2] = cmd->material.ao;
        mcb.pbrParams[3] = cmd->material.receiveShadows ? 1.0f : 0.0f;
        mcb.emissiveAndFlags[0] = cmd->material.emissiveColor.r * cmd->material.emissiveIntensity;
        mcb.emissiveAndFlags[1] = cmd->material.emissiveColor.g * cmd->material.emissiveIntensity;
        mcb.emissiveAndFlags[2] = cmd->material.emissiveColor.b * cmd->material.emissiveIntensity;
        mcb.emissiveAndFlags[3] = cmd->material.normalTexture.isValid() ? 1.0f : 0.0f;
        mcb.customParams[0] = static_cast<float>(cmd->material.shadingMode);
        mcb.customParams[1] = cmd->material.windStrength;
        mcb.customParams[2] = cmd->material.waterLevel;
        mcb.customParams[3] = cmd->material.rimIntensity;
        mcb.extraParams[0] = cmd->material.alphaCutoff;
        mcb.extraParams[1] = cmd->material.uvScale;
        mcb.extraParams[2] = cmd->material.clearcoat;
        mcb.extraParams[3] = cmd->material.emissiveTexture.isValid() ? 1.0f : 0.0f;
        mcb.maskParams[0] = cmd->material.sampleOcclusionFromOrmR ? 1.0f : 0.0f;
        mcb.maskParams[1] = cmd->material.alphaBlend ? 1.0f : 0.0f;
        (void)device_.updateBuffer(materialCBuffer_, 0, &mcb, sizeof(mcb));

        device_.setConstantBuffer(1, objectCBuffer_);
        device_.setConstantBuffer(2, materialCBuffer_);
        bindSkinConstantBuffer(device_, skinCBuffer_, identitySkinCBuffer_, cmd->skinMatrices);
        device_.bindTexture(0, cmd->material.albedoTexture.isValid() ? cmd->material.albedoTexture.handle : whiteTexture_.handle);
        device_.bindTexture(1, cmd->material.normalTexture.isValid() ? cmd->material.normalTexture.handle : flatNormalTexture_.handle);
        device_.bindTexture(2, cmd->material.metallicRoughnessTexture.isValid() ? cmd->material.metallicRoughnessTexture.handle : whiteTexture_.handle);
        device_.bindTexture(3, cmd->material.emissiveTexture.isValid() ? cmd->material.emissiveTexture.handle : whiteTexture_.handle);
        device_.setVertexBuffer(cmd->mesh.vertexBuffer, sizeof(Vertex3D));
        device_.setIndexBuffer(cmd->mesh.indexBuffer);
        device_.drawIndexed(cmd->mesh.indexCount, 0, 0);

        ++stats_.drawCalls;
        stats_.trianglesSubmitted += cmd->mesh.indexCount / 3u;
    };

    bool lastDoubleSided = false;
    bool firstBind = true;
    for (const MeshDrawDesc* cmd : visibleOpaque) {
        if (firstBind || cmd->material.doubleSided != lastDoubleSided) {
            device_.setPipeline(cmd->material.doubleSided ? pbrDoubleSidedPipeline_ : pbrCullBackPipeline_);
            lastDoubleSided = cmd->material.doubleSided;
            firstBind = false;
        }
        submitSingleDraw(cmd);
    }

    if (env_.enableSkyDome && skyPipeline_.isValid()) {
        device_.setPipeline(skyPipeline_);
        device_.setConstantBuffer(0, frameCBuffer_);
        device_.draw(3u, 0u);
        ++stats_.drawCalls;
    }

    if (!visibleAlpha.empty()) {
        bool alphaDoubleSided = false;
        bool alphaFirstBind = true;
        for (const auto& item : visibleAlpha) {
            const MeshDrawDesc* cmd = item.cmd;
            if (alphaFirstBind || cmd->material.doubleSided != alphaDoubleSided) {
                device_.setPipeline(cmd->material.doubleSided ? pbrAlphaDoubleSidedPipeline_ : pbrAlphaCullBackPipeline_);
                alphaDoubleSided = cmd->material.doubleSided;
                alphaFirstBind = false;
            }
            submitSingleDraw(cmd);
        }
    }

    if (!debugLineVerts_.empty()) {
        (void)device_.updateBuffer(debugLineCBuffer_, 0, vp.m.data(), sizeof(Mat4));
        (void)device_.updateBuffer(debugLineVBuffer_, 0, debugLineVerts_.data(),
                                   debugLineVerts_.size() * sizeof(DebugLineVertex));
        device_.setPipeline(debugLinePipeline_);
        device_.setConstantBuffer(0, debugLineCBuffer_);
        device_.setVertexBuffer(debugLineVBuffer_, sizeof(DebugLineVertex));
        device_.draw(static_cast<std::uint32_t>(debugLineVerts_.size()), 0);
        ++stats_.drawCalls;
    }

    device_.endRenderPass();

    if (manageDeviceFrame_) {
        auto ef = device_.endFrame();
        if (!ef) {
            return ef;
        }
        stats_.gpuFrameMs = device_.stats().gpuFrameTimeMs;
    }
    return Result<void>::ok();
}

Result<void> Renderer3D::endScene() {
    manageDeviceFrame_ = true;
    return endPass();
}

} // namespace Matrix
