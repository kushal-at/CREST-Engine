#include "matrix/audio/audio.hpp"
#include "matrix/core/engine.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/renderer2d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace {

class PongApp final : public Matrix::IApplication {
public:
    Matrix::Result<void> onInitialize(Matrix::Engine& engine) override {
        Matrix::RHI::DeviceDesc d;
        d.backend = engine.config().headless ? Matrix::RHI::BackendKind::Null : Matrix::RHI::BackendKind::Auto;
        d.nativeWindowHandle = engine.window() ? engine.window()->nativeHandle() : nullptr;
        d.width = engine.window() ? engine.window()->width() : 1280u;
        d.height = engine.window() ? engine.window()->height() : 720u;
        rhi_ = Matrix::RHI::createRHIDevice(d).value();
        renderer_ = std::make_unique<Matrix::Renderer2D>(*rhi_);
        auto r = renderer_->initialize();
        if (!r) return r;

        (void)audio_.initialize(engine.config().headless);
        hitSfx_ = audio_.createTone(520.0f, 0.08f, 0.4f, true);
        scoreSfx_ = audio_.createTone(260.0f, 0.18f, 0.4f, false);

        camera_.setViewport(rhi_->swapchainWidth(), rhi_->swapchainHeight());
        return Matrix::Result<void>::ok();
    }

    void onFixedUpdate(Matrix::Engine& engine, double fixedDt) override {
        const float dt = static_cast<float>(fixedDt);
        const float speed = 420.0f;
        if (engine.input().isKeyDown(Matrix::KeyCode::W)) leftY_ -= speed * dt;
        if (engine.input().isKeyDown(Matrix::KeyCode::S)) leftY_ += speed * dt;
        if (engine.input().isKeyDown(Matrix::KeyCode::Up)) rightY_ -= speed * dt;
        if (engine.input().isKeyDown(Matrix::KeyCode::Down)) rightY_ += speed * dt;

        // Simple AI for right paddle if no player input
        if (!engine.input().isKeyDown(Matrix::KeyCode::Up) &&
            !engine.input().isKeyDown(Matrix::KeyCode::Down)) {
            if (ballPos_.y > rightY_ + 10.0f) rightY_ += speed * 0.75f * dt;
            else if (ballPos_.y < rightY_ - 10.0f) rightY_ -= speed * 0.75f * dt;
        }

        leftY_ = std::clamp(leftY_, -280.0f, 280.0f);
        rightY_ = std::clamp(rightY_, -280.0f, 280.0f);

        ballPos_.x += ballVel_.x * dt;
        ballPos_.y += ballVel_.y * dt;
        if (ballPos_.y < -320.0f || ballPos_.y > 320.0f) {
            ballVel_.y = -ballVel_.y;
            ballPos_.y = std::clamp(ballPos_.y, -320.0f, 320.0f);
            audio_.play(hitSfx_);
        }
        // Left paddle collision
        if (ballPos_.x < -510.0f && ballPos_.x > -540.0f && std::abs(ballPos_.y - leftY_) < 60.0f) {
            ballVel_.x = std::abs(ballVel_.x) * 1.04f;
            audio_.play(hitSfx_);
        }
        // Right paddle collision
        if (ballPos_.x > 510.0f && ballPos_.x < 540.0f && std::abs(ballPos_.y - rightY_) < 60.0f) {
            ballVel_.x = -std::abs(ballVel_.x) * 1.04f;
            audio_.play(hitSfx_);
        }
        if (ballPos_.x < -620.0f) { ++scoreRight_; ballPos_ = {0.0f, 0.0f}; ballVel_ = {340.0f, 210.0f}; audio_.play(scoreSfx_); }
        if (ballPos_.x > 620.0f) { ++scoreLeft_; ballPos_ = {0.0f, 0.0f}; ballVel_ = {-340.0f, -210.0f}; audio_.play(scoreSfx_); }

        if (engine.input().isKeyPressed(Matrix::KeyCode::Escape)) {
            engine.requestShutdown();
        }
    }

    void onRender(Matrix::Engine&, double) override {
        renderer_->beginScene(camera_);
        renderer_->drawRectOutline({-580.0f, -330.0f, 1160.0f, 660.0f}, 3.0f, Matrix::Color::cyan());
        renderer_->drawLine({0.0f, -330.0f}, {0.0f, 330.0f}, 2.0f, Matrix::Color::fromRgba8(70, 90, 120));
        renderer_->drawQuad({-525.0f, leftY_}, {20.0f, 110.0f}, Matrix::Color::white());
        renderer_->drawQuad({525.0f, rightY_}, {20.0f, 110.0f}, Matrix::Color::amber());
        renderer_->drawQuad(ballPos_, {18.0f, 18.0f}, Matrix::Color::green());

        char hud[64];
        std::snprintf(hud, sizeof(hud), "PONG  %d : %d  [W/S + ESC]", scoreLeft_, scoreRight_);
        renderer_->drawText(hud, {-200.0f, -305.0f}, 3.0f, Matrix::Color::white(), 5);
        (void)renderer_->endScene();
    }

    void onShutdown(Matrix::Engine&) noexcept override {
        audio_.shutdown();
        if (renderer_) renderer_->shutdown();
    }

private:
    std::unique_ptr<Matrix::RHI::IRHIDevice> rhi_;
    std::unique_ptr<Matrix::Renderer2D> renderer_;
    Matrix::Audio::AudioEngine audio_;
    Matrix::Audio::SoundHandle hitSfx_{};
    Matrix::Audio::SoundHandle scoreSfx_{};
    Matrix::Camera2D camera_;
    float leftY_ = 0.0f;
    float rightY_ = 0.0f;
    Matrix::Vec2 ballPos_{0.0f, 0.0f};
    Matrix::Vec2 ballVel_{340.0f, 220.0f};
    int scoreLeft_ = 0;
    int scoreRight_ = 0;
};

} // namespace

int main(int argc, char** argv) {
    Matrix::EngineConfig cfg;
    cfg.appName = "Matrix Pong";
    cfg.window.title = "Matrix Engine - Official Sample: Pong";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) { cfg.headless = true; cfg.pacing.targetFps = 0; }
        else if (std::strcmp(argv[i], "--frames") == 0 && (i + 1) < argc) { cfg.maxFrames = std::strtoull(argv[++i], nullptr, 10); }
    }
    PongApp app;
    Matrix::Engine engine;
    if (!engine.initialize(cfg, &app)) return 1;
    (void)engine.run();
    engine.shutdown();
    return 0;
}
