#pragma once

#include "matrix/core/result.hpp"
#include "matrix/input/input_types.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Matrix {

enum class WindowMode : std::uint8_t {
    Windowed = 0,
    BorderlessFullscreen = 1,
    ExclusiveFullscreen = 2
};

struct WindowDesc {
    std::string title = "CREST Engine (Matrix Core & 2D/3D)";
    std::uint32_t width = 1280;
    std::uint32_t height = 720;
    WindowMode mode = WindowMode::Windowed;
    bool resizable = true;
    bool highDpi = true;
    bool visible = true;
};

struct MonitorInfo {
    std::string name;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    float dpiScale = 1.0f;
    bool primary = false;
};

class IWindow {
public:
    virtual ~IWindow() = default;

    [[nodiscard]] virtual std::uint32_t width() const noexcept = 0;
    [[nodiscard]] virtual std::uint32_t height() const noexcept = 0;
    [[nodiscard]] virtual float dpiScale() const noexcept = 0;
    [[nodiscard]] virtual bool shouldClose() const noexcept = 0;
    virtual void requestClose() noexcept = 0;
    virtual void setTitle(const std::string& title) = 0;
    virtual Result<void> setMode(WindowMode mode) = 0;
    [[nodiscard]] virtual void* nativeHandle() const noexcept = 0;
};

class IPlatform {
public:
    virtual ~IPlatform() = default;

    [[nodiscard]] virtual const char* backendName() const noexcept = 0;
    [[nodiscard]] virtual bool isHeadless() const noexcept = 0;

    [[nodiscard]] virtual std::vector<MonitorInfo> enumerateMonitors() const = 0;
    [[nodiscard]] virtual Result<std::unique_ptr<IWindow>> createWindow(const WindowDesc& desc) = 0;

    /// Pumps pending OS messages and appends translated events into `outEvents`.
    virtual void pollEvents(std::vector<PlatformEvent>& outEvents) = 0;

    /// Injects a synthetic event (useful for headless testing and automated input replay).
    virtual void pushSyntheticEvent(const PlatformEvent& event) = 0;
};

/// Creates the platform abstraction for either native OS windowing or headless execution.
[[nodiscard]] Result<std::unique_ptr<IPlatform>> createPlatform(bool headless);

} // namespace Matrix
