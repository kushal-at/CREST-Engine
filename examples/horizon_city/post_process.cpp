#include "post_process.hpp"

#include <algorithm>

namespace HorizonCity {

namespace {

struct alignas(16) PostCBData {
    float texelSize[4]; // x=1/w, y=1/h, z=w, w=h
    float params[4];    // x=exposure, y=bloomThreshold, z=bloomIntensity, w=vignetteStrength
    float extra[4];     // x=fxaaStrength, y=0, z=0, w=0
};

constexpr const char* kFullscreenVsHlsl = R"(
struct VSOut
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint vid : SV_VertexID)
{
    VSOut o;
    float2 ndc = float2((vid == 1u) ? 3.0f : -1.0f, (vid == 0u) ? 3.0f : -1.0f);
    o.pos = float4(ndc, 0.0f, 1.0f);
    o.uv = float2(ndc.x * 0.5f + 0.5f, -ndc.y * 0.5f + 0.5f);
    return o;
}
)";

constexpr const char* kBrightDownPsHlsl = R"(
Texture2D uSrc : register(t0);
SamplerState uPoint : register(s0);
SamplerState uLinear : register(s1);

cbuffer PostCB : register(b0)
{
    float4 uTexelSize;
    float4 uParams;
    float4 uExtra;
};

struct PSIn
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

float4 PSMain(PSIn i) : SV_TARGET
{
    float2 t = uTexelSize.xy;
    float2 u0 = clamp(i.uv + float2(-t.x, -t.y), 0.001f, 0.999f);
    float2 u1 = clamp(i.uv + float2( t.x, -t.y), 0.001f, 0.999f);
    float2 u2 = clamp(i.uv + float2(-t.x,  t.y), 0.001f, 0.999f);
    float2 u3 = clamp(i.uv + float2( t.x,  t.y), 0.001f, 0.999f);
    float3 c = 0.25f * (uSrc.Sample(uLinear, u0).rgb + uSrc.Sample(uLinear, u1).rgb +
                        uSrc.Sample(uLinear, u2).rgb + uSrc.Sample(uLinear, u3).rgb);
    c = min(c, float3(16.0f, 16.0f, 16.0f));
    float luma = dot(c, float3(0.2126f, 0.7152f, 0.0722f));
    float thresh = max(uParams.y, 0.05f);
    float knee = thresh * 0.55f;
    float soft = clamp(luma - thresh + knee, 0.0f, 2.0f * knee);
    soft = (soft * soft) / max(4.0f * knee, 1e-4f);
    float contrib = max(soft, luma - thresh) / max(luma, 1e-4f);
    return float4(c * max(0.0f, contrib), 1.0f);
}
)";

constexpr const char* kDownsamplePsHlsl = R"(
Texture2D uSrc : register(t0);
SamplerState uPoint : register(s0);
SamplerState uLinear : register(s1);

cbuffer PostCB : register(b0)
{
    float4 uTexelSize;
    float4 uParams;
    float4 uExtra;
};

struct PSIn
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

float4 PSMain(PSIn i) : SV_TARGET
{
    float2 t = uTexelSize.xy;
    float3 a = uSrc.Sample(uLinear, clamp(i.uv, 0.001f, 0.999f)).rgb;
    float3 b = uSrc.Sample(uLinear, clamp(i.uv + float2(-t.x, -t.y), 0.001f, 0.999f)).rgb;
    float3 c = uSrc.Sample(uLinear, clamp(i.uv + float2( t.x, -t.y), 0.001f, 0.999f)).rgb;
    float3 d = uSrc.Sample(uLinear, clamp(i.uv + float2(-t.x,  t.y), 0.001f, 0.999f)).rgb;
    float3 e = uSrc.Sample(uLinear, clamp(i.uv + float2( t.x,  t.y), 0.001f, 0.999f)).rgb;
    float3 sum = a * 0.4f + (b + c + d + e) * 0.15f;
    return float4(sum, 1.0f);
}
)";

constexpr const char* kUpsamplePsHlsl = R"(
Texture2D uSrc : register(t0);
SamplerState uPoint : register(s0);
SamplerState uLinear : register(s1);

cbuffer PostCB : register(b0)
{
    float4 uTexelSize;
    float4 uParams;
    float4 uExtra;
};

