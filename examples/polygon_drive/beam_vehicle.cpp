#include "beam_vehicle.hpp"

#include <algorithm>
#include <cmath>

namespace PolygonDrive {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kGravity = 9.81f;
constexpr float kPhysicsDt = 1.0f / 240.0f;

float clampf(float v, float lo, float hi) noexcept {
    return std::max(lo, std::min(hi, v));
}

float lerpf(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

float surfaceGripMultiplier(SurfaceKind s) noexcept {
    switch (s) {
    case SurfaceKind::Asphalt:        return 1.08f;
    case SurfaceKind::BridgeConcrete: return 1.02f;
    case SurfaceKind::Sidewalk:       return 0.94f;
    case SurfaceKind::DirtGravel:     return 0.80f;
    case SurfaceKind::Grass:          return 0.62f;
    }
    return 1.0f;
}

float surfaceRollingResistance(SurfaceKind s) noexcept {
    switch (s) {
    case SurfaceKind::Asphalt:        return 0.013f;
    case SurfaceKind::BridgeConcrete: return 0.015f;
    case SurfaceKind::Sidewalk:       return 0.018f;
    case SurfaceKind::DirtGravel:     return 0.038f;
    case SurfaceKind::Grass:          return 0.065f;
    }
    return 0.015f;
}

Matrix::Vec3 rotateByQuat(const Matrix::Quat& q, const Matrix::Vec3& v) noexcept {
    const Matrix::Vec3 qv{q.x, q.y, q.z};
    const Matrix::Vec3 t = Matrix::Vec3::cross(qv, v) * 2.0f;
    return v + t * q.w + Matrix::Vec3::cross(qv, t);
}

Matrix::Vec3 rotateByQuatInv(const Matrix::Quat& q, const Matrix::Vec3& v) noexcept {
    const Matrix::Quat inv{-q.x, -q.y, -q.z, q.w};
    return rotateByQuat(inv, v);
}

Matrix::Quat quatFromAxisAngle(const Matrix::Vec3& axis, float rad) noexcept {
    const float len = axis.length();
    if (len < 1e-6f) {
        return Matrix::Quat::identity();
    }
    const Matrix::Vec3 n = axis / len;
    const float half = rad * 0.5f;
    const float s = std::sin(half);
    return Matrix::Quat{n.x * s, n.y * s, n.z * s, std::cos(half)}.normalized();
}

float evaluateEngineTorqueFactor(float rpmNorm) noexcept {
    // Realistic NA/Turbo torque plateau from 25% to 88% RPM
    const float x = clampf(rpmNorm, 0.0f, 1.15f);
    if (x < 0.15f) {
        return 0.56f + (x / 0.15f) * 0.24f;
    }
    if (x < 0.72f) {
        return 0.80f + 0.20f * std::sin(((x - 0.15f) / 0.57f) * kPi * 0.5f);
    }
    if (x <= 1.0f) {
        return 1.0f - 0.18f * ((x - 0.72f) / 0.28f);
    }
    return std::max(0.10f, 0.82f - (x - 1.0f) * 4.5f);
}

} // namespace

void BeamVehicleSim::configure(const BeamVehicleSpec& spec, const Matrix::Vec3& spawnPos, float spawnYawRad) {
    spec_ = spec;
    resetAt(spawnPos, spawnYawRad);
}

void BeamVehicleSim::resetAt(const Matrix::Vec3& pos, float yawRad) {
    pos_ = pos;
    prevPos_ = pos;
    rot_ = quatFromAxisAngle(Matrix::Vec3{0.0f, 1.0f, 0.0f}, yawRad);
    prevRot_ = rot_;
    vel_ = {0.0f, 0.0f, 0.0f};
    angVel_ = {0.0f, 0.0f, 0.0f};

    smoothedSteer_ = 0.0f;
    shiftTimer_ = 0.0f;
    shiftCooldown_ = 0.0f;
    targetGear_ = 1;
    prevThrottle_ = 0.0f;
    popCooldown_ = 0.0f;
    crashCooldown_ = 0.0f;
    accumulator_ = 0.0f;
    prevCompression_.fill(0.45f);

    const bool keepManual = telemetry_.manualTransmission;
    const auto oldShift = telemetry_.shiftCounter;
    const auto oldBov = telemetry_.bovCounter;
    const auto oldPop = telemetry_.popCounter;
    const auto oldCrash = telemetry_.crashCounter;

    telemetry_ = VehicleTelemetry{};
    telemetry_.position = pos_;
    telemetry_.rotation = rot_;
    telemetry_.rpm = spec_.idleRpm;
    telemetry_.gear = 1;
    telemetry_.manualTransmission = keepManual;
    telemetry_.nitroAmount = 1.0f;
    telemetry_.structuralIntegrity = 1.0f;
    telemetry_.shiftCounter = oldShift;
    telemetry_.bovCounter = oldBov;
    telemetry_.popCounter = oldPop;
    telemetry_.crashCounter = oldCrash;

    const std::array<Matrix::Vec3, 4> hubs{
        Matrix::Vec3{-spec_.trackHalfWidth, spec_.mountHeightY, spec_.frontAxleZ},
        Matrix::Vec3{ spec_.trackHalfWidth, spec_.mountHeightY, spec_.frontAxleZ},
        Matrix::Vec3{-spec_.trackHalfWidth, spec_.mountHeightY, spec_.rearAxleZ},
        Matrix::Vec3{ spec_.trackHalfWidth, spec_.mountHeightY, spec_.rearAxleZ},
    };
    for (int i = 0; i < 4; ++i) {
        telemetry_.wheels[i].hubLocalOffset = hubs[i];
    }
}

void BeamVehicleSim::recoverUpright() {
    const Matrix::Vec3 fwd = rotateByQuat(rot_, Matrix::Vec3{0.0f, 0.0f, 1.0f});
    const float yaw = std::atan2(fwd.x, fwd.z);
    pos_.y += 1.15f;
    prevPos_ = pos_;
    rot_ = quatFromAxisAngle(Matrix::Vec3{0.0f, 1.0f, 0.0f}, yaw);
    prevRot_ = rot_;
    vel_ = {0.0f, 0.0f, 0.0f};
    angVel_ = {0.0f, 0.0f, 0.0f};
}

void BeamVehicleSim::repairAllDamage() {
    telemetry_.zoneDamage.fill(0.0f);
    telemetry_.structuralIntegrity = 1.0f;
    telemetry_.steerPullBias = 0.0f;
    for (auto& w : telemetry_.wheels) {
        w.camberDamageRad = 0.0f;
    }
}

Matrix::Vec3 BeamVehicleSim::renderPosition(float alpha) const noexcept {
    const float t = clampf(alpha, 0.0f, 1.0f);
    return prevPos_ + (pos_ - prevPos_) * t;
}

Matrix::Quat BeamVehicleSim::renderRotation(float alpha) const noexcept {
    const float t = clampf(alpha, 0.0f, 1.0f);
    Matrix::Quat q{
        lerpf(prevRot_.x, rot_.x, t),
        lerpf(prevRot_.y, rot_.y, t),
        lerpf(prevRot_.z, rot_.z, t),
        lerpf(prevRot_.w, rot_.w, t)
    };
    return q.normalized();
}

void BeamVehicleSim::applyDamageAtLocalPoint(const Matrix::Vec3& localPt, float impactSpeed) {
    if (impactSpeed < 4.5f) {
        return;
    }
    const float sev = clampf((impactSpeed - 4.5f) / 36.0f, 0.02f, 0.45f);
    const bool front = localPt.z > 0.65f;
    const bool rear = localPt.z < -0.65f;
    const bool left = localPt.x < -0.35f;
    const bool right = localPt.x > 0.35f;

    if (localPt.y > spec_.chassisCenterOffset.y + spec_.chassisHalfExtents.y * 0.72f) {
        telemetry_.zoneDamage[7] = clampf(telemetry_.zoneDamage[7] + sev * 0.9f, 0.0f, 1.0f);
    } else if (front) {
        if (left) {
            telemetry_.zoneDamage[0] = clampf(telemetry_.zoneDamage[0] + sev, 0.0f, 1.0f);
            telemetry_.wheels[0].camberDamageRad = clampf(telemetry_.wheels[0].camberDamageRad - sev * 0.12f, -0.22f, 0.22f);
            telemetry_.steerPullBias = clampf(telemetry_.steerPullBias - sev * 0.14f, -0.18f, 0.18f);
        } else if (right) {
            telemetry_.zoneDamage[2] = clampf(telemetry_.zoneDamage[2] + sev, 0.0f, 1.0f);
            telemetry_.wheels[1].camberDamageRad = clampf(telemetry_.wheels[1].camberDamageRad + sev * 0.12f, -0.22f, 0.22f);
            telemetry_.steerPullBias = clampf(telemetry_.steerPullBias + sev * 0.14f, -0.18f, 0.18f);
        } else {
            telemetry_.zoneDamage[1] = clampf(telemetry_.zoneDamage[1] + sev, 0.0f, 1.0f);
        }
    } else if (rear) {
        if (left) {
            telemetry_.zoneDamage[5] = clampf(telemetry_.zoneDamage[5] + sev, 0.0f, 1.0f);
            telemetry_.wheels[2].camberDamageRad = clampf(telemetry_.wheels[2].camberDamageRad - sev * 0.10f, -0.18f, 0.18f);
        } else if (right) {
            telemetry_.zoneDamage[6] = clampf(telemetry_.zoneDamage[6] + sev, 0.0f, 1.0f);
            telemetry_.wheels[3].camberDamageRad = clampf(telemetry_.wheels[3].camberDamageRad + sev * 0.10f, -0.18f, 0.18f);
        } else {
            telemetry_.zoneDamage[5] = clampf(telemetry_.zoneDamage[5] + sev * 0.5f, 0.0f, 1.0f);
            telemetry_.zoneDamage[6] = clampf(telemetry_.zoneDamage[6] + sev * 0.5f, 0.0f, 1.0f);
        }
    } else {
        if (left) telemetry_.zoneDamage[3] = clampf(telemetry_.zoneDamage[3] + sev, 0.0f, 1.0f);
        if (right) telemetry_.zoneDamage[4] = clampf(telemetry_.zoneDamage[4] + sev, 0.0f, 1.0f);
    }

    float sum = 0.0f;
    for (float d : telemetry_.zoneDamage) {
        sum += d;
    }
    telemetry_.structuralIntegrity = clampf(1.0f - (sum / 6.0f), 0.15f, 1.0f);
}

void BeamVehicleSim::updateTransmissionAndEngine(float dt, const VehicleControls& controls, float driveWheelOmega) {
    if (controls.toggleManualPressed) {
        telemetry_.manualTransmission = !telemetry_.manualTransmission;
    }

    shiftCooldown_ = std::max(0.0f, shiftCooldown_ - dt);
    popCooldown_ = std::max(0.0f, popCooldown_ - dt);

    const float fwdSpeed = telemetry_.forwardSpeedMps;
    if (controls.shiftUpPressed && shiftTimer_ <= 0.0f) {
        if (telemetry_.gear < spec_.forwardGears) {
            targetGear_ = (telemetry_.gear == -1) ? 1 : telemetry_.gear + 1;
            shiftTimer_ = spec_.shiftDuration;
            telemetry_.shiftCounter++;
            if (spec_.hasTurbo && telemetry_.turboBoost > 0.25f) {
                telemetry_.bovCounter++;
            }
        }
    } else if (controls.shiftDownPressed && shiftTimer_ <= 0.0f) {
        if (telemetry_.gear > 1) {
            targetGear_ = telemetry_.gear - 1;
            shiftTimer_ = spec_.shiftDuration;
            telemetry_.shiftCounter++;
            telemetry_.popCounter++;
        } else if (telemetry_.gear == 1 && fwdSpeed < 4.0f) {
            targetGear_ = -1;
            shiftTimer_ = spec_.shiftDuration;
            telemetry_.shiftCounter++;
        }
    }

    if (!telemetry_.manualTransmission && shiftTimer_ <= 0.0f && shiftCooldown_ <= 0.0f) {
        if (controls.brake > 0.25f && fwdSpeed < 1.2f && controls.throttle < 0.1f) {
            if (telemetry_.gear != -1) {
                targetGear_ = -1;
                shiftTimer_ = spec_.shiftDuration * 1.15f;
                shiftCooldown_ = 0.30f;
                telemetry_.shiftCounter++;
            }
        } else if (controls.throttle > 0.15f && telemetry_.gear == -1 && fwdSpeed > -1.5f) {
            targetGear_ = 1;
            shiftTimer_ = spec_.shiftDuration;
            shiftCooldown_ = 0.28f;
            telemetry_.shiftCounter++;
        } else if (telemetry_.gear >= 1) {
            const float upTrigger = lerpf(spec_.redlineRpm * 0.78f, spec_.redlineRpm * 0.94f, controls.throttle);
            const float downTrigger = spec_.idleRpm + (spec_.redlineRpm - spec_.idleRpm) * 0.28f;
            if (telemetry_.rpm > upTrigger && telemetry_.gear < spec_.forwardGears && fwdSpeed > 3.5f) {
                targetGear_ = telemetry_.gear + 1;
                shiftTimer_ = spec_.shiftDuration;
                shiftCooldown_ = 0.36f;
                telemetry_.shiftCounter++;
                if (spec_.hasTurbo && telemetry_.turboBoost > 0.22f) {
                    telemetry_.bovCounter++;
                }
            } else if (telemetry_.rpm < downTrigger && telemetry_.gear > 1) {
                targetGear_ = telemetry_.gear - 1;
                shiftTimer_ = spec_.shiftDuration * 0.85f;
                shiftCooldown_ = 0.35f;
                telemetry_.shiftCounter++;
            }
        }
    }

    if (shiftTimer_ > 0.0f) {
        shiftTimer_ = std::max(0.0f, shiftTimer_ - dt);
        telemetry_.shifting = true;
        if (shiftTimer_ == 0.0f) {
            telemetry_.gear = targetGear_;
            telemetry_.shifting = false;
        }
    } else {
        telemetry_.shifting = false;
    }

    // Effective throttle (in Reverse under auto mode, pressing brake acts as reverse throttle)
    float effThrottle = controls.throttle;
    if (!telemetry_.manualTransmission && telemetry_.gear == -1 && controls.brake > 0.1f && controls.throttle < 0.05f) {
        effThrottle = controls.brake;
    }

    // Overrun exhaust pop on quick lift-off at high RPM
    if (prevThrottle_ > 0.45f && effThrottle < 0.08f && telemetry_.rpm > spec_.redlineRpm * 0.56f && popCooldown_ <= 0.0f) {
        telemetry_.popCounter++;
        popCooldown_ = 0.55f;
        if (spec_.hasTurbo && telemetry_.turboBoost > 0.25f) {
            telemetry_.bovCounter++;
        }
    }
    prevThrottle_ = effThrottle;

    const float gearRatio = (telemetry_.gear < 0)
        ? spec_.reverseRatio
        : spec_.gearRatios[static_cast<std::size_t>(clampf(static_cast<float>(telemetry_.gear - 1), 0.0f, 6.0f))];
    const float totalRatio = gearRatio * spec_.finalDrive;

    const float wheelCoupledRpm = std::abs(driveWheelOmega) * (60.0f / (2.0f * kPi)) * totalRatio;
    const float freeRevRpm = spec_.idleRpm + effThrottle * (spec_.limiterRpm - spec_.idleRpm);
    const float targetRpm = telemetry_.shifting
        ? std::max(spec_.idleRpm, telemetry_.rpm - 2400.0f * dt)
        : std::max(spec_.idleRpm, std::max(wheelCoupledRpm, freeRevRpm * 0.62f));

    const float rpmResponse = (targetRpm > telemetry_.rpm) ? 14.0f : 7.5f;
    telemetry_.rpm = lerpf(telemetry_.rpm, targetRpm, clampf(rpmResponse * dt, 0.0f, 1.0f));
    telemetry_.rpm = clampf(telemetry_.rpm, spec_.idleRpm * 0.90f, spec_.limiterRpm + 80.0f);

    telemetry_.limiterActive = telemetry_.rpm >= spec_.redlineRpm;
    telemetry_.rpmNormalized = clampf((telemetry_.rpm - spec_.idleRpm) / (spec_.redlineRpm - spec_.idleRpm), 0.0f, 1.15f);
    telemetry_.throttle = effThrottle;

    if (spec_.hasTurbo) {
        const float targetBoost = (effThrottle > 0.25f && !telemetry_.shifting && telemetry_.rpm > 2100.0f)
            ? clampf((telemetry_.rpm - 2100.0f) / (spec_.redlineRpm - 2100.0f), 0.0f, 1.0f) * effThrottle
            : 0.0f;
        const float rate = (targetBoost > telemetry_.turboBoost) ? 4.2f : 7.8f;
        telemetry_.turboBoost = lerpf(telemetry_.turboBoost, targetBoost, clampf(rate * dt, 0.0f, 1.0f));
    } else {
        telemetry_.turboBoost = 0.0f;
    }
    telemetry_.engineLoad = clampf(effThrottle * 0.78f + (telemetry_.turboBoost * 0.22f), 0.05f, 1.0f);
}

void BeamVehicleSim::step(
    float frameDt,
    const VehicleControls& controls,
    const GroundSamplerFn& sampleGround,
    const ObstacleQueryFn& queryObstacles,
    std::vector<DynamicProp>* dynamicProps,
    std::vector<CrashImpulseEvent>* outCrashEvents) {
    const float clampedDt = clampf(frameDt, 0.0005f, 0.05f);
    accumulator_ += clampedDt;
    int substeps = 0;
    while (accumulator_ >= kPhysicsDt && substeps < 16) {
        prevPos_ = pos_;
        prevRot_ = rot_;
        stepSubstep(kPhysicsDt, controls, sampleGround, queryObstacles, dynamicProps, outCrashEvents);
        accumulator_ -= kPhysicsDt;
        ++substeps;
    }
    if (substeps == 16) {
        accumulator_ = 0.0f;
    }
}

void BeamVehicleSim::stepSubstep(
    float dt,
    const VehicleControls& controls,
    const GroundSamplerFn& sampleGround,
    const ObstacleQueryFn& queryObstacles,
    std::vector<DynamicProp>* dynamicProps,
    std::vector<CrashImpulseEvent>* outCrashEvents) {

    crashCooldown_ = std::max(0.0f, crashCooldown_ - dt);
    telemetry_.suspensionImpact = std::max(0.0f, telemetry_.suspensionImpact - dt * 3.5f);

    const Matrix::Vec3 localVel = rotateByQuatInv(rot_, vel_);
    telemetry_.forwardSpeedMps = localVel.z;
    telemetry_.lateralSpeedMps = localVel.x;
    telemetry_.speedMps = vel_.length();
    telemetry_.speedKmh = telemetry_.speedMps * 3.6f;
    telemetry_.hornActive = controls.hornDown;

    // Speed-sensitive steering smoothing (crisp at low speed, stable at 250 km/h)
    const float speedNorm = clampf(telemetry_.speedMps / 55.0f, 0.0f, 1.0f);
    const float maxSteerAtSpeed = lerpf(1.0f, 0.42f, speedNorm);
    const float targetSteer = clampf(controls.steer * maxSteerAtSpeed + telemetry_.steerPullBias, -1.0f, 1.0f);
    const float steerRate = (std::abs(targetSteer) > std::abs(smoothedSteer_)) ? 8.5f : 11.5f;
    smoothedSteer_ = lerpf(smoothedSteer_, targetSteer, clampf(steerRate * dt, 0.0f, 1.0f));
    telemetry_.steerAngleNorm = smoothedSteer_;
    const float frontSteerRad = smoothedSteer_ * (spec_.maxSteerDeg * kPi / 180.0f);

    // Nitro boost management
    telemetry_.nitroActive = controls.nitro && telemetry_.nitroAmount > 0.02f && controls.throttle > 0.1f;
    if (telemetry_.nitroActive) {
        telemetry_.nitroAmount = std::max(0.0f, telemetry_.nitroAmount - dt * 0.22f);
    } else {
        telemetry_.nitroAmount = std::min(1.0f, telemetry_.nitroAmount + dt * 0.045f);
    }

    // Drive wheel omega estimate for engine coupling
    const float driveOmega = (telemetry_.wheels[2].angularVelRadSec + telemetry_.wheels[3].angularVelRadSec) * 0.5f;
    updateTransmissionAndEngine(dt, controls, driveOmega);

    // Rigid body accumulators
    Matrix::Vec3 totalForce{0.0f, -spec_.massKg * kGravity, 0.0f};
    Matrix::Vec3 totalTorque{0.0f, 0.0f, 0.0f};

    // Aerodynamic drag + downforce
    const float vSq = vel_.lengthSq();
    if (vSq > 0.05f) {
        const float dragMag = 0.5f * 1.225f * spec_.aeroDragArea * vSq;
        totalForce -= vel_.normalized() * dragMag;
        const Matrix::Vec3 carDown = rotateByQuat(rot_, Matrix::Vec3{0.0f, -1.0f, 0.0f});
        const float downforce = 0.5f * 1.225f * spec_.aeroDownforce * std::max(0.0f, localVel.z * localVel.z);
        totalForce += carDown * downforce;
    }

    // Evaluate 4-wheel suspension & Pacejka tire forces
    const Matrix::Vec3 carUp = rotateByQuat(rot_, Matrix::Vec3{0.0f, 1.0f, 0.0f});
    const Matrix::Vec3 carFwd = rotateByQuat(rot_, Matrix::Vec3{0.0f, 0.0f, 1.0f});
    const Matrix::Vec3 carRight = rotateByQuat(rot_, Matrix::Vec3{1.0f, 0.0f, 0.0f});

    // Engine wheel drive torque
    float driveTorqueTotal = 0.0f;
    if (!telemetry_.shifting && !telemetry_.limiterActive) {
        const float gearRatio = (telemetry_.gear < 0)
            ? -spec_.reverseRatio
            : spec_.gearRatios[static_cast<std::size_t>(clampf(static_cast<float>(telemetry_.gear - 1), 0.0f, 6.0f))];
        const float engineMul = evaluateEngineTorqueFactor(telemetry_.rpmNormalized)
            * (1.0f + telemetry_.turboBoost * 0.24f)
            * (telemetry_.nitroActive ? 1.48f : 1.0f)
            * (0.65f + 0.35f * telemetry_.structuralIntegrity);
        float effThrottle = controls.throttle;
        if (!telemetry_.manualTransmission && telemetry_.gear == -1 && controls.brake > 0.1f && controls.throttle < 0.05f) {
            effThrottle = controls.brake;
        }
        driveTorqueTotal = effThrottle * spec_.peakTorqueNm * engineMul * gearRatio * spec_.finalDrive * 0.88f;
        // Engine braking when off-throttle
        if (effThrottle < 0.05f && std::abs(localVel.z) > 1.5f) {
            driveTorqueTotal -= std::copysign(1.0f, localVel.z) * 140.0f * std::abs(gearRatio);
        }
    }

    float maxSlip = 0.0f;
    float gravelCount = 0.0f;
    int groundedCount = 0;
    std::array<float, 4> wheelSuspForce{};
    std::array<GroundSample, 4> wheelGround{};
    std::array<Matrix::Vec3, 4> wheelHubWorld{};

    for (int i = 0; i < 4; ++i) {
        WheelState& w = telemetry_.wheels[i];
        wheelHubWorld[i] = pos_ + rotateByQuat(rot_, w.hubLocalOffset);
        const GroundSample gs = sampleGround(wheelHubWorld[i].x, wheelHubWorld[i].z, wheelHubWorld[i].y);
        wheelGround[i] = gs;
        w.surface = gs.surface;

        const float rayLen = spec_.suspensionRestLen + spec_.wheelRadius;
        const float distToGround = (wheelHubWorld[i].y - gs.height);
        if (distToGround <= rayLen && carUp.y > 0.20f) {
            w.grounded = true;
            ++groundedCount;
            const float compressionLen = clampf(rayLen - distToGround, 0.0f, spec_.suspensionRestLen);
            const float compNorm = compressionLen / std::max(0.05f, spec_.suspensionRestLen);
            const float compVel = (compNorm - prevCompression_[i]) / dt;
            prevCompression_[i] = compNorm;
            w.compression = compNorm;

            // Progressive spring + asymmetric damper
            const float damper = (compVel >= 0.0f) ? spec_.damperBump : spec_.damperRebound;
            const float bumpStop = (compNorm > 0.82f) ? (compNorm - 0.82f) * spec_.springStiffness * 1.8f : 0.0f;
            float fSusp = compressionLen * spec_.springStiffness + bumpStop + compVel * (spec_.suspensionRestLen * damper);
            fSusp = std::max(0.0f, fSusp);
            wheelSuspForce[i] = fSusp;

            if (compVel > 2.8f && compNorm > 0.55f) {
                telemetry_.suspensionImpact = std::max(telemetry_.suspensionImpact, clampf((compVel - 2.8f) / 7.0f, 0.0f, 1.0f));
            }
            w.worldContactPoint = {wheelHubWorld[i].x, gs.height, wheelHubWorld[i].z};
        } else {
            w.grounded = false;
            w.compression = 0.0f;
            prevCompression_[i] = 0.0f;
            wheelSuspForce[i] = 0.0f;
        }
    }

    // Anti-roll bars (front 0-1, rear 2-3)
    const float arbFront = (telemetry_.wheels[0].compression - telemetry_.wheels[1].compression) * spec_.antiRollStiffness * spec_.suspensionRestLen;
    const float arbRear  = (telemetry_.wheels[2].compression - telemetry_.wheels[3].compression) * spec_.antiRollStiffness * spec_.suspensionRestLen;
    if (telemetry_.wheels[0].grounded && telemetry_.wheels[1].grounded) {
        wheelSuspForce[0] = std::max(0.0f, wheelSuspForce[0] + arbFront);
        wheelSuspForce[1] = std::max(0.0f, wheelSuspForce[1] - arbFront);
    }
    if (telemetry_.wheels[2].grounded && telemetry_.wheels[3].grounded) {
        wheelSuspForce[2] = std::max(0.0f, wheelSuspForce[2] + arbRear);
        wheelSuspForce[3] = std::max(0.0f, wheelSuspForce[3] - arbRear);
    }

    telemetry_.absActive = false;
    telemetry_.tcsActive = false;

    for (int i = 0; i < 4; ++i) {
        WheelState& w = telemetry_.wheels[i];
        const bool isFront = (i < 2);
        const float steerRad = isFront ? frontSteerRad : 0.0f;
        w.visualSteerRad = steerRad;

        if (!w.grounded) {
            w.normalLoadN = 0.0f;
            w.slipIntensity = 0.0f;
            w.angularVelRadSec = lerpf(w.angularVelRadSec, localVel.z / spec_.wheelRadius, dt * 2.5f);
            w.spinAngleRad += w.angularVelRadSec * dt;
            continue;
        }

        const float fz = wheelSuspForce[i];
        w.normalLoadN = fz;

        const Matrix::Vec3 r = wheelHubWorld[i] - pos_;
        const Matrix::Vec3 hubVel = vel_ + Matrix::Vec3::cross(angVel_, r);

        // Wheel coordinate frame projected onto ground normal
        const float c = std::cos(steerRad);
        const float s = std::sin(steerRad);
        const Matrix::Vec3 wFwd = (carFwd * c + carRight * s);
        const Matrix::Vec3 wRight = (carRight * c - carFwd * s);

        const Matrix::Vec3 gNorm = wheelGround[i].normal;
        const Matrix::Vec3 projFwd = (wFwd - gNorm * Matrix::Vec3::dot(wFwd, gNorm)).normalized();
        const Matrix::Vec3 projRight = (wRight - gNorm * Matrix::Vec3::dot(wRight, gNorm)).normalized();

        const float vLong = Matrix::Vec3::dot(hubVel, projFwd);
        const float vLat = Matrix::Vec3::dot(hubVel, projRight);

        // Drive torque split (AWD / RWD / FWD)
        const float axleSplit = isFront ? (spec_.awdFrontTorqueSplit * 0.5f) : ((1.0f - spec_.awdFrontTorqueSplit) * 0.5f);
        float wheelDriveForce = (driveTorqueTotal * axleSplit) / spec_.wheelRadius;

        // Braking force (with ABS modulation & handbrake on rear)
        float brakeInput = controls.brake;
        if (!telemetry_.manualTransmission && telemetry_.gear == -1) {
            brakeInput = (controls.throttle > 0.05f && localVel.z < -0.5f) ? controls.throttle : 0.0f;
        }
        float brakeForce = brakeInput * spec_.maxBrakeForce * (isFront ? 0.34f : 0.16f);
        if (!isFront && controls.handbrake) {
            brakeForce += spec_.handbrakeForce * 0.5f;
        }

        const float mu = spec_.tireGrip * surfaceGripMultiplier(w.surface) * (isFront ? 1.02f : 0.98f);
        const float maxFriction = fz * mu;

        // Traction control & ABS
        if (std::abs(wheelDriveForce) > maxFriction * 1.05f && std::abs(vLong) > 2.0f) {
            wheelDriveForce = std::copysign(maxFriction * 1.02f, wheelDriveForce);
            telemetry_.tcsActive = true;
        }
        if (brakeForce > maxFriction * 1.04f && std::abs(vLong) > 4.0f && !controls.handbrake) {
            brakeForce = maxFriction * 0.96f;
            telemetry_.absActive = true;
        }

        float fLong = wheelDriveForce;
        if (std::abs(vLong) > 0.15f) {
            fLong -= std::copysign(brakeForce, vLong);
            fLong -= std::copysign(fz * surfaceRollingResistance(w.surface), vLong);
        } else if (brakeForce > 10.0f || std::abs(wheelDriveForce) < 50.0f) {
            // Static hold at very low speed
            fLong -= vLong * (spec_.massKg * 2.5f);
        }

        // Lateral Pacejka-style cornering force
        const float vAbs = std::max(0.8f, std::sqrt(vLong * vLong + vLat * vLat));
        const float slipAngle = std::atan2(vLat, std::abs(vLong) + 0.65f);
        w.slipAngleRad = slipAngle;
        const float corneringStiffness = 14.5f;
        float fLat = -std::sin(1.45f * std::atan(corneringStiffness * slipAngle / std::max(1.0f, mu * 4.5f))) * maxFriction;
        if (std::abs(vLong) < 0.8f && std::abs(vLat) < 0.8f) {
            fLat = -vLat * spec_.massKg * 2.2f;
        }
        if (!isFront && controls.handbrake) {
            fLat *= 0.36f; // Handbrake breaks rear lateral grip for crisp drifts!
        }

        // Friction circle combine
        const float totalMag = std::sqrt(fLong * fLong + fLat * fLat);
        if (totalMag > maxFriction && totalMag > 1e-4f) {
            const float scale = maxFriction / totalMag;
            fLong *= scale;
            fLat *= scale;
        }

        const float slipCombined = clampf((std::abs(slipAngle) / 0.32f) + (totalMag / std::max(1.0f, maxFriction)) * 0.45f - 0.55f, 0.0f, 1.0f);
        w.slipRatio = (vAbs > 1.0f) ? (totalMag / std::max(1.0f, maxFriction)) : 0.0f;
        w.slipIntensity = (telemetry_.speedMps > 2.2f) ? slipCombined : 0.0f;
        maxSlip = std::max(maxSlip, w.slipIntensity);
        if (w.surface == SurfaceKind::DirtGravel || w.surface == SurfaceKind::Grass) {
            gravelCount += 0.25f;
        }

        w.angularVelRadSec = vLong / spec_.wheelRadius;
        w.spinAngleRad += w.angularVelRadSec * dt;

        const Matrix::Vec3 fWorld = gNorm * fz + projFwd * fLong + projRight * fLat;
        totalForce += fWorld;
        totalTorque += Matrix::Vec3::cross(r, fWorld);
    }

    telemetry_.maxTireSlip = maxSlip;
    telemetry_.gravelMix = gravelCount;

    // Anti-flip & angular damping stabilization
    const float rollFactor = (groundedCount > 0) ? 0.55f : 0.15f;
    totalTorque -= angVel_ * (spec_.massKg * rollFactor);

    // Linear & angular integration
    vel_ += (totalForce / spec_.massKg) * dt;
    // Clamp absurd velocity spikes
    if (vel_.lengthSq() > 130.0f * 130.0f) {
        vel_ = vel_.normalized() * 130.0f;
    }
    pos_ += vel_ * dt;

    // Box inertia tensor
    const float wBox = spec_.chassisHalfExtents.x * 2.0f;
    const float hBox = spec_.chassisHalfExtents.y * 2.0f;
    const float lBox = spec_.chassisHalfExtents.z * 2.0f;
    const float ix = (spec_.massKg / 12.0f) * (hBox * hBox + lBox * lBox) * 1.15f;
    const float iy = (spec_.massKg / 12.0f) * (wBox * wBox + lBox * lBox) * 1.05f;
    const float iz = (spec_.massKg / 12.0f) * (wBox * wBox + hBox * hBox) * 1.15f;

    const Matrix::Vec3 localTorque = rotateByQuatInv(rot_, totalTorque);
    const Matrix::Vec3 localAngAccel{localTorque.x / ix, localTorque.y / iy, localTorque.z / iz};
    angVel_ += rotateByQuat(rot_, localAngAccel) * dt;

    const float angSpeed = angVel_.length();
    if (angSpeed > 1e-5f) {
        const Matrix::Quat dq = quatFromAxisAngle(angVel_, angSpeed * dt);
        rot_ = (dq * rot_).normalized();
    }

    // 1) BULLETPROOF CHASSIS GROUND + BRIDGE DECK CLAMPING (never fall through roads or terrain!)
    const std::array<Matrix::Vec3, 5> hullPts{
        Matrix::Vec3{0.0f, 0.10f, 0.0f},
        Matrix::Vec3{-spec_.chassisHalfExtents.x, 0.14f,  spec_.chassisHalfExtents.z},
        Matrix::Vec3{ spec_.chassisHalfExtents.x, 0.14f,  spec_.chassisHalfExtents.z},
        Matrix::Vec3{-spec_.chassisHalfExtents.x, 0.14f, -spec_.chassisHalfExtents.z},
        Matrix::Vec3{ spec_.chassisHalfExtents.x, 0.14f, -spec_.chassisHalfExtents.z},
    };
    for (const auto& lp : hullPts) {
        const Matrix::Vec3 wp = pos_ + rotateByQuat(rot_, lp);
        const GroundSample gs = sampleGround(wp.x, wp.z, wp.y);
        if (wp.y < gs.height + 0.03f) {
            const float pen = (gs.height + 0.03f) - wp.y;
            pos_.y += pen;
            if (vel_.y < 0.0f) {
                const float hitSpd = -vel_.y;
                vel_.y = -vel_.y * 0.18f;
                vel_.x *= 0.96f;
                vel_.z *= 0.96f;
                if (hitSpd > 5.0f && crashCooldown_ <= 0.0f) {
                    applyDamageAtLocalPoint(lp, hitSpd);
                    telemetry_.crashCounter++;
                    telemetry_.lastCrashIntensity = clampf(hitSpd / 25.0f, 0.1f, 1.0f);
                    crashCooldown_ = 0.12f;
                    if (outCrashEvents) {
                        outCrashEvents->push_back({wp, gs.normal, hitSpd, SolidObstacle::Material::Guardrail});
                    }
                }
            }
        }
    }

    // 2) BULLETPROOF SPATIAL HASH SOLID OBSTACLE COLLISION (buildings, canyon cliffs, pillars, trees)
    if (queryObstacles) {
        nearbyObstacles_.clear();
        queryObstacles(pos_.x, pos_.z, 7.0f, nearbyObstacles_);

        // 8-point perimeter + center car test in world space
        const float hx = spec_.chassisHalfExtents.x;
        const float hz = spec_.chassisHalfExtents.z;
        const std::array<Matrix::Vec3, 8> carSampleLocal{
            Matrix::Vec3{-hx, 0.45f,  hz},
            Matrix::Vec3{ 0.0f, 0.45f, hz},
            Matrix::Vec3{ hx, 0.45f,  hz},
            Matrix::Vec3{-hx, 0.45f, 0.0f},
            Matrix::Vec3{ hx, 0.45f, 0.0f},
            Matrix::Vec3{-hx, 0.45f, -hz},
            Matrix::Vec3{ 0.0f, 0.45f, -hz},
            Matrix::Vec3{ hx, 0.45f, -hz},
        };
        const float carBottomY = pos_.y + 0.12f;
        const float carTopY = pos_.y + spec_.chassisCenterOffset.y + spec_.chassisHalfExtents.y;

        for (const SolidObstacle* obs : nearbyObstacles_) {
            const float obsMinY = obs->center.y - obs->halfExtents.y;
            const float obsMaxY = obs->center.y + obs->halfExtents.y;
            if (carTopY < obsMinY || carBottomY > obsMaxY) {
                continue;
            }

            // Test each car perimeter point against OBB or Cylinder
            float maxPen = 0.0f;
            Matrix::Vec3 bestNormal{0.0f, 0.0f, 0.0f};
            Matrix::Vec3 bestContactWorld{};
            Matrix::Vec3 bestContactLocal{};

            for (const auto& lp : carSampleLocal) {
                const Matrix::Vec3 wp = pos_ + rotateByQuat(rot_, lp);
                if (obs->shape == SolidObstacle::Shape::Cylinder) {
                    const float dx = wp.x - obs->center.x;
                    const float dz = wp.z - obs->center.z;
                    const float distSq = dx * dx + dz * dz;
                    const float r = obs->halfExtents.x + 0.12f;
                    if (distSq < r * r) {
                        const float dist = std::sqrt(std::max(1e-6f, distSq));
                        const float pen = r - dist;
                        if (pen > maxPen) {
                            maxPen = pen;
                            bestNormal = {dx / dist, 0.0f, dz / dist};
                            bestContactWorld = wp;
                            bestContactLocal = lp;
                        }
                    }
                } else {
                    const float dx = wp.x - obs->center.x;
                    const float dz = wp.z - obs->center.z;
                    // Transform into obstacle local space
                    const float lx =  dx * obs->cosYaw + dz * obs->sinYaw;
                    const float lz = -dx * obs->sinYaw + dz * obs->cosYaw;
                    const float ox = obs->halfExtents.x + 0.10f;
                    const float oz = obs->halfExtents.z + 0.10f;
                    if (std::abs(lx) < ox && std::abs(lz) < oz) {
                        const float px = ox - std::abs(lx);
                        const float pz = oz - std::abs(lz);
                        float pen = 0.0f;
                        Matrix::Vec3 localN{};
                        if (px < pz) {
                            pen = px;
                            localN = {lx >= 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f};
                        } else {
                            pen = pz;
                            localN = {0.0f, 0.0f, lz >= 0.0f ? 1.0f : -1.0f};
                        }
                        if (pen > maxPen) {
                            maxPen = pen;
                            bestNormal = {
                                localN.x * obs->cosYaw - localN.z * obs->sinYaw,
                                0.0f,
                                localN.x * obs->sinYaw + localN.z * obs->cosYaw
                            };
                            bestContactWorld = wp;
                            bestContactLocal = lp;
                        }
                    }
                }
            }

            if (maxPen > 0.0f) {
                pos_ += bestNormal * maxPen;
                const Matrix::Vec3 r = bestContactWorld - pos_;
                const Matrix::Vec3 contactVel = vel_ + Matrix::Vec3::cross(angVel_, r);
                const float vn = Matrix::Vec3::dot(contactVel, bestNormal);
                if (vn < 0.0f) {
                    const float impactSpeed = -vn;
                    const float impulseMag = (1.0f + obs->restitution) * impactSpeed;
                    vel_ += bestNormal * impulseMag;
                    // Rotational crash spin
                    const Matrix::Vec3 torqueArm = Matrix::Vec3::cross(r, bestNormal * (impulseMag * 0.42f));
                    angVel_ += Matrix::Vec3{torqueArm.x * 0.4f, torqueArm.y * 0.85f, torqueArm.z * 0.4f};
                    // Tangential wall scrape friction
                    const Matrix::Vec3 tangentVel = vel_ - bestNormal * Matrix::Vec3::dot(vel_, bestNormal);
                    vel_ -= tangentVel * clampf(0.12f * dt * 60.0f, 0.0f, 0.45f);

                    if (impactSpeed > 4.2f && crashCooldown_ <= 0.0f) {
                        applyDamageAtLocalPoint(bestContactLocal, impactSpeed);
                        telemetry_.crashCounter++;
                        telemetry_.lastCrashIntensity = clampf(impactSpeed / 26.0f, 0.1f, 1.0f);
                        crashCooldown_ = 0.10f;
                        if (outCrashEvents) {
                            outCrashEvents->push_back({bestContactWorld, bestNormal, impactSpeed, obs->material});
                        }
                    }
                }
            }
        }
    }

    // 3) Dynamic Collidable Props (cones, crates, barrels)
    if (dynamicProps) {
        const float carRadius = 2.15f;
        for (auto& prop : *dynamicProps) {
            const float dx = prop.pos.x - pos_.x;
            const float dz = prop.pos.z - pos_.z;
            const float dy = prop.pos.y - pos_.y;
            if (std::abs(dy) > 2.0f) continue;
            const float minDist = carRadius + prop.radius;
            const float distSq = dx * dx + dz * dz;
            if (distSq < minDist * minDist && distSq > 1e-5f) {
                const float dist = std::sqrt(distSq);
                const Matrix::Vec3 n{dx / dist, 0.0f, dz / dist};
                prop.pos += n * (minDist - dist);
                prop.awake = true;
                const float hitSpd = std::max(3.5f, vel_.length());
                prop.vel = n * (hitSpd * 1.15f) + Matrix::Vec3{0.0f, std::min(7.5f, hitSpd * 0.35f), 0.0f};
                prop.angVel = Matrix::Vec3{n.z * 8.0f, 5.0f, -n.x * 8.0f};
                vel_ *= 0.992f;
            }
        }
    }

    telemetry_.position = pos_;
    telemetry_.rotation = rot_;
    telemetry_.velocity = vel_;
    telemetry_.angularVelocity = angVel_;
}

std::vector<BeamVehicleSpec> buildVehicleCatalog() {
    std::vector<BeamVehicleSpec> list;

    // 1. Apex GT-R V8 (Car_01)
    {
        BeamVehicleSpec s{};
        s.id = "car_01";
        s.displayName = "APEX GT-R V8";
        s.classTag = "AWD SPORT COUPE";
        s.glbFile = "Car_01.glb";
        s.interiorGlbFile = "Car_01_Interior.glb";
        s.massKg = 1420.0f;
        s.awdFrontTorqueSplit = 0.32f;
        s.peakTorqueNm = 560.0f;
        s.idleRpm = 860.0f;
        s.redlineRpm = 7600.0f;
        s.limiterRpm = 8050.0f;
        s.cylinders = 8;
        s.hasTurbo = true;
        s.tireGrip = 1.15f;
        list.push_back(std::move(s));
    }

    // 2. Veloce V10 (Car_02)
    {
        BeamVehicleSpec s{};
        s.id = "car_02";
        s.displayName = "VELOCE V10";
        s.classTag = "MID-ENGINE SUPERCAR";
        s.glbFile = "Car_02.glb";
        s.interiorGlbFile = "Car_02_Interior.glb";
        s.massKg = 1310.0f;
        s.awdFrontTorqueSplit = 0.18f;
        s.peakTorqueNm = 620.0f;
        s.idleRpm = 1050.0f;
        s.redlineRpm = 8800.0f;
        s.limiterRpm = 9250.0f;
        s.cylinders = 10;
        s.hasTurbo = false;
        s.forwardGears = 7;
        s.finalDrive = 3.92f;
        s.tireGrip = 1.22f;
        s.aeroDownforce = 3.4f;
        list.push_back(std::move(s));
    }

    // 3. Baja Rally RS (Car_03)
    {
        BeamVehicleSpec s{};
        s.id = "car_03";
        s.displayName = "BAJA RALLY RS";
        s.classTag = "ALL-TERRAIN AWD";
        s.glbFile = "Car_03.glb";
        s.interiorGlbFile = "Car_03_Interior.glb";
        s.massKg = 1280.0f;
        s.suspensionRestLen = 0.44f;
        s.springStiffness = 32000.0f;
        s.awdFrontTorqueSplit = 0.48f;
        s.peakTorqueNm = 490.0f;
        s.idleRpm = 900.0f;
        s.redlineRpm = 7500.0f;
        s.limiterRpm = 7900.0f;
        s.cylinders = 4;
        s.hasTurbo = true;
        s.forwardGears = 6;
        s.finalDrive = 4.10f;
        s.tireGrip = 1.18f;
        list.push_back(std::move(s));
    }

    // 4. Titan Muscle V8 (Car_04)
    {
        BeamVehicleSpec s{};
        s.id = "car_04";
        s.displayName = "TITAN MUSCLE V8";
        s.classTag = "RWD DRIFT MONSTER";
        s.glbFile = "Car_04.glb";
        s.interiorGlbFile = "Car_04_Interior.glb";
        s.massKg = 1610.0f;
        s.awdFrontTorqueSplit = 0.0f;
        s.peakTorqueNm = 740.0f;
        s.idleRpm = 740.0f;
        s.redlineRpm = 6800.0f;
        s.limiterRpm = 7200.0f;
        s.cylinders = 8;
        s.hasTurbo = false;
        s.finalDrive = 3.45f;
        s.tireGrip = 1.04f;
        list.push_back(std::move(s));
    }

    // 5. Apex Street I4 (Car_05)
    {
        BeamVehicleSpec s{};
        s.id = "car_05";
        s.displayName = "STREET TURBO I4";
        s.classTag = "LIGHTWEIGHT CANYON";
        s.glbFile = "Car_05.glb";
        s.interiorGlbFile = "Car_05_Interior.glb";
        s.massKg = 1140.0f;
        s.awdFrontTorqueSplit = 0.35f;
        s.peakTorqueNm = 430.0f;
        s.idleRpm = 920.0f;
        s.redlineRpm = 8100.0f;
        s.limiterRpm = 8500.0f;
        s.cylinders = 4;
        s.hasTurbo = true;
        s.finalDrive = 4.05f;
        s.tireGrip = 1.14f;
        list.push_back(std::move(s));
    }

    return list;
}

} // namespace PolygonDrive
