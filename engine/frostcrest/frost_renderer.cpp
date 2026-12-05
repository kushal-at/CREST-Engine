#include "matrix/frostcrest/frost_manager.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Matrix::FrostCrest {

namespace {

constexpr const char* kFrostVertexHlsl = R"(
cbuffer CameraCB : register(b0)
{
    column_major float4x4 uViewProj;
};

struct VSInput
{
    float3 pos : POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};

struct PSInput
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};

PSInput VSMain(VSInput input)
{
    PSInput output;
    output.pos = mul(uViewProj, float4(input.pos, 1.0f));
    output.uv  = input.uv;
    output.col = input.col;
    return output;
}
)";

constexpr const char* kFrostPixelHlsl = R"(
Texture2D uTex0 : register(t0);
SamplerState uLinearSampler : register(s1);

struct PSInput
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
    float4 col : COLOR0;
};

float4 PSMain(PSInput input) : SV_TARGET
{
    float4 tex = uTex0.Sample(uLinearSampler, input.uv);
    float4 outCol = tex * input.col;
    if (outCol.a < 0.004f) discard;
    return outCol;
}
)";

constexpr const char* kFrostVertexGlsl = R"(#version 300 es
precision highp float;

layout(std140) uniform CameraCB {
    mat4 uViewProj;
};

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aCol;

out vec2 vUv;
out vec4 vCol;

void main() {
    vec4 pos = uViewProj * vec4(aPos, 1.0);
    pos.z = pos.z * 2.0 - pos.w;
    gl_Position = pos;
    vUv = aUv;
    vCol = aCol;
}
)";

constexpr const char* kFrostPixelGlsl = R"(#version 300 es
precision highp float;

uniform sampler2D uTex0;

in vec2 vUv;
in vec4 vCol;
out vec4 oColor;

void main() {
    vec4 tex = texture(uTex0, vUv);
    vec4 outCol = tex * vCol;
    if (outCol.a < 0.004) discard;
    oColor = outCol;
}
)";

} // namespace

FrostRenderer::FrostRenderer(RHI::IRHIDevice& device) noexcept : device_(device) {}

FrostRenderer::~FrostRenderer() {
    shutdown();
}

Result<void> FrostRenderer::buildPipelines() {
    if (alphaPipeline_.isValid()) {
        device_.destroyPipeline(alphaPipeline_);
        alphaPipeline_ = {};
    }
    if (additivePipeline_.isValid()) {
        device_.destroyPipeline(additivePipeline_);
        additivePipeline_ = {};
    }

    const RHI::VertexAttribute attribs[] = {
        {"POSITION", 0, RHI::VertexAttribFormat::Float3, static_cast<std::uint32_t>(offsetof(FrostVertex, pos))},
        {"TEXCOORD", 0, RHI::VertexAttribFormat::Float2, static_cast<std::uint32_t>(offsetof(FrostVertex, uv))},
        {"COLOR",    0, RHI::VertexAttribFormat::Float4, static_cast<std::uint32_t>(offsetof(FrostVertex, color))},
    };

    RHI::PipelineDesc pd;
    pd.shader = shader_;
    pd.attributes = attribs;
    pd.attributeCount = 3u;
    pd.vertexStride = sizeof(FrostVertex);
    pd.cullMode = RHI::CullMode::None;
    pd.depthTest = true;
    pd.depthWrite = false;
    pd.depthCompare = RHI::DepthCompare::LessEqual;
    pd.colorFormat = colorFormat_;

    pd.blendMode = RHI::BlendMode::AlphaBlend;
    auto aRes = device_.createPipeline(pd);
    if (!aRes) return Result<void>::err(aRes.error());
    alphaPipeline_ = aRes.value();

    pd.blendMode = RHI::BlendMode::Additive;
    auto addRes = device_.createPipeline(pd);
    if (!addRes) {
        device_.destroyPipeline(alphaPipeline_);
        alphaPipeline_ = {};
        return Result<void>::err(addRes.error());
    }
    additivePipeline_ = addRes.value();
    return Result<void>::ok();
}

