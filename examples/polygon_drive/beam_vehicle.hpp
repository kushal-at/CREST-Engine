#pragma once

#include "matrix/math/math3d.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace PolygonDrive {

enum class SurfaceKind : std::uint8_t {
    Asphalt = 0,
    BridgeConcrete = 1,
    Sidewalk = 2,
    DirtGravel = 3,
    Grass = 4,
};

struct GroundSample {
    float height = 0.0f;
    Matrix::Vec3 normal{0.0f, 1.0f, 0.0f};
    SurfaceKind surface = SurfaceKind::Grass;
    bool onRoad = false;
    bool onBridge = false;
};

struct SolidObstacle {
    enum class Shape : std::uint8_t { Box = 0, Cylinder = 1 };
    enum class Material : std::uint8_t { Building = 0, RockCliff = 1, Guardrail = 2, Tree = 3, Prop = 4 };

    Shape shape = Shape::Box;
    Material material = Material::Building;
    Matrix::Vec3 center{0.0f, 0.0f, 0.0f};
    Matrix::Vec3 halfExtents{1.0f, 1.0f, 1.0f}; // Cylinder uses x = radius, y = halfHeight
    float yawRadians = 0.0f;
    float cosYaw = 1.0f;
    float sinYaw = 0.0f;
    float restitution = 0.28f;
};

struct DynamicProp {
    Matrix::Vec3 pos{0.0f, 0.0f, 0.0f};
    Matrix::Vec3 vel{0.0f, 0.0f, 0.0f};
    Matrix::Vec3 angVel{0.0f, 0.0f, 0.0f};
    Matrix::Quat rot = Matrix::Quat::identity();
    float radius = 0.45f;
    float halfHeight = 0.55f;
    float massKg = 25.0f;
    int kind = 0; // 0 = traffic cone, 1 = crate, 2 = barrier barrel
    bool awake = false;
};

struct BeamVehicleSpec {
    std::string id;
    std::string displayName;
    std::string classTag;
    std::string glbFile;
    std::string interiorGlbFile;

    float massKg = 1380.0f;
    Matrix::Vec3 chassisHalfExtents{0.92f, 0.44f, 2.15f};
    Matrix::Vec3 chassisCenterOffset{0.0f, 0.54f, 0.0f};
    float chassisRenderScale = 1.0f;

    float frontAxleZ = 1.38f;
    float rearAxleZ = -1.26f;
    float trackHalfWidth = 0.86f;
    float wheelRadius = 0.34f;
    float suspensionRestLen = 0.34f;
    float mountHeightY = 0.36f;

    float springStiffness = 38000.0f;
    float damperBump = 4100.0f;
    float damperRebound = 4800.0f;
    float antiRollStiffness = 11000.0f;

    float awdFrontTorqueSplit = 0.25f; // 0 = RWD, 0.25..0.5 = AWD, 1.0 = FWD
    float peakTorqueNm = 540.0f;
    float idleRpm = 860.0f;
    float redlineRpm = 7600.0f;
    float limiterRpm = 8050.0f;
    std::int32_t cylinders = 8;
    bool hasTurbo = true;

    float finalDrive = 3.73f;
    float reverseRatio = 3.30f;
    std::int32_t forwardGears = 6;
    std::array<float, 7> gearRatios{3.58f, 2.32f, 1.64f, 1.24f, 0.96f, 0.78f, 0.65f};
    float shiftDuration = 0.12f;

    float maxSteerDeg = 35.0f;
    float maxBrakeForce = 18500.0f;
    float handbrakeForce = 22000.0f;
    float tireGrip = 1.12f;
    float aeroDragArea = 0.60f;
    float aeroDownforce = 2.6f;
};

struct VehicleControls {
    float throttle = 0.0f; // 0..1
    float brake = 0.0f;    // 0..1
    float steer = 0.0f;    // -1 left .. +1 right
    bool handbrake = false;
    bool nitro = false;
    bool shiftUpPressed = false;
    bool shiftDownPressed = false;
    bool toggleManualPressed = false;
    bool hornDown = false;
};

struct WheelState {
    Matrix::Vec3 hubLocalOffset{};
    Matrix::Vec3 worldContactPoint{};
    float visualSteerRad = 0.0f;
    float spinAngleRad = 0.0f;
    float angularVelRadSec = 0.0f;
    float compression = 0.0f; // 0..1
    float slipRatio = 0.0f;
    float slipAngleRad = 0.0f;
    float slipIntensity = 0.0f; // 0..1 combined audio/smoke
    float normalLoadN = 0.0f;
    float camberDamageRad = 0.0f;
    bool grounded = false;
    SurfaceKind surface = SurfaceKind::Asphalt;
};

struct CrashImpulseEvent {
    Matrix::Vec3 worldPos{};
    Matrix::Vec3 normal{};
    float speedDeltaMps = 0.0f;
    SolidObstacle::Material material = SolidObstacle::Material::Building;
};

