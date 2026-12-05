#include "matrix/renderer2d/renderer2d.hpp"

#include "matrix/core/clock.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <cstring>
#include <numeric>

namespace Matrix {

namespace {

constexpr const char* kSpriteVertexHlsl = R"(
cbuffer CameraCB : register(b0)
{
    column_major float4x4 uViewProj;
};

struct VSInput
{
    float2 pos : POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
    uint   tex : TEXCOORD1;
};

struct PSInput
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
    nointerpolation uint tex : TEXCOORD1;
};

PSInput VSMain(VSInput input)
{
    PSInput output;
    output.pos = mul(uViewProj, float4(input.pos, 0.0f, 1.0f));
    output.uv  = input.uv;
    output.col = input.col;
    output.tex = input.tex;
    return output;
}
)";

constexpr const char* kSpritePixelHlsl = R"(
Texture2D uTex0 : register(t0);
Texture2D uTex1 : register(t1);
Texture2D uTex2 : register(t2);
Texture2D uTex3 : register(t3);
Texture2D uTex4 : register(t4);
Texture2D uTex5 : register(t5);
Texture2D uTex6 : register(t6);
Texture2D uTex7 : register(t7);

SamplerState uPointSampler  : register(s0);
SamplerState uLinearSampler : register(s1);

struct PSInput
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
    nointerpolation uint tex : TEXCOORD1;
};

float4 SampleSlot(uint slot, bool linearFilter, float2 uv)
{
    if (linearFilter)
    {
        switch (slot)
        {
        case 0: return uTex0.Sample(uLinearSampler, uv);
        case 1: return uTex1.Sample(uLinearSampler, uv);
        case 2: return uTex2.Sample(uLinearSampler, uv);
        case 3: return uTex3.Sample(uLinearSampler, uv);
        case 4: return uTex4.Sample(uLinearSampler, uv);
        case 5: return uTex5.Sample(uLinearSampler, uv);
        case 6: return uTex6.Sample(uLinearSampler, uv);
        default: return uTex7.Sample(uLinearSampler, uv);
        }
    }
    else
    {
        switch (slot)
        {
        case 0: return uTex0.Sample(uPointSampler, uv);
        case 1: return uTex1.Sample(uPointSampler, uv);
        case 2: return uTex2.Sample(uPointSampler, uv);
        case 3: return uTex3.Sample(uPointSampler, uv);
        case 4: return uTex4.Sample(uPointSampler, uv);
        case 5: return uTex5.Sample(uPointSampler, uv);
        case 6: return uTex6.Sample(uPointSampler, uv);
        default: return uTex7.Sample(uPointSampler, uv);
        }
    }
}

float4 PSMain(PSInput input) : SV_TARGET
{
    uint slot = input.tex & 0xFFu;
    bool linearFilter = ((input.tex >> 8u) & 0x1u) != 0u;
    float4 texColor = SampleSlot(slot, linearFilter, input.uv);
    return texColor * input.col;
}
)";

constexpr const char* kSdfVertexHlsl = R"(
cbuffer CameraCB : register(b0)
{
    column_major float4x4 uViewProj;
};

struct VSInput
{
    float2 pos       : POSITION;
    float2 localPos  : TEXCOORD0;
    float2 halfSize  : TEXCOORD1;
    float4 radii     : TEXCOORD2;
    float4 params    : TEXCOORD3;
    float4 fillTop   : COLOR0;
    float4 fillBot   : COLOR1;
    float4 borderCol : COLOR2;
};

struct PSInput
{
    float4 pos       : SV_POSITION;
    float2 localPos  : TEXCOORD0;
    float2 halfSize  : TEXCOORD1;
    float4 radii     : TEXCOORD2;
    float4 params    : TEXCOORD3;
    float4 fillTop   : COLOR0;
    float4 fillBot   : COLOR1;
    float4 borderCol : COLOR2;
};

PSInput VSMain(VSInput input)
{
    PSInput o;
    o.pos       = mul(uViewProj, float4(input.pos, 0.0f, 1.0f));
    o.localPos  = input.localPos;
    o.halfSize  = input.halfSize;
    o.radii     = input.radii;
    o.params    = input.params;
    o.fillTop   = input.fillTop;
    o.fillBot   = input.fillBot;
    o.borderCol = input.borderCol;
    return o;
}
)";

constexpr const char* kSdfPixelHlsl = R"(
struct PSInput
{
    float4 pos       : SV_POSITION;
    float2 localPos  : TEXCOORD0;
    float2 halfSize  : TEXCOORD1;
    float4 radii     : TEXCOORD2;
    float4 params    : TEXCOORD3;
    float4 fillTop   : COLOR0;
    float4 fillBot   : COLOR1;
    float4 borderCol : COLOR2;
};

float PickCornerValue(float2 p, float4 r)
{
    // y-down UI coordinates: top < 0, bottom >= 0
    if (p.y < 0.0f) return (p.x < 0.0f) ? r.x : r.y; // TL : TR
    return (p.x >= 0.0f) ? r.z : r.w;                // BR : BL
}

float SdRoundedBox(float2 p, float2 b, float4 r)
{
    float cr = min(PickCornerValue(p, r), min(b.x, b.y));
    float2 q = abs(p) - b + cr;
    return min(max(q.x, q.y), 0.0f) + length(max(q, 0.0f)) - cr;
}

float SdChamferBox(float2 p, float2 b, float4 r)
{
    float c = min(PickCornerValue(p, r), min(b.x, b.y));
    float2 a = abs(p);
    float dBox = max(a.x - b.x, a.y - b.y);
    if (c <= 0.001f) return dBox;
    float dCut = ((a.x - b.x) + (a.y - b.y) + c) * 0.70710678f;
    return max(dBox, dCut);
}

float4 PSMain(PSInput input) : SV_TARGET
{
    float2 p = input.localPos;
    float2 b = max(input.halfSize, float2(0.5f, 0.5f));
    float borderThick = max(0.0f, input.params.x);
    float blur = max(0.5f, input.params.y);
    int mode = (int)(input.params.z + 0.5f);

    float pxScale = max(0.75f, 0.65f * length(fwidth(p)));

    if (mode == 2)
    {
        float R = input.halfSize.x;
        float halfT = max(0.5f, input.halfSize.y);
        float dTrack = abs(length(p) - R) - halfT;
        float trackAlpha = 1.0f - smoothstep(-pxScale, pxScale, dTrack);

        float startA = input.radii.x;
        float span = clamp(input.radii.y - startA, 0.0f, 6.2831853f);
        float fillAlpha = 0.0f;
        if (span > 0.001f)
        {
            float dArc = dTrack;
            if (span < 6.282f)
            {
                float theta = atan2(p.y, p.x);
                float rel = fmod(theta - startA + 12.5663706f, 6.2831853f);
                if (rel > span)
                {
                    if (input.radii.z > 0.5f)
                    {
                        float2 pStart = float2(cos(startA), sin(startA)) * R;
                        float2 pEnd   = float2(cos(startA + span), sin(startA + span)) * R;
                        dArc = min(length(p - pStart), length(p - pEnd)) - halfT;
                    }
                    else
                    {
                        float dAng = min(abs(rel - span), 6.2831853f - rel) * R;
                        dArc = max(dTrack, dAng);
                    }
                }
            }
            fillAlpha = 1.0f - smoothstep(-pxScale, pxScale, dArc);
        }

        float4 tr = float4(input.borderCol.rgb, input.borderCol.a * trackAlpha);
        float4 fg = float4(input.fillTop.rgb,   input.fillTop.a * fillAlpha);
        float outA = fg.a + tr.a * (1.0f - fg.a);
        if (outA < 0.002f) discard;
        float3 outRgb = (fg.rgb * fg.a + tr.rgb * tr.a * (1.0f - fg.a)) / max(outA, 1e-4f);
        return float4(outRgb, outA);
    }

    float d = (mode == 1 || mode == 4) ? SdChamferBox(p, b, input.radii) : SdRoundedBox(p, b, input.radii);

    if (mode == 3 || mode == 4)
    {
        float fall = 1.0f - smoothstep(-blur * 0.45f, blur * 0.85f, d);
        float a = input.fillTop.a * fall * fall;
        if (a < 0.002f) discard;
        return float4(input.fillTop.rgb, a);
    }

    float outerCov = 1.0f - smoothstep(-pxScale, pxScale, d);
    if (outerCov < 0.002f) discard;

    float gradT = saturate((p.y / (2.0f * b.y)) + 0.5f);
    float4 fillCol = lerp(input.fillTop, input.fillBot, gradT);

    float4 res = float4(fillCol.rgb, fillCol.a * outerCov);
    if (borderThick > 0.01f && input.borderCol.a > 0.002f)
    {
        float innerEdge = 1.0f - smoothstep(-pxScale, pxScale, d + borderThick);
        float borderCov = saturate(outerCov - innerEdge);
        float ba = input.borderCol.a * borderCov;
        float totalA = ba + res.a * (1.0f - ba);
        if (totalA > 1e-4f)
        {
            res.rgb = (input.borderCol.rgb * ba + res.rgb * res.a * (1.0f - ba)) / totalA;
            res.a = totalA;
        }
    }
    return res;
}
)";

