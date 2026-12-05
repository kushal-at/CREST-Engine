#pragma once

#include "matrix/math/math3d.hpp"
#include "matrix/physics3d/physics3d.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace HorizonCity {

enum class SurfaceKind : std::uint8_t {
    Asphalt = 0,
    Sidewalk = 1,
    Turf = 2,
};

struct VehicleSpec {
    std::string id;
    std::string displayName;
    std::string subtitle;
    std::string glbFile;
    std::string interiorGlbFile;
    std::string emissiveFile;
    Matrix::Color uiAccent = Matrix::Color::cyan();

    float massKg = 1400.0f;
    Matrix::Vec3 chassisHalfExtents{0.92f, 0.48f, 2.15f};
    Matrix::Vec3 chassisBoxOffset{0.0f, 0.56f, 0.0f};
    float chassisRenderScale = 1.0f;

    float frontAxleZ = 1.38f;
    float rearAxleZ = -1.26f;
    float trackHalfWidth = 0.84f;
    float wheelRadius = 0.345f;
    float suspensionRestLen = 0.34f;
    float mountHeightY = 0.34f; // local height above body origin where suspension strut mounts

    float springStiffness = 34000.0f;
    float damperBump = 3600.0f;
    float damperRebound = 4200.0f;
    float antiRollStiffness = 9500.0f;

    float awdFrontTorqueSplit = 0.0f; // 0 = RWD, 0.35 = AWD
    float peakTorqueNm = 480.0f;
    float maxPowerBoost = 1.0f;
    float idleRpm = 880.0f;
    float redlineRpm = 7400.0f;
    float limiterRpm = 7850.0f;
    std::int32_t cylinders = 6;
    bool hasTurbo = true;

    float finalDrive = 3.73f;
    float reverseRatio = 3.35f;
    std::int32_t forwardGears = 6;
    std::array<float, 7> gearRatios{3.62f, 2.34f, 1.66f, 1.24f, 0.96f, 0.78f, 0.65f};
    float shiftDuration = 0.13f;

    float maxSteerDeg = 34.0f;
    float maxBrakeForce = 16500.0f;
    float handbrakeForce = 19000.0f;
    float gripMultiplier = 1.08f;
    float aeroDragArea = 0.62f;
    float aeroDownforce = 2.4f;
};

struct VehicleInput {
    float throttle = 0.0f; // 0..1
    float brake = 0.0f;    // 0..1
    float steer = 0.0f;    // -1 left .. +1 right
    bool handbrake = false;
    bool shiftUpPressed = false;
    bool shiftDownPressed = false;
    bool toggleManualPressed = false;
    bool toggleHeadlightsPressed = false;
    bool hornDown = false;
};

struct WheelRuntimeState {
    Matrix::Vec3 hubLocalOffset{};
    float visualSteerRad = 0.0f;
    float spinAngleRad = 0.0f;
    float angularVelRadSec = 0.0f;
    float compression = 0.0f; // 0..1
    float hitDistance = 0.34f;
    float slipFactor = 0.0f;
    bool grounded = false;
    SurfaceKind surface = SurfaceKind::Asphalt;
};

struct VehicleTelemetry {
    Matrix::Vec3 position{0.0f, 0.0f, 0.0f};
    Matrix::Quat rotation = Matrix::Quat::identity();
    Matrix::Vec3 velocity{0.0f, 0.0f, 0.0f};
    float speedMps = 0.0f;
    float speedKmh = 0.0f;
    float forwardSpeedMps = 0.0f;
    float rpm = 880.0f;
    float rpmNormalized = 0.0f;
    float throttle = 0.0f;
    float load = 0.0f;
    float turboBoost = 0.0f; // 0..1.2
    float steerAngleRad = 0.0f;
    float flywheelAngleRad = 0.0f;
    float tireSlipMax = 0.0f;
    float surfaceTurfBlend = 0.0f;
    std::int32_t gear = 1; // -1 = R, 0 = N, 1..7 = forward
    bool manualTransmission = false;
    bool shifting = false;
    bool limiterActive = false;
    bool shiftLightOn = false;
    bool headlightsOn = true;
    bool brakeLightsOn = false;
    bool reverseLightsOn = false;
    bool handbrakeEngaged = false;
    bool groundedAny = true;

