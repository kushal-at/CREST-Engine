#include "matrix/core/logger.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

#if defined(__ANDROID__)
#include <android/log.h>
#endif

namespace Matrix {

namespace {

struct LoggerState {
    std::atomic<LogLevel> minLevel{LogLevel::Info};
    std::atomic<bool> consoleEnabled{true};
    std::mutex mutex;
    LogSinkCallback customSink;
};

LoggerState& loggerState() noexcept {
    static LoggerState state;
    return state;
}

std::uint64_t currentThreadIdNumeric() noexcept {
    const auto id = std::this_thread::get_id();
    return static_cast<std::uint64_t>(std::hash<std::thread::id>{}(id));
}

std::uint64_t currentTimestampNs() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

} // namespace

void Logger::setMinLevel(LogLevel level) noexcept {
    loggerState().minLevel.store(level, std::memory_order_release);
}

LogLevel Logger::minLevel() noexcept {
    return loggerState().minLevel.load(std::memory_order_acquire);
}

void Logger::setConsoleEnabled(bool enabled) noexcept {
    loggerState().consoleEnabled.store(enabled, std::memory_order_release);
}

void Logger::setSink(LogSinkCallback callback) {
    auto& state = loggerState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.customSink = std::move(callback);
}

void Logger::clearSink() {
    auto& state = loggerState();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.customSink = nullptr;
}

std::string_view Logger::levelToString(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Trace:
        return "TRACE";
    case LogLevel::Debug:
        return "DEBUG";
    case LogLevel::Info:
        return "INFO";
    case LogLevel::Warn:
        return "WARN";
    case LogLevel::Error:
        return "ERROR";
    case LogLevel::Fatal:
        return "FATAL";
    }
    return "UNKNOWN";
}

void Logger::log(LogLevel level, std::string_view category, std::string_view message) {
    auto& state = loggerState();
    if (static_cast<std::uint8_t>(level) <
        static_cast<std::uint8_t>(state.minLevel.load(std::memory_order_acquire))) {
        return;
    }

    const LogRecord record{
        level,
        currentTimestampNs(),
        currentThreadIdNumeric(),
        category,
        message,
    };

    LogSinkCallback sinkCopy;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        if (state.consoleEnabled.load(std::memory_order_acquire)) {
            const auto lvlStr = levelToString(level);
            const double sec = static_cast<double>(record.timestampNs) / 1'000'000'000.0;
            std::FILE* stream =
                (static_cast<std::uint8_t>(level) >= static_cast<std::uint8_t>(LogLevel::Error))
                    ? stderr
                    : stdout;
            std::fprintf(stream, "[%8.3f][%.*s][%.*s] %.*s\n", sec,
                         static_cast<int>(lvlStr.size()), lvlStr.data(),
                         static_cast<int>(category.size()), category.data(),
                         static_cast<int>(message.size()), message.data());
#if defined(__ANDROID__)
            int prio = ANDROID_LOG_INFO;
            switch (level) {
            case LogLevel::Trace: prio = ANDROID_LOG_VERBOSE; break;
            case LogLevel::Debug: prio = ANDROID_LOG_DEBUG; break;
            case LogLevel::Info: prio = ANDROID_LOG_INFO; break;
            case LogLevel::Warn: prio = ANDROID_LOG_WARN; break;
            case LogLevel::Error: prio = ANDROID_LOG_ERROR; break;
            case LogLevel::Fatal: prio = ANDROID_LOG_FATAL; break;
            }
            const std::string tag = category.empty() ? std::string("CREST") : ("CREST." + std::string(category));
            __android_log_print(prio, tag.c_str(), "%.*s",
                                static_cast<int>(message.size()), message.data());
#endif
        }
        sinkCopy = state.customSink;
    }

    if (sinkCopy) {
        sinkCopy(record);
    }
}

void Logger::flush() {
    auto& state = loggerState();
    std::lock_guard<std::mutex> lock(state.mutex);
    std::fflush(stdout);
    std::fflush(stderr);
}

} // namespace Matrix
