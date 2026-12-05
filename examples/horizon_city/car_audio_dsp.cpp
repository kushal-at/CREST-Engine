#include "car_audio_dsp.hpp"

#include <algorithm>
#include <cmath>

namespace HorizonCity {

namespace {

constexpr double kTwoPi = 6.28318530717958647692;
constexpr float kTwoPiF = 6.28318530718f;

float fastTanhApprox(float x) noexcept {
    if (x < -4.0f) return -1.0f;
    if (x > 4.0f) return 1.0f;
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

} // namespace

void CarAudioDSP::attach(Matrix::Audio::AudioEngine& engine) noexcept {
    engine.setStreamCallback(&CarAudioDSP::streamCallback, this);
}

void CarAudioDSP::detach(Matrix::Audio::AudioEngine& engine) noexcept {
    engine.setStreamCallback(nullptr, nullptr);
}

void CarAudioDSP::streamCallback(float* outInterleavedStereo,
                                 std::uint32_t frameCount,
                                 std::uint32_t sampleRate,
                                 void* userData) noexcept {
    if (userData == nullptr || outInterleavedStereo == nullptr || frameCount == 0u || sampleRate == 0u) {
        return;
    }
    static_cast<CarAudioDSP*>(userData)->renderBlock(outInterleavedStereo, frameCount, sampleRate);
}

float CarAudioDSP::nextNoise() noexcept {
    rngState_ ^= rngState_ << 13u;
    rngState_ ^= rngState_ >> 17u;
    rngState_ ^= rngState_ << 5u;
    const float unit = static_cast<float>(rngState_ & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    return unit * 2.0f - 1.0f;
}

void CarAudioDSP::renderBlock(float* outInterleavedStereo,
                              std::uint32_t frameCount,
                              std::uint32_t sampleRate) noexcept {
    if (telemetry.muted.load(std::memory_order_relaxed)) {
        return;
    }

    const float targetRpm = std::clamp(telemetry.rpm.load(std::memory_order_relaxed), 400.0f, 12000.0f);
    const float idleRpm = std::max(500.0f, telemetry.idleRpm.load(std::memory_order_relaxed));
    const float redlineRpm = std::max(idleRpm + 1000.0f, telemetry.redlineRpm.load(std::memory_order_relaxed));
    const float targetThrottle = std::clamp(telemetry.throttle.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const float targetLoad = std::clamp(telemetry.load.load(std::memory_order_relaxed), -1.0f, 1.0f);
    const float targetSpeed = std::clamp(telemetry.speedMps.load(std::memory_order_relaxed), 0.0f, 140.0f);
    const float targetBoost = std::clamp(telemetry.turboBoost.load(std::memory_order_relaxed), 0.0f, 1.5f);
    const float targetSlip = std::clamp(telemetry.tireSlip.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const float tireLoad = std::clamp(telemetry.tireLoad.load(std::memory_order_relaxed), 0.0f, 1.5f);
    const float targetTurf = std::clamp(telemetry.onTurf.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const float masterGain = std::clamp(telemetry.masterGain.load(std::memory_order_relaxed), 0.0f, 1.5f);
    const std::int32_t gear = telemetry.gear.load(std::memory_order_relaxed);
    const std::int32_t cylinders = std::clamp(telemetry.cylinders.load(std::memory_order_relaxed), 4, 12);
    const bool limiter = telemetry.limiterActive.load(std::memory_order_relaxed);
    const bool cabin = telemetry.cabinInterior.load(std::memory_order_relaxed);
    const bool horn = telemetry.hornActive.load(std::memory_order_relaxed);

    const std::uint32_t shiftNow = telemetry.shiftCounter.load(std::memory_order_relaxed);
    if (shiftNow != lastShiftSeen_) {
        lastShiftSeen_ = shiftNow;
        shiftEnv_ = 1.0f;
    }
    const std::uint32_t bovNow = telemetry.bovCounter.load(std::memory_order_relaxed);
    if (bovNow != lastBovSeen_) {
        lastBovSeen_ = bovNow;
        bovEnv_ = 1.0f;
    }
    const std::uint32_t popNow = telemetry.popCounter.load(std::memory_order_relaxed);
    if (popNow != lastPopSeen_) {
        lastPopSeen_ = popNow;
        popEnv_ = 1.0f;
    }

    const float sr = static_cast<float>(sampleRate);
    const double invSr = 1.0 / static_cast<double>(sampleRate);
    const float smoothFast = std::min(1.0f, 180.0f / sr);
    const float smoothCtrl = std::min(1.0f, 80.0f / sr);
    const float targetCabinAlpha = cabin ? std::min(1.0f, kTwoPiF * 1150.0f / sr) : 1.0f;

    // Select real crank firing schedule (normalized across 720-degree 4-stroke cycle)
    static constexpr float kFire4[4]   = {0.0f, 0.25f, 0.50f, 0.75f};
    static constexpr float kGain4[4]   = {1.00f, 0.94f, 1.03f, 0.96f};
    static constexpr float kFire6[6]   = {0.0f, 0.1667f, 0.3333f, 0.50f, 0.6667f, 0.8333f};
    static constexpr float kGain6[6]   = {1.00f, 0.93f, 1.04f, 0.95f, 1.02f, 0.91f};
    static constexpr float kFire8[8]   = {0.0f, 0.125f, 0.270f, 0.375f, 0.500f, 0.610f, 0.765f, 0.875f};
    static constexpr float kGain8[8]   = {1.08f, 0.84f, 1.14f, 0.88f, 1.04f, 0.82f, 1.12f, 0.90f};
    static constexpr float kFire10[10] = {0.0f, 0.075f, 0.200f, 0.275f, 0.400f, 0.475f, 0.600f, 0.675f, 0.800f, 0.875f};
    static constexpr float kGain10[10] = {1.05f, 0.92f, 1.02f, 0.95f, 1.08f, 0.90f, 1.03f, 0.94f, 1.06f, 0.91f};

    const float* fireSched = kFire6;
    const float* gainSched = kGain6;
    int activeCyl = 6;
    float subCenterHz = 115.0f;
    float midCenterHz = 330.0f;
    float raspCenterHz = 960.0f;
    if (cylinders <= 4) {
        fireSched = kFire4;
        gainSched = kGain4;
        activeCyl = 4;
        subCenterHz = 105.0f;
        midCenterHz = 285.0f;
        raspCenterHz = 840.0f;
    } else if (cylinders == 8) {
        fireSched = kFire8;
        gainSched = kGain8;
        activeCyl = 8;
        subCenterHz = 88.0f;
        midCenterHz = 250.0f;
        raspCenterHz = 780.0f;
    } else if (cylinders >= 10) {
        fireSched = kFire10;
        gainSched = kGain10;
        activeCyl = 10;
        subCenterHz = 126.0f;
        midCenterHz = 385.0f;
        raspCenterHz = 1120.0f;
    }

    // SVF chamber coefficients (Chamberlin SVF stabilized for 48 kHz)
    auto svfCoeff = [&](float fc) -> float {
        return std::min(0.45f, 2.0f * std::sin(3.14159265f * fc / sr));
    };
    const float fSub = svfCoeff(subCenterHz);
    const float fMid = svfCoeff(midCenterHz);
    const float fRasp = svfCoeff(raspCenterHz);
    const float qSub = 0.58f;  // warm Q~1.7
    const float qMid = 0.48f;  // punchy Q~2.1
    const float qRasp = 0.55f; // clear metallic Q~1.8

    for (std::uint32_t i = 0; i < frameCount; ++i) {
        smoothedRpm_ += (targetRpm - smoothedRpm_) * smoothFast;
        smoothedThrottle_ += (targetThrottle - smoothedThrottle_) * smoothCtrl;
        smoothedLoad_ += (targetLoad - smoothedLoad_) * smoothCtrl;
        smoothedSpeed_ += (targetSpeed - smoothedSpeed_) * smoothCtrl;
        smoothedBoost_ += (targetBoost - smoothedBoost_) * smoothCtrl;
        smoothedSlip_ += (targetSlip - smoothedSlip_) * smoothCtrl;
        smoothedTurf_ += (targetTurf - smoothedTurf_) * smoothCtrl;
        cabinCutoffAlpha_ += (targetCabinAlpha - cabinCutoffAlpha_) * smoothCtrl;

        const float rpmNorm = std::clamp((smoothedRpm_ - idleRpm) / (redlineRpm - idleRpm), 0.0f, 1.15f);

        // White + pink noise bed
        const float white = nextNoise();
        pinkB0_ = 0.997f * pinkB0_ + white * 0.029f;
        pinkB1_ = 0.985f * pinkB1_ + white * 0.032f;
        pinkB2_ = 0.950f * pinkB2_ + white * 0.048f;
        const float pink = (pinkB0_ + pinkB1_ + pinkB2_ + white * 0.08f);

        // 1. 720-degree 4-stroke crank cycle (cycles/sec = RPM / 120)
        const double crankHz = static_cast<double>(smoothedRpm_) / 120.0;
        const double prevCrank = crankPhase_;
        crankPhase_ += crankHz * invSr;
        if (crankPhase_ >= 1.0) {
            crankPhase_ -= 1.0;
            // Subtle cycle-to-cycle combustion turbulence breaks robotic synthesizer repetition
            strokeJitter_ = 0.92f + 0.16f * (0.5f + 0.5f * pink);
        }
        (void)prevCrank;

        const float cPhase = static_cast<float>(crankPhase_);
        const float pulseSharpness = 3.2f + smoothedThrottle_ * 3.0f + rpmNorm * 2.2f;
        float cylPressure = 0.0f;
        for (std::size_t c = 0; c < static_cast<std::size_t>(activeCyl); ++c) {
            float dtCyc = cPhase - fireSched[c];
            if (dtCyc < 0.0f) dtCyc += 1.0f;
            // Scaled to firing slot duration so pulse decays naturally across the power stroke
            const float u = dtCyc * static_cast<float>(activeCyl) * 0.62f;
            const float env = std::exp(-u * pulseSharpness);
            // Smooth glottal-like combustion rise/fall + warm fundamental lobe
            const float strokeWave = std::sin(std::min(u * 2.8f, 3.14159f)) * env;
            const float tail = std::cos(dtCyc * kTwoPiF * static_cast<float>(activeCyl) * 0.5f) * 0.14f;
            cylPressure += (strokeWave + tail) * gainSched[c];
        }
        cylPressure = (cylPressure / std::sqrt(static_cast<float>(activeCyl))) * strokeJitter_;

        // Add subtle crankshaft half-order rumble + intake mechanical texture
        const float crankHalf = std::sin(cPhase * kTwoPiF) * 0.12f + std::sin(cPhase * kTwoPiF * 2.0f) * 0.16f;
        const float rawCombustion = fastTanhApprox((cylPressure * 1.95f + crankHalf) * (1.10f + smoothedThrottle_ * 1.15f));

        // Rev-limiter ignition cut + gear shift torque cut
        const float targetLimiter = limiter ? ((white > -0.15f) ? 0.15f : 1.0f) : 1.0f;
        limiterGate_ += (targetLimiter - limiterGate_) * std::min(1.0f, 360.0f / sr);
        const float shiftCut = 1.0f - shiftEnv_ * 0.75f;
        const float activeCombustion = rawCombustion * limiterGate_ * shiftCut;

        // 2. Physical 3-Chamber Exhaust Formant Bank (Sub Boom + Mid Bark + Header Rasp)
        formSub_.low  += fSub * formSub_.band;
        const float subHp = activeCombustion - formSub_.low - qSub * formSub_.band;
        formSub_.band += fSub * subHp;

        formMid_.low  += fMid * formMid_.band;
        const float midHp = activeCombustion - formMid_.low - qMid * formMid_.band;
        formMid_.band += fMid * midHp;

        formRasp_.low  += fRasp * formRasp_.band;
        const float raspHp = activeCombustion - formRasp_.low - qRasp * formRasp_.band;
        formRasp_.band += fRasp * raspHp;

        // Intake plenum suction roar when throttle opens (W pressed)
        const float fIntake = svfCoeff(190.0f + smoothedThrottle_ * 190.0f + rpmNorm * 220.0f);
        const float intakeSrc = (activeCombustion * 0.65f + pink * 0.45f) * (0.12f + smoothedThrottle_ * 0.88f);
        intakeSvf_.low  += fIntake * intakeSvf_.band;
        const float inHp = intakeSrc - intakeSvf_.low - 0.70f * intakeSvf_.band;
        intakeSvf_.band += fIntake * inHp;

        // Warm 1-pole body foundation so idle & low-RPM cruise have rich chest warmth
        exhaustLp1_ += std::min(0.65f, (130.0f + smoothedRpm_ * 0.045f) * kTwoPiF / sr) * (activeCombustion - exhaustLp1_);

        const float loadMix = 0.55f + 0.45f * smoothedThrottle_;
        const float subGain  = 0.52f + 0.25f * (1.0f - rpmNorm * 0.4f);
        const float midGain  = (0.34f + 0.48f * smoothedThrottle_) * (0.45f + 0.55f * rpmNorm);
        const float raspGain = (0.12f + 0.46f * smoothedThrottle_) * std::max(0.0f, rpmNorm - 0.15f);
        float engineSig = exhaustLp1_ * 0.50f * loadMix +
                          formSub_.band * subGain +
                          formMid_.band * midGain +
                          formRasp_.band * raspGain +
                          intakeSvf_.band * (0.32f * smoothedThrottle_ * (0.3f + 0.7f * rpmNorm));

        // Shift mechanical driveline thud & overrun exhaust crackles/pops
        if (shiftEnv_ > 0.0005f) {
            const float thud = std::sin(shiftEnv_ * 15.0f) * 0.55f + formSub_.low * 0.35f;
            engineSig += thud * shiftEnv_ * 0.45f;
            shiftEnv_ *= std::exp(-24.0f / sr);
        }
        if (popEnv_ > 0.0005f) {
            const float burst = (std::abs(white) > 0.52f ? white : 0.0f) + std::sin(popEnv_ * 26.0f) * 0.42f;
            engineSig += fastTanhApprox(burst * 2.0f) * popEnv_ * 0.30f;
            popEnv_ *= std::exp(-16.0f / sr);
        }

        // 3. Subtle Transmission Whirr (only Reverse gear or faint high-RPM motorsport load — never drill buzz!)
        float gearWhineSig = 0.0f;
        if (gear < 0 || (rpmNorm > 0.58f && smoothedLoad_ > 0.15f)) {
            const float gearOrder = (gear < 0) ? 14.5f : (10.0f + static_cast<float>(gear) * 2.0f);
            const double whineHz = std::clamp(210.0 + static_cast<double>(smoothedSpeed_) * static_cast<double>(gearOrder) * 1.35,
                                              120.0, 3400.0);
            whinePhase_ += whineHz * invSr;
            if (whinePhase_ >= 1.0) whinePhase_ -= 1.0;
            const float whineWave = std::sin(static_cast<float>(whinePhase_ * kTwoPi));
            const float whineAmp = (gear < 0 ? 0.045f : 0.010f * (rpmNorm - 0.58f)) *
                                   std::clamp(smoothedSpeed_ / 14.0f, 0.0f, 1.0f);
            gearWhineSig = whineWave * whineAmp;
        }

        // 4. Turbocharger compressor spool + Blow-off valve flutter (psshh-tu-tu-tu)
        float turboSig = 0.0f;
        if (smoothedBoost_ > 0.02f || bovEnv_ > 0.001f) {
            const double spoolHz = 2200.0 + static_cast<double>(smoothedBoost_) * 3000.0;
            turboPhase_ += spoolHz * invSr;
            if (turboPhase_ >= 1.0) turboPhase_ -= 1.0;
            turboSig += std::sin(static_cast<float>(turboPhase_ * kTwoPi)) * (0.018f * smoothedBoost_);
            if (bovEnv_ > 0.001f) {
                const float flutter = 0.5f + 0.5f * std::cos((1.0f - bovEnv_) * 38.0f);
                turboSig += (intakeSvf_.band * 0.45f + pink * 0.35f) * bovEnv_ * flutter * 0.22f;
                bovEnv_ *= std::exp(-7.5f / sr);
            }
        }

        // 5. Tire scrub, drift screech, turf/gravel texture & wind rush (only howl on real lateral/burnout slip!)
        const float rollFactor = std::clamp(smoothedSpeed_ / 35.0f, 0.0f, 1.0f);
        const float slipGain = std::clamp((smoothedSlip_ - 0.30f) * 1.45f, 0.0f, 1.0f) * tireLoad * rollFactor;
        const double screechHzA = 820.0 + static_cast<double>(smoothedSlip_) * 280.0 + static_cast<double>(pink) * 95.0;
        const double screechHzB = 1340.0 + static_cast<double>(smoothedSlip_) * 340.0 + static_cast<double>(white) * 110.0;
        screechPhaseA_ += screechHzA * invSr;
        screechPhaseB_ += screechHzB * invSr;
        if (screechPhaseA_ >= 1.0) screechPhaseA_ -= 1.0;
        if (screechPhaseB_ >= 1.0) screechPhaseB_ -= 1.0;

        const float squealTone = std::sin(static_cast<float>(screechPhaseA_ * kTwoPi)) * 0.42f +
                                 std::sin(static_cast<float>(screechPhaseB_ * kTwoPi)) * 0.32f +
                                 pink * 0.35f;
        const float scrubMod = 0.55f + 0.45f * std::abs(pink);
        const float asphaltScreech = squealTone * scrubMod * slipGain * (1.0f - smoothedTurf_ * 0.85f) * 0.16f;

        gravelLp_ += 0.25f * (white - gravelLp_);
        const float gravelStones = ((std::abs(white) > 0.72f) ? white * 0.8f : gravelLp_) *
                                   rollFactor * smoothedTurf_ * (0.28f + 0.55f * slipGain) * 0.30f;

        const float roadRumble = pink * rollFactor * 0.075f;
        windLp_ += std::min(0.6f, (160.0f + smoothedSpeed_ * 14.0f) * kTwoPiF / sr) * (white - windLp_);
        const float speedWindNorm = std::clamp(smoothedSpeed_ / 65.0f, 0.0f, 1.25f);
        const float windSig = windLp_ * speedWindNorm * speedWindNorm * 0.20f;

        // 6. Dual-tone car horn
        const float targetHorn = horn ? 1.0f : 0.0f;
        hornEnv_ += (targetHorn - hornEnv_) * std::min(1.0f, 45.0f / sr);
        float hornSig = 0.0f;
        if (hornEnv_ > 0.001f) {
            hornPhaseA_ += 415.0 * invSr;
            hornPhaseB_ += 523.25 * invSr;
            if (hornPhaseA_ >= 1.0) hornPhaseA_ -= 1.0;
            if (hornPhaseB_ >= 1.0) hornPhaseB_ -= 1.0;
            const float ha = fastTanhApprox(std::sin(static_cast<float>(hornPhaseA_ * kTwoPi)) * 2.4f);
            const float hb = fastTanhApprox(std::sin(static_cast<float>(hornPhaseB_ * kTwoPi)) * 2.4f);
            hornSig = (ha + hb) * 0.14f * hornEnv_;
        }

        // Stereo exhaust & induction imaging
        const float engAmt = 0.52f * masterGain;
        float monoCore = engineSig * engAmt + gearWhineSig * masterGain + turboSig * masterGain +
                         roadRumble * masterGain + windSig * masterGain + gravelStones * masterGain;
        float sideDiff = (asphaltScreech * 0.25f + windSig * 0.18f + formRasp_.band * 0.06f + pink * 0.012f) * masterGain;
        float left = monoCore + asphaltScreech * masterGain + sideDiff + hornSig * masterGain;
        float right = monoCore + asphaltScreech * masterGain * 0.92f - sideDiff + hornSig * masterGain;

        if (cabinCutoffAlpha_ < 0.99f) {
            cockpitLpL_ += cabinCutoffAlpha_ * (left - cockpitLpL_);
            cockpitLpR_ += cabinCutoffAlpha_ * (right - cockpitLpR_);
            left = cockpitLpL_ * 0.85f + left * 0.15f;
            right = cockpitLpR_ * 0.85f + right * 0.15f;
        } else {
            cockpitLpL_ = left;
            cockpitLpR_ = right;
        }

        outInterleavedStereo[static_cast<std::size_t>(i) * 2u + 0u] += fastTanhApprox(left);
        outInterleavedStereo[static_cast<std::size_t>(i) * 2u + 1u] += fastTanhApprox(right);
    }
}

} // namespace HorizonCity