struct PSIn
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

float4 PSMain(PSIn i) : SV_TARGET
{
    float2 t = uTexelSize.xy * 1.25f;
    float3 c = uSrc.Sample(uLinear, clamp(i.uv + float2(-t.x, -t.y), 0.001f, 0.999f)).rgb * 1.0f;
    c += uSrc.Sample(uLinear, clamp(i.uv + float2( 0.0f, -t.y), 0.001f, 0.999f)).rgb * 2.0f;
    c += uSrc.Sample(uLinear, clamp(i.uv + float2( t.x, -t.y), 0.001f, 0.999f)).rgb * 1.0f;
    c += uSrc.Sample(uLinear, clamp(i.uv + float2(-t.x,  0.0f), 0.001f, 0.999f)).rgb * 2.0f;
    c += uSrc.Sample(uLinear, clamp(i.uv,                      0.001f, 0.999f)).rgb * 4.0f;
    c += uSrc.Sample(uLinear, clamp(i.uv + float2( t.x,  0.0f), 0.001f, 0.999f)).rgb * 2.0f;
    c += uSrc.Sample(uLinear, clamp(i.uv + float2(-t.x,  t.y), 0.001f, 0.999f)).rgb * 1.0f;
    c += uSrc.Sample(uLinear, clamp(i.uv + float2( 0.0f,  t.y), 0.001f, 0.999f)).rgb * 2.0f;
    c += uSrc.Sample(uLinear, clamp(i.uv + float2( t.x,  t.y), 0.001f, 0.999f)).rgb * 1.0f;
    return float4(c * (0.65f / 16.0f), 1.0f);
}
)";

constexpr const char* kCompositePsHlsl = R"(
Texture2D uSceneHdr : register(t0);
Texture2D uBloom    : register(t1);
SamplerState uPoint : register(s0);
SamplerState uLinear : register(s1);

cbuffer PostCB : register(b0)
{
    float4 uTexelSize;
    float4 uParams;
    float4 uExtra;
};

struct PSIn
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

float3 ToneAndGamma(float3 hdr, float3 bloomCol, float exposure, float bloomInt)
{
    float3 c = (hdr + bloomCol * bloomInt) * exposure;
    c = (c * (2.51f * c + 0.03f)) / (c * (2.43f * c + 0.59f) + 0.14f);
    return pow(saturate(c), 1.0f / 2.2f);
}

float Luma(float3 rgb)
{
    return dot(rgb, float3(0.299f, 0.587f, 0.114f));
}

