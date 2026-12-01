#pragma once

#include "matrix/core/clock.hpp"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace Matrix::Profiling {

struct ProfileEvent {
    std::string name;
    std::uint64_t startNs = 0;
    std::uint64_t durationNs = 0;
    std::uint64_t threadId = 0;
};

struct FrameSummary {
    double meanMs = 0.0;
    double p50Ms = 0.0;
    double p95Ms = 0.0;
    double p99Ms = 0.0;
    double maxMs = 0.0;
    std::size_t sampleCount = 0;
};

/// CPU scope profiler, frame-time histogram, and Chrome Trace JSON exporter.
class Profiler {
public:
    static Profiler& instance() noexcept;

    void setEnabled(bool enabled) noexcept { enabled_ = enabled; }
    [[nodiscard]] bool isEnabled() const noexcept { return enabled_; }

    void recordScope(std::string name, std::uint64_t startNs, std::uint64_t durationNs);
    void recordFrameMs(double frameMs);

    [[nodiscard]] FrameSummary summarizeFrames() const;
    [[nodiscard]] std::string exportChromeTraceJson() const;
    void clear();

private:
    bool enabled_ = true;
    mutable std::mutex mutex_;
    std::vector<ProfileEvent> events_;
    std::vector<double> frameHistoryMs_;
};

class ScopedZone {
public:
    explicit ScopedZone(const char* name) noexcept
        : name_(name), startNs_(Clock::nowNanoseconds()) {}
    ~ScopedZone() {
        const auto endNs = Clock::nowNanoseconds();
        if (Profiler::instance().isEnabled()) {
            Profiler::instance().recordScope(name_, startNs_, endNs >= startNs_ ? (endNs - startNs_) : 0);
        }
    }

private:
    const char* name_;
    std::uint64_t startNs_;
};

#define MATRIX_PROFILE_SCOPE(name) ::Matrix::Profiling::ScopedZone matrix_prof_zone_##__LINE__(name)

} // namespace Matrix::Profiling
