#pragma once

#include "matrix/core/result.hpp"
#include "matrix/frostcrest/frost_effect.hpp"
#include "matrix/jobs/job_system.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/camera2d.hpp"
#include "matrix/renderer2d/texture.hpp"
#include "matrix/renderer3d/camera3d.hpp"
#include "matrix/renderer3d/renderer3d.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace Matrix::FrostCrest {

struct EffectHandle {
    std::uint32_t id = 0;
    std::uint32_t generation = 0;

    [[nodiscard]] constexpr bool isValid() const noexcept { return id != 0; }
    [[nodiscard]] constexpr bool operator==(EffectHandle rhs) const noexcept {
        return id == rhs.id && generation == rhs.generation;
    }
};

struct FrostStats {
    std::uint32_t activeEffects = 0;
    std::uint32_t activeParticles = 0;
    std::uint32_t peakParticles = 0;
    std::uint32_t culledEffects = 0;
    std::uint32_t culledParticles = 0;
    std::uint64_t spawnedTotal = 0;
    std::uint32_t drawCalls = 0;
    std::uint32_t verticesSubmitted = 0;
    double updateMs = 0.0;
    double renderBuildMs = 0.0;
};

struct FrostVertex {
    float pos[3];
    float uv[2];
    float color[4]; // Linear HDR float4 RGBA for clean bloom & additive glow
};

/// Zero-allocation Structure-of-Arrays (SoA) particle pool for cache-coherent SIMD-friendly updates.
struct ParticlePoolSoA {
    std::uint32_t capacity = 0;
    std::uint32_t count = 0;

    std::vector<float> posX, posY, posZ;
    std::vector<float> prevX, prevY, prevZ;
    std::vector<float> velX, velY, velZ;
    std::vector<float> accX, accY, accZ;
    std::vector<float> rotX, rotY, rotZ;
    std::vector<float> angVelX, angVelY, angVelZ;
    std::vector<float> scaleX, scaleY, scaleZ;
    std::vector<float> age;
    std::vector<float> invLifetime;
    std::vector<float> colR, colG, colB, colA;

    std::vector<std::uint32_t> effectSlot;
    std::vector<std::uint32_t> nodeIndex;
    std::vector<std::int32_t> prevRibbonSlot;
    std::vector<std::int32_t> nextRibbonSlot;
    std::vector<std::uint32_t> rngSeed;
    std::vector<std::uint8_t> bounceCount;

    void allocate(std::uint32_t maxParticles);
    void clear() noexcept;
};

/// Batched D3D12/RHI GPU renderer for FrostCrest Sprites, Ribbons, Rings, and Tracks.
/// Submits thousands of effects in 1-2 dynamic draw calls (AlphaBlend + AdditiveBlend).
class FrostRenderer {
public:
    static constexpr std::uint32_t kMaxBatchVertices = 65536u;
    static constexpr std::uint32_t kMaxBatchIndices = (kMaxBatchVertices / 4u) * 6u;

    explicit FrostRenderer(RHI::IRHIDevice& device) noexcept;
    ~FrostRenderer();

    FrostRenderer(const FrostRenderer&) = delete;
    FrostRenderer& operator=(const FrostRenderer&) = delete;

    Result<void> initialize();
    void shutdown() noexcept;
    Result<void> setColorTargetFormat(RHI::TextureFormat format);

    void setTexture(std::uint32_t slot, Texture2D tex) noexcept;
    [[nodiscard]] Texture2D softParticleTexture() const noexcept { return softCircleTex_; }

    /// Uploads and executes batched AlphaBlend and AdditiveBlend geometry against active depth buffer.
    Result<void> renderBatches(const Camera3D& camera,
                               const std::vector<FrostVertex>& alphaVerts,
                               const std::vector<std::uint32_t>& alphaIndices,
                               const std::vector<FrostVertex>& addVerts,
                               const std::vector<std::uint32_t>& addIndices,
                               const RHI::RenderPassDesc& passDesc = {});

    [[nodiscard]] std::uint32_t lastDrawCalls() const noexcept { return lastDrawCalls_; }
    [[nodiscard]] std::uint32_t lastVerticesSubmitted() const noexcept { return lastVerticesSubmitted_; }

private:
    Result<void> buildPipelines();
    Result<void> drawStream(RHI::PipelineHandle pso,
                            const Mat4& viewProj,
                            const std::vector<FrostVertex>& verts,
                            const std::vector<std::uint32_t>& indices,
                            const RHI::RenderPassDesc& passDesc);

    RHI::IRHIDevice& device_;
    bool initialized_ = false;
    RHI::TextureFormat colorFormat_ = RHI::TextureFormat::RGBA8Unorm;

    RHI::ShaderHandle shader_{};
    RHI::PipelineHandle alphaPipeline_{};
    RHI::PipelineHandle additivePipeline_{};
    RHI::BufferHandle vertexBuffer_{};
    RHI::BufferHandle indexBuffer_{};
    RHI::BufferHandle cameraCBuffer_{};
    Texture2D softCircleTex_{};
    std::array<Texture2D, 4> boundTextures_{};

    std::uint32_t lastDrawCalls_ = 0;
    std::uint32_t lastVerticesSubmitted_ = 0;
};