float4 PSMain(PSIn i) : SV_TARGET
{
    float2 uv = clamp(i.uv, 0.0005f, 0.9995f);
    float2 t = uTexelSize.xy;
    float3 bloomC = uBloom.Sample(uLinear, uv).rgb;
    float3 center = ToneAndGamma(uSceneHdr.Sample(uLinear, uv).rgb, bloomC, uParams.x, uParams.z);

    // Lightweight directional FXAA-style edge anti-aliasing over tone-mapped luminance
    if (uExtra.x > 0.01f)
    {
        float3 nW = ToneAndGamma(uSceneHdr.Sample(uLinear, clamp(uv + float2(-t.x, -t.y), 0.0005f, 0.9995f)).rgb, bloomC, uParams.x, uParams.z);
        float3 nE = ToneAndGamma(uSceneHdr.Sample(uLinear, clamp(uv + float2( t.x, -t.y), 0.0005f, 0.9995f)).rgb, bloomC, uParams.x, uParams.z);
        float3 sW = ToneAndGamma(uSceneHdr.Sample(uLinear, clamp(uv + float2(-t.x,  t.y), 0.0005f, 0.9995f)).rgb, bloomC, uParams.x, uParams.z);
        float3 sE = ToneAndGamma(uSceneHdr.Sample(uLinear, clamp(uv + float2( t.x,  t.y), 0.0005f, 0.9995f)).rgb, bloomC, uParams.x, uParams.z);

        float lNW = Luma(nW);
        float lNE = Luma(nE);
        float lSW = Luma(sW);
        float lSE = Luma(sE);
        float lM  = Luma(center);

        float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
        float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));

        float2 dir;
        dir.x = -((lNW + lNE) - (lSW + lSE));
        dir.y =  ((lNW + lSW) - (lNE + lSE));
        float dirReduce = max((lNW + lNE + lSW + lSE) * 0.03125f, 1.0f / 128.0f);
        float rcpDirMin = 1.0f / (min(abs(dir.x), abs(dir.y)) + dirReduce);
        dir = clamp(dir * rcpDirMin, float2(-6.0f, -6.0f), float2(6.0f, 6.0f)) * t;

        float3 rgbA = 0.5f * (
            ToneAndGamma(uSceneHdr.Sample(uLinear, clamp(uv + dir * (1.0f / 3.0f - 0.5f), 0.0005f, 0.9995f)).rgb, bloomC, uParams.x, uParams.z) +
            ToneAndGamma(uSceneHdr.Sample(uLinear, clamp(uv + dir * (2.0f / 3.0f - 0.5f), 0.0005f, 0.9995f)).rgb, bloomC, uParams.x, uParams.z)
        );
        float3 rgbB = rgbA * 0.5f + 0.25f * (
            ToneAndGamma(uSceneHdr.Sample(uLinear, clamp(uv + dir * -0.5f, 0.0005f, 0.9995f)).rgb, bloomC, uParams.x, uParams.z) +
            ToneAndGamma(uSceneHdr.Sample(uLinear, clamp(uv + dir *  0.5f, 0.0005f, 0.9995f)).rgb, bloomC, uParams.x, uParams.z)
        );
        float lB = Luma(rgbB);
        float3 aaCol = (lB < lMin || lB > lMax) ? rgbA : rgbB;
        center = lerp(center, aaCol, saturate(uExtra.x));
    }

    // Subtle cinematic edge vignette
    float2 v = uv * 2.0f - 1.0f;
    float vig = 1.0f - dot(v, v) * uParams.w * 0.5f;
    center *= clamp(vig, 0.55f, 1.0f);
    return float4(saturate(center), 1.0f);
}
)";

constexpr const char* kFullscreenVsGlsl = R"(#version 300 es
precision highp float;
out vec2 vUv;
void main() {
    vec2 ndc = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 0) ? 3.0 : -1.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    vUv = ndc * 0.5 + 0.5;
}
)";

constexpr const char* kBrightDownPsGlsl = R"(#version 300 es
precision highp float;
uniform sampler2D uSrc;
layout(std140) uniform PostCB {
    vec4 uTexelSize;
    vec4 uParams;
    vec4 uExtra;
};
in vec2 vUv;
out vec4 oColor;
void main() {
    vec2 t = uTexelSize.xy;
    vec2 u0 = clamp(vUv + vec2(-t.x, -t.y), 0.001, 0.999);
    vec2 u1 = clamp(vUv + vec2( t.x, -t.y), 0.001, 0.999);
    vec2 u2 = clamp(vUv + vec2(-t.x,  t.y), 0.001, 0.999);
    vec2 u3 = clamp(vUv + vec2( t.x,  t.y), 0.001, 0.999);
    vec3 c = 0.25 * (texture(uSrc, u0).rgb + texture(uSrc, u1).rgb +
                     texture(uSrc, u2).rgb + texture(uSrc, u3).rgb);
    c = min(c, vec3(16.0));
    float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float thresh = max(uParams.y, 0.05);
    float knee = thresh * 0.55;
    float soft = clamp(luma - thresh + knee, 0.0, 2.0 * knee);
    soft = (soft * soft) / max(4.0 * knee, 1e-4);
    float contrib = max(soft, luma - thresh) / max(luma, 1e-4);
    oColor = vec4(c * max(0.0, contrib), 1.0);
}
)";

