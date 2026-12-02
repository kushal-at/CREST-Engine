#pragma once

#include "matrix/core/result.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/camera2d.hpp"
#include "matrix/renderer2d/math2d.hpp"
#include "matrix/renderer2d/texture.hpp"

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace Matrix {

enum class SortMode : std::uint8_t {
    SubmissionOrder = 0,
    LayerAndDepth = 1,
    LayerAndTexture = 2
};

struct SpriteDesc {
    Texture2D texture{};
    Vec2 position{0.0f, 0.0f};
    Vec2 size{32.0f, 32.0f};
    Vec2 origin{0.5f, 0.5f}; // Normalized pivot [0..1]
    RectF uv{0.0f, 0.0f, 1.0f, 1.0f};
    Color color = Color::white();
    float rotationRadians = 0.0f;
    float depth = 0.0f;
    std::int16_t layer = 0;
    bool flipX = false;
    bool flipY = false;
};

struct NineSliceDesc {
    Texture2D texture{};
    RectF rect{0.0f, 0.0f, 128.0f, 64.0f};
    float borderLeft = 8.0f;
    float borderRight = 8.0f;
    float borderTop = 8.0f;
    float borderBottom = 8.0f;
    Color color = Color::white();
    std::int16_t layer = 0;
    float depth = 0.0f;
};

struct SpriteAnimationClip {
    std::uint32_t startFrame = 0;
    std::uint32_t frameCount = 1;
    float framesPerSecond = 8.0f;
    bool loop = true;

    [[nodiscard]] std::uint32_t evaluateFrame(double elapsedSeconds) const noexcept;
};

struct CornerRadii {
    float topLeft = 0.0f;
    float topRight = 0.0f;
    float bottomRight = 0.0f;
    float bottomLeft = 0.0f;

    [[nodiscard]] static constexpr CornerRadii all(float r) noexcept { return {r, r, r, r}; }
    [[nodiscard]] static constexpr CornerRadii top(float r) noexcept { return {r, r, 0.0f, 0.0f}; }
    [[nodiscard]] static constexpr CornerRadii bottom(float r) noexcept { return {0.0f, 0.0f, r, r}; }
    [[nodiscard]] static constexpr CornerRadii left(float r) noexcept { return {r, 0.0f, 0.0f, r}; }
    [[nodiscard]] static constexpr CornerRadii right(float r) noexcept { return {0.0f, r, r, 0.0f}; }
};

struct SdfBoxDesc {
    RectF rect{};
    CornerRadii radii{};
    Color fillTop = Color::white();
    Color fillBottom = Color::white();
    Color borderColor = Color::transparent();
    float borderThickness = 0.0f;
    float shadowBlur = 0.0f;
    Vec2 shadowOffset{0.0f, 4.0f};
    Color shadowColor = Color::fromRgba8(0, 0, 0, 110);
    bool chamferCorners = false;
    float skewX = 0.0f;
    std::int16_t layer = 0;
    float depth = 0.0f;
};

struct SdfRingDesc {
    Vec2 center{};
    float radius = 24.0f;
    float thickness = 4.0f;
    float startAngleRad = -1.5707963f;
    float endAngleRad = 4.7123889f;
    Color fillColor = Color::white();
    Color trackColor = Color::fromRgba8(255, 255, 255, 28);
    bool roundedCaps = true;
    std::int16_t layer = 0;
    float depth = 0.0f;
};

struct Renderer2DStats {
    std::uint64_t spritesSubmitted = 0;
    std::uint64_t drawCalls = 0;
    std::uint64_t batchFlushes = 0;
    std::uint64_t verticesSubmitted = 0;
    std::uint64_t trianglesSubmitted = 0;
    double cpuSortMs = 0.0;
    double cpuBatchEncodeMs = 0.0;
    double gpuFrameMs = 0.0;
    std::uint64_t gpuMemoryBytes = 0;
};

/// Hardware-accelerated, batched 2D renderer supporting multi-texture batching,
/// layered sorting, 9-slice, primitives, bitmap text, and offscreen render targets.
class Renderer2D {
public:
    static constexpr std::uint32_t kMaxSpritesPerBatch = 16384;
    static constexpr std::uint32_t kMaxTextureSlots = 8;

    explicit Renderer2D(RHI::IRHIDevice& device) noexcept;
    ~Renderer2D();

    Renderer2D(const Renderer2D&) = delete;
    Renderer2D& operator=(const Renderer2D&) = delete;

    Result<void> initialize();
    void shutdown() noexcept;

    [[nodiscard]] Result<Texture2D> createTextureFromRgba(std::uint32_t width,
                                                          std::uint32_t height,
                                                          const std::uint8_t* rgbaPixels,
                                                          RHI::FilterMode filter = RHI::FilterMode::Nearest,
                                                          bool renderTarget = false);
    [[nodiscard]] Result<Texture2D> createSolidTexture(std::uint32_t width,
                                                       std::uint32_t height,
                                                       Color color,
                                                       RHI::FilterMode filter = RHI::FilterMode::Nearest);
    [[nodiscard]] Result<Texture2D> createCheckerTexture(std::uint32_t width,
                                                         std::uint32_t height,
                                                         std::uint32_t cellSize,
                                                         Color a,
                                                         Color b,
                                                         RHI::FilterMode filter = RHI::FilterMode::Nearest);
    [[nodiscard]] Result<Texture2D> loadTextureFromFile(const std::string& path,
                                                        RHI::FilterMode filter = RHI::FilterMode::Nearest);
    void destroyTexture(Texture2D& texture) noexcept;

    [[nodiscard]] Texture2D whiteTexture() const noexcept { return whiteTexture_; }
    [[nodiscard]] Texture2D fontTexture() const noexcept { return fontTexture_; }
    [[nodiscard]] Texture2D radialLightTexture() const noexcept { return radialLightTexture_; }

    /// Single-pass convenience: wraps device_.beginFrame() ... device_.endFrame().
    void beginScene(const Camera2D& camera,
                    SortMode sortMode = SortMode::LayerAndTexture,
                    const RHI::RenderPassDesc& passDesc = {},
                    RHI::BlendMode blendMode = RHI::BlendMode::AlphaBlend);

    /// Multi-pass API: caller owns device_.beginFrame() / device_.endFrame().
    void beginPass(const Camera2D& camera,
                   SortMode sortMode = SortMode::LayerAndTexture,
                   const RHI::RenderPassDesc& passDesc = {},
                   RHI::BlendMode blendMode = RHI::BlendMode::AlphaBlend);
    Result<void> endPass();

    void drawSprite(const SpriteDesc& sprite);
    void drawQuad(Vec2 center, Vec2 size, Color color, float rotationRadians = 0.0f,
                  std::int16_t layer = 0, float depth = 0.0f);
    void drawQuadGradient(RectF rect, Color topLeft, Color topRight, Color bottomRight, Color bottomLeft,
                          std::int16_t layer = 0, float depth = 0.0f);
    void drawPolygonQuad(const Vec2 corners[4], const Color colors[4],
                         std::int16_t layer = 0, float depth = 0.0f);
    void drawSdfBox(const SdfBoxDesc& desc);
    void drawSdfRing(const SdfRingDesc& desc);

    void pushClipRect(RectF worldRect);
    void popClipRect();
    void clearClipRects() noexcept;

    void drawNineSlice(const NineSliceDesc& desc);
    void drawLine(Vec2 a, Vec2 b, float thickness, Color color,
                  std::int16_t layer = 0, float depth = 0.0f);
    void drawRectOutline(RectF rect, float thickness, Color color,
                         std::int16_t layer = 0, float depth = 0.0f);
    void drawCircle(Vec2 center, float radius, Color color, std::uint32_t segments = 24,
                    std::int16_t layer = 0, float depth = 0.0f);
    [[nodiscard]] static Vec2 measureText(std::string_view text, float pixelScale) noexcept;
    void drawText(std::string_view text, Vec2 topLeft, float pixelScale, Color color,
                  std::int16_t layer = 0, float depth = 0.0f);

    Result<void> endScene();

    [[nodiscard]] const Renderer2DStats& stats() const noexcept { return stats_; }
    [[nodiscard]] std::shared_ptr<const bool> aliveToken() const noexcept { return aliveToken_; }

private:
    struct SpriteVertex {
        float pos[2];
        float uv[2];
        std::uint32_t colorRgba;
        std::uint32_t texSlotAndSampler;
    };

    struct SdfVertex {
        float pos[2];
        float localPos[2];
        float halfSize[2];
        float radii[4];
        float params[4]; // x=borderThickness, y=blur, z=mode(0=round,1=chamfer,2=ring,3=shadowRound,4=shadowChamfer), w=unused
        std::uint32_t fillTopRgba;
        std::uint32_t fillBotRgba;
        std::uint32_t borderRgba;
    };

    struct PixelScissor {
        std::int32_t x = 0;
        std::int32_t y = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        bool operator==(const PixelScissor& o) const noexcept {
            return x == o.x && y == o.y && width == o.width && height == o.height;
        }
    };

    struct QueuedQuad {
        std::int16_t layer = 0;
        float depth = 0.0f;
        std::uint32_t textureId = 0;
        std::uint32_t submissionIndex = 0;
        std::int32_t clipIndex = -1;
        RHI::TextureHandle texture{};
        RHI::FilterMode filter = RHI::FilterMode::Nearest;
        Vec2 corners[4];
        Vec2 uvs[4];
        std::uint32_t colorsRgba[4]{0xffffffffu, 0xffffffffu, 0xffffffffu, 0xffffffffu};
    };

    struct QueuedSdf {
        std::int16_t layer = 0;
        float depth = 0.0f;
        std::uint32_t submissionIndex = 0;
        std::int32_t clipIndex = -1;
        SdfVertex vertices[4]{};
    };

    Result<void> createFontTexture();
    Result<void> createRadialLightTexture();
    Result<void> flushBatch();
    Result<void> flushSdfBatch();
    std::uint32_t resolveTextureSlot(RHI::TextureHandle handle, bool& needsFlush);

    RHI::IRHIDevice& device_;
    bool initialized_ = false;

    RHI::ShaderHandle spriteShader_{};
    RHI::PipelineHandle alphaPipeline_{};
    RHI::PipelineHandle additivePipeline_{};
    RHI::ShaderHandle sdfShader_{};
    RHI::PipelineHandle sdfPipeline_{};
    RHI::BufferHandle vertexBuffer_{};
    RHI::BufferHandle sdfVertexBuffer_{};
    RHI::BufferHandle indexBuffer_{};
    RHI::BufferHandle cameraCBuffer_{};
    Texture2D whiteTexture_{};
    Texture2D fontTexture_{};
    Texture2D radialLightTexture_{};

    Camera2D activeCamera_{};
    SortMode activeSortMode_ = SortMode::LayerAndTexture;
    RHI::RenderPassDesc activePassDesc_{};
    RHI::BlendMode activeBlendMode_ = RHI::BlendMode::AlphaBlend;
    bool manageDeviceFrame_ = false;

    struct SortItem {
        std::uint64_t key = 0;
        std::uint32_t index = 0;
        bool isSdf = false;
    };

    std::vector<QueuedQuad> queue_;
    std::vector<QueuedSdf> sdfQueue_;
    std::vector<RectF> clipWorldStack_;
    std::vector<std::int32_t> clipIndexStack_;
    std::vector<PixelScissor> clipRects_;
    std::vector<SortItem> sortItems_;
    std::vector<SpriteVertex> batchVertices_;
    std::vector<SdfVertex> sdfBatchVertices_;
    std::vector<RHI::TextureHandle> batchTextures_;
    std::shared_ptr<bool> aliveToken_ = std::make_shared<bool>(true);

    Renderer2DStats stats_{};
};

} // namespace Matrix
