#include "matrix/core/assert.hpp"
#include "matrix/core/logger.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace Matrix {

[[noreturn]] void reportAssertionFailure(std::string_view expression,
                                         std::string_view message,
                                         std::string_view file,
                                         std::uint32_t line) noexcept {
    char buffer[1024];
    std::snprintf(buffer, sizeof(buffer),
                  "Assertion failed (%.*s): %.*s [%.*s:%u]",
                  static_cast<int>(expression.size()), expression.data(),
                  static_cast<int>(message.size()), message.data(),
                  static_cast<int>(file.size()), file.data(), line);
    Logger::log(LogLevel::Fatal, "Assert", buffer);
    Logger::flush();
    std::abort();
}

} // namespace Matrix