constexpr const char* kDownsamplePsGlsl = R"(#version 300 es
precision highp float;
uniform sampler2D uSrc;
layout(std140) uniform PostCB {
    vec4 uTexelSize;
    vec4 uParams;
    vec4 uExtra;
};
in vec2 vUv;
out vec4 oColor;
void main() {
    vec2 t = uTexelSize.xy;
    vec3 a = texture(uSrc, clamp(vUv, 0.001, 0.999)).rgb;
    vec3 b = texture(uSrc, clamp(vUv + vec2(-t.x, -t.y), 0.001, 0.999)).rgb;
    vec3 c = texture(uSrc, clamp(vUv + vec2( t.x, -t.y), 0.001, 0.999)).rgb;
    vec3 d = texture(uSrc, clamp(vUv + vec2(-t.x,  t.y), 0.001, 0.999)).rgb;
    vec3 e = texture(uSrc, clamp(vUv + vec2( t.x,  t.y), 0.001, 0.999)).rgb;
    oColor = vec4(a * 0.4 + (b + c + d + e) * 0.15, 1.0);
}
)";

constexpr const char* kUpsamplePsGlsl = R"(#version 300 es
precision highp float;
uniform sampler2D uSrc;
layout(std140) uniform PostCB {
    vec4 uTexelSize;
    vec4 uParams;
    vec4 uExtra;
};
in vec2 vUv;
out vec4 oColor;
void main() {
    vec2 t = uTexelSize.xy * 1.25;
    vec3 c = texture(uSrc, clamp(vUv + vec2(-t.x, -t.y), 0.001, 0.999)).rgb * 1.0;
    c += texture(uSrc, clamp(vUv + vec2( 0.0, -t.y), 0.001, 0.999)).rgb * 2.0;
    c += texture(uSrc, clamp(vUv + vec2( t.x, -t.y), 0.001, 0.999)).rgb * 1.0;
    c += texture(uSrc, clamp(vUv + vec2(-t.x,  0.0), 0.001, 0.999)).rgb * 2.0;
    c += texture(uSrc, clamp(vUv,                    0.001, 0.999)).rgb * 4.0;
    c += texture(uSrc, clamp(vUv + vec2( t.x,  0.0), 0.001, 0.999)).rgb * 2.0;
    c += texture(uSrc, clamp(vUv + vec2(-t.x,  t.y), 0.001, 0.999)).rgb * 1.0;
    c += texture(uSrc, clamp(vUv + vec2( 0.0,  t.y), 0.001, 0.999)).rgb * 2.0;
    c += texture(uSrc, clamp(vUv + vec2( t.x,  t.y), 0.001, 0.999)).rgb * 1.0;
    oColor = vec4(c * (0.65 / 16.0), 1.0);
}
)";

constexpr const char* kCompositePsGlsl = R"(#version 300 es
precision highp float;
uniform sampler2D uSceneHdr;
uniform sampler2D uBloom;
layout(std140) uniform PostCB {
    vec4 uTexelSize;
    vec4 uParams;
    vec4 uExtra;
};
in vec2 vUv;
out vec4 oColor;

vec3 toneAndGamma(vec3 hdr, vec3 bloomCol, float exposure, float bloomInt) {
    vec3 c = (hdr + bloomCol * bloomInt) * exposure;
    c = (c * (2.51 * c + 0.03)) / (c * (2.43 * c + 0.59) + 0.14);
    return pow(clamp(c, vec3(0.0), vec3(1.0)), vec3(1.0 / 2.2));
}

float lumaFn(vec3 rgb) {
    return dot(rgb, vec3(0.299, 0.587, 0.114));
}

