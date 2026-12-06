#pragma once

#include "beam_vehicle.hpp"

#include "matrix/core/result.hpp"
#include "matrix/math/math3d.hpp"
#include "matrix/renderer3d/mesh.hpp"
#include "matrix/renderer3d/renderer3d.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace PolygonDrive {

enum class DistrictId : std::uint8_t {
    Downtown = 0,
    Midtown = 1,
    CanyonPass = 2,
    HarborBridge = 3,
    CoastalHighway = 4
};

struct WorldMaterialDesc {
    Matrix::Material3D material{};
    bool castShadows = true;
};

struct CpuChunkBatch {
    Matrix::Mesh3DData geometry{};
    std::uint32_t materialIdx = 0;
    Matrix::Aabb3D bounds{};
    bool castShadows = true;
};

struct GpuChunkBatch {
    Matrix::Mesh3D mesh{};
    std::uint32_t materialIdx = 0;
    Matrix::Aabb3D bounds{};
    bool castShadows = true;
};

struct CarSubPartCpu {
    Matrix::Mesh3DData geometry{};
    Matrix::Mat4 nodeTransform = Matrix::Mat4::identity();
    Matrix::Color baseColor = Matrix::Color::white();
    Matrix::Color emissiveColor = Matrix::Color::black();
    float metallic = 0.0f;
    float roughness = 0.65f;
    std::vector<std::uint8_t> embeddedTex;
    std::string externalTexPath;
    std::string nodeName;
};

struct CarSubPartGpu {
    Matrix::Mesh3D mesh{};
    Matrix::Material3D material{};
    Matrix::Mat4 nodeTransform = Matrix::Mat4::identity();
    std::string nodeName;
};

struct LoadedCarCpu {
    std::vector<CarSubPartCpu> chassisParts;
    std::array<CarSubPartCpu, 4> wheelParts{};
    bool wheelValid[4] = {false, false, false, false};
    std::array<Matrix::Vec3, 4> wheelHubs{};
    std::vector<CarSubPartCpu> interiorParts;
};

struct LoadedCarGpu {
    std::vector<CarSubPartGpu> chassisParts;
    std::array<CarSubPartGpu, 4> wheelParts{};
    bool wheelValid[4] = {false, false, false, false};
    std::array<Matrix::Vec3, 4> wheelHubs{};
    std::vector<CarSubPartGpu> interiorParts;
};

struct MinimapSegment {
    float x0 = 0.0f, z0 = 0.0f;
    float x1 = 0.0f, z1 = 0.0f;
    float halfWidth = 7.0f;
    bool isBridge = false;
};

struct TrafficCar {
    int variant = 0;
    float splineT = 0.0f;
    float laneOffset = 3.5f;
    float speedMps = 13.5f;
    float dirSign = 1.0f;
    Matrix::Vec3 pos{};
    float yawRad = 0.0f;
    float wheelSpin = 0.0f;
};

struct WorldParticle {
    Matrix::Vec3 pos{};
    Matrix::Vec3 vel{};
    Matrix::Color color{};
    float size = 0.4f;
    float age = 0.0f;
    float maxAge = 0.8f;
};

struct RoadSplineNode {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float halfWidth = 8.0f;
    bool isBridge = false;
    bool isCanyon = false;
};

class OpenWorld {
public:
    static constexpr float kWorldHalfExtent = 760.0f;
    static constexpr float kSpatialCellSize = 16.0f;

    /// Runs on background worker thread during dark-grey CREST splash screen.
    void buildCpuWorldAsync(std::atomic<float>& progress, std::string& statusText, std::atomic<bool>& statusLock);

    /// Uploads prepared CPU meshes & textures to GPU on main thread.
    Matrix::Result<void> uploadToGpu(Matrix::Renderer3D& renderer);

    /// Continuous ground + road + bridge deck height & surface sampler (O(1) spatial lookup).
    [[nodiscard]] GroundSample sampleGround(float x, float z, float refY) const noexcept;

    /// Spatial hash obstacle query for O(1) broadphase collision.
    void queryObstacles(float cx, float cz, float radius, std::vector<const SolidObstacle*>& out) const;

    /// Step traffic cars, knocked props, and smoke/sparks particles.
    void updateDynamicWorld(float dt, const VehicleTelemetry& player);

    /// Render sky, terrain, chunks, dynamic props, traffic, particles, and player car with damage flex.
    void renderWorld(Matrix::Renderer3D& renderer,
                     const Matrix::Camera3D& camera,
                     const BeamVehicleSim& playerVehicle,
                     int activeCarIdx,
                     bool hoodOrBumperCam,
                     float worldTime,
                     float renderAlpha);

    void emitCrashSparks(const CrashImpulseEvent& ev);

    [[nodiscard]] Matrix::Vec3 spawnPosition() const noexcept { return spawnPos_; }
    [[nodiscard]] float spawnYaw() const noexcept { return spawnYaw_; }
    [[nodiscard]] std::string districtNameAt(Matrix::Vec3 pos) const noexcept;
    [[nodiscard]] Matrix::Vec3 nearestRoadRespawn(Matrix::Vec3 pos, float& outYaw) const noexcept;

