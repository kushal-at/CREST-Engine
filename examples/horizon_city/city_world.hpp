#pragma once

#include "vehicle_physics.hpp"

#include "matrix/core/result.hpp"
#include "matrix/math/math3d.hpp"
#include "matrix/physics3d/physics3d.hpp"
#include "matrix/renderer3d/mesh.hpp"
#include "matrix/renderer3d/renderer3d.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace HorizonCity {

enum class AtmospherePreset : std::uint8_t {
    GoldenSunset = 0,
    CrispNoon = 1,
    MidnightRain = 2,
    MorningMist = 3,
    Count
};

enum class DistrictKind : std::uint8_t {
    DowntownCore = 0,
    Midtown = 1,
    CentralPark = 2,
    HarborDistrict = 3
};

struct CityMaterialTemplate {
    Matrix::Material3D baseMaterial{};
    bool litInteriorNightGlow = false;
    bool billboardGlow = false;
    bool lampBulbGlow = false;
    bool castShadows = true;
};

struct CityChunkBatch {
    Matrix::Mesh3D mesh{};
    std::uint32_t materialId = 0;
    Matrix::Aabb3D bounds{};
    float lodAnchorX = 0.0f;
    float lodAnchorZ = 0.0f;
    std::uint8_t lodTier = 0; // 0 = always (<500m), 1 = close detail (<=195m), 2 = distant skyline LOD (>195m)
    bool castShadows = true;
};

struct LoadedSubPart {
    Matrix::Mesh3D mesh{};
    std::uint32_t materialId = 0;
    Matrix::Mat4 nodeTransform = Matrix::Mat4::identity();
    std::string nodeName;
};

struct LoadedCarVisual {
    std::vector<LoadedSubPart> chassisParts;
    std::array<LoadedSubPart, 4> wheelParts{}; // FL, FR, RL, RR
    bool wheelValid[4] = {false, false, false, false};
    std::array<Matrix::Vec3, 4> wheelHubs{};
    std::array<Matrix::Quat, 4> wheelBaseRot{};
    float measuredWheelRadius = 0.34f;
    float centerOffsetX = 0.0f;

    std::vector<LoadedSubPart> interiorStaticParts;
    LoadedSubPart flywheelPart{};
    bool hasFlywheel = false;
    Matrix::Vec3 flywheelPivot{};
    Matrix::Quat flywheelBaseRot = Matrix::Quat::identity();

    Matrix::Vec3 cockpitEyeLocal{0.38f, 1.05f, 0.12f};
    Matrix::Vec3 hoodEyeLocal{0.0f, 1.10f, 1.05f};
};

struct TrafficVehicle {
    int modelVariant = 0; // 0..4 KayKit vehicles
    Matrix::Physics3D::BodyHandle3D collider{};
    Matrix::Vec3 position{};
    Matrix::Vec3 prevPosition{};
    float yawRadians = 0.0f;
    float prevYawRadians = 0.0f;
    float wheelSpin = 0.0f;
    float prevWheelSpin = 0.0f;
    float speedMps = 13.0f;
    float targetSpeedMps = 14.0f;
    int axisMode = 0; // 0 = +Z/-Z along xLane, 1 = +X/-X along zLane
    float dirSign = 1.0f;
    float laneCoord = 0.0f;
    float travelCoord = 0.0f;
    float brakeGlow = 0.0f;
};

struct StreetLampPoint {
    Matrix::Vec3 position{};
    Matrix::Color color = Matrix::Color::fromRgba8(255, 206, 138);
    float intensity = 14.0f;
    float range = 24.0f;
};

struct DistrictBlockInfo {
    float minX = 0.0f;
    float minZ = 0.0f;
    float maxX = 0.0f;
    float maxZ = 0.0f;
    DistrictKind kind = DistrictKind::Midtown;
};

struct MinimapRoadLine {
    float x0 = 0.0f;
    float z0 = 0.0f;
    float x1 = 0.0f;
    float z1 = 0.0f;
    float halfWidth = 6.0f;
};

struct TireSmokeParticle {
    Matrix::Vec3 pos{};
    Matrix::Vec3 vel{};
    float age = 0.0f;
    float life = 0.8f;
    float scale = 0.5f;
};

class CityWorld {
public:
    static constexpr float kBlockStride = 90.0f;
    static constexpr int kGridMin = -6;
    static constexpr int kGridMax = 6; // 13x13 intersections = 12x12 blocks (~1080m x 1080m core + expressways)
    static constexpr float kAsphaltY = -0.15f;

    Matrix::Result<void> initialize(Matrix::Renderer3D& renderer,
                                    Matrix::Physics3D::IPhysicsWorld3D& physics,
                                    bool headlessFastMode);
    void shutdown(Matrix::Renderer3D& renderer,
                  Matrix::Physics3D::IPhysicsWorld3D& physics) noexcept;

    void setAtmosphere(AtmospherePreset preset,
                       Matrix::Renderer3D& renderer) const noexcept;
    [[nodiscard]] static const char* atmosphereName(AtmospherePreset preset) noexcept;

    void updateTraffic(Matrix::Physics3D::IPhysicsWorld3D& physics,
                       Matrix::Vec3 playerPos,
                       float dt);

    void updateEffects(const VehicleTelemetry& telemetry,
                       const std::array<WheelRuntimeState, 4>& wheels,
                       float dt);