Result<void> FrostRenderer::initialize() {
    if (initialized_) return Result<void>::ok();

    auto shRes = device_.createShader({kFrostVertexHlsl, kFrostPixelHlsl, "VSMain", "PSMain",
                                     kFrostVertexGlsl, kFrostPixelGlsl});
    if (!shRes) return Result<void>::err(shRes.error());
    shader_ = shRes.value();

    auto pipRes = buildPipelines();
    if (!pipRes) {
        shutdown();
        return pipRes;
    }

    RHI::BufferDesc vbDesc;
    vbDesc.usage = RHI::BufferUsage::Vertex;
    vbDesc.sizeBytes = static_cast<std::size_t>(kMaxBatchVertices) * sizeof(FrostVertex);
    vbDesc.dynamic = true;
    auto vbRes = device_.createBuffer(vbDesc);
    if (!vbRes) {
        shutdown();
        return Result<void>::err(vbRes.error());
    }
    vertexBuffer_ = vbRes.value();

    RHI::BufferDesc ibDesc;
    ibDesc.usage = RHI::BufferUsage::Index;
    ibDesc.sizeBytes = static_cast<std::size_t>(kMaxBatchVertices * 3u) * sizeof(std::uint32_t);
    ibDesc.dynamic = true;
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

    // Create crisp 64x64 Gaussian radial soft particle sprite texture
    constexpr std::uint32_t kTexSize = 64u;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(kTexSize) * kTexSize * 4u, 255u);
    const float half = static_cast<float>(kTexSize - 1u) * 0.5f;
    for (std::uint32_t y = 0; y < kTexSize; ++y) {
        for (std::uint32_t x = 0; x < kTexSize; ++x) {
            const float dx = (static_cast<float>(x) - half) / half;
            const float dy = (static_cast<float>(y) - half) / half;
            const float r2 = dx * dx + dy * dy;
            const float alpha = (r2 >= 1.0f) ? 0.0f : std::pow(1.0f - r2, 1.85f);
            const std::size_t idx = (static_cast<std::size_t>(y) * kTexSize + x) * 4u;
            pixels[idx + 0u] = 255u;
            pixels[idx + 1u] = 255u;
            pixels[idx + 2u] = 255u;
            pixels[idx + 3u] = static_cast<std::uint8_t>(std::clamp(alpha * 255.0f, 0.0f, 255.0f));
        }
    }
    RHI::TextureDesc tDesc;
    tDesc.width = kTexSize;
    tDesc.height = kTexSize;
    tDesc.format = RHI::TextureFormat::RGBA8Unorm;
    tDesc.filter = RHI::FilterMode::Linear;
    tDesc.initialData = pixels.data();
    auto texRes = device_.createTexture(tDesc);
    if (!texRes) {
        shutdown();
        return Result<void>::err(texRes.error());
    }
    softCircleTex_ = {texRes.value(), kTexSize, kTexSize, RHI::FilterMode::Linear};
    boundTextures_[0] = softCircleTex_;

    initialized_ = true;
    return Result<void>::ok();
}

void FrostRenderer::shutdown() noexcept {
    if (softCircleTex_.isValid()) {
        device_.destroyTexture(softCircleTex_.handle);
        softCircleTex_ = {};
    }
    if (cameraCBuffer_.isValid()) { device_.destroyBuffer(cameraCBuffer_); cameraCBuffer_ = {}; }
    if (indexBuffer_.isValid())   { device_.destroyBuffer(indexBuffer_);   indexBuffer_ = {}; }
    if (vertexBuffer_.isValid())  { device_.destroyBuffer(vertexBuffer_);  vertexBuffer_ = {}; }
    if (alphaPipeline_.isValid())    { device_.destroyPipeline(alphaPipeline_);    alphaPipeline_ = {}; }
    if (additivePipeline_.isValid()) { device_.destroyPipeline(additivePipeline_); additivePipeline_ = {}; }
    if (shader_.isValid())           { device_.destroyShader(shader_);             shader_ = {}; }
    initialized_ = false;
}