constexpr const char* kSpriteVertexGlsl = R"(#version 300 es
precision highp float;
precision highp int;

layout(std140) uniform CameraCB {
    mat4 uViewProj;
};

layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aCol;
layout(location = 3) in uint aTex;

out vec2 vUv;
out vec4 vCol;
flat out uint vTex;

void main() {
    vec4 pos = uViewProj * vec4(aPos, 0.0, 1.0);
    pos.z = pos.z * 2.0 - pos.w;
    gl_Position = pos;
    vUv = aUv;
    vCol = aCol;
    vTex = aTex;
}
)";

constexpr const char* kSpritePixelGlsl = R"(#version 300 es
precision highp float;
precision highp int;

uniform sampler2D uTex0;
uniform sampler2D uTex1;
uniform sampler2D uTex2;
uniform sampler2D uTex3;
uniform sampler2D uTex4;
uniform sampler2D uTex5;
uniform sampler2D uTex6;
uniform sampler2D uTex7;

in vec2 vUv;
in vec4 vCol;
flat in uint vTex;

out vec4 oColor;

vec4 sampleSlot(uint slot, vec2 uv) {
    if (slot == 0u) return texture(uTex0, uv);
    if (slot == 1u) return texture(uTex1, uv);
    if (slot == 2u) return texture(uTex2, uv);
    if (slot == 3u) return texture(uTex3, uv);
    if (slot == 4u) return texture(uTex4, uv);
    if (slot == 5u) return texture(uTex5, uv);
    if (slot == 6u) return texture(uTex6, uv);
    return texture(uTex7, uv);
}

void main() {
    uint slot = vTex & 0xFFu;
    oColor = sampleSlot(slot, vUv) * vCol;
}
)";

constexpr const char* kSdfVertexGlsl = R"(#version 300 es
precision highp float;

layout(std140) uniform CameraCB {
    mat4 uViewProj;
};

layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aLocalPos;
layout(location = 2) in vec2 aHalfSize;
layout(location = 3) in vec4 aRadii;
layout(location = 4) in vec4 aParams;
layout(location = 5) in vec4 aFillTop;
layout(location = 6) in vec4 aFillBot;
layout(location = 7) in vec4 aBorderCol;

out vec2 vLocalPos;
out vec2 vHalfSize;
out vec4 vRadii;
out vec4 vParams;
out vec4 vFillTop;
out vec4 vFillBot;
out vec4 vBorderCol;

void main() {
    vec4 pos = uViewProj * vec4(aPos, 0.0, 1.0);
    pos.z = pos.z * 2.0 - pos.w;
    gl_Position = pos;
    vLocalPos = aLocalPos;
    vHalfSize = aHalfSize;
    vRadii = aRadii;
    vParams = aParams;
    vFillTop = aFillTop;
    vFillBot = aFillBot;
    vBorderCol = aBorderCol;
}
)";

constexpr const char* kSdfPixelGlsl = R"(#version 300 es
precision highp float;

in vec2 vLocalPos;
in vec2 vHalfSize;
in vec4 vRadii;
in vec4 vParams;
in vec4 vFillTop;
in vec4 vFillBot;
in vec4 vBorderCol;

out vec4 oColor;

float pickCornerValue(vec2 p, vec4 r) {
    if (p.y < 0.0) return (p.x < 0.0) ? r.x : r.y;
    return (p.x >= 0.0) ? r.z : r.w;
}

float sdRoundedRect(vec2 p, vec2 b, vec4 radii) {
    float r = pickCornerValue(p, radii);
    vec2 q = abs(p) - b + vec2(r, r);
    return min(max(q.x, q.y), 0.0) + length(max(q, vec2(0.0))) - r;
}

float sdCircle(vec2 p, float r) {
    return length(p) - r;
}

float sdCapsuleSegment(vec2 p, vec2 a, vec2 b, float r) {
    vec2 pa = p - a;
    vec2 ba = b - a;
    float h = clamp(dot(pa, ba) / max(dot(ba, ba), 1e-5), 0.0, 1.0);
    return length(pa - ba * h) - r;
}

void main() {
    int shapeType = int(vParams.x + 0.5);
    float borderThick = vParams.y;
    float softAa = max(vParams.z, 0.75);
    float angleRad = vParams.w;

    float d = 0.0;
    if (shapeType == 1) {
        d = sdCircle(vLocalPos, vHalfSize.x);
    } else if (shapeType == 2) {
        vec2 a = vec2(vRadii.x, vRadii.y);
        vec2 b = vec2(vRadii.z, vRadii.w);
        d = sdCapsuleSegment(vLocalPos, a, b, vHalfSize.x);
    } else if (shapeType == 3) {
        float c = cos(angleRad);
        float s = sin(angleRad);
        vec2 rp = vec2(c * vLocalPos.x + s * vLocalPos.y,
                       -s * vLocalPos.x + c * vLocalPos.y);
        vec2 inner = vHalfSize - vec2(vRadii.z, vRadii.z);
        vec2 q = abs(rp) - max(inner, vec2(0.0));
        float dOuter = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - vRadii.z;
        float dRing = abs(dOuter) - max(vRadii.w, 0.5);
        float theta = atan(-rp.y, rp.x);
        if (theta < 0.0) theta += 6.283185307;
        float startA = mod(vRadii.x, 6.283185307);
        if (startA < 0.0) startA += 6.283185307;
        float sweep = clamp(vRadii.y, 0.0, 6.283185307);
        float relA = theta - startA;
        if (relA < 0.0) relA += 6.283185307;
        if (sweep >= 6.28) {
            d = dRing;
        } else {
            float halfMid = sweep * 0.5;
            float angularDist = abs(relA - halfMid);
            if (angularDist > 3.14159265) angularDist = 6.283185307 - angularDist;
            float cutDist = (angularDist - halfMid) * max(vHalfSize.x, 1.0);
            d = max(dRing, cutDist);
        }
    } else {
        d = sdRoundedRect(vLocalPos, vHalfSize, vRadii);
    }

    float pxScale = max(fwidth(d), softAa);
    float outerCov = 1.0 - smoothstep(-pxScale, pxScale, d);
    if (outerCov <= 0.002) {
        discard;
    }

    float gradT = clamp((vLocalPos.y / max(vHalfSize.y * 2.0, 1.0)) + 0.5, 0.0, 1.0);
    vec4 fillCol = mix(vFillTop, vFillBot, gradT);

    vec4 res = vec4(fillCol.rgb, fillCol.a * outerCov);
    if (borderThick > 0.01 && vBorderCol.a > 0.002) {
        float innerEdge = 1.0 - smoothstep(-pxScale, pxScale, d + borderThick);
        float borderCov = clamp(outerCov - innerEdge, 0.0, 1.0);
        float ba = vBorderCol.a * borderCov;
        float totalA = ba + res.a * (1.0 - ba);
        if (totalA > 1e-4) {
            res.rgb = (vBorderCol.rgb * ba + res.rgb * res.a * (1.0 - ba)) / totalA;
            res.a = totalA;
        }
    }
    oColor = res;
}
)";

// Compact 5x7 crisp bitmap glyphs (columns LSB=top, MSB=bottom) for uppercase & HUD characters.
// Arranged in a 16x4 atlas (cells 8x8 -> 128x32 RGBA texture) covering ASCII 32..95.
struct GlyphRow {
    char ch;
    std::uint8_t cols[5];
};

