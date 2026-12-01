#include "matrix/core/engine.hpp"
#include "matrix/particles/particles.hpp"
#include "matrix/physics2d/physics2d.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/renderer2d.hpp"

#include <cstring>
#include <memory>

namespace {

class PhysicsSandboxApp final : public Matrix::IApplication {
public:
    Matrix::Result<void> onInitialize(Matrix::Engine& engine) override {
        Matrix::RHI::DeviceDesc d;
        d.backend = engine.config().headless ? Matrix::RHI::BackendKind::Null : Matrix::RHI::BackendKind::Auto;
        d.nativeWindowHandle = engine.window() ? engine.window()->nativeHandle() : nullptr;
        rhi_ = Matrix::RHI::createRHIDevice(d).value();
        renderer_ = std::make_unique<Matrix::Renderer2D>(*rhi_);
        auto r = renderer_->initialize();
        if (!r) return r;

        phys_ = Matrix::Physics2D::createPhysicsWorld2D();
        Matrix::Physics2D::RigidBodyDesc ground;
        ground.type = Matrix::Physics2D::BodyType::Static;
        ground.position = {0.0f, 220.0f};
        ground.shapes.push_back({Matrix::Physics2D::ShapeType::Box, {}, {480.0f, 20.0f}});
        (void)phys_->createBody(ground);

        for (int i = 0; i < 12; ++i) {
            Matrix::Physics2D::RigidBodyDesc ball;
            ball.type = Matrix::Physics2D::BodyType::Dynamic;
            ball.position = {static_cast<float>((i - 6) * 42), -120.0f - static_cast<float>(i * 18)};
            Matrix::Physics2D::ColliderShape2D cs;
            cs.type = Matrix::Physics2D::ShapeType::Circle;
            cs.radius = 16.0f;
            cs.material.restitution = 0.72f;
            ball.shapes.push_back(cs);
            (void)phys_->createBody(ball);
        }

        camera_.setViewport(rhi_->swapchainWidth(), rhi_->swapchainHeight());
        return Matrix::Result<void>::ok();
    }

    void onFixedUpdate(Matrix::Engine& engine, double fixedDt) override {
        phys_->step(static_cast<float>(fixedDt));
        emitter_.update(static_cast<float>(fixedDt));
        if (engine.input().isKeyPressed(Matrix::KeyCode::Escape)) engine.requestShutdown();
    }

    void onRender(Matrix::Engine&, double) override {
        renderer_->beginScene(camera_);
        phys_->debugDraw(*renderer_);
        emitter_.render(*renderer_);
        renderer_->drawText("PHYSICS2D + PARTICLE SANDBOX [ESC:QUIT]", {-240.0f, -300.0f}, 2.0f, Matrix::Color::white(), 10);
        (void)renderer_->endScene();
    }

    void onShutdown(Matrix::Engine&) noexcept override {
        if (renderer_) renderer_->shutdown();
    }

private:
    std::unique_ptr<Matrix::RHI::IRHIDevice> rhi_;
    std::unique_ptr<Matrix::Renderer2D> renderer_;
    std::unique_ptr<Matrix::Physics2D::IPhysicsWorld2D> phys_;
    Matrix::Particles::ParticleEmitter emitter_;
    Matrix::Camera2D camera_;
};

} // namespace

int main(int argc, char** argv) {
    Matrix::EngineConfig cfg;
    cfg.appName = "Matrix Physics Sandbox";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) { cfg.headless = true; cfg.pacing.targetFps = 0; }
        else if (std::strcmp(argv[i], "--frames") == 0 && (i + 1) < argc) { cfg.maxFrames = std::strtoull(argv[++i], nullptr, 10); }
    }
    PhysicsSandboxApp app;
    Matrix::Engine engine;
    if (!engine.initialize(cfg, &app)) return 1;
    (void)engine.run();
    engine.shutdown();
    return 0;
}
