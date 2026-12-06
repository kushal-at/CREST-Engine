#pragma once

#include "matrix/audio/audio.hpp"

#include <atomic>
#include <cstdint>

namespace PolygonDrive {

struct DriveAudioTelemetry {
    std::atomic<float> rpm{860.0f};
    std::atomic<float> idleRpm{860.0f};
    std::atomic<float> redlineRpm{7600.0f};
    std::atomic<float> throttle{0.0f};
    std::atomic<float> load{0.0f};
    std::atomic<float> speedMps{0.0f};
    std::atomic<float> turboBoost{0.0f};
    std::atomic<float> tireSlip{0.0f};
    std::atomic<float> gravelMix{0.0f};
    std::atomic<float> suspImpact{0.0f};
    std::atomic<float> lastCrashIntensity{0.0f};
    std::atomic<float> masterGain{0.82f};
    std::atomic<std::int32_t> gear{1};
    std::atomic<std::int32_t> cylinders{8};
    std::atomic<std::uint32_t> shiftCounter{0};
    std::atomic<std::uint32_t> bovCounter{0};
    std::atomic<std::uint32_t> popCounter{0};
    std::atomic<std::uint32_t> crashCounter{0};
    std::atomic<bool> limiterActive{false};
    std::atomic<bool> hornActive{false};
    std::atomic<bool> muted{false};
};

class DriveAudioDSP {
public:
    DriveAudioTelemetry telemetry{};

    void attach(Matrix::Audio::AudioEngine& engine) noexcept;
    void detach(Matrix::Audio::AudioEngine& engine) noexcept;

    static void streamCallback(float* outInterleavedStereo,
                               std::uint32_t frameCount,
                               std::uint32_t sampleRate,
                               void* userData) noexcept;

private:
    void renderBlock(float* outInterleavedStereo,
                     std::uint32_t frameCount,
                     std::uint32_t sampleRate) noexcept;
    float nextNoise() noexcept;

    struct Svf {
        float low = 0.0f;
        float band = 0.0f;
    };

    double crankPhase_ = 0.0;
    double whinePhase_ = 0.0;
    double turboPhase_ = 0.0;
    double screechPhaseA_ = 0.0;
    double screechPhaseB_ = 0.0;
    double hornPhaseA_ = 0.0;
    double hornPhaseB_ = 0.0;
    double thudPhase_ = 0.0;

    float smoothedRpm_ = 860.0f;
    float smoothedThrottle_ = 0.0f;
    float smoothedLoad_ = 0.0f;
    float smoothedSpeed_ = 0.0f;
    float smoothedBoost_ = 0.0f;
    float smoothedSlip_ = 0.0f;
    float smoothedGravel_ = 0.0f;

    float shiftEnv_ = 0.0f;
    float bovEnv_ = 0.0f;
    float popEnv_ = 0.0f;
    float crashEnv_ = 0.0f;
    float crashStrength_ = 0.0f;
    float thudEnv_ = 0.0f;
    float hornEnv_ = 0.0f;
    float limiterGate_ = 1.0f;
    float strokeJitter_ = 1.0f;
    int prevStrokeIdx_ = -1;

    std::uint32_t lastShift_ = 0;
    std::uint32_t lastBov_ = 0;
    std::uint32_t lastPop_ = 0;
    std::uint32_t lastCrash_ = 0;
    std::uint32_t rngState_ = 0x9E3779B9U;

    Svf formSub_{};
    Svf formMid_{};
    Svf formRasp_{};
    Svf intakeSvf_{};
    Svf crashSvf_{};
    float windLp_ = 0.0f;
    float gravelLp_ = 0.0f;
    float dcPrevInL_ = 0.0f, dcPrevOutL_ = 0.0f;
    float dcPrevInR_ = 0.0f, dcPrevOutR_ = 0.0f;
};

} // namespace PolygonDrive
