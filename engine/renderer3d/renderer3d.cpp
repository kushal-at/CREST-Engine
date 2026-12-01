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

struct PSInput
{
    float4 clipPos  : SV_POSITION;
    float3 worldPos : TEXCOORD0;
    float3 normalW  : TEXCOORD1;
    float2 uv       : TEXCOORD2;
    float3 tangentW : TEXCOORD3;
    float4 shadowPos: TEXCOORD4;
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
    o.clipPos = mul(uViewProj, wp);
    o.worldPos = wp.xyz;
    o.normalW = normalize(mul((float3x3)uNormalMat, localNorm));
    o.tangentW = normalize(mul((float3x3)uModel, localTang));
    o.uv = input.uv;
    o.shadowPos = mul(uLightViewProj, wp);
    return o;
}
)";

constexpr const char* kPbrPixelHlsl = R"(
Texture2D uAlbedoTex   : register(t0);
Texture2D uNormalTex   : register(t1);
Texture2D uMetalRough  : register(t2);
Texture2D uUnusedTex   : register(t3);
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
};

cbuffer MaterialCB : register(b2)
{
    float4 uAlbedoColor;
    float4 uPbrParams;
    float4 uEmissiveAndFlags;
};

struct PSInput
{
    float4 clipPos  : SV_POSITION;
    float3 worldPos : TEXCOORD0;
    float3 normalW  : TEXCOORD1;
    float2 uv       : TEXCOORD2;
    float3 tangentW : TEXCOORD3;
    float4 shadowPos: TEXCOORD4;
};

static const float PI = 3.14159265359f;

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

float SampleShadowPCF(float4 shadowPos)
{
    float3 proj = shadowPos.xyz / max(shadowPos.w, 1e-5f);
    float2 uv = float2(proj.x * 0.5f + 0.5f, -proj.y * 0.5f + 0.5f);
    if (uv.x < 0.0f || uv.x > 1.0f || uv.y < 0.0f || uv.y > 1.0f || proj.z < 0.0f || proj.z > 1.0f)
    {
        return 1.0f;
    }
    float texel = uSkyHorizonAndTexel.w;
    float shadow = 0.0f;
    [unroll]
    for (int y = -1; y <= 1; ++y)
    {
        [unroll]
        for (int x = -1; x <= 1; ++x)
        {
            shadow += uShadowMap.SampleCmpLevelZero(uShadowSampler, uv + float2(x, y) * texel, proj.z - 0.0015f);
        }
    }
    return shadow / 9.0f;
}

float3 EvalLightBRDF(float3 N, float3 V, float3 L, float3 radiance, float3 albedo, float metallic, float roughness, float3 F0)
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
    return (kD * albedo / PI + specular) * radiance * NdotL;
}

float4 PSMain(PSInput input) : SV_TARGET
{
    float4 texCol = uAlbedoTex.Sample(uLinearSampler, input.uv);
    float4 baseCol = texCol * uAlbedoColor;
    if (baseCol.a < 0.01f)
    {
        discard;
    }

    float3 albedo = pow(max(baseCol.rgb, 0.0f), 2.2f);
    float4 mrSample = uMetalRough.Sample(uLinearSampler, input.uv);
    float metallic = clamp(uPbrParams.x * mrSample.b, 0.0f, 1.0f);
    float roughness = clamp(uPbrParams.y * mrSample.g, 0.045f, 1.0f);
    float ao = clamp(uPbrParams.z, 0.0f, 1.0f);

    float3 N = normalize(input.normalW);
    if (uEmissiveAndFlags.w > 0.5f)
    {
        float3 T = normalize(input.tangentW - N * dot(N, input.tangentW));
        float3 B = cross(N, T);
        float3 nMap = uNormalTex.Sample(uLinearSampler, input.uv).xyz * 2.0f - 1.0f;
        N = normalize(nMap.x * T + nMap.y * B + nMap.z * N);
    }

    float3 V = normalize(uCameraPosAndFog.xyz - input.worldPos);
    float3 F0 = lerp(float3(0.04f, 0.04f, 0.04f), albedo, metallic);

    // Directional sunlight + PCF shadow
    float3 Lo = float3(0.0f, 0.0f, 0.0f);
    float3 Lsun = normalize(-uSunDirAndShadow.xyz);
    float shadowFactor = (uSunDirAndShadow.w > 0.5f && uPbrParams.w > 0.5f) ? SampleShadowPCF(input.shadowPos) : 1.0f;
    float3 sunRad = uSunColorAndInt.rgb * uSunColorAndInt.w * shadowFactor;
    Lo += EvalLightBRDF(N, V, Lsun, sunRad, albedo, metallic, roughness, F0);

    // Point lights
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
            Lo += EvalLightBRDF(N, V, Lp, rad, albedo, metallic, roughness, F0);
        }
    }

    // Hemisphere ambient IBL approximation
    float hemi = N.y * 0.5f + 0.5f;
    float3 skyAmb = lerp(uSkyHorizonAndTexel.rgb * 0.35f, uSkyZenithAndAmb.rgb, hemi);
    float3 ambient = skyAmb * uSkyZenithAndAmb.w * albedo * ao;
    float3 color = ambient + Lo + uEmissiveAndFlags.rgb;

    // Exponential distance fog
    float viewDist = length(uCameraPosAndFog.xyz - input.worldPos);
    float fogFactor = 1.0f - exp(-pow(viewDist * uCameraPosAndFog.w, 2.0f));
    color = lerp(color, pow(max(uFogColorAndPointCount.rgb, 0.0f), 2.2f), saturate(fogFactor));

    // ACES filmic tone map + gamma
    color = (color * (2.51f * color + 0.03f)) / (color * (2.43f * color + 0.59f) + 0.14f);
    color = pow(saturate(color), 1.0f / 2.2f);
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
};

