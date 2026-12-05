#pragma once

#include "matrix/core/result.hpp"
#include "matrix/math/math3d.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/texture.hpp"
#include "matrix/renderer3d/camera3d.hpp"
#include "matrix/renderer3d/mesh.hpp"
#include "matrix/renderer3d/skeleton3d.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Matrix {

enum class MaterialShadingMode : std::uint8_t {
    StandardPBR = 0,
    ProceduralTerrain = 1,
    Water = 2,
    FoliageWind = 3
};

struct Material3D {
    Color albedoColor = Color::white();
    float metallic = 0.0f;
    float roughness = 0.5f;
    float ao = 1.0f;
    Color emissiveColor = Color::black();
    float emissiveIntensity = 0.0f;
    Texture2D albedoTexture{};
    Texture2D normalTexture{};
    Texture2D metallicRoughnessTexture{};
    Texture2D emissiveTexture{};
    bool doubleSided = false;
    bool receiveShadows = true;
    bool sampleOcclusionFromOrmR = false;
    bool alphaBlend = false;
    MaterialShadingMode shadingMode = MaterialShadingMode::StandardPBR;
    float windStrength = 0.0f;
    float waterLevel = 0.0f;
    float rimIntensity = 0.22f;
    float alphaCutoff = 0.01f;
    float clearcoat = 0.0f;
    float uvScale = 1.0f;
};

struct DirectionalLight3D {
    Vec3 direction{-0.45f, -0.8f, 0.38f}; // World direction light travels
    Color color = Color::fromRgba8(255, 248, 232);
    float intensity = 2.6f;
    bool castShadows = true;
    float shadowOrthoRadius = 35.0f;
};

struct PointLight3D {
    Vec3 position{0.0f, 2.0f, 0.0f};
    Color color = Color::white();
    float intensity = 4.0f;
    float range = 12.0f;
};

struct Environment3D {
    Color skyZenithColor = Color::fromRgba8(38, 86, 158);
    Color skyHorizonColor = Color::fromRgba8(135, 175, 218);
    float ambientIntensity = 0.35f;
    Color fogColor = Color::fromRgba8(135, 175, 218);
    float fogDensity = 0.004f;
    float timeSeconds = 0.0f;
    float waterLevel = 0.0f;
    float windStrength = 1.0f;
    bool enableSkyDome = true;
    bool hdrLinearOutput = false;
    float fogHeightFalloff = 0.0f;
    float cloudCoverage = 0.35f;
    float starIntensity = 0.0f;
    float wetSurface = 0.0f;
};

struct MeshDrawDesc {
    Mesh3D mesh{};
    Mat4 model = Mat4::identity();
    Material3D material{};
    std::vector<Mat4> skinMatrices;
    bool castShadows = true;
};

struct Renderer3DStats {
    std::uint64_t meshesSubmitted = 0;
    std::uint64_t meshesCulled = 0;
    std::uint64_t shadowDrawCalls = 0;
    std::uint64_t drawCalls = 0;
    std::uint64_t trianglesSubmitted = 0;
    double gpuFrameMs = 0.0;
};

/// Forward Cook-Torrance GGX PBR + Directional PCF Shadow 3D Renderer.
class Renderer3D {
public:
    static constexpr std::uint32_t kShadowMapSize = 2048;
    static constexpr std::uint32_t kMaxPointLights = 8;
    static constexpr std::uint32_t kMaxDebugLineVertices = 32768;

    explicit Renderer3D(RHI::IRHIDevice& device) noexcept;
    ~Renderer3D();

    Renderer3D(const Renderer3D&) = delete;
    Renderer3D& operator=(const Renderer3D&) = delete;

    Result<void> initialize();
    void shutdown() noexcept;

    /// Replaces the default PBR surface shader (useful for loading external .hlsl game shaders).
    Result<void> setCustomSurfaceShader(const std::string& vertexHlsl, const std::string& pixelHlsl);
    /// Replaces the procedural atmospheric sky dome shader (fullscreen triangle via SV_VertexID).
    Result<void> setCustomSkyShader(const std::string& vertexHlsl, const std::string& pixelHlsl);
    /// Sets the target color format (e.g. RGBA16F for HDR rendering passes) and rebuilds pipelines.
    Result<void> setColorTargetFormat(RHI::TextureFormat format);
    [[nodiscard]] RHI::BufferHandle frameConstantBuffer() const noexcept { return frameCBuffer_; }

    [[nodiscard]] Result<Mesh3D> createMesh(const Mesh3DData& data);
    void destroyMesh(Mesh3D& mesh) noexcept;

    [[nodiscard]] Result<Texture2D> createTextureFromRgba(std::uint32_t width,
                                                          std::uint32_t height,
                                                          const std::uint8_t* rgbaPixels,
                                                          RHI::FilterMode filter = RHI::FilterMode::Linear);
    [[nodiscard]] Result<Texture2D> loadTextureFromFile(const std::string& path,
                                                        RHI::FilterMode filter = RHI::FilterMode::Linear);
    void destroyTexture(Texture2D& texture) noexcept;

