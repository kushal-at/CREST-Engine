#pragma once

#include <chrono>
#include <cstdint>

namespace Matrix {

/// Monotonic high-resolution clock for frame timing and profiling.
class Clock {
public:
    using SteadyClock = std::chrono::steady_clock;
    using TimePoint = SteadyClock::time_point;

    Clock() noexcept;

    void reset() noexcept;

    /// Returns elapsed seconds since construction/reset.
    [[nodiscard]] double elapsedSeconds() const noexcept;

    /// Returns elapsed nanoseconds since construction/reset.
    [[nodiscard]] std::uint64_t elapsedNanoseconds() const noexcept;

    /// Advances the frame clock, returning raw delta seconds since previous tick().
    [[nodiscard]] double tick() noexcept;

    [[nodiscard]] static std::uint64_t nowNanoseconds() noexcept;

private:
    TimePoint startTime_;
    TimePoint lastTickTime_;
};

struct FramePacerConfig {
    double fixedDeltaSeconds = 1.0 / 60.0;
    double maxDeltaSeconds = 0.25;
    std::uint32_t maxFixedStepsPerFrame = 8;
    std::uint32_t targetFps = 0; // 0 = uncapped
};

struct FrameStepMetrics {
    std::uint64_t frameIndex = 0;
    double rawDeltaSeconds = 0.0;
    double clampedDeltaSeconds = 0.0;
    double fixedAlpha = 0.0;
    std::uint32_t fixedStepsExecuted = 0;
    double totalElapsedSeconds = 0.0;
};

/// Manages fixed-timestep accumulation and hybrid sleep/spin frame pacing.
class FramePacer {
public:
    explicit FramePacer(FramePacerConfig config = {}) noexcept;

    void reset() noexcept;
    void setConfig(FramePacerConfig config) noexcept;
    [[nodiscard]] const FramePacerConfig& config() const noexcept { return config_; }

    /// Begins a frame, returning raw/clamped delta and resetting step count.
    void beginFrame() noexcept;

    [[nodiscard]] double rawDeltaSeconds() const noexcept { return rawDeltaSeconds_; }
    [[nodiscard]] double clampedDeltaSeconds() const noexcept { return clampedDeltaSeconds_; }

    /// Consumes one fixed-timestep slice if enough time has accumulated.
    [[nodiscard]] bool consumeFixedStep() noexcept;

    /// Finalizes frame metrics (interpolation alpha) and applies FPS cap pacing if configured.
    [[nodiscard]] FrameStepMetrics endFrameAndPace() noexcept;

private:
    FramePacerConfig config_;
    Clock clock_;
    Clock::TimePoint frameStart_;
    double accumulatorSeconds_ = 0.0;
    double rawDeltaSeconds_ = 0.0;
    double clampedDeltaSeconds_ = 0.0;
    std::uint64_t frameIndex_ = 0;
    std::uint32_t fixedStepsThisFrame_ = 0;
};

} // namespace Matrix
