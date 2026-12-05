#include "matrix/profiling/profiler.hpp"

#include <algorithm>
#include <functional>
#include <numeric>
#include <sstream>
#include <thread>

namespace Matrix::Profiling {

Profiler& Profiler::instance() noexcept {
    static Profiler p;
    return p;
}

void Profiler::recordScope(std::string name, std::uint64_t startNs, std::uint64_t durationNs) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (events_.size() >= 16384u) {
        events_.erase(events_.begin(), events_.begin() + 4096);
    }
    const auto tid = static_cast<std::uint64_t>(std::hash<std::thread::id>{}(std::this_thread::get_id()));
    events_.push_back(ProfileEvent{std::move(name), startNs, durationNs, tid});
}

void Profiler::recordFrameMs(double frameMs) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (frameHistoryMs_.size() >= 4096u) {
        frameHistoryMs_.erase(frameHistoryMs_.begin());
    }
    frameHistoryMs_.push_back(frameMs);
}

FrameSummary Profiler::summarizeFrames() const {
    std::vector<double> copy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        copy = frameHistoryMs_;
    }
    FrameSummary s;
    if (copy.empty()) {
        return s;
    }
    std::sort(copy.begin(), copy.end());
    s.sampleCount = copy.size();
    s.meanMs = std::accumulate(copy.begin(), copy.end(), 0.0) / static_cast<double>(copy.size());
    auto pct = [&](double p) -> double {
        const std::size_t idx = static_cast<std::size_t>(
            std::min<double>(static_cast<double>(copy.size() - 1), p * static_cast<double>(copy.size() - 1)));
        return copy[idx];
    };
    s.p50Ms = pct(0.50);
    s.p95Ms = pct(0.95);
    s.p99Ms = pct(0.99);
    s.maxMs = copy.back();
    return s;
}

std::string Profiler::exportChromeTraceJson() const {
    std::vector<ProfileEvent> copy;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        copy = events_;
    }
    std::ostringstream os;
    auto escapeJson = [](const std::string& in) -> std::string {
        std::string out;
        out.reserve(in.size() + 4);
        for (char rawCh : in) {
            const auto uc = static_cast<unsigned char>(rawCh);
            switch (uc) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (uc < 0x20) {
                    char buf[7];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(uc));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(uc));
                }
                break;
            }
        }
        return out;
    };

    os << "{\"traceEvents\":[";
    for (std::size_t i = 0; i < copy.size(); ++i) {
        const auto& e = copy[i];
        if (i > 0) os << ",";
        os << "{\"name\":\"" << escapeJson(e.name) << "\",\"ph\":\"X\",\"ts\":" << (e.startNs / 1000ULL)
           << ",\"dur\":" << (e.durationNs / 1000ULL) << ",\"pid\":1,\"tid\":" << e.threadId << "}";
    }
    os << "]}";
    return os.str();
}

void Profiler::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    events_.clear();
    frameHistoryMs_.clear();
}

} // namespace Matrix::Profiling