    std::uint32_t shiftSerial = 0;
    std::uint32_t bovSerial = 0;
    std::uint32_t popSerial = 0;
};

/// Returns all 5 playable car configurations built around C:\gamedev\game assets\3D\Cars\Models\Car_01..05.glb.
[[nodiscard]] std::array<VehicleSpec, 5> defaultVehicleCatalog();

/// 4-wheel raycast suspension + Pacejka lateral/longitudinal grip + multi-speed transmission vehicle sim.
class VehicleSim {
public:
    static constexpr std::uint32_t kPhysicsLayerVehicle = 2u;
    static constexpr std::uint32_t kWorldRayMask = 1u | 4u; // static city geometry (1) + ramps/traffic (4)

    void spawn(Matrix::Physics3D::IPhysicsWorld3D& world,
               const VehicleSpec& spec,
               Matrix::Vec3 spawnPos,
               float yawRadians);

    /// Updates suspension, axle geometry from real GLB wheel hubs (keeps center/track synchronized).
    void calibrateFromWheelHubs(const std::array<Matrix::Vec3, 4>& hubsLocal,
                                float measuredWheelRadius) noexcept;

    void resetAt(Matrix::Physics3D::IPhysicsWorld3D& world,
                 Matrix::Vec3 pos,
                 float yawRadians);

    void destroy(Matrix::Physics3D::IPhysicsWorld3D& world) noexcept;

    void step(Matrix::Physics3D::IPhysicsWorld3D& world,
              const VehicleInput& input,
              float fixedDt);

    [[nodiscard]] const VehicleSpec& spec() const noexcept { return spec_; }
    [[nodiscard]] const VehicleTelemetry& telemetry() const noexcept { return telemetry_; }
    [[nodiscard]] Matrix::Vec3 interpolatedPosition(float alpha) const noexcept {
        return Matrix::Vec3::lerp(prevPos_, telemetry_.position, std::clamp(alpha, 0.0f, 1.0f));
    }
    [[nodiscard]] Matrix::Quat interpolatedRotation(float alpha) const noexcept {
        return Matrix::Quat::slerp(prevRot_, telemetry_.rotation, std::clamp(alpha, 0.0f, 1.0f));
    }
    [[nodiscard]] const std::array<WheelRuntimeState, 4>& wheels() const noexcept { return wheels_; }
    [[nodiscard]] Matrix::Physics3D::BodyHandle3D bodyHandle() const noexcept { return body_; }
    [[nodiscard]] bool isValid(const Matrix::Physics3D::IPhysicsWorld3D& world) const noexcept {
        return body_.isValid() && world.isBodyValid(body_);
    }

private:
    VehicleSpec spec_{};
    Matrix::Physics3D::BodyHandle3D body_{};
    std::array<WheelRuntimeState, 4> wheels_{};
    VehicleTelemetry telemetry_{};
    Matrix::Vec3 prevPos_{0.0f, 0.0f, 0.0f};
    Matrix::Quat prevRot_ = Matrix::Quat::identity();

    float steerCurrent_ = 0.0f;
    float shiftTimer_ = 0.0f;
    std::int32_t targetGearAfterShift_ = 1;
    float downshiftCooldown_ = 0.0f;
    float upshiftCooldown_ = 0.0f;
    float limiterBounceTimer_ = 0.0f;
    float popCooldown_ = 0.0f;
    float prevThrottle_ = 0.0f;
    float lastRpm_ = 880.0f;
};

} // namespace HorizonCity
