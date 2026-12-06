#include "drive_audio.hpp"

#include <algorithm>
#include <cmath>

namespace PolygonDrive {
namespace {

constexpr double kTwoPi = 6.28318530717958647692;

float clampf(float v, float lo, float hi) noexcept {
    return std::max(lo, std::min(hi, v));
}

float lerpf(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

float stepSvf(float in, float cutoffHz, float q, float sampleRate, float& low, float& band) noexcept {
    const float f = clampf(2.0f * std::sin(3.14159265f * cutoffHz / sampleRate), 0.001f, 0.85f);
    const float high = in - low - q * band;
    band += f * high;
    low += f * band;
    return band;
}

} // namespace

void DriveAudioDSP::attach(Matrix::Audio::AudioEngine& engine) noexcept {
    engine.setStreamCallback(&DriveAudioDSP::streamCallback, this);
}

void DriveAudioDSP::detach(Matrix::Audio::AudioEngine& engine) noexcept {
    engine.setStreamCallback(nullptr, nullptr);
}

void DriveAudioDSP::streamCallback(float* outInterleavedStereo,
                                   std::uint32_t frameCount,
                                   std::uint32_t sampleRate,
                                   void* userData) noexcept {
    auto* self = static_cast<DriveAudioDSP*>(userData);
    if (!self || !outInterleavedStereo || frameCount == 0 || sampleRate == 0) {
        return;
    }
    self->renderBlock(outInterleavedStereo, frameCount, sampleRate);
}

float DriveAudioDSP::nextNoise() noexcept {
    rngState_ ^= rngState_ << 13;
    rngState_ ^= rngState_ >> 17;
    rngState_ ^= rngState_ << 5;
    return (static_cast<float>(rngState_ & 0x00FFFFFFU) / 8388608.0f) - 1.0f;
}

void DriveAudioDSP::renderBlock(float* out, std::uint32_t frameCount, std::uint32_t sampleRate) noexcept {
    const bool muted = telemetry.muted.load(std::memory_order_relaxed);
    if (muted) {
        std::fill(out, out + frameCount * 2, 0.0f);
        return;
    }

    const float targetRpm = telemetry.rpm.load(std::memory_order_relaxed);
    const float idleRpm = std::max(500.0f, telemetry.idleRpm.load(std::memory_order_relaxed));
    const float redlineRpm = std::max(4000.0f, telemetry.redlineRpm.load(std::memory_order_relaxed));
    const float targetThrottle = telemetry.throttle.load(std::memory_order_relaxed);
    const float targetLoad = telemetry.load.load(std::memory_order_relaxed);
    const float targetSpeed = telemetry.speedMps.load(std::memory_order_relaxed);
    const float targetBoost = telemetry.turboBoost.load(std::memory_order_relaxed);
    const float targetSlip = telemetry.tireSlip.load(std::memory_order_relaxed);
    const float targetGravel = telemetry.gravelMix.load(std::memory_order_relaxed);
    const float suspImpact = telemetry.suspImpact.load(std::memory_order_relaxed);
    const float masterGain = telemetry.masterGain.load(std::memory_order_relaxed);
    const std::int32_t gear = telemetry.gear.load(std::memory_order_relaxed);
    const std::int32_t cyl = std::max(4, telemetry.cylinders.load(std::memory_order_relaxed));
    const bool limiter = telemetry.limiterActive.load(std::memory_order_relaxed);
    const bool horn = telemetry.hornActive.load(std::memory_order_relaxed);

    const std::uint32_t sCnt = telemetry.shiftCounter.load(std::memory_order_relaxed);
    if (sCnt != lastShift_) {
        lastShift_ = sCnt;
        shiftEnv_ = 1.0f;
    }
    const std::uint32_t bCnt = telemetry.bovCounter.load(std::memory_order_relaxed);
    if (bCnt != lastBov_) {
        lastBov_ = bCnt;
        bovEnv_ = 1.0f;
    }
    const std::uint32_t pCnt = telemetry.popCounter.load(std::memory_order_relaxed);
    if (pCnt != lastPop_) {
        lastPop_ = pCnt;
        popEnv_ = 1.0f;
    }
    const std::uint32_t cCnt = telemetry.crashCounter.load(std::memory_order_relaxed);
    if (cCnt != lastCrash_) {
        lastCrash_ = cCnt;
        crashEnv_ = 1.0f;
        crashStrength_ = clampf(telemetry.lastCrashIntensity.load(std::memory_order_relaxed), 0.2f, 1.0f);
        thudEnv_ = std::max(thudEnv_, crashStrength_);
    }
    if (suspImpact > 0.25f) {
        thudEnv_ = std::max(thudEnv_, suspImpact * 0.7f);
    }

    const float sr = static_cast<float>(sampleRate);
    const float invSr = 1.0f / sr;
    const float smoothAlpha = clampf(140.0f * invSr, 0.001f, 0.25f);

    for (std::uint32_t i = 0; i < frameCount; ++i) {
        smoothedRpm_ = lerpf(smoothedRpm_, targetRpm, smoothAlpha);
        smoothedThrottle_ = lerpf(smoothedThrottle_, targetThrottle, smoothAlpha);
        smoothedLoad_ = lerpf(smoothedLoad_, targetLoad, smoothAlpha);
        smoothedSpeed_ = lerpf(smoothedSpeed_, targetSpeed, smoothAlpha);
        smoothedBoost_ = lerpf(smoothedBoost_, targetBoost, smoothAlpha);
        smoothedSlip_ = lerpf(smoothedSlip_, targetSlip, smoothAlpha * 0.8f);
        smoothedGravel_ = lerpf(smoothedGravel_, targetGravel, smoothAlpha);

        const float rpmNorm = clampf((smoothedRpm_ - idleRpm) / (redlineRpm - idleRpm), 0.0f, 1.15f);
        const float firingHz = (smoothedRpm_ / 60.0f) * (static_cast<float>(cyl) * 0.5f);
        crankPhase_ += static_cast<double>(firingHz) * invSr;
        if (crankPhase_ >= 1.0) {
            crankPhase_ -= std::floor(crankPhase_);
        }

        // Per-cylinder firing variation for organic V8/V10/I4 texture
        const int strokeIdx = static_cast<int>(crankPhase_ * static_cast<double>(cyl)) % cyl;
        if (strokeIdx != prevStrokeIdx_) {
            prevStrokeIdx_ = strokeIdx;
            const float v8Lump = (cyl == 8) ? (((strokeIdx & 1) == 0) ? 1.12f : 0.89f) : 1.0f;
            strokeJitter_ = v8Lump * (0.94f + 0.12f * (nextNoise() * 0.5f + 0.5f));
        }

        // Rev limiter fuel cut at 26 Hz
        if (limiter) {
            const float cutWave = std::sin(static_cast<float>(crankPhase_) * 12.0f);
            limiterGate_ = (cutWave > -0.15f) ? 1.0f : 0.12f;
        } else {
            limiterGate_ = lerpf(limiterGate_, 1.0f, 0.05f);
        }

        const float p = static_cast<float>(crankPhase_ * kTwoPi);
        // Asymmetric pulse + sub-octave crankshaft fundamental + mechanical overtones
        const float subOctave = std::sin(p * 0.5f) * (cyl == 8 ? 0.52f : 0.34f);
        const float firePulse = std::tanh((std::sin(p) + 0.55f * std::sin(p * 2.0f + 0.4f) + 0.28f * std::sin(p * 3.0f)) *
                                          (1.35f + smoothedLoad_ * 1.45f)) *
                                strokeJitter_;
        const float rawCombustion = (subOctave + firePulse) * limiterGate_;

        // 3 Resonant Exhaust Formants
        const float subBand = stepSvf(rawCombustion, 78.0f + rpmNorm * 45.0f, 0.55f, sr, formSub_.low, formSub_.band);
        const float midBand = stepSvf(rawCombustion, 235.0f + rpmNorm * 240.0f, 0.48f, sr, formMid_.low, formMid_.band);
        const float raspBand = stepSvf(rawCombustion + nextNoise() * 0.08f, 680.0f + rpmNorm * 950.0f, 0.62f, sr, formRasp_.low, formRasp_.band);

        // Intake induction roar (scales directly with throttle)
        const float intakeNoise = nextNoise() * (0.14f + 0.45f * smoothedThrottle_);
        const float intakeTone = stepSvf(rawCombustion * 0.4f + intakeNoise, 420.0f + smoothedThrottle_ * 1100.0f, 0.55f, sr, intakeSvf_.low, intakeSvf_.band);

        float engineSig = subBand * 0.65f + midBand * (0.55f + 0.35f * smoothedLoad_) +
                          raspBand * (0.20f + 0.42f * rpmNorm) +
                          intakeTone * (0.22f + 0.36f * smoothedThrottle_);

        // Gear shift thump & ignition cut
        if (shiftEnv_ > 0.001f) {
            engineSig *= (1.0f - shiftEnv_ * 0.52f);
            shiftEnv_ *= std::exp(-18.0f * invSr);
        }

        // Exhaust overrun pops/crackles
        float popSig = 0.0f;
        if (popEnv_ > 0.002f) {
            popSig = std::tanh(nextNoise() * 2.6f) * popEnv_ * 0.62f;
            popEnv_ *= std::exp(-16.0f * invSr);
        }

        // Turbo spool whine + BOV psshhh
        float turboSig = 0.0f;
        if (smoothedBoost_ > 0.02f) {
            turboPhase_ += static_cast<double>(1800.0f + smoothedBoost_ * 4200.0f) * invSr;
            if (turboPhase_ >= 1.0) turboPhase_ -= std::floor(turboPhase_);
            turboSig = std::sin(static_cast<float>(turboPhase_ * kTwoPi)) * smoothedBoost_ * 0.065f;
        }
        if (bovEnv_ > 0.002f) {
            const float flutter = 0.65f + 0.35f * std::sin(bovEnv_ * 52.0f);
            turboSig += nextNoise() * bovEnv_ * flutter * 0.24f;
            bovEnv_ *= std::exp(-8.5f * invSr);
        }

        // Transmission helical gear whine
        const float gearMul = (gear < 0) ? 1.55f : (1.15f - clampf(static_cast<float>(gear) * 0.08f, 0.0f, 0.5f));
        whinePhase_ += static_cast<double>(160.0f + smoothedSpeed_ * 34.0f * gearMul) * invSr;
        if (whinePhase_ >= 1.0) whinePhase_ -= std::floor(whinePhase_);
        const float whineSig = std::sin(static_cast<float>(whinePhase_ * kTwoPi)) * clampf(smoothedSpeed_ / 55.0f, 0.0f, 1.0f) * 0.045f;

        // Tire screech + gravel/grass rumble + wind rush
        float tireSig = 0.0f;
        if (smoothedSlip_ > 0.04f) {
            const float squealAmt = smoothedSlip_ * (1.0f - clampf(smoothedGravel_, 0.0f, 0.85f));
            screechPhaseA_ += static_cast<double>(920.0f + smoothedSlip_ * 320.0f) * invSr;
            screechPhaseB_ += static_cast<double>(1285.0f + smoothedSlip_ * 260.0f) * invSr;
            if (screechPhaseA_ >= 1.0) screechPhaseA_ -= std::floor(screechPhaseA_);
            if (screechPhaseB_ >= 1.0) screechPhaseB_ -= std::floor(screechPhaseB_);
            const float squeal = (std::sin(static_cast<float>(screechPhaseA_ * kTwoPi)) * 0.6f +
                                  std::sin(static_cast<float>(screechPhaseB_ * kTwoPi)) * 0.4f +
                                  nextNoise() * 0.25f) *
                                 squealAmt * 0.22f;
            tireSig += squeal;
        }
        if (smoothedGravel_ > 0.02f && smoothedSpeed_ > 1.5f) {
            gravelLp_ = lerpf(gravelLp_, nextNoise(), 0.08f);
            tireSig += gravelLp_ * smoothedGravel_ * clampf(smoothedSpeed_ / 25.0f, 0.0f, 1.0f) * 0.34f;
        }

        windLp_ = lerpf(windLp_, nextNoise(), 0.045f);
        const float windSig = windLp_ * clampf((smoothedSpeed_ - 12.0f) / 65.0f, 0.0f, 1.0f) * 0.16f;

        // Metallic crash crunch + suspension landing thud
        float impactSig = 0.0f;
        if (crashEnv_ > 0.002f) {
            const float metallic = stepSvf(nextNoise() * 1.8f, 920.0f, 0.32f, sr, crashSvf_.low, crashSvf_.band);
            impactSig += (metallic * 0.85f + nextNoise() * 0.5f) * crashEnv_ * crashStrength_ * 0.85f;
            crashEnv_ *= std::exp(-9.0f * invSr);
        }
        if (thudEnv_ > 0.002f) {
            thudPhase_ += 62.0 * invSr;
            if (thudPhase_ >= 1.0) thudPhase_ -= std::floor(thudPhase_);
            impactSig += std::sin(static_cast<float>(thudPhase_ * kTwoPi)) * thudEnv_ * 0.60f;
            thudEnv_ *= std::exp(-14.0f * invSr);
        }

        // Dual-tone horn
        hornEnv_ = lerpf(hornEnv_, horn ? 1.0f : 0.0f, 0.02f);
        float hornSig = 0.0f;
        if (hornEnv_ > 0.005f) {
            hornPhaseA_ += 415.0 * invSr;
            hornPhaseB_ += 523.25 * invSr;
            if (hornPhaseA_ >= 1.0) hornPhaseA_ -= std::floor(hornPhaseA_);
            if (hornPhaseB_ >= 1.0) hornPhaseB_ -= std::floor(hornPhaseB_);
            hornSig = std::tanh((std::sin(static_cast<float>(hornPhaseA_ * kTwoPi)) +
                                 std::sin(static_cast<float>(hornPhaseB_ * kTwoPi))) * 1.4f) *
                      hornEnv_ * 0.20f;
        }

        const float mono = (engineSig * 0.56f + popSig + turboSig + whineSig + tireSig + windSig + impactSig + hornSig) * masterGain;
        // Subtle stereo width on road/tire/wind
        const float leftRaw = std::tanh(mono + tireSig * 0.12f - windSig * 0.08f);
        const float rightRaw = std::tanh(mono - tireSig * 0.12f + windSig * 0.08f);

        // DC blocker
        const float outL = leftRaw - dcPrevInL_ + 0.996f * dcPrevOutL_;
        dcPrevInL_ = leftRaw;
        dcPrevOutL_ = outL;
        const float outR = rightRaw - dcPrevInR_ + 0.996f * dcPrevOutR_;
        dcPrevInR_ = rightRaw;
        dcPrevOutR_ = outR;

        out[i * 2 + 0] = clampf(outL, -0.96f, 0.96f);
        out[i * 2 + 1] = clampf(outR, -0.96f, 0.96f);
    }
}

} // namespace PolygonDrive