constexpr GlyphRow kFontGlyphs[] = {
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00}},
    {'!', {0x00, 0x00, 0x5F, 0x00, 0x00}},
    {'"', {0x00, 0x07, 0x00, 0x07, 0x00}},
    {'#', {0x14, 0x7F, 0x14, 0x7F, 0x14}},
    {'$', {0x24, 0x2A, 0x7F, 0x2A, 0x12}},
    {'%', {0x23, 0x13, 0x08, 0x64, 0x62}},
    {'&', {0x36, 0x49, 0x55, 0x22, 0x50}},
    {'\'',{0x00, 0x05, 0x03, 0x00, 0x00}},
    {'(', {0x00, 0x1C, 0x22, 0x41, 0x00}},
    {')', {0x00, 0x41, 0x22, 0x1C, 0x00}},
    {'*', {0x14, 0x08, 0x3E, 0x08, 0x14}},
    {'+', {0x08, 0x08, 0x3E, 0x08, 0x08}},
    {',', {0x00, 0x50, 0x30, 0x00, 0x00}},
    {'-', {0x08, 0x08, 0x08, 0x08, 0x08}},
    {'.', {0x00, 0x60, 0x60, 0x00, 0x00}},
    {'/', {0x20, 0x10, 0x08, 0x04, 0x02}},
    {'0', {0x3E, 0x51, 0x49, 0x45, 0x3E}},
    {'1', {0x00, 0x42, 0x7F, 0x40, 0x00}},
    {'2', {0x42, 0x61, 0x51, 0x49, 0x46}},
    {'3', {0x21, 0x41, 0x45, 0x4B, 0x31}},
    {'4', {0x18, 0x14, 0x12, 0x7F, 0x10}},
    {'5', {0x27, 0x45, 0x45, 0x45, 0x39}},
    {'6', {0x3C, 0x4A, 0x49, 0x49, 0x30}},
    {'7', {0x01, 0x71, 0x09, 0x05, 0x03}},
    {'8', {0x36, 0x49, 0x49, 0x49, 0x36}},
    {'9', {0x06, 0x49, 0x49, 0x29, 0x1E}},
    {':', {0x00, 0x36, 0x36, 0x00, 0x00}},
    {';', {0x00, 0x56, 0x36, 0x00, 0x00}},
    {'<', {0x08, 0x14, 0x22, 0x41, 0x00}},
    {'=', {0x14, 0x14, 0x14, 0x14, 0x14}},
    {'>', {0x00, 0x41, 0x22, 0x14, 0x08}},
    {'?', {0x02, 0x01, 0x51, 0x09, 0x06}},
    {'@', {0x32, 0x49, 0x79, 0x41, 0x3E}},
    {'A', {0x7E, 0x11, 0x11, 0x11, 0x7E}},
    {'B', {0x7F, 0x49, 0x49, 0x49, 0x36}},
    {'C', {0x3E, 0x41, 0x41, 0x41, 0x22}},
    {'D', {0x7F, 0x41, 0x41, 0x22, 0x1C}},
    {'E', {0x7F, 0x49, 0x49, 0x49, 0x41}},
    {'F', {0x7F, 0x09, 0x09, 0x09, 0x01}},
    {'G', {0x3E, 0x41, 0x49, 0x49, 0x7A}},
    {'H', {0x7F, 0x08, 0x08, 0x08, 0x7F}},
    {'I', {0x00, 0x41, 0x7F, 0x41, 0x00}},
    {'J', {0x20, 0x40, 0x41, 0x3F, 0x01}},
    {'K', {0x7F, 0x08, 0x14, 0x22, 0x41}},
    {'L', {0x7F, 0x40, 0x40, 0x40, 0x40}},
    {'M', {0x7F, 0x02, 0x0C, 0x02, 0x7F}},
    {'N', {0x7F, 0x04, 0x08, 0x10, 0x7F}},
    {'O', {0x3E, 0x41, 0x41, 0x41, 0x3E}},
    {'P', {0x7F, 0x09, 0x09, 0x09, 0x06}},
    {'Q', {0x3E, 0x41, 0x51, 0x21, 0x5E}},
    {'R', {0x7F, 0x09, 0x19, 0x29, 0x46}},
    {'S', {0x46, 0x49, 0x49, 0x49, 0x31}},
    {'T', {0x01, 0x01, 0x7F, 0x01, 0x01}},
    {'U', {0x3F, 0x40, 0x40, 0x40, 0x3F}},
    {'V', {0x1F, 0x20, 0x40, 0x20, 0x1F}},
    {'W', {0x3F, 0x40, 0x38, 0x40, 0x3F}},
    {'X', {0x63, 0x14, 0x08, 0x14, 0x63}},
    {'Y', {0x07, 0x08, 0x70, 0x08, 0x07}},
    {'Z', {0x61, 0x51, 0x49, 0x45, 0x43}},
    {'[', {0x00, 0x7F, 0x41, 0x41, 0x00}},
    {'\\',{0x02, 0x04, 0x08, 0x10, 0x20}},
    {']', {0x00, 0x41, 0x41, 0x7F, 0x00}},
    {'^', {0x04, 0x02, 0x01, 0x02, 0x04}},
    {'_', {0x40, 0x40, 0x40, 0x40, 0x40}},
};

} // namespace

std::uint32_t SpriteAnimationClip::evaluateFrame(double elapsedSeconds) const noexcept {
    if (frameCount <= 1 || framesPerSecond <= 0.0f) {
        return startFrame;
    }
    const double raw = std::max(0.0, elapsedSeconds) * static_cast<double>(framesPerSecond);
    const auto idx = static_cast<std::uint64_t>(raw);
    if (loop) {
        return startFrame + static_cast<std::uint32_t>(idx % frameCount);
    }
    return startFrame + static_cast<std::uint32_t>(std::min<std::uint64_t>(idx, frameCount - 1));
}

Renderer2D::Renderer2D(RHI::IRHIDevice& device) noexcept : device_(device) {}

Renderer2D::~Renderer2D() {
    shutdown();
    if (aliveToken_) {
        *aliveToken_ = false;
    }
}