    void renderWorld(Matrix::Renderer3D& renderer,
                     const Matrix::Camera3D& camera,
                     AtmospherePreset atmosphere,
                     const VehicleSim& activeVehicle,
                     int activeCarIdx,
                     bool cockpitCameraMode,
                     float worldTime,
                     float renderAlpha = 1.0f);

    void renderCheckpointGate(Matrix::Renderer3D& renderer,
                              Matrix::Vec3 pos,
                              float worldTime) const;

    [[nodiscard]] const LoadedCarVisual& carVisual(int carIdx) const noexcept {
        return playerCars_[static_cast<std::size_t>(std::clamp(carIdx, 0, 4))];
    }

    [[nodiscard]] const std::vector<DistrictBlockInfo>& districts() const noexcept { return districts_; }
    [[nodiscard]] const std::vector<MinimapRoadLine>& roadLines() const noexcept { return roadLines_; }
    [[nodiscard]] const std::vector<TrafficVehicle>& traffic() const noexcept { return traffic_; }
    [[nodiscard]] const std::vector<Matrix::Vec3>& checkpoints() const noexcept { return checkpoints_; }
    [[nodiscard]] std::string districtNameAt(Matrix::Vec3 pos) const noexcept;
    [[nodiscard]] Matrix::Vec3 nearestRoadRespawn(Matrix::Vec3 pos, float& outYaw) const noexcept;

    [[nodiscard]] std::size_t chunkCount() const noexcept { return chunks_.size(); }
    [[nodiscard]] std::size_t mergedSourcePiecesCount() const noexcept { return totalMergedPieces_; }
    [[nodiscard]] bool hasExternalAssets() const noexcept { return hasExternalAssets_; }
    [[nodiscard]] const std::string& externalAssetsRoot() const noexcept { return externalRoot_; }
    [[nodiscard]] const std::string& foleyTurfClipPath() const noexcept { return foleyTurfPath_; }
    [[nodiscard]] const std::string& foleyAmbientLoopPath() const noexcept { return foleyLoopPath_; }

private:
    struct PrefabPrimitive {
        Matrix::Mesh3DData geometry;
        std::uint32_t materialId = 0;
        std::string nodeName;
        std::string materialName;
        Matrix::Mat4 nodeTransform = Matrix::Mat4::identity();
    };

    struct PrefabAsset {
        std::vector<PrefabPrimitive> prims;
        Matrix::Aabb3D bounds{};
        bool valid = false;
    };

    void locateAssetRoots();
    std::uint32_t registerMaterialFromSub(Matrix::Renderer3D& renderer,
                                          const Matrix::GlbSubMesh& sub,
                                          bool isFoliage,
                                          bool clearcoatPaint);
    std::uint32_t internMaterial(const CityMaterialTemplate& tmpl);
    Matrix::Texture2D loadCachedTexture(Matrix::Renderer3D& renderer,
                                        const std::string& uri,
                                        const std::vector<std::uint8_t>& embeddedBytes);
    const PrefabAsset& loadPrefab(Matrix::Renderer3D& renderer,
                                  const std::string& key,
                                  const std::string& fullPath,
                                  bool bakeTransforms,
                                  bool isFoliage = false);

    Matrix::Result<void> loadPlayableCars(Matrix::Renderer3D& renderer);
    Matrix::Result<void> loadTrafficCars(Matrix::Renderer3D& renderer);
    void buildCityLayout(Matrix::Renderer3D& renderer,
                         Matrix::Physics3D::IPhysicsWorld3D& physics,
                         bool headlessFastMode);
    void spawnTrafficFleet(Matrix::Physics3D::IPhysicsWorld3D& physics, int count);

    std::string externalRoot_;
    bool hasExternalAssets_ = false;
    std::string foleyTurfPath_;
    std::string foleyLoopPath_;

    std::unordered_map<std::string, Matrix::Texture2D> textureCache_;
    std::vector<CityMaterialTemplate> materials_;
    std::unordered_map<std::string, PrefabAsset> prefabs_;

    std::vector<CityChunkBatch> chunks_;
    std::size_t totalMergedPieces_ = 0;

    std::array<LoadedCarVisual, 5> playerCars_{};
    std::array<std::vector<LoadedSubPart>, 5> trafficChassis_{};
    std::array<std::array<LoadedSubPart, 4>, 5> trafficWheels_{};
    std::array<std::array<Matrix::Vec3, 4>, 5> trafficWheelHubs_{};

    std::vector<TrafficVehicle> traffic_;
    std::vector<StreetLampPoint> streetLamps_;
    std::vector<DistrictBlockInfo> districts_;
    std::vector<MinimapRoadLine> roadLines_;
    std::vector<Matrix::Vec3> checkpoints_;
    std::vector<TireSmokeParticle> smoke_;

    Matrix::Texture2D texSmoke_{};
    Matrix::Texture2D texBillboardHorizon_{};
    Matrix::Texture2D texBillboardApex_{};
    std::uint32_t matSmoke_ = 0;
    std::uint32_t matTailGlowRed_ = 0;
    std::uint32_t matReverseGlowWhite_ = 0;
    std::uint32_t matCheckpointRing_ = 0;
    Matrix::Mesh3D meshQuadPlane_{};
};

} // namespace HorizonCity
