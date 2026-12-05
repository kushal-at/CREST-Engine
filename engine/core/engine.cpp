#include "matrix/core/engine.hpp"
#include "matrix/core/version.hpp"

#include <chrono>
#include <cstdio>
#include <thread>

namespace Matrix {

Engine::~Engine() {
    shutdown();
}

Result<void> Engine::initialize(const EngineConfig& config, IApplication* app) {
    if (initialized_) {
        return Result<void>::err(ErrorCode::InvalidState, "Engine is already initialized");
    }
    if (config.pacing.fixedDeltaSeconds <= 0.0) {
        return Result<void>::err(ErrorCode::InvalidArgument,
                                 "fixedDeltaSeconds must be strictly positive");
    }

    config_ = config;
    app_ = app;
    shutdownRequested_.store(false, std::memory_order_release);
    suspended_ = false;
#if defined(__ANDROID__)
    hasSurface_ = false;
#else
    hasSurface_ = true;
#endif
    totalFrames_ = 0;
    totalFixedSteps_ = 0;
    lastRawDeltaSeconds_ = 0.0;
    lastFixedAlpha_ = 0.0;
    totalElapsedSeconds_ = 0.0;

    Logger::setMinLevel(config_.logLevel);
    Logger::setConsoleEnabled(config_.logToConsole);

    {
        char msg[256];
        std::snprintf(msg, sizeof(msg), "Initializing %s Engine v%s [%s Core & 2D/3D] (%s, headless=%s)",
                      kEngineName, kEngineVersionString, kMatrixRuntimeName,
                      config_.appName.c_str(),
                      config_.headless ? "true" : "false");
        MATRIX_LOG_INFO("Engine", msg);
    }

    auto platformResult = createPlatform(config_.headless);
    if (!platformResult) {
        return Result<void>::err(platformResult.error());
    }
    platform_ = std::move(platformResult).value();

    if (!config_.headless) {
        WindowDesc winDesc = config_.window;
        if (winDesc.title.empty()) {
            winDesc.title = config_.appName;
        }
        auto windowResult = platform_->createWindow(winDesc);
        if (!windowResult) {
            platform_.reset();
            return Result<void>::err(windowResult.error());
        }
        window_ = std::move(windowResult).value();

        char winMsg[256];
        std::snprintf(winMsg, sizeof(winMsg), "Created native window (%ux%u, dpiScale=%.2f, backend=%s)",
                      window_->width(), window_->height(), static_cast<double>(window_->dpiScale()),
                      platform_->backendName());
        MATRIX_LOG_INFO("Platform", winMsg);
    } else {
        MATRIX_LOG_INFO("Platform", "Running in headless mode (no OS window)");
    }

    if (window_ && !config_.headless) {
#if defined(__ANDROID__)
        hasSurface_ = (window_->nativeHandle() != nullptr);
#else
        hasSurface_ = true;
#endif
    }

    input_.reset();
    eventChannel_.clear();
    frameEvents_.clear();
    pacer_.setConfig(config_.pacing);
    pacer_.reset();
    initialized_ = true;

    if (app_ != nullptr) {
        auto appRes = app_->onInitialize(*this);
        if (!appRes) {
            MATRIX_LOG_ERROR("Engine", appRes.error().message);
            shutdown();
            return appRes;
        }
        appInitialized_ = true;
    }

    MATRIX_LOG_INFO("Engine", "Initialization complete");
    return Result<void>::ok();
}

Result<bool> Engine::step() {
    if (!initialized_) {
        return Result<bool>::err(ErrorCode::InvalidState, "Engine is not initialized");
    }

    if (shutdownRequested_.load(std::memory_order_acquire)) {
        return Result<bool>::ok(false);
    }
    if (config_.maxFrames > 0 && totalFrames_ >= config_.maxFrames) {
        return Result<bool>::ok(false);
    }
    if (window_ && window_->shouldClose()) {
        return Result<bool>::ok(false);
    }

    pacer_.beginFrame();
    input_.beginFrame();

    frameEvents_.clear();
    if (platform_) {
        platform_->pollEvents(frameEvents_);
    }

    for (const auto& ev : frameEvents_) {
        input_.processEvent(ev);
        eventChannel_.enqueue(ev);

        if (ev.type == PlatformEventType::WindowCloseRequested) {
            shutdownRequested_.store(true, std::memory_order_release);
        } else if (ev.type == PlatformEventType::AppSuspended) {
            suspended_ = true;
            if (app_ != nullptr) {
                app_->onAppPause(*this);
            }
        } else if (ev.type == PlatformEventType::AppResumed) {
            suspended_ = false;
            pacer_.reset();
            if (app_ != nullptr) {
                app_->onAppResume(*this);
            }
        } else if (ev.type == PlatformEventType::SurfaceCreated) {
            hasSurface_ = true;
            if (app_ != nullptr) {
                app_->onSurfaceCreated(*this, ev.data.surface.nativeWindow,
                                       ev.data.surface.width, ev.data.surface.height);
            }
        } else if (ev.type == PlatformEventType::SurfaceDestroyed) {
            hasSurface_ = false;
            if (app_ != nullptr) {
                app_->onSurfaceDestroyed(*this);
            }
        }
        if (app_ != nullptr) {
            app_->onEvent(*this, ev);
        }
    }
    eventChannel_.dispatchAll();

    if (suspended_) {
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
        const bool keepRunningPaused = !shutdownRequested_.load(std::memory_order_acquire) &&
                                       !(window_ && window_->shouldClose());
        return Result<bool>::ok(keepRunningPaused);
    }

    while (pacer_.consumeFixedStep()) {
        if (app_ != nullptr) {
            app_->onFixedUpdate(*this, config_.pacing.fixedDeltaSeconds);
        }
        ++totalFixedSteps_;
    }

    const double clampedDt = pacer_.clampedDeltaSeconds();
    if (app_ != nullptr) {
        app_->onUpdate(*this, clampedDt);
    }

    const FrameStepMetrics metrics = pacer_.endFrameAndPace();
    if (app_ != nullptr && hasSurface_) {
        app_->onRender(*this, metrics.fixedAlpha);
    }

    ++totalFrames_;
    lastRawDeltaSeconds_ = metrics.rawDeltaSeconds;
    lastFixedAlpha_ = metrics.fixedAlpha;
    totalElapsedSeconds_ = metrics.totalElapsedSeconds;

    const bool keepRunning = !shutdownRequested_.load(std::memory_order_acquire) &&
                             !(window_ && window_->shouldClose()) &&
                             !(config_.maxFrames > 0 && totalFrames_ >= config_.maxFrames);
    return Result<bool>::ok(keepRunning);
}

Result<void> Engine::run() {
    if (!initialized_) {
        return Result<void>::err(ErrorCode::InvalidState, "Engine is not initialized");
    }

    while (true) {
        auto stepRes = step();
        if (!stepRes) {
            return Result<void>::err(stepRes.error());
        }
        if (!stepRes.value()) {
            break;
        }
    }
    return Result<void>::ok();
}

void Engine::requestShutdown() noexcept {
    shutdownRequested_.store(true, std::memory_order_release);
    if (window_) {
        window_->requestClose();
    }
}

void Engine::shutdown() noexcept {
    if (!initialized_) {
        return;
    }

    MATRIX_LOG_INFO("Engine", "Shutting down CREST Engine [Matrix Runtime]...");

    if (app_ != nullptr && appInitialized_) {
        app_->onShutdown(*this);
        appInitialized_ = false;
    }

    eventChannel_.clear();
    frameEvents_.clear();
    window_.reset();
    platform_.reset();
    if (window_ && !config_.headless) {
#if defined(__ANDROID__)
        hasSurface_ = (window_->nativeHandle() != nullptr);
#else
        hasSurface_ = true;
#endif
    }

    input_.reset();

    initialized_ = false;
    app_ = nullptr;

    MATRIX_LOG_INFO("Engine", "Shutdown complete");
    Logger::flush();
}

EngineStats Engine::stats() const noexcept {
    EngineStats s;
    s.totalFrames = totalFrames_;
    s.totalFixedSteps = totalFixedSteps_;
    s.elapsedSeconds = totalElapsedSeconds_;
    s.lastRawDeltaSeconds = lastRawDeltaSeconds_;
    s.lastFixedAlpha = lastFixedAlpha_;
    s.averageFrameMs =
        (totalFrames_ > 0) ? (totalElapsedSeconds_ * 1000.0 / static_cast<double>(totalFrames_)) : 0.0;
    if (window_) {
        s.windowWidth = window_->width();
        s.windowHeight = window_->height();
    }
    s.initialized = initialized_;
    s.headless = config_.headless;
    return s;
}

} // namespace Matrix
