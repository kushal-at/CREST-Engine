#include "matrix/platform/android_bridge.hpp"
#include "matrix/core/asset_pack.hpp"
#include "matrix/core/logger.hpp"

#include <atomic>
#include <cstring>
#include <mutex>

#if defined(__ANDROID__)
#include <android/asset_manager.h>
#include <android_native_app_glue.h>
#endif

namespace Matrix::Android {

namespace {

std::atomic<android_app*> gAndroidApp{nullptr};
std::atomic<AAssetManager*> gAssetManager{nullptr};
std::mutex gPathMutex;
std::string gInternalDataPath;

std::string normalizeAndroidAssetPath(const std::string& rawPath) {
    std::string normalized = AssetPack::normalizePath(rawPath);
    while (normalized.rfind("./", 0) == 0) {
        normalized.erase(0, 2);
    }
    while (!normalized.empty() && normalized.front() == '/') {
        normalized.erase(normalized.begin());
    }
    return normalized;
}

} // namespace

void setAndroidApp(android_app* app) noexcept {
    gAndroidApp.store(app, std::memory_order_release);
#if defined(__ANDROID__)
    if (app != nullptr && app->activity != nullptr) {
        if (app->activity->assetManager != nullptr) {
            setAssetManager(app->activity->assetManager);
        }
        if (app->activity->internalDataPath != nullptr) {
            setInternalDataPath(app->activity->internalDataPath);
        }
    }
#else
    (void)app;
#endif
}

android_app* getAndroidApp() noexcept {
    return gAndroidApp.load(std::memory_order_acquire);
}

void setAssetManager(AAssetManager* manager) noexcept {
    gAssetManager.store(manager, std::memory_order_release);
    if (manager != nullptr) {
        AssetVFS::setFallbackHooks(&assetExists, &readAssetBytes);
    } else {
        AssetVFS::setFallbackHooks(nullptr, nullptr);
    }
}

AAssetManager* getAssetManager() noexcept {
    return gAssetManager.load(std::memory_order_acquire);
}

void setInternalDataPath(const char* path) {
    std::lock_guard<std::mutex> lock(gPathMutex);
    gInternalDataPath = (path != nullptr) ? path : "";
}

std::string internalDataPath() {
    std::lock_guard<std::mutex> lock(gPathMutex);
    return gInternalDataPath;
}

bool assetExists(const std::string& path) {
#if defined(__ANDROID__)
    AAssetManager* mgr = gAssetManager.load(std::memory_order_acquire);
    if (mgr == nullptr) {
        return false;
    }
    const std::string rel = normalizeAndroidAssetPath(path);
    if (rel.empty()) {
        return false;
    }
    AAsset* asset = AAssetManager_open(mgr, rel.c_str(), AASSET_MODE_UNKNOWN);
    if (asset != nullptr) {
        AAsset_close(asset);
        return true;
    }
    return false;
#else
    (void)normalizeAndroidAssetPath(path);
    return false;
#endif
}

Result<std::vector<std::uint8_t>> readAssetBytes(const std::string& path, std::size_t maxBytes) {
#if defined(__ANDROID__)
    AAssetManager* mgr = gAssetManager.load(std::memory_order_acquire);
    if (mgr == nullptr) {
        return Result<std::vector<std::uint8_t>>::err(ErrorCode::InvalidState,
                                                     "Android AAssetManager is not registered");
    }
    const std::string rel = normalizeAndroidAssetPath(path);
    if (rel.empty()) {
        return Result<std::vector<std::uint8_t>>::err(ErrorCode::InvalidArgument,
                                                     "Empty Android asset path");
    }
    AAsset* asset = AAssetManager_open(mgr, rel.c_str(), AASSET_MODE_BUFFER);
    if (asset == nullptr) {
        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure,
                                                     "Android asset not found: " + rel);
    }
    const off64_t len64 = AAsset_getLength64(asset);
    if (len64 <= 0 || static_cast<std::size_t>(len64) > maxBytes) {
        AAsset_close(asset);
        return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure,
                                                     "Android asset empty or exceeds size limit: " + rel);
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(len64));
    std::size_t totalRead = 0;
    while (totalRead < data.size()) {
        const int r = AAsset_read(asset, data.data() + totalRead, data.size() - totalRead);
        if (r <= 0) {
            AAsset_close(asset);
            return Result<std::vector<std::uint8_t>>::err(ErrorCode::IoFailure,
                                                         "Failed reading Android asset: " + rel);
        }
        totalRead += static_cast<std::size_t>(r);
    }
    AAsset_close(asset);
    return Result<std::vector<std::uint8_t>>::ok(std::move(data));
#else
    (void)path;
    (void)maxBytes;
    return Result<std::vector<std::uint8_t>>::err(ErrorCode::NotSupported,
                                                 "Android AAssetManager is unavailable on this platform");
#endif
}

int runAndroidMain(android_app* app, AndroidMainEntry entry) {
    setAndroidApp(app);
    if (entry == nullptr) {
        MATRIX_LOG_ERROR("Android", "Null Android entry function");
        return 1;
    }
    char progName[] = "crest_android";
    char* argv[] = {progName, nullptr};
    const int exitCode = entry(1, argv);
#if defined(__ANDROID__)
    if (app != nullptr && app->activity != nullptr && !app->destroyRequested) {
        ANativeActivity_finish(app->activity);
    }
#endif
    return exitCode;
}

} // namespace Matrix::Android