    [[nodiscard]] Mesh3D cubeMesh() const noexcept { return cubeMesh_; }
    [[nodiscard]] Mesh3D sphereMesh() const noexcept { return sphereMesh_; }
    [[nodiscard]] Mesh3D planeMesh() const noexcept { return planeMesh_; }
    [[nodiscard]] Mesh3D capsuleMesh() const noexcept { return capsuleMesh_; }
    [[nodiscard]] Mesh3D cylinderMesh() const noexcept { return cylinderMesh_; }
    [[nodiscard]] Texture2D whiteTexture() const noexcept { return whiteTexture_; }
    [[nodiscard]] Texture2D flatNormalTexture() const noexcept { return flatNormalTexture_; }

    void setSunLight(const DirectionalLight3D& sun) noexcept { sunLight_ = sun; }
    [[nodiscard]] const DirectionalLight3D& sunLight() const noexcept { return sunLight_; }

    void setEnvironment(const Environment3D& env) noexcept { env_ = env; }
    [[nodiscard]] const Environment3D& environment() const noexcept { return env_; }

    void clearPointLights() noexcept { pointLights_.clear(); }
    void addPointLight(const PointLight3D& light);

    void beginScene(const Camera3D& camera,
                    const RHI::RenderPassDesc& passDesc = {});
    void beginPass(const Camera3D& camera,
                   const RHI::RenderPassDesc& passDesc = {});

    void submitMesh(const MeshDrawDesc& draw);
    void drawLine3D(Vec3 a, Vec3 b, Color color);
    void drawWireBox3D(Vec3 center, Vec3 halfExtents, Quat rotation, Color color);
    void drawWireSphere3D(Vec3 center, float radius, Color color, std::uint32_t segments = 16);

    Result<void> endPass();
    Result<void> endScene();

    [[nodiscard]] const Renderer3DStats& stats() const noexcept { return stats_; }
    [[nodiscard]] std::shared_ptr<const bool> aliveToken() const noexcept { return aliveToken_; }

private:
    struct DebugLineVertex {
        float pos[3];
        std::uint32_t colorRgba;
    };

    RHI::IRHIDevice& device_;
    bool initialized_ = false;
    bool manageDeviceFrame_ = true;

    RHI::ShaderHandle pbrShader_{};
    RHI::ShaderHandle shadowShader_{};
    RHI::ShaderHandle debugLineShader_{};
    RHI::ShaderHandle skyShader_{};
    RHI::PipelineHandle pbrCullBackPipeline_{};
    RHI::PipelineHandle pbrDoubleSidedPipeline_{};
    RHI::PipelineHandle pbrAlphaCullBackPipeline_{};
    RHI::PipelineHandle pbrAlphaDoubleSidedPipeline_{};
    RHI::PipelineHandle shadowPipeline_{};
    RHI::PipelineHandle debugLinePipeline_{};
    RHI::PipelineHandle skyPipeline_{};

    RHI::BufferHandle frameCBuffer_{};
    RHI::BufferHandle shadowFarFrameCBuffer_{};
    RHI::BufferHandle objectCBuffer_{};
    RHI::BufferHandle materialCBuffer_{};
    RHI::BufferHandle skinCBuffer_{};
    RHI::BufferHandle identitySkinCBuffer_{};
    RHI::BufferHandle debugLineCBuffer_{};
    RHI::BufferHandle debugLineVBuffer_{};

    Texture2D whiteTexture_{};
    Texture2D flatNormalTexture_{};
    RHI::TextureHandle shadowMapTex_{};

    Mesh3D cubeMesh_{};
    Mesh3D sphereMesh_{};
    Mesh3D planeMesh_{};
    Mesh3D capsuleMesh_{};
    Mesh3D cylinderMesh_{};

    Camera3D activeCamera_{};
    RHI::RenderPassDesc activePassDesc_{};
    DirectionalLight3D sunLight_{};
    Environment3D env_{};
    RHI::TextureFormat colorTargetFormat_ = RHI::TextureFormat::RGBA8Unorm;
    std::vector<PointLight3D> pointLights_;
    std::vector<MeshDrawDesc> queue_;
    std::vector<DebugLineVertex> debugLineVerts_;
    std::vector<Aabb3D> worldBoundsScratch_;
    std::vector<const MeshDrawDesc*> visibleOpaqueScratch_;
    struct AlphaVisibleItem {
        const MeshDrawDesc* cmd = nullptr;
        float distSq = 0.0f;
    };
    std::vector<AlphaVisibleItem> visibleAlphaScratch_;

    std::shared_ptr<bool> aliveToken_ = std::make_shared<bool>(true);
    Renderer3DStats stats_{};
};

} // namespace Matrix
