#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace Matrix {

enum class LogLevel : std::uint8_t {
    Trace = 0,
    Debug = 1,
    Info = 2,
    Warn = 3,
    Error = 4,
    Fatal = 5
};

struct LogRecord {
    LogLevel level = LogLevel::Info;
    std::uint64_t timestampNs = 0;
    std::uint64_t threadId = 0;
    std::string_view category;
    std::string_view message;
};

using LogSinkCallback = std::function<void(const LogRecord&)>;

/// Thread-safe structured logger with category filtering and pluggable sinks.
class Logger {
public:
    static void setMinLevel(LogLevel level) noexcept;
    [[nodiscard]] static LogLevel minLevel() noexcept;

    static void setConsoleEnabled(bool enabled) noexcept;

    /// Installs or clears a custom sink callback. Callback is invoked under sink dispatch;
    /// callers must avoid re-entrant logging inside the sink.
    static void setSink(LogSinkCallback callback);
    static void clearSink();

    static void log(LogLevel level, std::string_view category, std::string_view message);
    static void flush();

    [[nodiscard]] static std::string_view levelToString(LogLevel level) noexcept;
};

#define MATRIX_LOG_TRACE(cat, msg) ::Matrix::Logger::log(::Matrix::LogLevel::Trace, (cat), (msg))
#define MATRIX_LOG_DEBUG(cat, msg) ::Matrix::Logger::log(::Matrix::LogLevel::Debug, (cat), (msg))
#define MATRIX_LOG_INFO(cat, msg)  ::Matrix::Logger::log(::Matrix::LogLevel::Info, (cat), (msg))
#define MATRIX_LOG_WARN(cat, msg)  ::Matrix::Logger::log(::Matrix::LogLevel::Warn, (cat), (msg))
#define MATRIX_LOG_ERROR(cat, msg) ::Matrix::Logger::log(::Matrix::LogLevel::Error, (cat), (msg))
#define MATRIX_LOG_FATAL(cat, msg) ::Matrix::Logger::log(::Matrix::LogLevel::Fatal, (cat), (msg))

} // namespace Matrix
