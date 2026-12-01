#pragma once

#include "matrix/platform/platform.hpp"

#include <mutex>
#include <vector>

namespace Matrix {

class HeadlessWindow final : public IWindow {
public:
    explicit HeadlessWindow(const WindowDesc& desc);

    std::uint32_t width() const noexcept override { return width_; }
    std::uint32_t height() const noexcept override { return height_; }
    float dpiScale() const noexcept override { return 1.0f; }
    bool shouldClose() const noexcept override { return shouldClose_; }
    void requestClose() noexcept override { shouldClose_ = true; }
    void setTitle(const std::string& title) override { title_ = title; }
    Result<void> setMode(WindowMode mode) override;
    void* nativeHandle() const noexcept override { return nullptr; }

private:
    std::string title_;
    std::uint32_t width_ = 1280;
    std::uint32_t height_ = 720;
    WindowMode mode_ = WindowMode::Windowed;
    bool shouldClose_ = false;
};

class HeadlessPlatform final : public IPlatform {
public:
    const char* backendName() const noexcept override { return "Headless"; }
    bool isHeadless() const noexcept override { return true; }

    std::vector<MonitorInfo> enumerateMonitors() const override;
    Result<std::unique_ptr<IWindow>> createWindow(const WindowDesc& desc) override;
    void pollEvents(std::vector<PlatformEvent>& outEvents) override;
    void pushSyntheticEvent(const PlatformEvent& event) override;

private:
    std::mutex syntheticMutex_;
    std::vector<PlatformEvent> syntheticQueue_;
};

} // namespace Matrix