void main() {
    vec2 uv = clamp(vUv, 0.0005, 0.9995);
    vec2 t = uTexelSize.xy;
    vec3 bloomC = texture(uBloom, uv).rgb;
    vec3 center = toneAndGamma(texture(uSceneHdr, uv).rgb, bloomC, uParams.x, uParams.z);

    if (uExtra.x > 0.01) {
        vec3 nW = toneAndGamma(texture(uSceneHdr, clamp(uv + vec2(-t.x, -t.y), 0.0005, 0.9995)).rgb, bloomC, uParams.x, uParams.z);
        vec3 nE = toneAndGamma(texture(uSceneHdr, clamp(uv + vec2( t.x, -t.y), 0.0005, 0.9995)).rgb, bloomC, uParams.x, uParams.z);
        vec3 sW = toneAndGamma(texture(uSceneHdr, clamp(uv + vec2(-t.x,  t.y), 0.0005, 0.9995)).rgb, bloomC, uParams.x, uParams.z);
        vec3 sE = toneAndGamma(texture(uSceneHdr, clamp(uv + vec2( t.x,  t.y), 0.0005, 0.9995)).rgb, bloomC, uParams.x, uParams.z);
        float lNW = lumaFn(nW), lNE = lumaFn(nE), lSW = lumaFn(sW), lSE = lumaFn(sE), lM = lumaFn(center);
        float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
        float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
        vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));
        float dirReduce = max((lNW + lNE + lSW + lSE) * 0.03125, 1.0 / 128.0);
        float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
        dir = clamp(dir * rcpDirMin, vec2(-6.0), vec2(6.0)) * t;
        vec3 rgbA = 0.5 * (
            toneAndGamma(texture(uSceneHdr, clamp(uv + dir * (1.0 / 3.0 - 0.5), 0.0005, 0.9995)).rgb, bloomC, uParams.x, uParams.z) +
            toneAndGamma(texture(uSceneHdr, clamp(uv + dir * (2.0 / 3.0 - 0.5), 0.0005, 0.9995)).rgb, bloomC, uParams.x, uParams.z));
        vec3 rgbB = rgbA * 0.5 + 0.25 * (
            toneAndGamma(texture(uSceneHdr, clamp(uv + dir * -0.5, 0.0005, 0.9995)).rgb, bloomC, uParams.x, uParams.z) +
            toneAndGamma(texture(uSceneHdr, clamp(uv + dir *  0.5, 0.0005, 0.9995)).rgb, bloomC, uParams.x, uParams.z));
        float lB = lumaFn(rgbB);
        vec3 aaCol = (lB < lMin || lB > lMax) ? rgbA : rgbB;
        center = mix(center, aaCol, clamp(uExtra.x, 0.0, 1.0));
    }

    vec2 v = uv * 2.0 - 1.0;
    float vig = 1.0 - dot(v, v) * uParams.w * 0.5;
    center *= clamp(vig, 0.55, 1.0);
    oColor = vec4(clamp(center, vec3(0.0), vec3(1.0)), 1.0);
}
)";

} // namespace

PostProcessPipeline::~PostProcessPipeline() {
    shutdown();
}

Matrix::Result<void> PostProcessPipeline::initialize(std::uint32_t width, std::uint32_t height) {
    if (initialized_) {
        return resize(width, height);
    }

    auto mkShader = [&](const char* psSrc, const char* psGlsl,
                      Matrix::RHI::ShaderHandle& outSh) -> Matrix::Result<void> {
        auto r = device_.createShader({kFullscreenVsHlsl, psSrc, "VSMain", "PSMain",
                                       kFullscreenVsGlsl, psGlsl});
        if (!r) return Matrix::Result<void>::err(r.error());
        outSh = r.value();
        return Matrix::Result<void>::ok();
    };
    if (auto r = mkShader(kBrightDownPsHlsl, kBrightDownPsGlsl, brightDownShader_); !r) { shutdown(); return r; }
    if (auto r = mkShader(kDownsamplePsHlsl, kDownsamplePsGlsl, downsampleShader_); !r) { shutdown(); return r; }
    if (auto r = mkShader(kUpsamplePsHlsl, kUpsamplePsGlsl, upsampleShader_); !r) { shutdown(); return r; }
    if (auto r = mkShader(kCompositePsHlsl, kCompositePsGlsl, compositeShader_); !r) { shutdown(); return r; }

    auto mkPso = [&](Matrix::RHI::ShaderHandle sh,
                     Matrix::RHI::BlendMode blend,
                     Matrix::RHI::TextureFormat fmt,
                     Matrix::RHI::PipelineHandle& outPso) -> Matrix::Result<void> {
        Matrix::RHI::PipelineDesc d;
        d.shader = sh;
        d.blendMode = blend;
        d.cullMode = Matrix::RHI::CullMode::None;
        d.depthTest = false;
        d.depthWrite = false;
        d.colorFormat = fmt;
        auto r = device_.createPipeline(d);
        if (!r) return Matrix::Result<void>::err(r.error());
        outPso = r.value();
        return Matrix::Result<void>::ok();
    };

    if (auto r = mkPso(brightDownShader_, Matrix::RHI::BlendMode::Opaque, Matrix::RHI::TextureFormat::RGBA16F, brightDownPso_); !r) { shutdown(); return r; }
    if (auto r = mkPso(downsampleShader_, Matrix::RHI::BlendMode::Opaque, Matrix::RHI::TextureFormat::RGBA16F, downsamplePso_); !r) { shutdown(); return r; }
    if (auto r = mkPso(upsampleShader_, Matrix::RHI::BlendMode::Additive, Matrix::RHI::TextureFormat::RGBA16F, upsamplePso_); !r) { shutdown(); return r; }
    if (auto r = mkPso(compositeShader_, Matrix::RHI::BlendMode::Opaque, Matrix::RHI::TextureFormat::RGBA8Unorm, compositePso_); !r) { shutdown(); return r; }

    auto cbRes = device_.createBuffer({Matrix::RHI::BufferUsage::Constant, sizeof(PostCBData), true, nullptr});
    if (!cbRes) { shutdown(); return Matrix::Result<void>::err(cbRes.error()); }
    postCB_ = cbRes.value();

    if (auto r = createTargets(width, height); !r) { shutdown(); return r; }
    initialized_ = true;
    return Matrix::Result<void>::ok();
}

