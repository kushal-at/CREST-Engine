#pragma once

#include <cstdint>
#include <string_view>

namespace Matrix {

/// Reports a failed assertion via Logger and triggers a debug break or abort.
[[noreturn]] void reportAssertionFailure(std::string_view expression,
                                         std::string_view message,
                                         std::string_view file,
                                         std::uint32_t line) noexcept;

} // namespace Matrix

#if defined(_MSC_VER)
#define MATRIX_DEBUG_BREAK() __debugbreak()
#elif defined(__clang__) || defined(__GNUC__)
#define MATRIX_DEBUG_BREAK() __builtin_trap()
#else
#include <cstdlib>
#define MATRIX_DEBUG_BREAK() std::abort()
#endif

#if !defined(NDEBUG)
#define MATRIX_ASSERT(expr, msg)                                                                   \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            ::Matrix::reportAssertionFailure(#expr, (msg), __FILE__,                               \
                                             static_cast<std::uint32_t>(__LINE__));                \
        }                                                                                          \
    } while (false)
#else
#define MATRIX_ASSERT(expr, msg)                                                                   \
    do {                                                                                           \
        (void)sizeof(expr);                                                                        \
    } while (false)
#endif

#define MATRIX_VERIFY(expr, msg)                                                                   \
    do {                                                                                           \
        if (!(expr)) {                                                                             \
            ::Matrix::reportAssertionFailure(#expr, (msg), __FILE__,                               \
                                             static_cast<std::uint32_t>(__LINE__));                \
        }                                                                                          \
    } while (false)