struct VSOut
{
    float4 clipPos : SV_POSITION;
    float2 ndc     : TEXCOORD0;
};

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
    float sunGlow = pow(sunCos, 16.0f) * 0.45f + smoothstep(0.997f, 0.9994f, sunCos) * 4.5f;
    sky += uSunColorAndInt.rgb * sunGlow;
    sky = (sky * (2.51f * sky + 0.03f)) / (sky * (2.43f * sky + 0.59f) + 0.14f);
    sky = pow(saturate(sky), 1.0f / 2.2f);
    return float4(sky, 1.0f);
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

    auto pbrSh = device_.createShader({kPbrVertexHlsl, kPbrPixelHlsl, "VSMain", "PSMain"});
    if (!pbrSh) return Result<void>::err(pbrSh.error());
    pbrShader_ = pbrSh.value();

    auto shadSh = device_.createShader({kShadowVertexHlsl, kShadowPixelHlsl, "VSMain", "PSMain"});
    if (!shadSh) { shutdown(); return Result<void>::err(shadSh.error()); }
    shadowShader_ = shadSh.value();

    auto dbgSh = device_.createShader({kDebugLineVertexHlsl, kDebugLinePixelHlsl, "VSMain", "PSMain"});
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

    auto skySh = device_.createShader({kSkyVertexHlsl, kSkyPixelHlsl, "VSMain", "PSMain"});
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
        kShadowMapSize,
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
    destroyBuf(frameCBuffer_);
    auto destroyPso = [&](RHI::PipelineHandle& p) {
        if (p.isValid()) { device_.destroyPipeline(p); p = {}; }
    };
    destroyPso(skyPipeline_);
    destroyPso(debugLinePipeline_);
    destroyPso(shadowPipeline_);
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
    device_.waitIdle();
    if (pbrCullBackPipeline_.isValid()) device_.destroyPipeline(pbrCullBackPipeline_);
    if (pbrDoubleSidedPipeline_.isValid()) device_.destroyPipeline(pbrDoubleSidedPipeline_);
    if (pbrShader_.isValid()) device_.destroyShader(pbrShader_);
    pbrShader_ = shRes.value();
    pbrCullBackPipeline_ = pBack.value();
    pbrDoubleSidedPipeline_ = pNone.value();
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
        device_.destroyPipeline(pBack.value());
        device_.destroyPipeline(pNone.value());
        device_.destroyPipeline(pLine.value());
        return Result<void>::err(pSky.error());
    }

    device_.waitIdle();
    if (pbrCullBackPipeline_.isValid()) device_.destroyPipeline(pbrCullBackPipeline_);
    if (pbrDoubleSidedPipeline_.isValid()) device_.destroyPipeline(pbrDoubleSidedPipeline_);
    if (debugLinePipeline_.isValid()) device_.destroyPipeline(debugLinePipeline_);
    if (skyPipeline_.isValid()) device_.destroyPipeline(skyPipeline_);
    pbrCullBackPipeline_ = pBack.value();
    pbrDoubleSidedPipeline_ = pNone.value();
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
    const Vec3 shadowFocus = activeCamera_.position + activeCamera_.forward() * 10.0f;
    const Vec3 lightEye = shadowFocus - sunDir * 45.0f;
    const Vec3 upHint = (std::abs(sunDir.y) > 0.95f) ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{0.0f, 1.0f, 0.0f};
    const Mat4 lightView = Math3D::lookAtLH(lightEye, shadowFocus, upHint);
    const float r = std::max(5.0f, sunLight_.shadowOrthoRadius);
    const Mat4 lightProj = Mat4::ortho(-r, r, -r, r, 0.5f, 120.0f);
    const Mat4 lightVp = lightProj * lightView;

    FrameCBData fcb{};
    std::memcpy(fcb.viewProj, vp.m.data(), sizeof(fcb.viewProj));
    std::memcpy(fcb.lightViewProj, lightVp.m.data(), sizeof(fcb.lightViewProj));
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

    (void)device_.updateBuffer(frameCBuffer_, 0, &fcb, sizeof(fcb));

    // Pass 1: Directional Shadow Map
    if (sunLight_.castShadows && !queue_.empty()) {
        RHI::RenderPassDesc shadPass;
        shadPass.depthTarget = shadowMapTex_;
        shadPass.clear = false;
        shadPass.enableDepth = true;
        shadPass.clearDepth = true;
        shadPass.depthClearValue = 1.0f;
        if (auto sr = device_.beginRenderPass(shadPass); sr.isOk()) {
            device_.setViewport(0.0f, 0.0f, static_cast<float>(kShadowMapSize), static_cast<float>(kShadowMapSize));
            device_.setScissor(0, 0, kShadowMapSize, kShadowMapSize);
            device_.setPipeline(shadowPipeline_);
            device_.setConstantBuffer(0, frameCBuffer_);
            for (const auto& cmd : queue_) {
                if (!cmd.castShadows) continue;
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
            device_.endRenderPass();
        }
    }

    // Pass 2: Forward PBR + Shadows + Debug Wireframes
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

    // Frustum cull + collect visible draws
    std::vector<const MeshDrawDesc*> visible;
    visible.reserve(queue_.size());
    for (const auto& cmd : queue_) {
        ++stats_.meshesSubmitted;
        const Aabb3D worldBox = cmd.mesh.bounds.transformed(cmd.model);
        if (!frustum.intersectsAabb(worldBox)) {
            ++stats_.meshesCulled;
            continue;
        }
        visible.push_back(&cmd);
    }

    std::sort(visible.begin(), visible.end(), [](const MeshDrawDesc* a, const MeshDrawDesc* b) {
        if (a->material.doubleSided != b->material.doubleSided) {
            return !a->material.doubleSided;
        }
        return a->material.albedoTexture.handle.id < b->material.albedoTexture.handle.id;
    });

    bool lastDoubleSided = false;
    bool firstBind = true;
    for (const MeshDrawDesc* cmd : visible) {
        if (firstBind || cmd->material.doubleSided != lastDoubleSided) {
            device_.setPipeline(cmd->material.doubleSided ? pbrDoubleSidedPipeline_ : pbrCullBackPipeline_);
            lastDoubleSided = cmd->material.doubleSided;
            firstBind = false;
        }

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
        (void)device_.updateBuffer(materialCBuffer_, 0, &mcb, sizeof(mcb));

        device_.setConstantBuffer(1, objectCBuffer_);
        device_.setConstantBuffer(2, materialCBuffer_);
        bindSkinConstantBuffer(device_, skinCBuffer_, identitySkinCBuffer_, cmd->skinMatrices);
        device_.bindTexture(0, cmd->material.albedoTexture.isValid() ? cmd->material.albedoTexture.handle : whiteTexture_.handle);
        device_.bindTexture(1, cmd->material.normalTexture.isValid() ? cmd->material.normalTexture.handle : flatNormalTexture_.handle);
        device_.bindTexture(2, cmd->material.metallicRoughnessTexture.isValid() ? cmd->material.metallicRoughnessTexture.handle : whiteTexture_.handle);
        device_.setVertexBuffer(cmd->mesh.vertexBuffer, sizeof(Vertex3D));
        device_.setIndexBuffer(cmd->mesh.indexBuffer);
        device_.drawIndexed(cmd->mesh.indexCount, 0, 0);

        ++stats_.drawCalls;
        stats_.trianglesSubmitted += cmd->mesh.indexCount / 3u;
    }

    if (env_.enableSkyDome && skyPipeline_.isValid()) {
        device_.setPipeline(skyPipeline_);
        device_.setConstantBuffer(0, frameCBuffer_);
        device_.draw(3u, 0u);
        ++stats_.drawCalls;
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