    [[nodiscard]] const std::vector<MinimapSegment>& minimapRoads() const noexcept { return minimapRoads_; }
    [[nodiscard]] const std::vector<TrafficCar>& traffic() const noexcept { return traffic_; }
    [[nodiscard]] std::vector<DynamicProp>& dynamicProps() noexcept { return dynamicProps_; }
    [[nodiscard]] const std::vector<SolidObstacle>& obstacles() const noexcept { return obstacles_; }
    [[nodiscard]] bool hasExternalAssets() const noexcept { return hasExternalAssets_; }
    [[nodiscard]] std::size_t chunkCount() const noexcept { return gpuChunks_.size(); }

private:
    struct RoadGridCell {
        float roadHeight = 0.0f;
        float distToCenter = 9999.0f;
        float roadHalfWidth = 8.0f;
        float tangentX = 0.0f;
        float tangentZ = 1.0f;
        bool isBridge = false;
        bool isCanyon = false;
    };

    void locateAssetsRoot();
    void loadVehicleCpus(std::atomic<float>& progress);
    void generateRoadNetwork();
    void bakeRoadHeightGrid();
    void generateCanyonTerrainAndCliffs();
    void generateCitiesAndProps();
    void registerObstacle(const SolidObstacle& obs);

    void appendBox(std::uint32_t matIdx,
                   const Matrix::Vec3& center,
                   const Matrix::Vec3& halfExtents,
                   float yawRad,
                   bool castShadows = true);
    void appendPrism(std::uint32_t matIdx,
                     const Matrix::Vec3& center,
                     float radius,
                     float height,
                     int sides,
                     float yawRad,
                     bool castShadows = true);
    void appendQuad(std::uint32_t matIdx,
                    const Matrix::Vec3& p0,
                    const Matrix::Vec3& p1,
                    const Matrix::Vec3& p2,
                    const Matrix::Vec3& p3,
                    const Matrix::Vec3& normal);
    void appendMeshTransformed(std::uint32_t matIdx,
                               const Matrix::Mesh3DData& src,
                               const Matrix::Mat4& xform,
                               bool castShadows = true);

    float evalBaseTerrainHeight(float x, float z) const noexcept;

    std::string assetsRoot_;
    bool hasExternalAssets_ = false;

    std::vector<WorldMaterialDesc> materialDescs_;
    std::vector<Matrix::Material3D> gpuMaterials_;
    std::unordered_map<std::uint64_t, CpuChunkBatch> cpuChunkMap_;
    std::vector<GpuChunkBatch> gpuChunks_;

    std::array<LoadedCarCpu, 5> carCpus_{};
    std::array<LoadedCarGpu, 5> carGpus_{};

    // High-speed 4m-resolution road & terrain lookup grid covering [-760, 760]^2 (381 x 381)
    static constexpr int kGridRes = 381;
    static constexpr float kGridStep = 4.0f;
    std::vector<RoadGridCell> roadGrid_;
    std::vector<float> terrainHeightGrid_;

    std::vector<RoadSplineNode> mainLoopNodes_;
    std::vector<RoadSplineNode> crossLoopNodes_;
    std::vector<MinimapSegment> minimapRoads_;

    std::vector<SolidObstacle> obstacles_;
    std::unordered_map<std::int64_t, std::vector<std::uint32_t>> obstacleSpatialGrid_;
    std::vector<DynamicProp> dynamicProps_;
    std::vector<TrafficCar> traffic_;
    std::vector<WorldParticle> particles_;

    // Preloaded external prop meshes for dense city/nature dressing
    std::vector<Matrix::Mesh3DData> cityBuildingMeshes_;
    std::vector<Matrix::Color> cityBuildingColors_;
    std::vector<Matrix::Mesh3DData> natureTreeMeshes_;
    std::vector<Matrix::Color> natureTreeColors_;

    std::uint32_t matAsphalt_ = 0;
    std::uint32_t matRedStripe_ = 0;
    std::uint32_t matYellowLine_ = 0;
    std::uint32_t matWhiteLine_ = 0;
    std::uint32_t matGrass_ = 0;
    std::uint32_t matSandstone_ = 0;
    std::uint32_t matSandstoneDark_ = 0;
    std::uint32_t matBridgeSteel_ = 0;
    std::uint32_t matBridgeDeck_ = 0;
    std::uint32_t matSidewalk_ = 0;
    std::uint32_t matTreeCanopy_ = 0;
    std::uint32_t matTreeTrunk_ = 0;
    std::uint32_t matFlowerOrange_ = 0;
    std::uint32_t matConeOrange_ = 0;
    std::uint32_t matCrateWood_ = 0;
    std::uint32_t matGuardrail_ = 0;
    std::uint32_t matWater_ = 0;
    std::vector<std::uint32_t> cityPaletteMats_;

    Matrix::Vec3 spawnPos_{0.0f, 1.0f, -260.0f};
    float spawnYaw_ = 0.0f;
};

} // namespace PolygonDrive
