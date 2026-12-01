#include "matrix/core/engine.hpp"
#include "matrix/core/logger.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/camera2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

namespace {

class BasicWindowApp final : public Matrix::IApplication {
public:
    Matrix::Result<void> onInitialize(Matrix::Engine& engine) override {
        engine.input().bindAction("Quit", Matrix::InputBinding::fromKey(Matrix::KeyCode::Escape));
        engine.input().bindAction("ToggleSpin", Matrix::InputBinding::fromKey(Matrix::KeyCode::Space));

        Matrix::RHI::DeviceDesc rhiDesc;
        rhiDesc.backend = engine.config().headless ? Matrix::RHI::BackendKind::Null
                                                   : Matrix::RHI::BackendKind::Auto;
        rhiDesc.nativeWindowHandle =
            engine.window() ? engine.window()->nativeHandle() : nullptr;
        rhiDesc.width = engine.window() ? engine.window()->width() : 1280u;
        rhiDesc.height = engine.window() ? engine.window()->height() : 720u;
        rhiDesc.vsync = true;

        auto rhiRes = Matrix::RHI::createRHIDevice(rhiDesc);
        if (!rhiRes) {
            return Matrix::Result<void>::err(rhiRes.error());
        }
        rhi_ = std::move(rhiRes).value();

        renderer_ = std::make_unique<Matrix::Renderer2D>(*rhi_);
        auto initRes = renderer_->initialize();
        if (!initRes) {
            return initRes;
        }

        auto texRes = renderer_->createCheckerTexture(
            64, 64, 16, Matrix::Color::cyan(), Matrix::Color::fromRgba8(24, 52, 92));
        if (!texRes) {
            return Matrix::Result<void>::err(texRes.error());
        }
        spriteTex_ = texRes.value();
        atlas_ = Matrix::TextureAtlas(spriteTex_);

        camera_.setViewport(rhi_->swapchainWidth(), rhi_->swapchainHeight());
        hudCamera_.setViewport(rhi_->swapchainWidth(), rhi_->swapchainHeight());
        return Matrix::Result<void>::ok();
    }

    void onEvent(Matrix::Engine& /*engine*/, const Matrix::PlatformEvent& ev) override {
        if (ev.type == Matrix::PlatformEventType::WindowResized && rhi_) {
            (void)rhi_->resizeSwapchain(ev.data.resize.width, ev.data.resize.height);
            camera_.setViewport(ev.data.resize.width, ev.data.resize.height);
            hudCamera_.setViewport(ev.data.resize.width, ev.data.resize.height);
        } else if (ev.type == Matrix::PlatformEventType::MouseScrolled) {
            camera_.zoom = std::clamp(camera_.zoom + ev.data.mouseScroll.deltaY * 0.15f, 0.25f, 4.0f);
        }
    }

    void onFixedUpdate(Matrix::Engine& /*engine*/, double fixedDt) override {
        if (!paused_) {
            simTime_ += fixedDt;
        }
    }

    void onUpdate(Matrix::Engine& engine, double dt) override {
        const float panSpeed = 350.0f / std::max(0.25f, camera_.zoom);
        const float step = panSpeed * static_cast<float>(dt);

        if (engine.input().isKeyDown(Matrix::KeyCode::A) ||
            engine.input().isKeyDown(Matrix::KeyCode::Left)) {
            camera_.position.x -= step;
        }
        if (engine.input().isKeyDown(Matrix::KeyCode::D) ||
            engine.input().isKeyDown(Matrix::KeyCode::Right)) {
            camera_.position.x += step;
        }
        if (engine.input().isKeyDown(Matrix::KeyCode::W) ||
            engine.input().isKeyDown(Matrix::KeyCode::Up)) {
            camera_.position.y -= step;
        }
        if (engine.input().isKeyDown(Matrix::KeyCode::S) ||
            engine.input().isKeyDown(Matrix::KeyCode::Down)) {
            camera_.position.y += step;
        }

        if (engine.input().isActionPressed("ToggleSpin")) {
            paused_ = !paused_;
        }
        if (engine.input().isActionPressed("Quit")) {
            engine.requestShutdown();
        }
    }