Result<void> Renderer2D::initialize() {
    if (initialized_) {
        return Result<void>::ok();
    }

    RHI::ShaderDesc shDesc;
    shDesc.vertexSource = kSpriteVertexHlsl;
    shDesc.pixelSource = kSpritePixelHlsl;
    shDesc.vertexEntry = "VSMain";
    shDesc.pixelEntry = "PSMain";
    shDesc.glslVertexSource = kSpriteVertexGlsl;
    shDesc.glslPixelSource = kSpritePixelGlsl;

    auto shRes = device_.createShader(shDesc);
    if (!shRes) {
        return Result<void>::err(shRes.error());
    }
    spriteShader_ = shRes.value();

    const RHI::VertexAttribute attribs[] = {
        {"POSITION", 0, RHI::VertexAttribFormat::Float2,
         static_cast<std::uint32_t>(offsetof(SpriteVertex, pos))},
        {"TEXCOORD", 0, RHI::VertexAttribFormat::Float2,
         static_cast<std::uint32_t>(offsetof(SpriteVertex, uv))},
        {"COLOR", 0, RHI::VertexAttribFormat::UByte4Norm,
         static_cast<std::uint32_t>(offsetof(SpriteVertex, colorRgba))},
        {"TEXCOORD", 1, RHI::VertexAttribFormat::UInt1,
         static_cast<std::uint32_t>(offsetof(SpriteVertex, texSlotAndSampler))},
    };

    RHI::PipelineDesc psoDesc;
    psoDesc.shader = spriteShader_;
    psoDesc.attributes = attribs;
    psoDesc.attributeCount = 4;
    psoDesc.vertexStride = sizeof(SpriteVertex);
    psoDesc.blendMode = RHI::BlendMode::AlphaBlend;

    auto psoRes = device_.createPipeline(psoDesc);
    if (!psoRes) {
        shutdown();
        return Result<void>::err(psoRes.error());
    }
    alphaPipeline_ = psoRes.value();

    psoDesc.blendMode = RHI::BlendMode::Additive;
    auto addPsoRes = device_.createPipeline(psoDesc);
    if (!addPsoRes) {
        shutdown();
        return Result<void>::err(addPsoRes.error());
    }
    additivePipeline_ = addPsoRes.value();

    // SDF Vector UI Pipeline
    RHI::ShaderDesc sdfShDesc;
    sdfShDesc.vertexSource = kSdfVertexHlsl;
    sdfShDesc.pixelSource = kSdfPixelHlsl;
    sdfShDesc.vertexEntry = "VSMain";
    sdfShDesc.pixelEntry = "PSMain";
    sdfShDesc.glslVertexSource = kSdfVertexGlsl;
    sdfShDesc.glslPixelSource = kSdfPixelGlsl;
    auto sdfShRes = device_.createShader(sdfShDesc);
    if (!sdfShRes) {
        shutdown();
        return Result<void>::err(sdfShRes.error());
    }
    sdfShader_ = sdfShRes.value();

    const RHI::VertexAttribute sdfAttribs[] = {
        {"POSITION", 0, RHI::VertexAttribFormat::Float2, static_cast<std::uint32_t>(offsetof(SdfVertex, pos))},
        {"TEXCOORD", 0, RHI::VertexAttribFormat::Float2, static_cast<std::uint32_t>(offsetof(SdfVertex, localPos))},
        {"TEXCOORD", 1, RHI::VertexAttribFormat::Float2, static_cast<std::uint32_t>(offsetof(SdfVertex, halfSize))},
        {"TEXCOORD", 2, RHI::VertexAttribFormat::Float4, static_cast<std::uint32_t>(offsetof(SdfVertex, radii))},
        {"TEXCOORD", 3, RHI::VertexAttribFormat::Float4, static_cast<std::uint32_t>(offsetof(SdfVertex, params))},
        {"COLOR",    0, RHI::VertexAttribFormat::UByte4Norm, static_cast<std::uint32_t>(offsetof(SdfVertex, fillTopRgba))},
        {"COLOR",    1, RHI::VertexAttribFormat::UByte4Norm, static_cast<std::uint32_t>(offsetof(SdfVertex, fillBotRgba))},
        {"COLOR",    2, RHI::VertexAttribFormat::UByte4Norm, static_cast<std::uint32_t>(offsetof(SdfVertex, borderRgba))},
    };
    RHI::PipelineDesc sdfPsoDesc;
    sdfPsoDesc.shader = sdfShader_;
    sdfPsoDesc.attributes = sdfAttribs;
    sdfPsoDesc.attributeCount = 8;
    sdfPsoDesc.vertexStride = sizeof(SdfVertex);
    sdfPsoDesc.blendMode = RHI::BlendMode::AlphaBlend;
    auto sdfPsoRes = device_.createPipeline(sdfPsoDesc);
    if (!sdfPsoRes) {
        shutdown();
        return Result<void>::err(sdfPsoRes.error());
    }
    sdfPipeline_ = sdfPsoRes.value();

    constexpr std::uint32_t kMaxSdfQuadsPerBatch = 4096u;
    RHI::BufferDesc sdfVbDesc;
    sdfVbDesc.usage = RHI::BufferUsage::Vertex;
    sdfVbDesc.sizeBytes = static_cast<std::size_t>(kMaxSdfQuadsPerBatch) * 4u * sizeof(SdfVertex);
    sdfVbDesc.dynamic = true;
    auto sdfVbRes = device_.createBuffer(sdfVbDesc);
    if (!sdfVbRes) {
        shutdown();
        return Result<void>::err(sdfVbRes.error());
    }
    sdfVertexBuffer_ = sdfVbRes.value();

    RHI::BufferDesc vbDesc;
    vbDesc.usage = RHI::BufferUsage::Vertex;
    vbDesc.sizeBytes = static_cast<std::size_t>(kMaxSpritesPerBatch) * 4u * sizeof(SpriteVertex);
    vbDesc.dynamic = true;
    auto vbRes = device_.createBuffer(vbDesc);
    if (!vbRes) {
        shutdown();
        return Result<void>::err(vbRes.error());
    }
    vertexBuffer_ = vbRes.value();

    std::vector<std::uint32_t> indices(static_cast<std::size_t>(kMaxSpritesPerBatch) * 6u);
    for (std::uint32_t i = 0; i < kMaxSpritesPerBatch; ++i) {
        const std::uint32_t v = i * 4u;
        const std::size_t idx = static_cast<std::size_t>(i) * 6u;
        indices[idx + 0] = v + 0;
        indices[idx + 1] = v + 1;
        indices[idx + 2] = v + 2;
        indices[idx + 3] = v + 2;
        indices[idx + 4] = v + 3;
        indices[idx + 5] = v + 0;
    }

    RHI::BufferDesc ibDesc;
    ibDesc.usage = RHI::BufferUsage::Index;
    ibDesc.sizeBytes = indices.size() * sizeof(std::uint32_t);
    ibDesc.dynamic = false;
    ibDesc.initialData = indices.data();
    auto ibRes = device_.createBuffer(ibDesc);
    if (!ibRes) {
        shutdown();
        return Result<void>::err(ibRes.error());
    }
    indexBuffer_ = ibRes.value();

    RHI::BufferDesc cbDesc;
    cbDesc.usage = RHI::BufferUsage::Constant;
    cbDesc.sizeBytes = sizeof(Mat4);
    cbDesc.dynamic = true;
    auto cbRes = device_.createBuffer(cbDesc);
    if (!cbRes) {
        shutdown();
        return Result<void>::err(cbRes.error());
    }
    cameraCBuffer_ = cbRes.value();

    auto whiteRes = createSolidTexture(1, 1, Color::white(), RHI::FilterMode::Nearest);
    if (!whiteRes) {
        shutdown();
        return Result<void>::err(whiteRes.error());
    }
    whiteTexture_ = whiteRes.value();

    auto fontRes = createFontTexture();
    if (!fontRes) {
        shutdown();
        return fontRes;
    }

    auto lightRes = createRadialLightTexture();
    if (!lightRes) {
        shutdown();
        return lightRes;
    }

    batchVertices_.reserve(static_cast<std::size_t>(kMaxSpritesPerBatch) * 4u);
    batchTextures_.reserve(kMaxTextureSlots);
    queue_.reserve(1024);
    sortItems_.reserve(1024);

    initialized_ = true;
    return Result<void>::ok();
}

void Renderer2D::shutdown() noexcept {
    device_.waitIdle();
    destroyTexture(radialLightTexture_);
    destroyTexture(fontTexture_);
    destroyTexture(whiteTexture_);

    if (cameraCBuffer_.isValid()) {
        device_.destroyBuffer(cameraCBuffer_);
        cameraCBuffer_ = {};
    }
    if (indexBuffer_.isValid()) {
        device_.destroyBuffer(indexBuffer_);
        indexBuffer_ = {};
    }
    if (vertexBuffer_.isValid()) {
        device_.destroyBuffer(vertexBuffer_);
        vertexBuffer_ = {};
    }
    if (sdfVertexBuffer_.isValid()) {
        device_.destroyBuffer(sdfVertexBuffer_);
        sdfVertexBuffer_ = {};
    }
    if (additivePipeline_.isValid()) {
        device_.destroyPipeline(additivePipeline_);
        additivePipeline_ = {};
    }
    if (alphaPipeline_.isValid()) {
        device_.destroyPipeline(alphaPipeline_);
        alphaPipeline_ = {};
    }
    if (sdfPipeline_.isValid()) {
        device_.destroyPipeline(sdfPipeline_);
        sdfPipeline_ = {};
    }
    if (spriteShader_.isValid()) {
        device_.destroyShader(spriteShader_);
        spriteShader_ = {};
    }
    if (sdfShader_.isValid()) {
        device_.destroyShader(sdfShader_);
        sdfShader_ = {};
    }
    initialized_ = false;
}

Result<void> Renderer2D::createRadialLightTexture() {
    constexpr std::uint32_t kSize = 128;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(kSize) * kSize * 4u, 0u);
    const float half = static_cast<float>(kSize) * 0.5f;
    for (std::uint32_t y = 0; y < kSize; ++y) {
        for (std::uint32_t x = 0; x < kSize; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f - half) / half;
            const float dy = (static_cast<float>(y) + 0.5f - half) / half;
            const float dist = std::sqrt(dx * dx + dy * dy);
            const float falloff = std::clamp(1.0f - dist, 0.0f, 1.0f);
            const float smooth = falloff * falloff;
            const auto alpha = static_cast<std::uint8_t>(smooth * 255.0f + 0.5f);
            const std::size_t idx = (static_cast<std::size_t>(y) * kSize + x) * 4u;
            pixels[idx + 0] = 255;
            pixels[idx + 1] = 255;
            pixels[idx + 2] = 255;
            pixels[idx + 3] = alpha;
        }
    }
    auto res = createTextureFromRgba(kSize, kSize, pixels.data(), RHI::FilterMode::Linear, false);
    if (!res) {
        return Result<void>::err(res.error());
    }
    radialLightTexture_ = res.value();
    return Result<void>::ok();
}