Matrix::Result<void> PostProcessPipeline::createTargets(std::uint32_t width, std::uint32_t height) {
    width_ = std::max(1u, width);
    height_ = std::max(1u, height);

    auto mkRt = [&](std::uint32_t w, std::uint32_t h, Matrix::RHI::TextureHandle& outTex) -> Matrix::Result<void> {
        Matrix::RHI::TextureDesc td;
        td.width = std::max(1u, w);
        td.height = std::max(1u, h);
        td.format = Matrix::RHI::TextureFormat::RGBA16F;
        td.filter = Matrix::RHI::FilterMode::Linear;
        td.wrap = Matrix::RHI::WrapMode::ClampToEdge;
        td.renderTarget = true;
        auto r = device_.createTexture(td);
        if (!r) return Matrix::Result<void>::err(r.error());
        outTex = r.value();
        return Matrix::Result<void>::ok();
    };

    if (auto r = mkRt(width_, height_, sceneHdrRT_); !r) return r;
    if (auto r = mkRt(std::max(1u, width_ / 2u), std::max(1u, height_ / 2u), bloomHalf_); !r) return r;
    if (auto r = mkRt(std::max(1u, width_ / 4u), std::max(1u, height_ / 4u), bloomQuarter_); !r) return r;
    if (auto r = mkRt(std::max(1u, width_ / 8u), std::max(1u, height_ / 8u), bloomEighth_); !r) return r;
    if (auto r = mkRt(std::max(1u, width_ / 16u), std::max(1u, height_ / 16u), bloomSixteenth_); !r) return r;
    return Matrix::Result<void>::ok();
}

void PostProcessPipeline::destroyTargets() noexcept {
    auto killTex = [&](Matrix::RHI::TextureHandle& h) {
        if (h.isValid()) {
            device_.destroyTexture(h);
            h = {};
        }
    };
    killTex(bloomSixteenth_);
    killTex(bloomEighth_);
    killTex(bloomQuarter_);
    killTex(bloomHalf_);
    killTex(sceneHdrRT_);
}

Matrix::Result<void> PostProcessPipeline::resize(std::uint32_t width, std::uint32_t height) {
    const std::uint32_t w = std::max(1u, width);
    const std::uint32_t h = std::max(1u, height);
    if (initialized_ && w == width_ && h == height_) {
        return Matrix::Result<void>::ok();
    }
    device_.waitIdle();
    destroyTargets();
    return createTargets(w, h);
}

void PostProcessPipeline::shutdown() noexcept {
    device_.waitIdle();
    destroyTargets();
    if (postCB_.isValid()) { device_.destroyBuffer(postCB_); postCB_ = {}; }
    auto killPso = [&](Matrix::RHI::PipelineHandle& p) { if (p.isValid()) { device_.destroyPipeline(p); p = {}; } };
    killPso(compositePso_);
    killPso(upsamplePso_);
    killPso(downsamplePso_);
    killPso(brightDownPso_);
    auto killSh = [&](Matrix::RHI::ShaderHandle& s) { if (s.isValid()) { device_.destroyShader(s); s = {}; } };
    killSh(compositeShader_);
    killSh(upsampleShader_);
    killSh(downsampleShader_);
    killSh(brightDownShader_);
    initialized_ = false;
}