    void onRender(Matrix::Engine& engine, double /*alpha*/) override {
        if (!renderer_) {
            return;
        }

        const float t = static_cast<float>(simTime_);

        // World pass
        Matrix::RHI::RenderPassDesc pass;
        pass.clear = true;
        pass.clearColor[0] = 0.05f;
        pass.clearColor[1] = 0.07f;
        pass.clearColor[2] = 0.11f;
        pass.clearColor[3] = 1.0f;

        renderer_->beginScene(camera_, Matrix::SortMode::LayerAndTexture, pass);

        // Background coordinate grid
        for (int g = -600; g <= 600; g += 100) {
            const Matrix::Color gridCol =
                (g == 0) ? Matrix::Color::fromRgba8(70, 110, 160, 180)
                         : Matrix::Color::fromRgba8(35, 45, 65, 140);
            renderer_->drawLine({static_cast<float>(g), -400.0f},
                                {static_cast<float>(g), 400.0f}, 1.5f, gridCol, -2);
            renderer_->drawLine({-600.0f, static_cast<float>(g)},
                                {600.0f, static_cast<float>(g)}, 1.5f, gridCol, -2);
        }

        // Orbiting animated sprites
        for (int i = 0; i < 256; ++i) {
            const float angle = static_cast<float>(i) * 0.2454f + t * 0.65f;
            const float radius = 60.0f + static_cast<float>(i % 16) * 20.0f;
            const auto cell = atlas_.gridCell(static_cast<std::uint32_t>(i & 1),
                                              static_cast<std::uint32_t>((i >> 1) & 1), 32, 32);

            Matrix::SpriteDesc s;
            s.texture = spriteTex_;
            s.uv = cell.uv;
            s.position = {std::cos(angle) * radius, std::sin(angle) * radius * 0.72f};
            s.size = {22.0f, 22.0f};
            s.rotationRadians = t * 1.5f + static_cast<float>(i) * 0.05f;
            s.color = (i % 4 == 0) ? Matrix::Color::amber()
                                   : (i % 4 == 1 ? Matrix::Color::cyan()
                                                 : (i % 4 == 2 ? Matrix::Color::green()
                                                               : Matrix::Color::white()));
            s.layer = 0;
            renderer_->drawSprite(s);
        }

        renderer_->drawCircle({0.0f, 0.0f}, 42.0f + std::sin(t * 2.5f) * 6.0f,
                              Matrix::Color::amber(), 32, 1);

        // Screen-space HUD overlay in top-left of viewport
        const float halfW = static_cast<float>(hudCamera_.viewportWidth) * 0.5f;
        const float halfH = static_cast<float>(hudCamera_.viewportHeight) * 0.5f;
        const Matrix::Vec2 hudTopLeft = camera_.screenToWorld({16.0f, 16.0f});
        const float hudScale = 2.0f / std::max(0.25f, camera_.zoom);

        const auto st = renderer_->stats();
        const auto engStats = engine.stats();
        char hud[256];
        std::snprintf(hud, sizeof(hud),
                      "MATRIX ENGINE [%s]\nFRAMES:%llu DRAWS:%llu SPRITES:%llu\nGPU:%.3fMS AVG:%.3fMS ZOOM:%.2f\nWASD:PAN WHEEL:ZOOM SPACE:PAUSE ESC:QUIT",
                      rhi_->adapterName(),
                      static_cast<unsigned long long>(engStats.totalFrames),
                      static_cast<unsigned long long>(st.drawCalls),
                      static_cast<unsigned long long>(st.spritesSubmitted),
                      st.gpuFrameMs,
                      engStats.averageFrameMs,
                      static_cast<double>(camera_.zoom));
        (void)halfW;
        (void)halfH;
        renderer_->drawText(hud, hudTopLeft, hudScale, Matrix::Color::white(), 10);

        (void)renderer_->endScene();
    }

    void onShutdown(Matrix::Engine& engine) noexcept override {
        if (renderer_) {
            renderer_->destroyTexture(spriteTex_);
            renderer_->shutdown();
            renderer_.reset();
        }
        rhi_.reset();

        const auto s = engine.stats();
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "Summary: frames=%llu, fixedSteps=%llu, simTime=%.3fs, elapsed=%.3fs, avgFrame=%.3fms",
                      static_cast<unsigned long long>(s.totalFrames),
                      static_cast<unsigned long long>(s.totalFixedSteps),
                      simTime_,
                      s.elapsedSeconds,
                      s.averageFrameMs);
        MATRIX_LOG_INFO("SampleApp", buf);
    }

private:
    std::unique_ptr<Matrix::RHI::IRHIDevice> rhi_;
    std::unique_ptr<Matrix::Renderer2D> renderer_;
    Matrix::Texture2D spriteTex_{};
    Matrix::TextureAtlas atlas_{};
    Matrix::Camera2D camera_{};
    Matrix::Camera2D hudCamera_{};
    double simTime_ = 0.0;
    bool paused_ = false;
};

} // namespace

int main(int argc, char** argv) {
    Matrix::EngineConfig config;
    config.appName = "Matrix Basic Window Sample";
    config.window.title = "Matrix Engine - Phase 2 Direct3D 12 2D Renderer (ESC to quit)";
    config.window.width = 1280;
    config.window.height = 720;
    config.pacing.fixedDeltaSeconds = 1.0 / 60.0;
    config.pacing.targetFps = 60;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) {
            config.headless = true;
            config.pacing.targetFps = 0;
        } else if (std::strcmp(argv[i], "--frames") == 0 && (i + 1) < argc) {
            config.maxFrames = std::strtoull(argv[++i], nullptr, 10);
        } else if (std::strcmp(argv[i], "--uncapped") == 0) {
            config.pacing.targetFps = 0;
        }
    }

    BasicWindowApp app;
    Matrix::Engine engine;

    auto initRes = engine.initialize(config, &app);
    if (!initRes) {
        std::fprintf(stderr, "Engine initialization failed: %s\n", initRes.error().message.c_str());
        return 1;
    }

    auto runRes = engine.run();
    engine.shutdown();

    if (!runRes) {
        std::fprintf(stderr, "Engine runtime error: %s\n", runRes.error().message.c_str());
        return 1;
    }
    return 0;
}
