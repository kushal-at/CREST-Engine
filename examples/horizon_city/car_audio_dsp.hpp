#pragma once

#include "matrix/audio/audio.hpp"

#include <atomic>
#include <cstdint>

namespace HorizonCity {

/// Lock-free telemetry snapshot updated by simulation thread and consumed at 48 kHz by audio callback.
struct CarAudioTelemetry {
    std::atomic<float> rpm{880.0f};
    std::atomic<float> idleRpm{850.0f};
    std::atomic<float> redlineRpm{7500.0f};
    std::atomic<float> throttle{0.0f};
    std::atomic<float> load{0.0f};
    std::atomic<float> speedMps{0.0f};
    std::atomic<float> turboBoost{0.0f};
    std::atomic<float> tireSlip{0.0f};
    std::atomic<float> tireLoad{1.0f};
    std::atomic<float> onTurf{0.0f};
    std::atomic<float> masterGain{0.80f};
    std::atomic<std::int32_t> gear{1};
    std::atomic<std::int32_t> cylinders{6};
    std::atomic<std::uint32_t> shiftCounter{0};
    std::atomic<std::uint32_t> bovCounter{0};
    std::atomic<std::uint32_t> popCounter{0};
    std::atomic<bool> limiterActive{false};
    std::atomic<bool> cabinInterior{false};
    std::atomic<bool> hornActive{false};
    std::atomic<bool> muted{false};
};

/// Real-time procedural multi-cylinder engine, helical transmission, turbo BOV,
/// tire scrub/screech, aerodynamic wind, and horn DSP synthesizer.
class CarAudioDSP {
public:
    CarAudioDSP() = default;

    CarAudioTelemetry telemetry{};

    /// Installs this synthesizer onto an initialized Matrix::Audio::AudioEngine.
    void attach(Matrix::Audio::AudioEngine& engine) noexcept;
    void detach(Matrix::Audio::AudioEngine& engine) noexcept;

    /// Direct DSP render callback matching AudioEngine::StereoStreamCallback.
    static void streamCallback(float* outInterleavedStereo,
                               std::uint32_t frameCount,
                               std::uint32_t sampleRate,
                               void* userData) noexcept;

private:
    void renderBlock(float* outInterleavedStereo,
                     std::uint32_t frameCount,
                     std::uint32_t sampleRate) noexcept;

    float nextNoise() noexcept;

    double crankPhase_ = 0.0;
    double whinePhase_ = 0.0;
    double turboPhase_ = 0.0;
    double screechPhaseA_ = 0.0;
    double screechPhaseB_ = 0.0;
    double hornPhaseA_ = 0.0;
    double hornPhaseB_ = 0.0;

    float smoothedRpm_ = 880.0f;
    float smoothedThrottle_ = 0.0f;
    float smoothedLoad_ = 0.0f;
    float smoothedSpeed_ = 0.0f;
    float smoothedBoost_ = 0.0f;
    float smoothedSlip_ = 0.0f;
    float smoothedTurf_ = 0.0f;
    float cabinCutoffAlpha_ = 1.0f;

    float shiftEnv_ = 0.0f;
    float bovEnv_ = 0.0f;
    float popEnv_ = 0.0f;
    float hornEnv_ = 0.0f;
    float limiterGate_ = 1.0f;
    float strokeJitter_ = 1.0f;
    std::uint32_t lastShiftSeen_ = 0;
    std::uint32_t lastBovSeen_ = 0;
    std::uint32_t lastPopSeen_ = 0;

    // 3 SVF Exhaust Formants (Sub-Boom, Mid-Pipe Growl, Collector Rasp) + Intake & Environmental Filters
    struct SvfState {
        float low = 0.0f;
        float band = 0.0f;
    };
    SvfState formSub_{};
    SvfState formMid_{};
    SvfState formRasp_{};
    SvfState intakeSvf_{};
    float exhaustLp1_ = 0.0f;
    float windLp_ = 0.0f;
    float gravelLp_ = 0.0f;
    float pinkB0_ = 0.0f;
    float pinkB1_ = 0.0f;
    float pinkB2_ = 0.0f;
    float cockpitLpL_ = 0.0f;
    float cockpitLpR_ = 0.0f;
    std::uint32_t rngState_ = 0x9E3779B9u;
};

} // namespace HorizonCity
