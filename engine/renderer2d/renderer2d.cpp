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
    if (additivePipeline_.isValid()) {
        device_.destroyPipeline(additivePipeline_);
        additivePipeline_ = {};
    }
    if (alphaPipeline_.isValid()) {
        device_.destroyPipeline(alphaPipeline_);
        alphaPipeline_ = {};
    }
    if (spriteShader_.isValid()) {
        device_.destroyShader(spriteShader_);
        spriteShader_ = {};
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
    manageDeviceFrame_ = true;
    beginPass(camera, sortMode, passDesc, blendMode);
}

void Renderer2D::beginPass(const Camera2D& camera,
                           SortMode sortMode,
                           const RHI::RenderPassDesc& passDesc,
                           RHI::BlendMode blendMode) {
    activeCamera_ = camera;
    activeSortMode_ = sortMode;
    activePassDesc_ = passDesc;
    activeBlendMode_ = blendMode;
    queue_.clear();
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
    q.submissionIndex = static_cast<std::uint32_t>(queue_.size());
    q.texture = tex.handle;
    q.filter = tex.filter;
    q.colorRgba = sprite.color.toPackedRgba8();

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
    sortItems_.resize(qSize);
    if (activeSortMode_ == SortMode::LayerAndTexture) {
        for (std::size_t i = 0; i < qSize; ++i) {
            const auto& q = queue_[i];
            const std::uint64_t layerBits = static_cast<std::uint64_t>(static_cast<std::uint16_t>(
                static_cast<std::int32_t>(q.layer) + 32768));
            const std::uint64_t texBits = static_cast<std::uint64_t>(q.textureId & 0xFFFFu);
            sortItems_[i] = SortItem{(layerBits << 48u) | (texBits << 32u) | q.submissionIndex,
                                     static_cast<std::uint32_t>(i)};
        }
        std::sort(sortItems_.begin(), sortItems_.end(), [](const SortItem& a, const SortItem& b) {
            return a.key < b.key;
        });
    } else if (activeSortMode_ == SortMode::LayerAndDepth) {
        for (std::size_t i = 0; i < qSize; ++i) {
            sortItems_[i] = SortItem{0u, static_cast<std::uint32_t>(i)};
        }
        std::sort(sortItems_.begin(), sortItems_.end(), [&](const SortItem& a, const SortItem& b) {
            const auto& qa = queue_[a.index];
            const auto& qb = queue_[b.index];
            if (qa.layer != qb.layer) {
                return qa.layer < qb.layer;
            }
            if (qa.depth != qb.depth) {
                return qa.depth < qb.depth;
            }
            return qa.submissionIndex < qb.submissionIndex;
        });
    } else {
        for (std::size_t i = 0; i < qSize; ++i) {
            sortItems_[i] = SortItem{i, static_cast<std::uint32_t>(i)};
        }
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
    device_.setPipeline(activeBlendMode_ == RHI::BlendMode::Additive ? additivePipeline_
                                                                     : alphaPipeline_);
    device_.setConstantBuffer(0, cameraCBuffer_);

    batchVertices_.clear();
    batchTextures_.clear();

    for (const SortItem& item : sortItems_) {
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
            v.colorRgba = q.colorRgba;
            v.texSlotAndSampler = packedTex;
            batchVertices_.push_back(v);
        }
    }

    auto lastFlush = flushBatch();
    if (!lastFlush) {
        return lastFlush;
    }

    device_.endRenderPass();
    if (manageDeviceFrame_) {
        auto efRes = device_.endFrame();
        if (!efRes) {
            return efRes;
        }
    }

    stats_.cpuBatchEncodeMs = phaseClock.tick() * 1000.0;
    const auto rhiStats = device_.stats();
    stats_.spritesSubmitted = queue_.size();
    stats_.drawCalls = rhiStats.drawCalls;
    stats_.verticesSubmitted = rhiStats.verticesSubmitted;
    stats_.trianglesSubmitted = (rhiStats.indicesSubmitted / 3u);
    stats_.gpuFrameMs = rhiStats.gpuFrameTimeMs;
    stats_.gpuMemoryBytes = rhiStats.gpuMemoryBytes;

    manageDeviceFrame_ = false;
    return Result<void>::ok();
}

} // namespace Matrix