Matrix::Result<void> PostProcessPipeline::executeComposite(const PostProcessSettings& settings) {
    if (!initialized_) {
        return Matrix::Result<void>::err(Matrix::ErrorCode::InvalidState, "PostProcessPipeline not initialized");
    }

    auto runPass = [&](Matrix::RHI::TextureHandle dst,
                       std::uint32_t dstW,
                       std::uint32_t dstH,
                       Matrix::RHI::PipelineHandle pso,
                       Matrix::RHI::TextureHandle src0,
                       Matrix::RHI::TextureHandle src1,
                       std::uint32_t srcW,
                       std::uint32_t srcH,
                       bool clearDst) -> Matrix::Result<void> {
        PostCBData cb{};
        cb.texelSize[0] = 1.0f / static_cast<float>(std::max(1u, srcW));
        cb.texelSize[1] = 1.0f / static_cast<float>(std::max(1u, srcH));
        cb.texelSize[2] = static_cast<float>(srcW);
        cb.texelSize[3] = static_cast<float>(srcH);
        cb.params[0] = settings.exposure;
        cb.params[1] = settings.bloomThreshold;
        cb.params[2] = settings.bloomIntensity;
        cb.params[3] = settings.vignetteStrength;
        cb.extra[0] = settings.fxaaStrength;
        (void)device_.updateBuffer(postCB_, 0, &cb, sizeof(cb));

        Matrix::RHI::RenderPassDesc rp;
        rp.renderTarget = dst;
        rp.clear = clearDst;
        rp.enableDepth = false;
        rp.clearDepth = false;
        auto bp = device_.beginRenderPass(rp);
        if (!bp) return bp;
        device_.setViewport(0.0f, 0.0f, static_cast<float>(dstW), static_cast<float>(dstH));
        device_.setScissor(0, 0, dstW, dstH);
        device_.setPipeline(pso);
        device_.setConstantBuffer(0, postCB_);
        if (src0.isValid()) device_.bindTexture(0, src0);
        if (src1.isValid()) device_.bindTexture(1, src1);
        device_.draw(3u, 0u);
        device_.endRenderPass();
        return Matrix::Result<void>::ok();
    };

    const std::uint32_t w2 = std::max(1u, width_ / 2u), h2 = std::max(1u, height_ / 2u);
    const std::uint32_t w4 = std::max(1u, width_ / 4u), h4 = std::max(1u, height_ / 4u);
    const std::uint32_t w8 = std::max(1u, width_ / 8u), h8 = std::max(1u, height_ / 8u);
    const std::uint32_t w16 = std::max(1u, width_ / 16u), h16 = std::max(1u, height_ / 16u);

    // 1. Bright extract + downsample pyramid
    if (auto r = runPass(bloomHalf_, w2, h2, brightDownPso_, sceneHdrRT_, {}, width_, height_, true); !r) return r;
    if (auto r = runPass(bloomQuarter_, w4, h4, downsamplePso_, bloomHalf_, {}, w2, h2, true); !r) return r;
    if (auto r = runPass(bloomEighth_, w8, h8, downsamplePso_, bloomQuarter_, {}, w4, h4, true); !r) return r;
    if (auto r = runPass(bloomSixteenth_, w16, h16, downsamplePso_, bloomEighth_, {}, w8, h8, true); !r) return r;

    // 2. Additive tent upsample pyramid
    if (auto r = runPass(bloomEighth_, w8, h8, upsamplePso_, bloomSixteenth_, {}, w16, h16, false); !r) return r;
    if (auto r = runPass(bloomQuarter_, w4, h4, upsamplePso_, bloomEighth_, {}, w8, h8, false); !r) return r;
    if (auto r = runPass(bloomHalf_, w2, h2, upsamplePso_, bloomQuarter_, {}, w4, h4, false); !r) return r;

    // 3. Final HDR Composite + ACES ToneMapping + FXAA onto Swapchain Backbuffer (invalid renderTarget = swapchain)
    return runPass({}, width_, height_, compositePso_, sceneHdrRT_, bloomHalf_, width_, height_, true);
}

} // namespace HorizonCity