struct VehicleTelemetry {
    Matrix::Vec3 position{0.0f, 0.0f, 0.0f};
    Matrix::Quat rotation = Matrix::Quat::identity();
    Matrix::Vec3 velocity{0.0f, 0.0f, 0.0f};
    Matrix::Vec3 angularVelocity{0.0f, 0.0f, 0.0f};
    float speedMps = 0.0f;
    float speedKmh = 0.0f;
    float forwardSpeedMps = 0.0f;
    float lateralSpeedMps = 0.0f;
    float rpm = 860.0f;
    float rpmNormalized = 0.0f;
    float throttle = 0.0f;
    float engineLoad = 0.0f;
    float turboBoost = 0.0f;
    float steerAngleNorm = 0.0f;
    std::int32_t gear = 1; // -1 = R, 0 = N, 1..N
    bool manualTransmission = false;
    bool limiterActive = false;
    bool shifting = false;
    bool absActive = false;
    bool tcsActive = false;
    bool hornActive = false;
    float nitroAmount = 1.0f; // 0..1
    bool nitroActive = false;
    float maxTireSlip = 0.0f;
    float gravelMix = 0.0f;
    float structuralIntegrity = 1.0f; // 1.0 intact -> 0.0 wrecked
    float steerPullBias = 0.0f;
    float suspensionImpact = 0.0f;
    std::array<float, 8> zoneDamage{}; // FL, FC, FR, ML, MR, RL, RR, Roof
    std::array<WheelState, 4> wheels{}; // FL, FR, RL, RR
    std::uint32_t shiftCounter = 0;
    std::uint32_t bovCounter = 0;
    std::uint32_t popCounter = 0;
    std::uint32_t crashCounter = 0;
    float lastCrashIntensity = 0.0f;
};

class BeamVehicleSim {
public:
    using GroundSamplerFn = std::function<GroundSample(float x, float z, float refY)>;
    using ObstacleQueryFn = std::function<void(float cx, float cz, float radius, std::vector<const SolidObstacle*>& out)>;

    void configure(const BeamVehicleSpec& spec, const Matrix::Vec3& spawnPos, float spawnYawRad);
    void resetAt(const Matrix::Vec3& pos, float yawRad);
    void recoverUpright();
    void repairAllDamage();

    void step(float frameDt,
              const VehicleControls& controls,
              const GroundSamplerFn& sampleGround,
              const ObstacleQueryFn& queryObstacles,
              std::vector<DynamicProp>* dynamicProps,
              std::vector<CrashImpulseEvent>* outCrashEvents);

    [[nodiscard]] const BeamVehicleSpec& spec() const noexcept { return spec_; }
    [[nodiscard]] const VehicleTelemetry& telemetry() const noexcept { return telemetry_; }

    // Interpolation state for silky smooth rendering at any refresh rate
    [[nodiscard]] Matrix::Vec3 renderPosition(float alpha) const noexcept;
    [[nodiscard]] Matrix::Quat renderRotation(float alpha) const noexcept;

private:
    void stepSubstep(float dt,
                     const VehicleControls& controls,
                     const GroundSamplerFn& sampleGround,
                     const ObstacleQueryFn& queryObstacles,
                     std::vector<DynamicProp>* dynamicProps,
                     std::vector<CrashImpulseEvent>* outCrashEvents);

    void updateTransmissionAndEngine(float dt, const VehicleControls& controls, float driveWheelOmega);
    void applyDamageAtLocalPoint(const Matrix::Vec3& localPt, float impactSpeed);

    BeamVehicleSpec spec_{};
    VehicleTelemetry telemetry_{};

    Matrix::Vec3 pos_{0.0f, 1.0f, 0.0f};
    Matrix::Vec3 prevPos_{0.0f, 1.0f, 0.0f};
    Matrix::Quat rot_ = Matrix::Quat::identity();
    Matrix::Quat prevRot_ = Matrix::Quat::identity();
    Matrix::Vec3 vel_{0.0f, 0.0f, 0.0f};
    Matrix::Vec3 angVel_{0.0f, 0.0f, 0.0f};

    float smoothedSteer_ = 0.0f;
    float shiftTimer_ = 0.0f;
    float shiftCooldown_ = 0.0f;
    std::int32_t targetGear_ = 1;
    float prevThrottle_ = 0.0f;
    float popCooldown_ = 0.0f;
    float crashCooldown_ = 0.0f;
    float accumulator_ = 0.0f;
    std::array<float, 4> prevCompression_{};
    std::vector<const SolidObstacle*> nearbyObstacles_;
};

/// Returns the 5 selectable Polygon Drive 3D vehicles backed by Game Assets Car_01..Car_05.
std::vector<BeamVehicleSpec> buildVehicleCatalog();

} // namespace PolygonDrive