Result<void> Renderer2D::createFontTexture() {
    constexpr std::uint32_t kCols = 16;
    constexpr std::uint32_t kRows = 4;
    constexpr std::uint32_t kCell = 8;
    constexpr std::uint32_t kTexW = kCols * kCell;
    constexpr std::uint32_t kTexH = kRows * kCell;

    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(kTexW) * kTexH * 4u, 0u);

    for (std::size_t g = 0; g < std::size(kFontGlyphs); ++g) {
        const std::uint32_t cellX = static_cast<std::uint32_t>(g % kCols) * kCell;
        const std::uint32_t cellY = static_cast<std::uint32_t>(g / kCols) * kCell;
        for (std::uint32_t col = 0; col < 5; ++col) {
            const std::uint8_t bits = kFontGlyphs[g].cols[col];
            for (std::uint32_t row = 0; row < 7; ++row) {
                if ((bits & (1u << row)) != 0u) {
                    const std::size_t px =
                        (static_cast<std::size_t>(cellY + row) * kTexW + (cellX + col)) * 4u;
                    pixels[px + 0] = 255;
                    pixels[px + 1] = 255;
                    pixels[px + 2] = 255;
                    pixels[px + 3] = 255;
                }
            }
        }
    }

    auto res = createTextureFromRgba(kTexW, kTexH, pixels.data(), RHI::FilterMode::Nearest, false);
    if (!res) {
        return Result<void>::err(res.error());
    }
    fontTexture_ = res.value();
    return Result<void>::ok();
}

Result<Texture2D> Renderer2D::createTextureFromRgba(std::uint32_t width,
                                                    std::uint32_t height,
                                                    const std::uint8_t* rgbaPixels,
                                                    RHI::FilterMode filter,
                                                    bool renderTarget) {
    RHI::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = RHI::TextureFormat::RGBA8Unorm;
    desc.filter = filter;
    desc.renderTarget = renderTarget;
    desc.initialData = rgbaPixels;

    auto res = device_.createTexture(desc);
    if (!res) {
        return Result<Texture2D>::err(res.error());
    }
    return Result<Texture2D>::ok(Texture2D{res.value(), width, height, filter});
}

Result<Texture2D> Renderer2D::createSolidTexture(std::uint32_t width,
                                                 std::uint32_t height,
                                                 Color color,
                                                 RHI::FilterMode filter) {
    const std::uint32_t packed = color.toPackedRgba8();
    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(width) * height, packed);
    return createTextureFromRgba(width, height,
                                 reinterpret_cast<const std::uint8_t*>(pixels.data()),
                                 filter, false);
}

Result<Texture2D> Renderer2D::createCheckerTexture(std::uint32_t width,
                                                   std::uint32_t height,
                                                   std::uint32_t cellSize,
                                                   Color a,
                                                   Color b,
                                                   RHI::FilterMode filter) {
    const std::uint32_t pa = a.toPackedRgba8();
    const std::uint32_t pb = b.toPackedRgba8();
    const std::uint32_t cell = std::max(1u, cellSize);
    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(width) * height);
    for (std::uint32_t y = 0; y < height; ++y) {
        for (std::uint32_t x = 0; x < width; ++x) {
            const bool even = (((x / cell) + (y / cell)) & 1u) == 0u;
            pixels[static_cast<std::size_t>(y) * width + x] = even ? pa : pb;
        }
    }
    return createTextureFromRgba(width, height,
                                 reinterpret_cast<const std::uint8_t*>(pixels.data()),
                                 filter, false);
}

Result<Texture2D> Renderer2D::loadTextureFromFile(const std::string& path, RHI::FilterMode filter) {
    auto imgRes = ImageLoader::loadFromFile(path);
    if (!imgRes) {
        return Result<Texture2D>::err(imgRes.error());
    }
    const auto& img = imgRes.value();
    return createTextureFromRgba(img.width, img.height, img.rgbaPixels.data(), filter, false);
}

void Renderer2D::destroyTexture(Texture2D& texture) noexcept {
    if (texture.isValid()) {
        device_.destroyTexture(texture.handle);
        texture = {};
    }
}

void Renderer2D::beginScene(const Camera2D& camera,
                            SortMode sortMode,
                            const RHI::RenderPassDesc& passDesc,
                            RHI::BlendMode blendMode) {
    beginPass(camera, sortMode, passDesc, blendMode);
    manageDeviceFrame_ = true;
}

void Renderer2D::beginPass(const Camera2D& camera,
                           SortMode sortMode,
                           const RHI::RenderPassDesc& passDesc,
                           RHI::BlendMode blendMode) {
    manageDeviceFrame_ = false;
    activeCamera_ = camera;
    activeSortMode_ = sortMode;
    activePassDesc_ = passDesc;
    activeBlendMode_ = blendMode;
    queue_.clear();
    sdfQueue_.clear();
    clipWorldStack_.clear();
    clipIndexStack_.clear();
    clipRects_.clear();
    sortItems_.clear();
    stats_ = Renderer2DStats{};
}

void Renderer2D::drawSprite(const SpriteDesc& sprite) {
    const Texture2D tex = sprite.texture.isValid() ? sprite.texture : whiteTexture_;

    const float ox = -sprite.origin.x * sprite.size.x;
    const float oy = -sprite.origin.y * sprite.size.y;
    const float x0 = ox;
    const float y0 = oy;
    const float x1 = ox + sprite.size.x;
    const float y1 = oy + sprite.size.y;

    QueuedQuad q;
    q.layer = sprite.layer;
    q.depth = sprite.depth;
    q.textureId = tex.handle.id;
    q.submissionIndex = static_cast<std::uint32_t>(queue_.size() + sdfQueue_.size());
    q.clipIndex = clipIndexStack_.empty() ? -1 : clipIndexStack_.back();
    q.texture = tex.handle;
    q.filter = tex.filter;
    const std::uint32_t col = sprite.color.toPackedRgba8();
    q.colorsRgba[0] = col;
    q.colorsRgba[1] = col;
    q.colorsRgba[2] = col;
    q.colorsRgba[3] = col;

    if (std::abs(sprite.rotationRadians) < 1e-6f) {
        q.corners[0] = {sprite.position.x + x0, sprite.position.y + y0};
        q.corners[1] = {sprite.position.x + x1, sprite.position.y + y0};
        q.corners[2] = {sprite.position.x + x1, sprite.position.y + y1};
        q.corners[3] = {sprite.position.x + x0, sprite.position.y + y1};
    } else {
        const float c = std::cos(sprite.rotationRadians);
        const float s = std::sin(sprite.rotationRadians);
        auto xform = [&](float lx, float ly) -> Vec2 {
            return {sprite.position.x + (lx * c - ly * s),
                    sprite.position.y + (lx * s + ly * c)};
        };
        q.corners[0] = xform(x0, y0);
        q.corners[1] = xform(x1, y0);
        q.corners[2] = xform(x1, y1);
        q.corners[3] = xform(x0, y1);
    }

    float u0 = sprite.uv.x;
    float v0 = sprite.uv.y;
    float u1 = sprite.uv.x + sprite.uv.width;
    float v1 = sprite.uv.y + sprite.uv.height;
    if (sprite.flipX) {
        std::swap(u0, u1);
    }
    if (sprite.flipY) {
        std::swap(v0, v1);
    }

    q.uvs[0] = {u0, v0};
    q.uvs[1] = {u1, v0};
    q.uvs[2] = {u1, v1};
    q.uvs[3] = {u0, v1};

    queue_.push_back(q);
}

void Renderer2D::drawQuad(Vec2 center, Vec2 size, Color color, float rotationRadians,
                          std::int16_t layer, float depth) {
    SpriteDesc s;
    s.texture = whiteTexture_;
    s.position = center;
    s.size = size;
    s.origin = {0.5f, 0.5f};
    s.color = color;
    s.rotationRadians = rotationRadians;
    s.layer = layer;
    s.depth = depth;
    drawSprite(s);
}

void Renderer2D::drawQuadGradient(RectF rect, Color topLeft, Color topRight,
                                  Color bottomRight, Color bottomLeft,
                                  std::int16_t layer, float depth) {
    const Vec2 corners[4] = {
        {rect.x, rect.y},
        {rect.x + rect.width, rect.y},
        {rect.x + rect.width, rect.y + rect.height},
        {rect.x, rect.y + rect.height},
    };
    const Color colors[4] = {topLeft, topRight, bottomRight, bottomLeft};
    drawPolygonQuad(corners, colors, layer, depth);
}