using ExternalRayCallback = std::function<bool(Vec3 start, Vec3 end, Vec3& outHitPos, Vec3& outNormal)>;

/// High-performance Effect Runtime Manager (stripped & SoA-optimized from Effekseer::Manager).
class FrostManager {
public:
    static constexpr std::uint32_t kDefaultMaxEffects = 512u;
    static constexpr std::uint32_t kDefaultMaxParticles = 32768u;

    explicit FrostManager(std::uint32_t maxEffects = kDefaultMaxEffects,
                          std::uint32_t maxParticles = kDefaultMaxParticles);

    void setLodMask(std::uint32_t mask) noexcept { lodMask_ = mask; }
    [[nodiscard]] std::uint32_t lodMask() const noexcept { return lodMask_; }

    void setExternalCollisionCallback(ExternalRayCallback cb) { externalCollision_ = std::move(cb); }

    EffectHandle play(const EffectAsset& asset,
                      Vec3 position,
                      Vec3 eulerRadians = {},
                      float scale = 1.0f,
                      Color tint = Color::white());

    EffectHandle playPreset(FrostPreset preset,
                            Vec3 position,
                            Color tint = Color::white(),
                            float scale = 1.0f,
                            Vec3 eulerRadians = {});

    void stop(EffectHandle handle) noexcept;
    void stopRoot(EffectHandle handle) noexcept;
    void stopAll() noexcept;

    [[nodiscard]] bool exists(EffectHandle handle) const noexcept;
    void setTransform(EffectHandle handle, Vec3 position, Vec3 eulerRadians = {}, float scale = 1.0f) noexcept;
    void setColorTint(EffectHandle handle, Color tint) noexcept;
    void setPaused(EffectHandle handle, bool paused) noexcept;
    void setSpeed(EffectHandle handle, float speed) noexcept;

    void update(float dtSeconds, Vec3 cameraPos = {0.0f, 0.0f, 0.0f});
    void updateParallel(float dtSeconds, Jobs::JobSystem& jobs, Vec3 cameraPos = {0.0f, 0.0f, 0.0f});

    /// Builds frustum-culled GPU batches and renders with FrostRenderer (+ optional 3D Model meshes via Renderer3D).
    Result<void> render(FrostRenderer& renderer,
                        const Camera3D& camera,
                        const RHI::RenderPassDesc& passDesc = {},
                        Renderer3D* meshRenderer = nullptr);

    /// CPU-only vertex batch builder (great for headless tests / profiling without GPU).
    void buildBatches(const Camera3D& camera, Renderer3D* meshRenderer = nullptr);

    [[nodiscard]] const std::vector<FrostVertex>& alphaVertices() const noexcept { return alphaVerts_; }
    [[nodiscard]] const std::vector<FrostVertex>& additiveVertices() const noexcept { return addVerts_; }
    [[nodiscard]] const ParticlePoolSoA& pool() const noexcept { return pool_; }
    [[nodiscard]] const FrostStats& stats() const noexcept { return stats_; }

private:
    struct NodeEmitRuntime {
        float emitAccum = 0.0f;
        float nodeAge = 0.0f;
        std::uint32_t spawnedSoFar = 0;
        std::int32_t lastRibbonSlot = -1;
        std::uint32_t orderCursor = 0;
        bool burstFired = false;
    };

    struct ActiveEffect {
        std::uint32_t generation = 1u;
        bool alive = false;
        bool rootStopped = false;
        bool paused = false;
        float speed = 1.0f;
        float totalAge = 0.0f;
        Vec3 position{};
        Vec3 eulerRadians{};
        float scale = 1.0f;
        Color tint = Color::white();
        LodLevel currentLod = LodLevel::Full;
        EffectAsset asset{};
        std::vector<NodeEmitRuntime> nodeStates;
        std::vector<LightCurlNoise3D> nodeNoise;
    };

    void spawnParticle(std::uint32_t effSlot,
                       std::uint32_t nodeIdx,
                       const EffectNodeDesc& node,
                       Vec3 originPos,
                       bool hasVelocityOverride = false,
                       Vec3 velOverride = {});

    void integrateChunk(std::size_t begin, std::size_t end, float dt, std::vector<std::uint32_t>& pendingTriggers);
    void compactDeadParticles() noexcept;
    void emitQuad(std::vector<FrostVertex>& vBuf,
                  std::vector<std::uint32_t>& iBuf,
                  Vec3 c0, Vec3 c1, Vec3 c2, Vec3 c3,
                  Vec2 uv0, Vec2 uv1,
                  const float col[4]) const;

    ParticlePoolSoA pool_;
    std::vector<ActiveEffect> effects_;
    std::vector<std::uint32_t> freeEffectSlots_;
    std::uint32_t lodMask_ = 0xFFFFFFFFu;
    ExternalRayCallback externalCollision_;
    FastRng rng_{};

    // Reused zero-alloc vertex/index staging buffers
    std::vector<FrostVertex> alphaVerts_;
    std::vector<std::uint32_t> alphaIndices_;
    std::vector<FrostVertex> addVerts_;
    std::vector<std::uint32_t> addIndices_;
    std::vector<std::uint32_t> pendingDeathSlots_;

    FrostStats stats_{};
};

} // namespace Matrix::FrostCrest
