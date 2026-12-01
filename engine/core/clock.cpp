#include "matrix/core/clock.hpp"

#include <algorithm>
#include <thread>

namespace Matrix {

Clock::Clock() noexcept
    : startTime_(SteadyClock::now()), lastTickTime_(startTime_) {}

void Clock::reset() noexcept {
    startTime_ = SteadyClock::now();
    lastTickTime_ = startTime_;
}

double Clock::elapsedSeconds() const noexcept {
    const auto now = SteadyClock::now();
    return std::chrono::duration<double>(now - startTime_).count();
}

std::uint64_t Clock::elapsedNanoseconds() const noexcept {
    const auto now = SteadyClock::now();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now - startTime_).count());
}

double Clock::tick() noexcept {
    const auto now = SteadyClock::now();
    const double delta = std::chrono::duration<double>(now - lastTickTime_).count();
    lastTickTime_ = now;
    return delta;
}

std::uint64_t Clock::nowNanoseconds() noexcept {
    const auto now = SteadyClock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

FramePacer::FramePacer(FramePacerConfig config) noexcept : config_(config) {
    reset();
}

void FramePacer::reset() noexcept {
    clock_.reset();
    frameStart_ = Clock::SteadyClock::now();
    accumulatorSeconds_ = 0.0;
    rawDeltaSeconds_ = 0.0;
    clampedDeltaSeconds_ = 0.0;
    frameIndex_ = 0;
    fixedStepsThisFrame_ = 0;
}

void FramePacer::setConfig(FramePacerConfig config) noexcept {
    config_ = config;
}

void FramePacer::beginFrame() noexcept {
    frameStart_ = Clock::SteadyClock::now();
    rawDeltaSeconds_ = std::max(0.0, clock_.tick());
    clampedDeltaSeconds_ = std::min(rawDeltaSeconds_, config_.maxDeltaSeconds);
    accumulatorSeconds_ += clampedDeltaSeconds_;
    fixedStepsThisFrame_ = 0;
}

bool FramePacer::consumeFixedStep() noexcept {
    if (config_.fixedDeltaSeconds <= 0.0) {
        return false;
    }
    if (fixedStepsThisFrame_ >= config_.maxFixedStepsPerFrame) {
        // Drop excess accumulated time on severe hitches to avoid spiral-of-death.
        accumulatorSeconds_ = std::min(accumulatorSeconds_, config_.fixedDeltaSeconds);
        return false;
    }
    if (accumulatorSeconds_ + 1e-9 >= config_.fixedDeltaSeconds) {
        accumulatorSeconds_ = std::max(0.0, accumulatorSeconds_ - config_.fixedDeltaSeconds);
        ++fixedStepsThisFrame_;
        return true;
    }
    return false;
}

FrameStepMetrics FramePacer::endFrameAndPace() noexcept {
    if (config_.targetFps > 0) {
        const auto targetDuration = std::chrono::duration<double>(1.0 / static_cast<double>(config_.targetFps));
        const auto targetEnd =
            frameStart_ + std::chrono::duration_cast<Clock::SteadyClock::duration>(targetDuration);

        // Coarse OS sleep for remainder minus 1.5 ms margin, followed by short spin-wait.
        constexpr auto kSpinMargin = std::chrono::microseconds(1500);
        auto now = Clock::SteadyClock::now();
        if (now + kSpinMargin < targetEnd) {
            std::this_thread::sleep_until(targetEnd - kSpinMargin);
        }
        while (Clock::SteadyClock::now() < targetEnd) {
            std::this_thread::yield();
        }
    }

    const double alpha = (config_.fixedDeltaSeconds > 0.0)
                             ? std::clamp(accumulatorSeconds_ / config_.fixedDeltaSeconds, 0.0, 1.0)
                             : 0.0;

    FrameStepMetrics metrics;
    metrics.frameIndex = frameIndex_++;
    metrics.rawDeltaSeconds = rawDeltaSeconds_;
    metrics.clampedDeltaSeconds = clampedDeltaSeconds_;
    metrics.fixedAlpha = alpha;
    metrics.fixedStepsExecuted = fixedStepsThisFrame_;
    metrics.totalElapsedSeconds = clock_.elapsedSeconds();
    return metrics;
}

} // namespace Matrix