void Renderer2D::drawPolygonQuad(const Vec2 corners[4], const Color colors[4],
                                 std::int16_t layer, float depth) {
    if (corners == nullptr || colors == nullptr) return;
    QueuedQuad q;
    q.layer = layer;
    q.depth = depth;
    q.textureId = whiteTexture_.handle.id;
    q.submissionIndex = static_cast<std::uint32_t>(queue_.size() + sdfQueue_.size());
    q.clipIndex = clipIndexStack_.empty() ? -1 : clipIndexStack_.back();
    q.texture = whiteTexture_.handle;
    q.filter = whiteTexture_.filter;
    for (int i = 0; i < 4; ++i) {
        q.corners[i] = corners[i];
        q.uvs[i] = {0.5f, 0.5f};
        q.colorsRgba[i] = colors[i].toPackedRgba8();
    }
    queue_.push_back(std::move(q));
}

void Renderer2D::drawSdfBox(const SdfBoxDesc& desc) {
    if (desc.rect.width <= 0.1f || desc.rect.height <= 0.1f) return;

    const float halfW = desc.rect.width * 0.5f;
    const float halfH = desc.rect.height * 0.5f;
    const Vec2 center{desc.rect.x + halfW, desc.rect.y + halfH};
    const std::int32_t activeClip = clipIndexStack_.empty() ? -1 : clipIndexStack_.back();

    auto emitSdf = [&](Vec2 c, float pad, float mode, Color topC, Color botC, Color brdC,
                       float brdThick, float blur) {
        const float lw = halfW + pad;
        const float lh = halfH + pad;
        const float lxs[4] = {-lw, +lw, +lw, -lw};
        const float lys[4] = {-lh, -lh, +lh, +lh};

        QueuedSdf s;
        s.layer = desc.layer;
        s.depth = desc.depth;
        s.submissionIndex = static_cast<std::uint32_t>(queue_.size() + sdfQueue_.size());
        s.clipIndex = activeClip;

        const std::uint32_t cTop = topC.toPackedRgba8();
        const std::uint32_t cBot = botC.toPackedRgba8();
        const std::uint32_t cBrd = brdC.toPackedRgba8();

        for (int i = 0; i < 4; ++i) {
            SdfVertex& v = s.vertices[i];
            v.pos[0] = c.x + lxs[i] - desc.skewX * lys[i];
            v.pos[1] = c.y + lys[i];
            v.localPos[0] = lxs[i];
            v.localPos[1] = lys[i];
            v.halfSize[0] = halfW;
            v.halfSize[1] = halfH;
            v.radii[0] = desc.radii.topLeft;
            v.radii[1] = desc.radii.topRight;
            v.radii[2] = desc.radii.bottomRight;
            v.radii[3] = desc.radii.bottomLeft;
            v.params[0] = brdThick;
            v.params[1] = blur;
            v.params[2] = mode;
            v.params[3] = 1.0f;
            v.fillTopRgba = cTop;
            v.fillBotRgba = cBot;
            v.borderRgba = cBrd;
        }
        sdfQueue_.push_back(s);
    };

    if (desc.shadowBlur > 0.25f && desc.shadowColor.a > 0.004f) {
        emitSdf(center + desc.shadowOffset, desc.shadowBlur + 2.0f,
                desc.chamferCorners ? 4.0f : 3.0f,
                desc.shadowColor, desc.shadowColor, Color::transparent(),
                0.0f, desc.shadowBlur);
    }

    emitSdf(center, 2.0f, desc.chamferCorners ? 1.0f : 0.0f,
            desc.fillTop, desc.fillBottom, desc.borderColor,
            desc.borderThickness, 1.0f);
}

void Renderer2D::drawSdfRing(const SdfRingDesc& desc) {
    if (desc.radius <= 0.5f || desc.thickness <= 0.1f) return;

    const float rMid = std::max(0.5f, desc.radius - desc.thickness * 0.5f);
    const float halfT = desc.thickness * 0.5f;
    const float ext = desc.radius + 2.5f;
    const float lxs[4] = {-ext, +ext, +ext, -ext};
    const float lys[4] = {-ext, -ext, +ext, +ext};

    QueuedSdf s;
    s.layer = desc.layer;
    s.depth = desc.depth;
    s.submissionIndex = static_cast<std::uint32_t>(queue_.size() + sdfQueue_.size());
    s.clipIndex = clipIndexStack_.empty() ? -1 : clipIndexStack_.back();

    const std::uint32_t cFill = desc.fillColor.toPackedRgba8();
    const std::uint32_t cTrack = desc.trackColor.toPackedRgba8();

    for (int i = 0; i < 4; ++i) {
        SdfVertex& v = s.vertices[i];
        v.pos[0] = desc.center.x + lxs[i];
        v.pos[1] = desc.center.y + lys[i];
        v.localPos[0] = lxs[i];
        v.localPos[1] = lys[i];
        v.halfSize[0] = rMid;
        v.halfSize[1] = halfT;
        v.radii[0] = desc.startAngleRad;
        v.radii[1] = desc.endAngleRad;
        v.radii[2] = desc.roundedCaps ? 1.0f : 0.0f;
        v.radii[3] = 0.0f;
        v.params[0] = 0.0f;
        v.params[1] = 1.0f;
        v.params[2] = 2.0f;
        v.params[3] = 1.0f;
        v.fillTopRgba = cFill;
        v.fillBotRgba = cFill;
        v.borderRgba = cTrack;
    }
    sdfQueue_.push_back(s);
}

void Renderer2D::pushClipRect(RectF worldRect) {
    RectF clamped = worldRect;
    if (!clipWorldStack_.empty()) {
        const RectF& prev = clipWorldStack_.back();
        const float x0 = std::max(prev.x, worldRect.x);
        const float y0 = std::max(prev.y, worldRect.y);
        const float x1 = std::min(prev.right(), worldRect.right());
        const float y1 = std::min(prev.bottom(), worldRect.bottom());
        clamped = {x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0)};
    }
    clipWorldStack_.push_back(clamped);

    const Vec2 sTL = activeCamera_.worldToScreen({clamped.x, clamped.y});
    const Vec2 sBR = activeCamera_.worldToScreen({clamped.right(), clamped.bottom()});
    const float camW = static_cast<float>(std::max(1u, activeCamera_.viewportWidth));
    const float camH = static_cast<float>(std::max(1u, activeCamera_.viewportHeight));
    const float devW = static_cast<float>(std::max(1u, device_.swapchainWidth()));
    const float devH = static_cast<float>(std::max(1u, device_.swapchainHeight()));
    const float sx = devW / camW;
    const float sy = devH / camH;

    const float px0 = std::clamp(std::min(sTL.x, sBR.x) * sx, 0.0f, devW);
    const float py0 = std::clamp(std::min(sTL.y, sBR.y) * sy, 0.0f, devH);
    const float px1 = std::clamp(std::max(sTL.x, sBR.x) * sx, 0.0f, devW);
    const float py1 = std::clamp(std::max(sTL.y, sBR.y) * sy, 0.0f, devH);

    PixelScissor sc;
    sc.x = static_cast<std::int32_t>(std::floor(px0));
    sc.y = static_cast<std::int32_t>(std::floor(py0));
    sc.width = static_cast<std::uint32_t>(std::max(1.0f, std::ceil(px1 - px0)));
    sc.height = static_cast<std::uint32_t>(std::max(1.0f, std::ceil(py1 - py0)));
    clipRects_.push_back(sc);
    clipIndexStack_.push_back(static_cast<std::int32_t>(clipRects_.size() - 1u));
}

void Renderer2D::popClipRect() {
    if (!clipWorldStack_.empty()) clipWorldStack_.pop_back();
    if (!clipIndexStack_.empty()) clipIndexStack_.pop_back();
}

void Renderer2D::clearClipRects() noexcept {
    clipWorldStack_.clear();
    clipIndexStack_.clear();
}

