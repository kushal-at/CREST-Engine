#include "matrix/core/engine.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/renderer2d.hpp"
#include "matrix/ui/ui.hpp"

#include <cstring>
#include <memory>

namespace {

class UIShowcaseApp final : public Matrix::IApplication {
public:
    Matrix::Result<void> onInitialize(Matrix::Engine& engine) override {
        Matrix::RHI::DeviceDesc d;
        d.backend = engine.config().headless ? Matrix::RHI::BackendKind::Null : Matrix::RHI::BackendKind::Auto;
        d.nativeWindowHandle = engine.window() ? engine.window()->nativeHandle() : nullptr;
        rhi_ = Matrix::RHI::createRHIDevice(d).value();
        renderer_ = std::make_unique<Matrix::Renderer2D>(*rhi_);
        auto r = renderer_->initialize();
        if (!r) return r;

        ui_.addPanel({24.0f, 24.0f, 380.0f, 260.0f});
        ui_.addLabel("MATRIX RUNTIME UI", {42.0f, 40.0f}, 2.0f);
        progressId_ = ui_.addProgressBar({42.0f, 90.0f, 320.0f, 22.0f}, 0.5f);
        ui_.addButton("BOOST +10%", {42.0f, 130.0f, 180.0f, 42.0f}, [this]() {
            if (auto* p = ui_.findWidget(progressId_)) {
                p->value = (p->value + 0.1f > 1.0f) ? 0.1f : (p->value + 0.1f);
            }
        });
        ui_.addCheckbox("DEBUG BOUNDS", {42.0f, 195.0f}, false, [this](bool val) {
            ui_.debugBounds = val;
        });

        camera_.setViewport(rhi_->swapchainWidth(), rhi_->swapchainHeight());
        return Matrix::Result<void>::ok();
    }

    void onUpdate(Matrix::Engine& engine, double) override {
        ui_.processInput(engine.input(), rhi_->swapchainWidth(), rhi_->swapchainHeight());
        if (engine.input().isKeyPressed(Matrix::KeyCode::Escape)) engine.requestShutdown();
    }

    void onRender(Matrix::Engine&, double) override {
        renderer_->beginScene(camera_);
        ui_.render(*renderer_, rhi_->swapchainWidth(), rhi_->swapchainHeight());
        (void)renderer_->endScene();
    }

    void onShutdown(Matrix::Engine&) noexcept override {
        if (renderer_) renderer_->shutdown();
    }

private:
    std::unique_ptr<Matrix::RHI::IRHIDevice> rhi_;
    std::unique_ptr<Matrix::Renderer2D> renderer_;
    Matrix::UI::UICanvas ui_;
    std::uint32_t progressId_ = 0;
    Matrix::Camera2D camera_;
};

} // namespace

int main(int argc, char** argv) {
    Matrix::EngineConfig cfg;
    cfg.appName = "Matrix UI Showcase";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) { cfg.headless = true; cfg.pacing.targetFps = 0; }
        else if (std::strcmp(argv[i], "--frames") == 0 && (i + 1) < argc) { cfg.maxFrames = std::strtoull(argv[++i], nullptr, 10); }
    }
    UIShowcaseApp app;
    Matrix::Engine engine;
    if (!engine.initialize(cfg, &app)) return 1;
    (void)engine.run();
    engine.shutdown();
    return 0;
}
