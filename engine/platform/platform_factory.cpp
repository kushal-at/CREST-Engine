#include "platform_headless.hpp"

namespace Matrix {

#if defined(_WIN32) || defined(__ANDROID__)
Result<std::unique_ptr<IPlatform>> createNativePlatform();
#endif

Result<std::unique_ptr<IPlatform>> createPlatform(bool headless) {
    if (headless) {
        return Result<std::unique_ptr<IPlatform>>::ok(std::make_unique<HeadlessPlatform>());
    }
#if defined(_WIN32) || defined(__ANDROID__)
    return createNativePlatform();
#else
    return Result<std::unique_ptr<IPlatform>>::err(
        ErrorCode::NotSupported,
        "Native windowing backend for this OS is scheduled for the next platform target; use headless mode.");
#endif
}

} // namespace Matrix