void Renderer2D::drawNineSlice(const NineSliceDesc& desc) {
    const Texture2D tex = desc.texture.isValid() ? desc.texture : whiteTexture_;
    const float tw = static_cast<float>(std::max(1u, tex.width));
    const float th = static_cast<float>(std::max(1u, tex.height));

    const float bl = std::min(desc.borderLeft, desc.rect.width * 0.5f);
    const float br = std::min(desc.borderRight, desc.rect.width * 0.5f);
    const float bt = std::min(desc.borderTop, desc.rect.height * 0.5f);
    const float bb = std::min(desc.borderBottom, desc.rect.height * 0.5f);

    const float xs[4] = {
        desc.rect.x,
        desc.rect.x + bl,
        desc.rect.x + desc.rect.width - br,
        desc.rect.x + desc.rect.width,
    };
    const float ys[4] = {
        desc.rect.y,
        desc.rect.y + bt,
        desc.rect.y + desc.rect.height - bb,
        desc.rect.y + desc.rect.height,
    };

    const float uxs[4] = {0.0f, desc.borderLeft / tw, 1.0f - desc.borderRight / tw, 1.0f};
    const float uys[4] = {0.0f, desc.borderTop / th, 1.0f - desc.borderBottom / th, 1.0f};

    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            const float pw = xs[col + 1] - xs[col];
            const float ph = ys[row + 1] - ys[row];
            if (pw <= 0.0f || ph <= 0.0f) {
                continue;
            }
            SpriteDesc piece;
            piece.texture = tex;
            piece.position = {xs[col], ys[row]};
            piece.size = {pw, ph};
            piece.origin = {0.0f, 0.0f};
            piece.uv = {uxs[col], uys[row], uxs[col + 1] - uxs[col], uys[row + 1] - uys[row]};
            piece.color = desc.color;
            piece.layer = desc.layer;
            piece.depth = desc.depth;
            drawSprite(piece);
        }
    }
}

void Renderer2D::drawLine(Vec2 a, Vec2 b, float thickness, Color color,
                          std::int16_t layer, float depth) {
    const Vec2 d = b - a;
    const float len = std::sqrt(d.x * d.x + d.y * d.y);
    if (len < 1e-5f) {
        return;
    }
    const float angle = std::atan2(d.y, d.x);
    drawQuad((a + b) * 0.5f, {len, std::max(0.5f, thickness)}, color, angle, layer, depth);
}

void Renderer2D::drawRectOutline(RectF rect, float thickness, Color color,
                                 std::int16_t layer, float depth) {
    const Vec2 tl{rect.x, rect.y};
    const Vec2 tr{rect.x + rect.width, rect.y};
    const Vec2 br{rect.x + rect.width, rect.y + rect.height};
    const Vec2 bl{rect.x, rect.y + rect.height};
    drawLine(tl, tr, thickness, color, layer, depth);
    drawLine(tr, br, thickness, color, layer, depth);
    drawLine(br, bl, thickness, color, layer, depth);
    drawLine(bl, tl, thickness, color, layer, depth);
}

void Renderer2D::drawCircle(Vec2 center, float radius, Color color, std::uint32_t segments,
                            std::int16_t layer, float depth) {
    const std::uint32_t segs = std::max(6u, segments);
    constexpr float kTwoPi = 6.28318530718f;
    for (std::uint32_t i = 0; i < segs; ++i) {
        const float a0 = kTwoPi * static_cast<float>(i) / static_cast<float>(segs);
        const float a1 = kTwoPi * static_cast<float>(i + 1u) / static_cast<float>(segs);
        const Vec2 p0{center.x + std::cos(a0) * radius, center.y + std::sin(a0) * radius};
        const Vec2 p1{center.x + std::cos(a1) * radius, center.y + std::sin(a1) * radius};
        drawLine(p0, p1, 2.0f, color, layer, depth);
    }
}

Vec2 Renderer2D::measureText(std::string_view text, float pixelScale) noexcept {
    if (text.empty()) {
        return {0.0f, 0.0f};
    }
    const float scale = std::max(1.0f, pixelScale);
    const float advanceX = 6.0f * scale;
    const float lineAdvanceY = 9.0f * scale;
    const float glyphW = 5.0f * scale;
    const float glyphH = 7.0f * scale;

    float curX = 0.0f;
    float maxX = 0.0f;
    int lines = 1;
    for (char ch : text) {
        if (ch == '\n') {
            maxX = std::max(maxX, curX > 0.0f ? (curX - scale) : 0.0f);
            curX = 0.0f;
            ++lines;
        } else {
            curX += advanceX;
        }
    }
    maxX = std::max(maxX, curX > 0.0f ? std::max(glyphW, curX - scale) : 0.0f);
    const float totalH = (lines <= 1) ? glyphH : (static_cast<float>(lines - 1) * lineAdvanceY + glyphH);
    return {maxX, totalH};
}

void Renderer2D::drawText(std::string_view text, Vec2 topLeft, float pixelScale, Color color,
                          std::int16_t layer, float depth) {
    const float scale = std::max(1.0f, pixelScale);
    const float advanceX = 6.0f * scale;
    const float lineAdvanceY = 9.0f * scale;
    float cursorX = topLeft.x;
    float cursorY = topLeft.y;

    constexpr float kCellU = 8.0f / 128.0f;
    constexpr float kCellV = 8.0f / 32.0f;
    constexpr float kGlyphU = 5.0f / 128.0f;
    constexpr float kGlyphV = 7.0f / 32.0f;

    for (char rawCh : text) {
        if (rawCh == '\n') {
            cursorX = topLeft.x;
            cursorY += lineAdvanceY;
            continue;
        }
        if (rawCh == ' ') {
            cursorX += advanceX;
            continue;
        }
        const char ch = static_cast<char>(std::toupper(static_cast<unsigned char>(rawCh)));
        const int code = static_cast<int>(ch);
        if (code >= 32 && code <= 95) {
            const std::uint32_t idx = static_cast<std::uint32_t>(code - 32);
            const std::uint32_t col = idx % 16u;
            const std::uint32_t row = idx / 16u;

            SpriteDesc glyph;
            glyph.texture = fontTexture_;
            glyph.position = {cursorX, cursorY};
            glyph.size = {5.0f * scale, 7.0f * scale};
            glyph.origin = {0.0f, 0.0f};
            glyph.uv = {static_cast<float>(col) * kCellU,
                        static_cast<float>(row) * kCellV,
                        kGlyphU,
                        kGlyphV};
            glyph.color = color;
            glyph.layer = layer;
            glyph.depth = depth;
            drawSprite(glyph);
        }
        cursorX += advanceX;
    }
}

std::uint32_t Renderer2D::resolveTextureSlot(RHI::TextureHandle handle, bool& needsFlush) {
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(batchTextures_.size()); ++i) {
        if (batchTextures_[i] == handle) {
            return i;
        }
    }
    if (batchTextures_.size() < kMaxTextureSlots) {
        batchTextures_.push_back(handle);
        return static_cast<std::uint32_t>(batchTextures_.size() - 1u);
    }
    needsFlush = true;
    return 0;
}

Result<void> Renderer2D::flushBatch() {
    const std::uint32_t spriteCount = static_cast<std::uint32_t>(batchVertices_.size() / 4u);
    if (spriteCount == 0) {
        return Result<void>::ok();
    }

    auto vbRes = device_.updateBuffer(vertexBuffer_, 0, batchVertices_.data(),
                                      batchVertices_.size() * sizeof(SpriteVertex));
    if (!vbRes) {
        return vbRes;
    }

    device_.setVertexBuffer(vertexBuffer_, sizeof(SpriteVertex));
    device_.setIndexBuffer(indexBuffer_);

    for (std::uint32_t s = 0; s < kMaxTextureSlots; ++s) {
        const RHI::TextureHandle tex =
            (s < batchTextures_.size()) ? batchTextures_[s] : whiteTexture_.handle;
        device_.bindTexture(s, tex);
    }

    device_.drawIndexed(spriteCount * 6u, 0, 0);

    ++stats_.batchFlushes;
    batchVertices_.clear();
    batchTextures_.clear();
    return Result<void>::ok();
}

Result<void> Renderer2D::flushSdfBatch() {
    const std::uint32_t quadCount = static_cast<std::uint32_t>(sdfBatchVertices_.size() / 4u);
    if (quadCount == 0u) {
        return Result<void>::ok();
    }

    auto vbRes = device_.updateBuffer(sdfVertexBuffer_, 0, sdfBatchVertices_.data(),
                                      sdfBatchVertices_.size() * sizeof(SdfVertex));
    if (!vbRes) {
        return vbRes;
    }

    device_.setVertexBuffer(sdfVertexBuffer_, sizeof(SdfVertex));
    device_.setIndexBuffer(indexBuffer_);
    device_.drawIndexed(quadCount * 6u, 0, 0);

    ++stats_.batchFlushes;
    sdfBatchVertices_.clear();
    return Result<void>::ok();
}

Result<void> Renderer2D::endScene() {
    manageDeviceFrame_ = true;
    return endPass();
}

