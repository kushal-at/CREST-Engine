#pragma once

#include "matrix/core/result.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct android_app;
struct AAssetManager;

namespace Matrix::Android {

using AndroidMainEntry = int (*)(int argc, char** argv);

/// Registers the active NativeActivity / GameActivity `android_app` instance,
/// binding its AAssetManager into `Matrix::AssetVFS` and storing internal data paths.
void setAndroidApp(android_app* app) noexcept;
[[nodiscard]] android_app* getAndroidApp() noexcept;

void setAssetManager(AAssetManager* manager) noexcept;
[[nodiscard]] AAssetManager* getAssetManager() noexcept;

void setInternalDataPath(const char* path);
[[nodiscard]] std::string internalDataPath();

[[nodiscard]] bool assetExists(const std::string& path);
[[nodiscard]] Result<std::vector<std::uint8_t>> readAssetBytes(
    const std::string& path,
    std::size_t maxBytes = 128u * 1024u * 1024u);

/// Runs a portable `int main(int argc, char** argv)` entry point from `android_main`.
int runAndroidMain(android_app* app, AndroidMainEntry entry);

} // namespace Matrix::Android

#if defined(__ANDROID__)
#define MATRIX_DEFINE_ANDROID_MAIN(MainFn)                                                        \
    extern "C" void android_main(struct android_app* app) {                                       \
        (void)Matrix::Android::runAndroidMain(app, &(MainFn));                                    \
    }
#else
#define MATRIX_DEFINE_ANDROID_MAIN(MainFn)
#endif