Result<void> FrostRenderer::setColorTargetFormat(RHI::TextureFormat format) {
    if (colorFormat_ == format) return Result<void>::ok();
    colorFormat_ = format;
    if (!initialized_) return Result<void>::ok();
    device_.waitIdle();
    return buildPipelines();
}

void FrostRenderer::setTexture(std::uint32_t slot, Texture2D tex) noexcept {
    if (slot < boundTextures_.size()) {
        boundTextures_[slot] = tex;
    }
}

Result<void> FrostRenderer::drawStream(RHI::PipelineHandle pso,
                                       const Mat4& viewProj,
                                       const std::vector<FrostVertex>& verts,
                                       const std::vector<std::uint32_t>& indices,
                                       const RHI::RenderPassDesc& passDesc) {
    if (verts.empty() || indices.empty()) return Result<void>::ok();

    const std::size_t vCount = std::min<std::size_t>(verts.size(), kMaxBatchVertices);
    const std::size_t iCount = std::min<std::size_t>(indices.size(), static_cast<std::size_t>(kMaxBatchVertices) * 3u);

    auto cbRes = device_.updateBuffer(cameraCBuffer_, 0, &viewProj, sizeof(viewProj));
    if (!cbRes) return cbRes;
    auto vbRes = device_.updateBuffer(vertexBuffer_, 0, verts.data(), vCount * sizeof(FrostVertex));
    if (!vbRes) return vbRes;
    auto ibRes = device_.updateBuffer(indexBuffer_, 0, indices.data(), iCount * sizeof(std::uint32_t));
    if (!ibRes) return ibRes;

    auto bp = device_.beginRenderPass(passDesc);
    if (!bp) return bp;

    const float vpW = static_cast<float>(std::max(1u, device_.swapchainWidth()));
    const float vpH = static_cast<float>(std::max(1u, device_.swapchainHeight()));
    device_.setViewport(0.0f, 0.0f, vpW, vpH);
    device_.setScissor(0, 0, device_.swapchainWidth(), device_.swapchainHeight());
    device_.setPipeline(pso);
    device_.setConstantBuffer(0, cameraCBuffer_);
    device_.setVertexBuffer(vertexBuffer_, sizeof(FrostVertex));
    device_.setIndexBuffer(indexBuffer_);

    const RHI::TextureHandle tex0 = boundTextures_[0].isValid() ? boundTextures_[0].handle : softCircleTex_.handle;
    device_.bindTexture(0, tex0);
    device_.drawIndexed(static_cast<std::uint32_t>(iCount), 0, 0);
    device_.endRenderPass();

    ++lastDrawCalls_;
    lastVerticesSubmitted_ += static_cast<std::uint32_t>(vCount);
    return Result<void>::ok();
}

Result<void> FrostRenderer::renderBatches(const Camera3D& camera,
                                          const std::vector<FrostVertex>& alphaVerts,
                                          const std::vector<std::uint32_t>& alphaIndices,
                                          const std::vector<FrostVertex>& addVerts,
                                          const std::vector<std::uint32_t>& addIndices,
                                          const RHI::RenderPassDesc& passDesc) {
    if (!initialized_) {
        return Result<void>::err(ErrorCode::InvalidState, "FrostRenderer is not initialized");
    }
    lastDrawCalls_ = 0u;
    lastVerticesSubmitted_ = 0u;

    const Mat4 vp = camera.viewProjectionMatrix();
    RHI::RenderPassDesc rp = passDesc;
    rp.clear = false;
    rp.enableDepth = true;
    rp.clearDepth = false;

    if (!alphaVerts.empty() && !alphaIndices.empty()) {
        auto r = drawStream(alphaPipeline_, vp, alphaVerts, alphaIndices, rp);
        if (!r) return r;
    }
    if (!addVerts.empty() && !addIndices.empty()) {
        auto r = drawStream(additivePipeline_, vp, addVerts, addIndices, rp);
        if (!r) return r;
    }
    return Result<void>::ok();
}

} // namespace Matrix::FrostCrest
