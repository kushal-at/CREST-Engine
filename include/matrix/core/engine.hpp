#pragma once

#include "matrix/core/clock.hpp"
#include "matrix/core/event_bus.hpp"
#include "matrix/core/logger.hpp"
#include "matrix/core/result.hpp"
#include "matrix/input/input_system.hpp"
#include "matrix/platform/platform.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Matrix {

class Engine;

struct EngineConfig {
    std::string appName = "CREST Application";
    bool headless = false;
    LogLevel logLevel = LogLevel::Info;
    bool logToConsole = true;
    WindowDesc window{};
    FramePacerConfig pacing{};
    /// Optional non-zero limit on total frames for deterministic test runs (0 = unlimited).
    std::uint64_t maxFrames = 0;
};

struct EngineStats {
    std::uint64_t totalFrames = 0;
    std::uint64_t totalFixedSteps = 0;
    double elapsedSeconds = 0.0;
    double lastRawDeltaSeconds = 0.0;
    double lastFixedAlpha = 0.0;
    double averageFrameMs = 0.0;
    std::uint32_t windowWidth = 0;
    std::uint32_t windowHeight = 0;
    bool initialized = false;
    bool headless = false;
};

/// Application lifecycle interface implemented by games and engine hosts.
class IApplication {
public:
    virtual ~IApplication() = default;

    virtual Result<void> onInitialize(Engine& /*engine*/) { return Result<void>::ok(); }
    virtual void onEvent(Engine& /*engine*/, const PlatformEvent& /*event*/) {}
    virtual void onFixedUpdate(Engine& /*engine*/, double /*fixedDt*/) {}
    virtual void onUpdate(Engine& /*engine*/, double /*dt*/) {}
    virtual void onRender(Engine& /*engine*/, double /*alpha*/) {}
    virtual void onAppPause(Engine& /*engine*/) {}
    virtual void onAppResume(Engine& /*engine*/) {}
    virtual void onSurfaceCreated(Engine& /*engine*/,
                                  void* /*nativeWindow*/,
                                  std::uint32_t /*width*/,
                                  std::uint32_t /*height*/) {}
    virtual void onSurfaceDestroyed(Engine& /*engine*/) {}
    virtual void onShutdown(Engine& /*engine*/) noexcept {}
};

/// Core engine runtime owning platform, window, input, frame pacing, and event dispatch.
class Engine {
public:
    Engine() = default;
    ~Engine();

    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;
    Engine(Engine&&) = delete;
    Engine& operator=(Engine&&) = delete;

    Result<void> initialize(const EngineConfig& config, IApplication* app = nullptr);

    /// Executes a single frame (poll events, fixed updates, variable update, render, pace).
    /// Returns false when shutdown has been requested or maxFrames reached.
    [[nodiscard]] Result<bool> step();

    /// Runs the main loop until shutdown is requested or maxFrames is reached.
    Result<void> run();

    /// Thread-safe shutdown request.
    void requestShutdown() noexcept;

    /// Tears down subsystems in reverse initialization order. Safe to call multiple times.
    void shutdown() noexcept;

    [[nodiscard]] bool isInitialized() const noexcept { return initialized_; }
    [[nodiscard]] bool isSuspended() const noexcept { return suspended_; }
    [[nodiscard]] bool hasRenderSurface() const noexcept { return hasSurface_; }
    [[nodiscard]] bool isShutdownRequested() const noexcept {
        return shutdownRequested_.load(std::memory_order_acquire);
    }

    [[nodiscard]] EngineStats stats() const noexcept;
    [[nodiscard]] const EngineConfig& config() const noexcept { return config_; }

    [[nodiscard]] IPlatform* platform() noexcept { return platform_.get(); }
    [[nodiscard]] const IPlatform* platform() const noexcept { return platform_.get(); }
    [[nodiscard]] IWindow* window() noexcept { return window_.get(); }
    [[nodiscard]] const IWindow* window() const noexcept { return window_.get(); }
    [[nodiscard]] InputSystem& input() noexcept { return input_; }
    [[nodiscard]] const InputSystem& input() const noexcept { return input_; }
    [[nodiscard]] EventChannel<PlatformEvent>& events() noexcept { return eventChannel_; }

private:
    EngineConfig config_{};
    IApplication* app_ = nullptr;

    std::unique_ptr<IPlatform> platform_;
    std::unique_ptr<IWindow> window_;
    InputSystem input_{};
    EventChannel<PlatformEvent> eventChannel_{};
    FramePacer pacer_{};

    std::vector<PlatformEvent> frameEvents_;
    std::atomic<bool> shutdownRequested_{false};
    bool initialized_ = false;
    bool appInitialized_ = false;
    bool suspended_ = false;
    bool hasSurface_ = true;

    std::uint64_t totalFrames_ = 0;
    std::uint64_t totalFixedSteps_ = 0;
    double lastRawDeltaSeconds_ = 0.0;
    double lastFixedAlpha_ = 0.0;
    double totalElapsedSeconds_ = 0.0;
};

} // namespace Matrix
