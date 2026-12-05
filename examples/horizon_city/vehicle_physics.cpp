#include "vehicle_physics.hpp"

#include <algorithm>
#include <cmath>

namespace HorizonCity {

namespace {

constexpr float kPi = 3.14159265359f;
constexpr float kTwoPi = 6.28318530718f;
constexpr float kDegToRad = kPi / 180.0f;

float engineTorqueFactor(float rpmNorm) noexcept {
    // Realistic naturally-aspirated/turbo broad torque curve from idle (0.0) to redline (1.0)
    const float t = std::clamp(rpmNorm, 0.0f, 1.05f);
    if (t < 0.25f) {
        return 0.58f + (t / 0.25f) * 0.24f;
    }
    if (t < 0.72f) {
        return 0.82f + ((t - 0.25f) / 0.47f) * 0.18f;
    }
    return std::max(0.62f, 1.0f - ((t - 0.72f) / 0.33f) * 0.24f);
}

} // namespace

std::array<VehicleSpec, 5> defaultVehicleCatalog() {
    std::array<VehicleSpec, 5> list{};

    // 1. APEX GT (Car_01) — Agile Twin-Turbo Inline-6 Sport Coupe
    {
        auto& s = list[0];
        s.id = "car_01";
        s.displayName = "Apex GT";
        s.subtitle = "3.0L Twin-Turbo I6 / 6-Spd RWD";
        s.glbFile = "Car_01.glb";
        s.interiorGlbFile = "Car_01_Interior.glb";
        s.emissiveFile = "Car_01_Emissor.png";
        s.uiAccent = Matrix::Color::fromRgba8(56, 200, 255);
        s.massKg = 1380.0f;
        s.chassisHalfExtents = {0.86f, 0.44f, 1.98f};
        s.chassisBoxOffset = {0.0f, 0.54f, 0.0f};
        s.frontAxleZ = 1.32f;
        s.rearAxleZ = -1.29f;
        s.trackHalfWidth = 0.76f;
        s.wheelRadius = 0.343f;
        s.suspensionRestLen = 0.32f;
        s.mountHeightY = 0.32f;
        s.springStiffness = 34500.0f;
        s.damperBump = 3650.0f;
        s.damperRebound = 4350.0f;
        s.antiRollStiffness = 9800.0f;
        s.awdFrontTorqueSplit = 0.0f;
        s.peakTorqueNm = 510.0f;
        s.idleRpm = 860.0f;
        s.redlineRpm = 7600.0f;
        s.limiterRpm = 8050.0f;
        s.cylinders = 6;
        s.hasTurbo = true;
        s.finalDrive = 3.73f;
        s.reverseRatio = 3.35f;
        s.forwardGears = 6;
        s.gearRatios = {3.62f, 2.34f, 1.66f, 1.24f, 0.96f, 0.78f, 0.65f};
        s.shiftDuration = 0.12f;
        s.maxSteerDeg = 35.0f;
        s.gripMultiplier = 1.32f;
        s.aeroDragArea = 0.52f;
        s.aeroDownforce = 2.6f;
    }

    // 2. IRON V8 (Car_02) — Torquey Heavy Muscle Interceptor
    {
        auto& s = list[1];
        s.id = "car_02";
        s.displayName = "Iron V8";
        s.subtitle = "6.2L Supercharged V8 / 5-Spd RWD";
        s.glbFile = "Car_02.glb";
        s.interiorGlbFile = "Car_02_Interior.glb";
        s.emissiveFile = "Car_02_Emissor.png";
        s.uiAccent = Matrix::Color::fromRgba8(255, 138, 45);
        s.massKg = 1660.0f;
        s.chassisHalfExtents = {1.10f, 0.52f, 2.45f};
        s.chassisBoxOffset = {0.0f, 0.62f, 0.0f};
        s.frontAxleZ = 1.72f;
        s.rearAxleZ = -1.72f;
        s.trackHalfWidth = 0.96f;
        s.wheelRadius = 0.389f;
        s.suspensionRestLen = 0.36f;
        s.mountHeightY = 0.36f;
        s.springStiffness = 39500.0f;
        s.damperBump = 4100.0f;
        s.damperRebound = 4800.0f;
        s.antiRollStiffness = 11200.0f;
        s.awdFrontTorqueSplit = 0.0f;
        s.peakTorqueNm = 690.0f;
        s.idleRpm = 720.0f;
        s.redlineRpm = 6500.0f;
        s.limiterRpm = 6900.0f;
        s.cylinders = 8;
        s.hasTurbo = false;
        s.finalDrive = 3.42f;
        s.reverseRatio = 3.10f;
        s.forwardGears = 5;
        s.gearRatios = {3.28f, 2.12f, 1.48f, 1.08f, 0.80f, 0.66f, 0.55f};
        s.shiftDuration = 0.16f;
        s.maxSteerDeg = 33.0f;
        s.gripMultiplier = 1.26f;
        s.aeroDragArea = 0.62f;
        s.aeroDownforce = 2.0f;
    }

    // 3. RS SPEC (Car_03) — High-Revving AWD Track/Rally Machine
    {
        auto& s = list[2];
        s.id = "car_03";
        s.displayName = "RS Spec";
        s.subtitle = "2.5L Turbo Flat-4 / 6-Spd AWD";
        s.glbFile = "Car_03.glb";
        s.interiorGlbFile = "Car_03_Interior.glb";
        s.emissiveFile = "Car_03_Emissor.png";
        s.uiAccent = Matrix::Color::fromRgba8(98, 240, 162);
        s.massKg = 1280.0f;
        s.chassisHalfExtents = {0.92f, 0.44f, 2.25f};
        s.chassisBoxOffset = {0.0f, 0.52f, 0.0f};
        s.frontAxleZ = 1.56f;
        s.rearAxleZ = -1.55f;
        s.trackHalfWidth = 0.77f;
        s.wheelRadius = 0.350f;
        s.suspensionRestLen = 0.36f;
        s.mountHeightY = 0.36f;
        s.springStiffness = 33000.0f;
        s.damperBump = 3500.0f;
        s.damperRebound = 4100.0f;
        s.antiRollStiffness = 9400.0f;
        s.awdFrontTorqueSplit = 0.42f;
        s.peakTorqueNm = 460.0f;
        s.idleRpm = 940.0f;
        s.redlineRpm = 8300.0f;
        s.limiterRpm = 8750.0f;
        s.cylinders = 4;
        s.hasTurbo = true;
        s.finalDrive = 4.11f;
        s.reverseRatio = 3.45f;
        s.forwardGears = 6;
        s.gearRatios = {3.75f, 2.48f, 1.76f, 1.33f, 1.04f, 0.84f, 0.70f};
        s.shiftDuration = 0.11f;
        s.maxSteerDeg = 37.0f;
        s.gripMultiplier = 1.36f;
        s.aeroDragArea = 0.55f;
        s.aeroDownforce = 3.1f;
    }

    // 4. HYPERION V10 (Car_04) — Mid-Engine Exotic Flagship
    {
        auto& s = list[3];
        s.id = "car_04";
        s.displayName = "Hyperion V10";
        s.subtitle = "5.2L NA V10 / 7-Spd DCT AWD";
        s.glbFile = "Car_04.glb";
        s.interiorGlbFile = "Car_04_Interior.glb";
        s.emissiveFile = "Car_04_Emissor.png";
        s.uiAccent = Matrix::Color::fromRgba8(255, 68, 128);
        s.massKg = 1340.0f;
        s.chassisHalfExtents = {0.98f, 0.39f, 2.38f};
        s.chassisBoxOffset = {0.0f, 0.48f, 0.0f};
        s.frontAxleZ = 1.44f;
        s.rearAxleZ = -1.45f;
        s.trackHalfWidth = 0.84f;
        s.wheelRadius = 0.345f;
        s.suspensionRestLen = 0.28f;
        s.mountHeightY = 0.28f;
        s.springStiffness = 38500.0f;
        s.damperBump = 3950.0f;
        s.damperRebound = 4650.0f;
        s.antiRollStiffness = 12000.0f;
        s.awdFrontTorqueSplit = 0.30f;
        s.peakTorqueNm = 620.0f;
        s.idleRpm = 1050.0f;
        s.redlineRpm = 8800.0f;
        s.limiterRpm = 9250.0f;
        s.cylinders = 10;
        s.hasTurbo = false;
        s.finalDrive = 3.85f;
        s.reverseRatio = 3.20f;
        s.forwardGears = 7;
        s.gearRatios = {3.55f, 2.42f, 1.78f, 1.38f, 1.11f, 0.91f, 0.76f};
        s.shiftDuration = 0.075f;
        s.maxSteerDeg = 33.0f;
        s.gripMultiplier = 1.44f;
        s.aeroDragArea = 0.46f;
        s.aeroDownforce = 4.2f;
    }

    // 5. NOMAD V8 (Car_05) — Long-Travel Armored Urban Off-Roader
    {
        auto& s = list[4];
        s.id = "car_05";
        s.displayName = "Nomad V8";
        s.subtitle = "4.4L Twin-Turbo V8 / AWD";
        s.glbFile = "Car_05.glb";
        s.interiorGlbFile = "Car_05_Interior.glb";
        s.emissiveFile = "Car_05_Emissor.png";
        s.uiAccent = Matrix::Color::fromRgba8(245, 198, 72);
        s.massKg = 1980.0f;
        s.chassisHalfExtents = {1.12f, 0.56f, 2.38f};
        s.chassisBoxOffset = {0.0f, 0.68f, 0.0f};
        s.frontAxleZ = 1.54f;
        s.rearAxleZ = -1.54f;
        s.trackHalfWidth = 0.91f;
        s.wheelRadius = 0.430f;
        s.suspensionRestLen = 0.44f;
        s.mountHeightY = 0.44f;
        s.springStiffness = 44500.0f;
        s.damperBump = 4600.0f;
        s.damperRebound = 5400.0f;
        s.antiRollStiffness = 10500.0f;
        s.awdFrontTorqueSplit = 0.48f;
        s.peakTorqueNm = 660.0f;
        s.idleRpm = 780.0f;
        s.redlineRpm = 6200.0f;
        s.limiterRpm = 6600.0f;
        s.cylinders = 8;
        s.hasTurbo = true;
        s.finalDrive = 3.90f;
        s.reverseRatio = 3.60f;
        s.forwardGears = 5;
        s.gearRatios = {3.85f, 2.46f, 1.70f, 1.25f, 0.92f, 0.74f, 0.62f};
        s.shiftDuration = 0.16f;
        s.maxSteerDeg = 34.0f;
        s.gripMultiplier = 1.24f;
        s.aeroDragArea = 0.78f;
        s.aeroDownforce = 1.5f;
    }

    return list;
}

void VehicleSim::spawn(Matrix::Physics3D::IPhysicsWorld3D& world,
                       const VehicleSpec& spec,
                       Matrix::Vec3 spawnPos,
                       float yawRadians) {
    destroy(world);
    spec_ = spec;

    Matrix::Physics3D::ColliderShape3D bodyShape;
    bodyShape.type = Matrix::Physics3D::ShapeType3D::Box;
    bodyShape.offset = spec_.chassisBoxOffset;
    bodyShape.halfExtents = spec_.chassisHalfExtents;
    bodyShape.layer = kPhysicsLayerVehicle;
    bodyShape.mask = 0xFFFFFFFFu;
    bodyShape.material.friction = 0.02f;
    bodyShape.material.restitution = 0.22f;
    // Density scaled so computed box volume mass closely matches spec_.massKg
    const float vol = std::max(0.25f, spec_.chassisHalfExtents.x * 2.0f *
                                          spec_.chassisHalfExtents.y * 2.0f *
                                          spec_.chassisHalfExtents.z * 2.0f);
    bodyShape.material.density = spec_.massKg / vol;

    Matrix::Physics3D::RigidBody3DDesc rbDesc;
    rbDesc.type = Matrix::Physics3D::BodyType3D::Dynamic;
    rbDesc.position = spawnPos;
    rbDesc.rotation = Matrix::Quat::fromAxisAngle({0.0f, 1.0f, 0.0f}, yawRadians);
    rbDesc.linearDamping = 0.04f;
    rbDesc.angularDamping = 0.35f;
    rbDesc.gravityScale = 1.0f;
    rbDesc.fixedRotation = false;
    rbDesc.allowSleep = false;
    rbDesc.shapes.push_back(bodyShape);
    rbDesc.userData = 9999u;

    body_ = world.createBody(rbDesc);

    const float fl = spec_.frontAxleZ;
    const float rl = spec_.rearAxleZ;
    const float tw = spec_.trackHalfWidth;
    const float my = spec_.mountHeightY;
    wheels_[0] = {};
    wheels_[0].hubLocalOffset = {-tw, my, fl}; // Front Left
    wheels_[1] = {};
    wheels_[1].hubLocalOffset = {+tw, my, fl}; // Front Right
    wheels_[2] = {};
    wheels_[2].hubLocalOffset = {-tw, my, rl}; // Rear Left
    wheels_[3] = {};
    wheels_[3].hubLocalOffset = {+tw, my, rl}; // Rear Right

    telemetry_ = {};
    telemetry_.position = spawnPos;
    telemetry_.rotation = rbDesc.rotation;
    prevPos_ = spawnPos;
    prevRot_ = rbDesc.rotation;
    telemetry_.gear = 1;
    telemetry_.rpm = spec_.idleRpm;
    telemetry_.headlightsOn = true;
    steerCurrent_ = 0.0f;
    shiftTimer_ = 0.0f;
    targetGearAfterShift_ = 1;
    lastRpm_ = spec_.idleRpm;
}

void VehicleSim::calibrateFromWheelHubs(const std::array<Matrix::Vec3, 4>& hubsLocal,
                                        float measuredWheelRadius) noexcept {
    if (measuredWheelRadius > 0.12f) {
        spec_.wheelRadius = measuredWheelRadius;
    }
    wheels_[0].hubLocalOffset = hubsLocal[0];
    wheels_[1].hubLocalOffset = hubsLocal[1];
    wheels_[2].hubLocalOffset = hubsLocal[2];
    wheels_[3].hubLocalOffset = hubsLocal[3];
    spec_.frontAxleZ = (hubsLocal[0].z + hubsLocal[1].z) * 0.5f;
    spec_.rearAxleZ = (hubsLocal[2].z + hubsLocal[3].z) * 0.5f;
    spec_.trackHalfWidth = std::max(0.45f,
        (std::abs(hubsLocal[0].x) + std::abs(hubsLocal[1].x)) * 0.5f);
    const float avgHubY = (hubsLocal[0].y + hubsLocal[1].y + hubsLocal[2].y + hubsLocal[3].y) * 0.25f;
    const float eqComp = (spec_.massKg * 9.81f) / (4.0f * std::max(1000.0f, spec_.springStiffness));
    spec_.mountHeightY = avgHubY + spec_.suspensionRestLen - eqComp;
    for (int wi = 0; wi < 4; ++wi) {
        auto& w = wheels_[static_cast<std::size_t>(wi)];
        w.hubLocalOffset.y = hubsLocal[static_cast<std::size_t>(wi)].y + spec_.suspensionRestLen - eqComp;
        w.hitDistance = spec_.suspensionRestLen + spec_.wheelRadius;
    }
}

void VehicleSim::resetAt(Matrix::Physics3D::IPhysicsWorld3D& world,
                         Matrix::Vec3 pos,
                         float yawRadians) {
    if (!body_.isValid() || !world.isBodyValid(body_)) return;
    world.setPosition(body_, pos);
    world.setRotation(body_, Matrix::Quat::fromAxisAngle({0.0f, 1.0f, 0.0f}, yawRadians));
    world.setVelocity(body_, {});
    world.setAngularVelocity(body_, {});
    prevPos_ = pos;
    prevRot_ = Matrix::Quat::fromAxisAngle({0.0f, 1.0f, 0.0f}, yawRadians);
    telemetry_.position = pos;
    telemetry_.rotation = prevRot_;
    telemetry_.velocity = {};
    steerCurrent_ = 0.0f;
    shiftTimer_ = 0.0f;
    telemetry_.gear = 1;
    telemetry_.rpm = spec_.idleRpm;
    telemetry_.turboBoost = 0.0f;
}

void VehicleSim::destroy(Matrix::Physics3D::IPhysicsWorld3D& world) noexcept {
    if (body_.isValid()) {
        world.destroyBody(body_);
        body_ = {};
    }
}

void VehicleSim::step(Matrix::Physics3D::IPhysicsWorld3D& world,
                      const VehicleInput& input,
                      float fixedDt) {
    if (fixedDt <= 0.0f || !isValid(world)) return;

    prevPos_ = world.position(body_);
    prevRot_ = world.rotation(body_);

    if (input.toggleManualPressed) {
        telemetry_.manualTransmission = !telemetry_.manualTransmission;
        if (telemetry_.gear < 1) telemetry_.gear = 1;
    }
    if (input.toggleHeadlightsPressed) {
        telemetry_.headlightsOn = !telemetry_.headlightsOn;
    }

    downshiftCooldown_ = std::max(0.0f, downshiftCooldown_ - fixedDt);
    upshiftCooldown_ = std::max(0.0f, upshiftCooldown_ - fixedDt);
    popCooldown_ = std::max(0.0f, popCooldown_ - fixedDt);
    limiterBounceTimer_ = std::max(0.0f, limiterBounceTimer_ - fixedDt);

    const float rawThrottle = std::clamp(input.throttle, 0.0f, 1.0f);
    const float rawBrake = std::clamp(input.brake, 0.0f, 1.0f);
    telemetry_.handbrakeEngaged = input.handbrake;

    // Gearbox logic (Automatic AT or Manual MT)
    auto triggerShift = [&](std::int32_t newGear) {
        if (newGear == telemetry_.gear) return;
        const bool isDownshift = (newGear < telemetry_.gear && newGear >= 1 && telemetry_.gear >= 1);
        const bool isShuttle = (newGear <= 0 || telemetry_.gear <= 0);
        targetGearAfterShift_ = newGear;
        shiftTimer_ = isShuttle ? 0.03f : spec_.shiftDuration;
        ++telemetry_.shiftSerial;
        if (spec_.hasTurbo && telemetry_.turboBoost > 0.25f && !isDownshift) {
            ++telemetry_.bovSerial;
            telemetry_.turboBoost *= 0.25f;
        }
        if (isDownshift) {
            // Rev-matching blip & exhaust bark
            telemetry_.rpm = std::min(spec_.limiterRpm, telemetry_.rpm + 1150.0f);
            ++telemetry_.popSerial;
        }
    };

    const float curFwdSpeed = Matrix::Vec3::dot(
        world.velocity(body_),
        world.rotation(body_).rotate({0.0f, 0.0f, 1.0f}));

    if (telemetry_.manualTransmission) {
        if (input.shiftUpPressed) {
            if (telemetry_.gear == -1) triggerShift(0);
            else if (telemetry_.gear == 0) triggerShift(1);
            else if (telemetry_.gear < spec_.forwardGears) triggerShift(telemetry_.gear + 1);
        } else if (input.shiftDownPressed) {
            if (telemetry_.gear > 1) triggerShift(telemetry_.gear - 1);
            else if (telemetry_.gear == 1) triggerShift(0);
            else if (telemetry_.gear == 0 && curFwdSpeed < 3.0f) triggerShift(-1);
        }
    } else {
        // Intuitive Automatic Gearbox: Brake stops car -> S reverses smoothly; W engages 1st
        if (telemetry_.gear <= 0) {
            if (rawThrottle > 0.08f && curFwdSpeed > -2.5f) {
                triggerShift(1);
            }
        } else {
            if (rawBrake > 0.15f && curFwdSpeed < 1.2f && rawThrottle < 0.05f) {
                triggerShift(-1);
            }
        }
    }

    // Active throttle / brake mapping depending on Forward vs Reverse gear
    float driveThrottle = rawThrottle;
    float serviceBrake = rawBrake;
    if (telemetry_.gear == -1) {
        // In Reverse, holding S/Brake drives backward and W brakes forward
        if (rawBrake > 0.05f && rawThrottle < 0.05f) {
            driveThrottle = rawBrake;
            serviceBrake = 0.0f;
        } else if (rawThrottle > 0.05f) {
            driveThrottle = 0.0f;
            serviceBrake = rawThrottle;
        } else {
            driveThrottle = 0.0f;
        }
        telemetry_.reverseLightsOn = true;
    } else {
        telemetry_.reverseLightsOn = false;
    }
    telemetry_.brakeLightsOn = (serviceBrake > 0.05f || input.handbrake);

    if (shiftTimer_ > 0.0f) {
        shiftTimer_ = std::max(0.0f, shiftTimer_ - fixedDt);
        if (shiftTimer_ <= 0.0f) {
            telemetry_.gear = targetGearAfterShift_;
            upshiftCooldown_ = 0.25f;
            downshiftCooldown_ = 0.28f;
        }
    }
    telemetry_.shifting = (shiftTimer_ > 0.0f);

    // 3x Physics Substeps (180 Hz total when outer fixedDt == 1/60s) for high-speed collision & suspension stability
    constexpr int kSubsteps = 3;
    const float subDt = fixedDt / static_cast<float>(kSubsteps);

    float maxSlipSample = 0.0f;
    float turfSample = 0.0f;
    int groundedCount = 0;

    for (int sub = 0; sub < kSubsteps; ++sub) {
        Matrix::Vec3 pos = world.position(body_);
        if (pos.y < -0.55f) {
            pos.y = 0.20f;
            world.setPosition(body_, pos);
            Matrix::Vec3 fixV = world.velocity(body_);
            if (fixV.y < 0.0f) fixV.y = 0.0f;
            world.setVelocity(body_, fixV);
        }
        const Matrix::Quat rot = world.rotation(body_);
        const Matrix::Vec3 vel = world.velocity(body_);
        const Matrix::Vec3 angVel = world.angularVelocity(body_);

        const Matrix::Vec3 carRight = rot.rotate({1.0f, 0.0f, 0.0f}).normalized({1.0f, 0.0f, 0.0f});
        const Matrix::Vec3 carUp = rot.rotate({0.0f, 1.0f, 0.0f}).normalized({0.0f, 1.0f, 0.0f});
        const Matrix::Vec3 carFwd = rot.rotate({0.0f, 0.0f, 1.0f}).normalized({0.0f, 0.0f, 1.0f});
        const float fwdSpeed = Matrix::Vec3::dot(vel, carFwd);
        const float absSpeed = vel.length();

        // Speed-sensitive steering lock (sharp agile turn-in across city & highway speeds)
        const float speedKmh = absSpeed * 3.6f;
        const float steerSpeedAtten = 1.0f / (1.0f + std::pow(speedKmh / 120.0f, 1.30f) * 1.45f);
        const float maxSteer = spec_.maxSteerDeg * kDegToRad * std::clamp(steerSpeedAtten, 0.24f, 1.0f);
        const float targetSteer = std::clamp(input.steer, -1.0f, 1.0f) * maxSteer;
        const float steerRate = (std::abs(targetSteer) > std::abs(steerCurrent_)) ? 11.0f : 15.5f;
        steerCurrent_ += (targetSteer - steerCurrent_) * std::min(1.0f, steerRate * subDt);

        // Aero drag & downforce
        if (absSpeed > 0.2f) {
            const float dragMag = 0.5f * 1.225f * spec_.aeroDragArea * absSpeed * absSpeed;
            world.applyForce(body_, -vel * (dragMag / absSpeed));
            const float downMag = spec_.aeroDownforce * absSpeed * absSpeed;
            world.applyForce(body_, -carUp * downMag);
        }

        // Upright roll/pitch assist + progressive yaw stability control (active when not initiating handbrake drift)
        const Matrix::Vec3 worldUp{0.0f, 1.0f, 0.0f};
        const Matrix::Vec3 rightingAxis = Matrix::Vec3::cross(carUp, worldUp);
        const float tiltMag = rightingAxis.length();
        const float yawRate = Matrix::Vec3::dot(angVel, carUp);
        const float yawStabilize = input.handbrake ? 110.0f : ((std::abs(input.steer) < 0.15f) ? 1650.0f : 420.0f);
        const Matrix::Vec3 yawAssist = -carUp * (yawRate * yawStabilize);
        if (tiltMag > 0.02f) {
            const float recoverStrength = (carUp.y < 0.35f) ? 26000.0f : 4200.0f;
            world.applyTorque(body_, rightingAxis * recoverStrength + yawAssist - Matrix::Vec3{angVel.x * 1600.0f, 0.0f, angVel.z * 1600.0f});
        } else {
            world.applyTorque(body_, yawAssist - Matrix::Vec3{angVel.x * 1200.0f, 0.0f, angVel.z * 1200.0f});
        }

        // Engine & Drivetrain RPM + Wheel Torque Calculation
        const float ratio = (telemetry_.gear < 0)
                                ? spec_.reverseRatio
                                : (telemetry_.gear == 0
                                       ? 0.0f
                                       : spec_.gearRatios[static_cast<std::size_t>(std::clamp(telemetry_.gear - 1, 0, spec_.forwardGears - 1))]);

        const float avgDriveWheelRpm =
            ((spec_.awdFrontTorqueSplit > 0.01f)
                 ? (wheels_[0].angularVelRadSec + wheels_[1].angularVelRadSec +
                    wheels_[2].angularVelRadSec + wheels_[3].angularVelRadSec) * 0.25f
                 : (wheels_[2].angularVelRadSec + wheels_[3].angularVelRadSec) * 0.5f) *
            (60.0f / kTwoPi);

        const float roadDrivenRpm = std::abs(avgDriveWheelRpm) * ratio * spec_.finalDrive;
        const float clutchEngage = (telemetry_.gear == 0 || telemetry_.shifting)
                                       ? 0.0f
                                       : std::clamp((std::abs(fwdSpeed) - 0.6f) / 6.0f, 0.12f, 1.0f);
        const float freeRevRpm = spec_.idleRpm + driveThrottle * (spec_.limiterRpm - spec_.idleRpm) * 0.96f;
        float desiredRpm = std::max(spec_.idleRpm, freeRevRpm * (1.0f - clutchEngage) + roadDrivenRpm * clutchEngage);
        if (telemetry_.gear != 0 && !telemetry_.shifting && driveThrottle > 0.2f && std::abs(fwdSpeed) < 12.0f) {
            // Slight converter/clutch slip flare off the line
            desiredRpm = std::max(desiredRpm, spec_.idleRpm + driveThrottle * 2400.0f);
        }

        // Rev limiter spark cut bounce
        telemetry_.limiterActive = (telemetry_.rpm >= spec_.limiterRpm - 90.0f && driveThrottle > 0.15f);
        if (telemetry_.limiterActive) {
            limiterBounceTimer_ += subDt;
            desiredRpm = spec_.limiterRpm - 180.0f * (0.5f + 0.5f * std::sin(limiterBounceTimer_ * 45.0f));
        }

        const float rpmRate = (desiredRpm > telemetry_.rpm) ? 14.0f : 7.5f;
        telemetry_.rpm += (desiredRpm - telemetry_.rpm) * std::min(1.0f, rpmRate * subDt);
        telemetry_.rpm = std::clamp(telemetry_.rpm, spec_.idleRpm, spec_.limiterRpm + 80.0f);
        const float rpmNorm = std::clamp((telemetry_.rpm - spec_.idleRpm) / (spec_.redlineRpm - spec_.idleRpm), 0.0f, 1.15f);
        telemetry_.rpmNormalized = rpmNorm;

        // Turbocharger spool dynamics
        if (spec_.hasTurbo) {
            const float targetBoost = (driveThrottle > 0.2f && !telemetry_.shifting && rpmNorm > 0.25f)
                                          ? std::clamp((rpmNorm - 0.2f) * 1.15f * driveThrottle, 0.0f, 1.1f)
                                          : 0.0f;
            if (prevThrottle_ > 0.35f && driveThrottle < 0.08f && telemetry_.turboBoost > 0.32f) {
                ++telemetry_.bovSerial;
                telemetry_.turboBoost *= 0.22f;
            }
            const float boostLag = (targetBoost > telemetry_.turboBoost) ? 4.8f : 7.5f;
            telemetry_.turboBoost += (targetBoost - telemetry_.turboBoost) * std::min(1.0f, boostLag * subDt);
        } else {
            telemetry_.turboBoost = 0.0f;
        }

        // Overrun exhaust pops when lifting throttle at high RPM
        if (prevThrottle_ > 0.35f && driveThrottle < 0.06f && rpmNorm > 0.58f && popCooldown_ <= 0.0f) {
            ++telemetry_.popSerial;
            popCooldown_ = 0.26f;
        }
        prevThrottle_ = driveThrottle;

        float activeDriveForceTotal = 0.0f;
        if (!telemetry_.shifting && telemetry_.gear != 0 && !telemetry_.limiterActive) {
            const float torqueAtCrank = spec_.peakTorqueNm * engineTorqueFactor(rpmNorm) *
                                        (1.0f + (spec_.hasTurbo ? telemetry_.turboBoost * 0.24f : 0.0f)) *
                                        driveThrottle;
            const float wheelTorque = torqueAtCrank * ratio * spec_.finalDrive * 0.90f;
            const float signedSign = (telemetry_.gear < 0) ? -1.0f : 1.0f;
            activeDriveForceTotal = signedSign * (wheelTorque / std::max(0.2f, spec_.wheelRadius));
        }

        const Matrix::Vec3 downDir = -carUp;
        const float rayLen = spec_.suspensionRestLen + spec_.wheelRadius + 0.06f;

        std::array<float, 4> wheelNormalLoad{0.0f, 0.0f, 0.0f, 0.0f};
        std::array<float, 4> wheelCompression{0.0f, 0.0f, 0.0f, 0.0f};
        std::array<Matrix::Vec3, 4> hitPoints{};
        std::array<Matrix::Vec3, 4> hitNormals{};

        // 1) Raycast all 4 wheels for suspension compression
        for (int wi = 0; wi < 4; ++wi) {
            auto& w = wheels_[wi];
            const float prevCompDist = w.compression * spec_.suspensionRestLen;
            const Matrix::Vec3 origin = pos + rot.rotate(w.hubLocalOffset);
            const auto hit = world.raycast(origin, downDir, rayLen, kWorldRayMask, body_);

            if (hit.hit && hit.distance > 0.02f && hit.normal.y > 0.45f) {
                w.grounded = true;
                // Smooth sharp vertical step impulses (curbs / ramp seams) so suspension doesn't vault the car
                const float targetDist = hit.distance;
                const float maxStepUp = 0.045f;
                const float filteredDist = (targetDist < w.hitDistance)
                                               ? std::max(targetDist, w.hitDistance - maxStepUp)
                                               : targetDist;
                w.hitDistance = filteredDist;
                const float springLen = std::clamp(filteredDist - spec_.wheelRadius, 0.0f, spec_.suspensionRestLen);
                const float compDist = spec_.suspensionRestLen - springLen;
                const float compVel = std::clamp((compDist - prevCompDist) / subDt, -2.6f, 2.6f);
                w.compression = std::clamp(compDist / spec_.suspensionRestLen, 0.0f, 1.0f);

                const float kDamp = (compVel >= 0.0f) ? spec_.damperBump : spec_.damperRebound;
                const float rawForce = spec_.springStiffness * compDist + kDamp * compVel;
                const float clampedLoad = std::clamp(rawForce, 0.0f, spec_.massKg * 14.0f);
                wheelNormalLoad[wi] = clampedLoad;
                wheelCompression[wi] = compDist;
                hitPoints[wi] = hit.point;
                hitNormals[wi] = hit.normal.normalized(carUp);

                // Detect Park Turf / grass vs asphalt surface from ground collider Y or contact normal
                if (hit.point.y >= -0.02f &&
                    ((hit.point.x >= 270.0f && hit.point.x <= 450.0f &&
                      hit.point.z >= -180.0f && hit.point.z <= 180.0f))) {
                    w.surface = SurfaceKind::Turf;
                } else if (hit.point.y >= -0.02f) {
                    w.surface = SurfaceKind::Sidewalk;
                } else {
                    w.surface = SurfaceKind::Asphalt;
                }
            } else {
                w.grounded = false;
                w.hitDistance = rayLen;
                w.compression = std::max(0.0f, w.compression - 6.0f * subDt);
                w.slipFactor = 0.0f;
            }
        }

        // Anti-roll bars reduce body lean into hard corners
        const float frontArb = (wheelCompression[0] - wheelCompression[1]) * spec_.antiRollStiffness;
        const float rearArb = (wheelCompression[2] - wheelCompression[3]) * spec_.antiRollStiffness;
        if (wheels_[0].grounded) wheelNormalLoad[0] = std::max(0.0f, wheelNormalLoad[0] + frontArb);
        if (wheels_[1].grounded) wheelNormalLoad[1] = std::max(0.0f, wheelNormalLoad[1] - frontArb);
        if (wheels_[2].grounded) wheelNormalLoad[2] = std::max(0.0f, wheelNormalLoad[2] + rearArb);
        if (wheels_[3].grounded) wheelNormalLoad[3] = std::max(0.0f, wheelNormalLoad[3] - rearArb);

        // Apply suspension vertical forces slightly inboard vertically so weight transfer feels progressive without flipping
        for (int wi = 0; wi < 4; ++wi) {
            if (!wheels_[wi].grounded || wheelNormalLoad[wi] <= 0.0f) continue;
            const Matrix::Vec3 appPt = pos + rot.rotate({wheels_[wi].hubLocalOffset.x * 0.88f, 0.0f, wheels_[wi].hubLocalOffset.z});
            world.applyForceAtPoint(body_, carUp * wheelNormalLoad[wi], appPt);
            if (sub == kSubsteps - 1) {
                ++groundedCount;
                if (wheels_[wi].surface == SurfaceKind::Turf) turfSample += 0.25f;
            }
        }

        // 2) Apply Pacejka-inspired Lateral + Longitudinal Tire Forces per grounded wheel
        for (int wi = 0; wi < 4; ++wi) {
            auto& w = wheels_[wi];
            const bool isFront = (wi < 2);
            const float wheelSteer = isFront ? steerCurrent_ : 0.0f;
            w.visualSteerRad = wheelSteer;

            const float wheelDriveShare = isFront
                                              ? (spec_.awdFrontTorqueSplit * 0.5f)
                                              : ((1.0f - spec_.awdFrontTorqueSplit) * 0.5f);

            const Matrix::Vec3 patchOrigin = pos + rot.rotate({w.hubLocalOffset.x * 0.85f, 0.0f, w.hubLocalOffset.z});
            const Matrix::Vec3 patchVel = vel + Matrix::Vec3::cross(angVel, patchOrigin - pos);

            const Matrix::Quat steerQ = Matrix::Quat::fromAxisAngle(carUp, wheelSteer);
            const Matrix::Vec3 wFwd = steerQ.rotate(carFwd).normalized(carFwd);
            const Matrix::Vec3 wRight = steerQ.rotate(carRight).normalized(carRight);

            const float vLong = Matrix::Vec3::dot(patchVel, wFwd);
            const float vLat = Matrix::Vec3::dot(patchVel, wRight);

            if (!w.grounded || wheelNormalLoad[wi] <= 10.0f) {
                // Free-spinning airborne wheel matches drivetrain rpm
                const float targetFreeW = (activeDriveForceTotal * wheelDriveShare > 0.0f) ? (activeDriveForceTotal > 0 ? 45.0f : -25.0f) : w.angularVelRadSec * (1.0f - 2.0f * subDt);
                w.angularVelRadSec += (targetFreeW - w.angularVelRadSec) * std::min(1.0f, 4.0f * subDt);
                w.spinAngleRad = std::fmod(w.spinAngleRad + w.angularVelRadSec * subDt, kTwoPi);
                continue;
            }

            const float surfaceMu = (w.surface == SurfaceKind::Turf) ? 0.68f : 1.0f;
            const float handbrakeMul = (!isFront && input.handbrake) ? 0.36f : 1.0f; // Handbrake breaks rear lateral grip for crisp drifts!
            const float maxFrictionForce = wheelNormalLoad[wi] * spec_.gripMultiplier * surfaceMu * handbrakeMul;

            // Longitudinal force: Engine Drive - Brake - Handbrake - Rolling Resistance
            float fLong = activeDriveForceTotal * wheelDriveShare;
            if (serviceBrake > 0.01f) {
                const float bForce = spec_.maxBrakeForce * 0.25f * serviceBrake * (isFront ? 1.2f : 0.8f);
                if (std::abs(vLong) > 0.25f) {
                    fLong -= std::copysign(bForce, vLong);
                } else {
                    fLong -= vLong * (spec_.massKg * 0.25f / std::max(0.01f, subDt)) * serviceBrake * 0.35f;
                }
            }
            if (!isFront && input.handbrake) {
                if (std::abs(vLong) > 0.3f) {
                    fLong -= std::copysign(spec_.handbrakeForce * 0.4f, vLong);
                } else {
                    fLong -= vLong * (spec_.massKg * 0.15f / std::max(0.01f, subDt));
                }
            }
            // Rolling drag + engine braking off-throttle
            const float engineBrake = (driveThrottle < 0.05f && telemetry_.gear != 0) ? 24.0f : 2.2f;
            fLong -= vLong * engineBrake;

            // Lateral force (Pacejka-like atan curve with smooth stationary damping to prevent jitter!)
            const float speedScale = std::max(std::abs(vLong), 1.6f);
            const float slipAngle = std::atan2(vLat, speedScale);
            const float latStiff = (!isFront && input.handbrake) ? 2.6f : (isFront ? 6.0f : 7.4f);
            float fLat = -std::sin(1.42f * std::atan(latStiff * slipAngle)) * maxFrictionForce;

            // Gentle stationary lateral lock so parked cars don't creep sideways on slopes
            if (absSpeed < 1.2f && serviceBrake > 0.0f) {
                const float maxStopLat = (spec_.massKg * 0.22f) * std::abs(vLat) / std::max(0.008f, subDt);
                fLat = std::clamp(fLat, -maxStopLat, maxStopLat);
            } else {
                const float noOvershootLat = (spec_.massKg * 0.24f) * std::abs(vLat) / std::max(0.008f, subDt);
                if (std::abs(fLat) > noOvershootLat) {
                    fLat = std::copysign(noOvershootLat, fLat);
                }
            }

            // Combined friction circle with longitudinal peak + lateral bite reserve (prevents spinout on launch!)
            const float maxLongCap = maxFrictionForce * (input.handbrake ? 1.0f : 1.18f);
            float longSlipExcess = 0.0f;
            if (std::abs(fLong) > maxLongCap) {
                longSlipExcess = std::clamp((std::abs(fLong) - maxLongCap) / std::max(300.0f, maxLongCap), 0.0f, 1.0f);
                fLong = std::copysign(maxLongCap, fLong);
            }
            const float longNorm = std::min(0.92f, std::abs(fLong) / std::max(1.0f, maxLongCap));
            const float ellipseFactor = std::sqrt(std::max(0.0f, 1.0f - longNorm * longNorm * 0.65f));
            const float availLat = maxFrictionForce * std::max(input.handbrake ? 0.26f : 0.50f, ellipseFactor);
            if (std::abs(fLat) > availLat) {
                longSlipExcess = std::max(longSlipExcess, std::clamp((std::abs(fLat) - availLat) / std::max(250.0f, availLat), 0.0f, 1.0f));
                fLat = std::copysign(availLat, fLat);
            }

            const Matrix::Vec3 totalTireForce = wFwd * fLong + wRight * fLat;
            const Matrix::Vec3 tireAppPt = pos + rot.rotate({w.hubLocalOffset.x * 0.85f, -0.14f, w.hubLocalOffset.z});
            world.applyForceAtPoint(body_, totalTireForce, tireAppPt);

            // Wheel spin angular speed (accounts for locked rear under handbrake & controlled launch wheelspin)
            if (!isFront && input.handbrake) {
                w.angularVelRadSec = 0.0f;
                if (absSpeed > 2.5f) longSlipExcess = std::max(longSlipExcess, 0.75f);
            } else {
                const float rollW = vLong / std::max(0.2f, spec_.wheelRadius);
                const float spinFlare = (longSlipExcess > 0.25f && activeDriveForceTotal * wheelDriveShare > 500.0f)
                                            ? ((longSlipExcess - 0.25f) * 8.0f * (telemetry_.gear < 0 ? -1.0f : 1.0f))
                                            : 0.0f;
                w.angularVelRadSec = rollW + spinFlare;
            }
            w.spinAngleRad = std::fmod(w.spinAngleRad + w.angularVelRadSec * subDt, kTwoPi);

            const float latSlipNorm = std::clamp((std::abs(vLat) - 1.5f) / 7.5f, 0.0f, 1.0f);
            w.slipFactor = std::clamp(std::max(latSlipNorm, longSlipExcess * 0.75f), 0.0f, 1.0f);
            if (sub == kSubsteps - 1) {
                maxSlipSample = std::max(maxSlipSample, w.slipFactor);
            }
        }

        world.step(subDt);
    }

    // Automatic transmission shifting evaluation after substepping
    if (!telemetry_.manualTransmission && !telemetry_.shifting && telemetry_.gear >= 1) {
        const float upThreshold = spec_.redlineRpm * (0.72f + 0.22f * driveThrottle);
        const float downThreshold = spec_.redlineRpm * (0.34f + 0.16f * driveThrottle);
        if (telemetry_.rpm >= upThreshold && telemetry_.gear < spec_.forwardGears &&
            upshiftCooldown_ <= 0.0f && maxSlipSample < 0.85f) {
            triggerShift(telemetry_.gear + 1);
        } else if (telemetry_.rpm <= downThreshold && telemetry_.gear > 1 && downshiftCooldown_ <= 0.0f) {
            triggerShift(telemetry_.gear - 1);
        }
    }

    // Populate clean public telemetry snapshot
    telemetry_.position = world.position(body_);
    telemetry_.rotation = world.rotation(body_);
    telemetry_.velocity = world.velocity(body_);
    telemetry_.speedMps = telemetry_.velocity.length();
    telemetry_.speedKmh = telemetry_.speedMps * 3.6f;
    const Matrix::Vec3 fwdWorld = telemetry_.rotation.rotate({0.0f, 0.0f, 1.0f});
    telemetry_.forwardSpeedMps = Matrix::Vec3::dot(telemetry_.velocity, fwdWorld);
    telemetry_.throttle = driveThrottle;
    telemetry_.load = std::clamp(driveThrottle - serviceBrake * 0.8f, -1.0f, 1.0f);
    telemetry_.steerAngleRad = steerCurrent_;
    // Steering wheel rotates ~1.45 turns lock-to-lock!
    const float maxSteerSafe = std::max(0.15f, spec_.maxSteerDeg * kDegToRad);
    telemetry_.flywheelAngleRad = (steerCurrent_ / maxSteerSafe) * (kTwoPi * 0.72f);
    telemetry_.tireSlipMax = maxSlipSample;
    telemetry_.surfaceTurfBlend = turfSample;
    telemetry_.groundedAny = (groundedCount > 0);
    telemetry_.shiftLightOn = (telemetry_.gear >= 1 && telemetry_.gear < spec_.forwardGears &&
                               telemetry_.rpm >= spec_.redlineRpm * 0.90f);
    lastRpm_ = telemetry_.rpm;
}

} // namespace HorizonCity