Result<void> Renderer2D::endPass() {
    if (!initialized_) {
        return Result<void>::err(ErrorCode::InvalidState, "Renderer2D is not initialized");
    }

    Clock phaseClock;

    const std::size_t qSize = queue_.size();
    const std::size_t sSize = sdfQueue_.size();
    const std::size_t totalItems = qSize + sSize;
    sortItems_.resize(totalItems);

    if (activeSortMode_ == SortMode::LayerAndTexture) {
        for (std::size_t i = 0; i < qSize; ++i) {
            const auto& q = queue_[i];
            const std::uint64_t layerBits = static_cast<std::uint64_t>(static_cast<std::uint16_t>(
                static_cast<std::int32_t>(q.layer) + 32768));
            const std::uint64_t texBits = static_cast<std::uint64_t>((q.textureId + 1u) & 0xFFFFu);
            sortItems_[i] = SortItem{(layerBits << 48u) | (texBits << 32u) | q.submissionIndex,
                                     static_cast<std::uint32_t>(i), false};
        }
        for (std::size_t i = 0; i < sSize; ++i) {
            const auto& s = sdfQueue_[i];
            const std::uint64_t layerBits = static_cast<std::uint64_t>(static_cast<std::uint16_t>(
                static_cast<std::int32_t>(s.layer) + 32768));
            sortItems_[qSize + i] = SortItem{(layerBits << 48u) | s.submissionIndex,
                                             static_cast<std::uint32_t>(i), true};
        }
        std::sort(sortItems_.begin(), sortItems_.end(), [](const SortItem& a, const SortItem& b) {
            return a.key < b.key;
        });
    } else if (activeSortMode_ == SortMode::LayerAndDepth) {
        for (std::size_t i = 0; i < qSize; ++i) {
            sortItems_[i] = SortItem{0u, static_cast<std::uint32_t>(i), false};
        }
        for (std::size_t i = 0; i < sSize; ++i) {
            sortItems_[qSize + i] = SortItem{0u, static_cast<std::uint32_t>(i), true};
        }
        std::sort(sortItems_.begin(), sortItems_.end(), [&](const SortItem& a, const SortItem& b) {
            const std::int16_t la = a.isSdf ? sdfQueue_[a.index].layer : queue_[a.index].layer;
            const std::int16_t lb = b.isSdf ? sdfQueue_[b.index].layer : queue_[b.index].layer;
            if (la != lb) return la < lb;
            const float da = a.isSdf ? sdfQueue_[a.index].depth : queue_[a.index].depth;
            const float db = b.isSdf ? sdfQueue_[b.index].depth : queue_[b.index].depth;
            if (da != db) return da < db;
            const std::uint32_t sa = a.isSdf ? sdfQueue_[a.index].submissionIndex : queue_[a.index].submissionIndex;
            const std::uint32_t sb = b.isSdf ? sdfQueue_[b.index].submissionIndex : queue_[b.index].submissionIndex;
            return sa < sb;
        });
    } else {
        for (std::size_t i = 0; i < qSize; ++i) {
            sortItems_[i] = SortItem{queue_[i].submissionIndex, static_cast<std::uint32_t>(i), false};
        }
        for (std::size_t i = 0; i < sSize; ++i) {
            sortItems_[qSize + i] = SortItem{sdfQueue_[i].submissionIndex, static_cast<std::uint32_t>(i), true};
        }
        std::sort(sortItems_.begin(), sortItems_.end(), [](const SortItem& a, const SortItem& b) {
            return a.key < b.key;
        });
    }
    stats_.cpuSortMs = phaseClock.tick() * 1000.0;

    if (manageDeviceFrame_) {
        auto bfRes = device_.beginFrame();
        if (!bfRes) {
            return bfRes;
        }
    }

    const Mat4 vp = activeCamera_.viewProjectionMatrix();
    auto cbRes = device_.updateBuffer(cameraCBuffer_, 0, &vp, sizeof(vp));
    if (!cbRes) {
        return cbRes;
    }

    auto brpRes = device_.beginRenderPass(activePassDesc_);
    if (!brpRes) {
        return brpRes;
    }

    const float vpW = static_cast<float>(std::max(1u, device_.swapchainWidth()));
    const float vpH = static_cast<float>(std::max(1u, device_.swapchainHeight()));
    device_.setViewport(0.0f, 0.0f, vpW, vpH);
    device_.setScissor(0, 0, device_.swapchainWidth(), device_.swapchainHeight());
    const RHI::PipelineHandle spritePso =
        (activeBlendMode_ == RHI::BlendMode::Additive) ? additivePipeline_ : alphaPipeline_;
    bool usingSdfPso = false;
    device_.setPipeline(spritePso);
    device_.setConstantBuffer(0, cameraCBuffer_);

    batchVertices_.clear();
    sdfBatchVertices_.clear();
    batchTextures_.clear();
    std::int32_t activeClip = -1;

    auto applyClip = [&](std::int32_t nextClip) -> Result<void> {
        if (nextClip == activeClip) return Result<void>::ok();
        if (auto r = flushBatch(); !r) return r;
        if (auto r = flushSdfBatch(); !r) return r;
        activeClip = nextClip;
        if (activeClip < 0 || static_cast<std::size_t>(activeClip) >= clipRects_.size()) {
            device_.setScissor(0, 0, device_.swapchainWidth(), device_.swapchainHeight());
        } else {
            const auto& sc = clipRects_[static_cast<std::size_t>(activeClip)];
            device_.setScissor(sc.x, sc.y, sc.width, sc.height);
        }
        return Result<void>::ok();
    };

    for (const SortItem& item : sortItems_) {
        const std::int32_t itemClip = item.isSdf ? sdfQueue_[item.index].clipIndex
                                                : queue_[item.index].clipIndex;
        if (itemClip != activeClip) {
            if (auto r = applyClip(itemClip); !r) return r;
        }

        if (item.isSdf) {
            if (!usingSdfPso) {
                if (auto r = flushBatch(); !r) return r;
                device_.setPipeline(sdfPipeline_);
                device_.setConstantBuffer(0, cameraCBuffer_);
                usingSdfPso = true;
            }
            if ((sdfBatchVertices_.size() / 4u) >= 4096u) {
                if (auto r = flushSdfBatch(); !r) return r;
            }
            const auto& s = sdfQueue_[item.index];
            for (int c = 0; c < 4; ++c) {
                sdfBatchVertices_.push_back(s.vertices[c]);
            }
            continue;
        }

        if (usingSdfPso) {
            if (auto r = flushSdfBatch(); !r) return r;
            device_.setPipeline(spritePso);
            device_.setConstantBuffer(0, cameraCBuffer_);
            usingSdfPso = false;
        }

        const auto& q = queue_[item.index];
        bool needsFlush = (batchVertices_.size() / 4u) >= kMaxSpritesPerBatch;
        std::uint32_t slot = 0;
        if (!needsFlush) {
            slot = resolveTextureSlot(q.texture, needsFlush);
        }
        if (needsFlush) {
            auto flRes = flushBatch();
            if (!flRes) {
                return flRes;
            }
            bool unused = false;
            slot = resolveTextureSlot(q.texture, unused);
        }

        const std::uint32_t packedTex =
            (slot & 0xFFu) | ((q.filter == RHI::FilterMode::Linear ? 1u : 0u) << 8u);

        for (int c = 0; c < 4; ++c) {
            SpriteVertex v{};
            v.pos[0] = q.corners[c].x;
            v.pos[1] = q.corners[c].y;
            v.uv[0] = q.uvs[c].x;
            v.uv[1] = q.uvs[c].y;
            v.colorRgba = q.colorsRgba[c];
            v.texSlotAndSampler = packedTex;
            batchVertices_.push_back(v);
        }
    }

    if (auto r = flushBatch(); !r) return r;
    if (auto r = flushSdfBatch(); !r) return r;

    device_.endRenderPass();
    if (manageDeviceFrame_) {
        auto efRes = device_.endFrame();
        if (!efRes) {
            return efRes;
        }
    }

    stats_.cpuBatchEncodeMs = phaseClock.tick() * 1000.0;
    const auto rhiStats = device_.stats();
    stats_.spritesSubmitted = totalItems;
    stats_.drawCalls = rhiStats.drawCalls;
    stats_.verticesSubmitted = rhiStats.verticesSubmitted;
    stats_.trianglesSubmitted = (rhiStats.indicesSubmitted / 3u);
    stats_.gpuFrameMs = rhiStats.gpuFrameTimeMs;
    stats_.gpuMemoryBytes = rhiStats.gpuMemoryBytes;

    manageDeviceFrame_ = false;
    return Result<void>::ok();
}

} // namespace Matrix
