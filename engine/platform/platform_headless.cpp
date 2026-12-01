#include "platform_headless.hpp"

namespace Matrix {

HeadlessWindow::HeadlessWindow(const WindowDesc& desc)
    : title_(desc.title),
      width_(desc.width == 0 ? 1280u : desc.width),
      height_(desc.height == 0 ? 720u : desc.height),
      mode_(desc.mode) {}

Result<void> HeadlessWindow::setMode(WindowMode mode) {
    mode_ = mode;
    return Result<void>::ok();
}

std::vector<MonitorInfo> HeadlessPlatform::enumerateMonitors() const {
    MonitorInfo primary;
    primary.name = "HeadlessDisplay0";
    primary.x = 0;
    primary.y = 0;
    primary.width = 1920;
    primary.height = 1080;
    primary.dpiScale = 1.0f;
    primary.primary = true;
    return {primary};
}

Result<std::unique_ptr<IWindow>> HeadlessPlatform::createWindow(const WindowDesc& desc) {
    return Result<std::unique_ptr<IWindow>>::ok(std::make_unique<HeadlessWindow>(desc));
}

void HeadlessPlatform::pollEvents(std::vector<PlatformEvent>& outEvents) {
    std::lock_guard<std::mutex> lock(syntheticMutex_);
    outEvents.insert(outEvents.end(), syntheticQueue_.begin(), syntheticQueue_.end());
    syntheticQueue_.clear();
}

void HeadlessPlatform::pushSyntheticEvent(const PlatformEvent& event) {
    std::lock_guard<std::mutex> lock(syntheticMutex_);
    syntheticQueue_.push_back(event);
}

} // namespace Matrix
