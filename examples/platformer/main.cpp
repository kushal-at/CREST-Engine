#include "matrix/animation/animation.hpp"
#include "matrix/core/engine.hpp"
#include "matrix/physics2d/physics2d.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/renderer2d.hpp"
#include "matrix/tilemap/tilemap.hpp"

#include <cstring>
#include <memory>

namespace {

class PlatformerApp final : public Matrix::IApplication {
public:
    Matrix::Result<void> onInitialize(Matrix::Engine& engine) override {
        Matrix::RHI::DeviceDesc d;
        d.backend = engine.config().headless ? Matrix::RHI::BackendKind::Null : Matrix::RHI::BackendKind::Auto;
        d.nativeWindowHandle = engine.window() ? engine.window()->nativeHandle() : nullptr;
        rhi_ = Matrix::RHI::createRHIDevice(d).value();
        renderer_ = std::make_unique<Matrix::Renderer2D>(*rhi_);
        auto r = renderer_->initialize();
        if (!r) return r;

        tilemap_.registerTile({1, true, false, 1, 0.0f, Matrix::Color::fromRgba8(85, 110, 150)});
        for (int x = -12; x <= 12; ++x) tilemap_.setTile(x, 5, 1);
        for (int x = 3; x <= 7; ++x) tilemap_.setTile(x, 2, 1);

        phys_ = Matrix::Physics2D::createPhysicsWorld2D();
        Matrix::Physics2D::RigidBodyDesc floor;
        floor.type = Matrix::Physics2D::BodyType::Static;
        floor.position = {0.0f, 176.0f};
        floor.shapes.push_back({Matrix::Physics2D::ShapeType::Box, {}, {400.0f, 16.0f}});
        (void)phys_->createBody(floor);

        Matrix::Physics2D::RigidBodyDesc pDesc;
        pDesc.type = Matrix::Physics2D::BodyType::Dynamic;
        pDesc.position = {-120.0f, 0.0f};
        pDesc.shapes.push_back({Matrix::Physics2D::ShapeType::Box, {}, {16.0f, 24.0f}});
        player_ = phys_->createBody(pDesc);

        camera_.setViewport(rhi_->swapchainWidth(), rhi_->swapchainHeight());
        return Matrix::Result<void>::ok();
    }

    void onFixedUpdate(Matrix::Engine& engine, double fixedDt) override {
        auto vel = phys_->velocity(player_);
        if (engine.input().isKeyDown(Matrix::KeyCode::A)) vel.x = -220.0f;
        else if (engine.input().isKeyDown(Matrix::KeyCode::D)) vel.x = 220.0f;
        else vel.x *= 0.85f;
        if (engine.input().isKeyPressed(Matrix::KeyCode::Space)) vel.y = -420.0f;
        phys_->setVelocity(player_, vel);
        phys_->step(static_cast<float>(fixedDt));
        if (engine.input().isKeyPressed(Matrix::KeyCode::Escape)) engine.requestShutdown();
    }

    void onRender(Matrix::Engine&, double alpha) override {
        const auto pos = phys_->interpolatedPosition(player_, static_cast<float>(alpha));
        camera_.position = {pos.x * 0.5f, 40.0f};
        renderer_->beginScene(camera_);
        tilemap_.render(*renderer_, camera_, renderer_->whiteTexture(), 1);
        renderer_->drawQuad(pos, {32.0f, 48.0f}, Matrix::Color::cyan(), 0.0f, 2);
        renderer_->drawText("2D PLATFORMER [A/D:MOVE SPACE:JUMP ESC:QUIT]",
                            {camera_.position.x - 260.0f, -260.0f}, 2.0f, Matrix::Color::white(), 10);
        (void)renderer_->endScene();
    }

    void onShutdown(Matrix::Engine&) noexcept override {
        if (renderer_) renderer_->shutdown();
    }

private:
    std::unique_ptr<Matrix::RHI::IRHIDevice> rhi_;
    std::unique_ptr<Matrix::Renderer2D> renderer_;
    std::unique_ptr<Matrix::Physics2D::IPhysicsWorld2D> phys_;
    Matrix::Physics2D::BodyHandle player_{};
    Matrix::Tilemap::TileMap tilemap_{32.0f, 32.0f};
    Matrix::Camera2D camera_;
};

} // namespace

int main(int argc, char** argv) {
    Matrix::EngineConfig cfg;
    cfg.appName = "Matrix 2D Platformer";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) { cfg.headless = true; cfg.pacing.targetFps = 0; }
        else if (std::strcmp(argv[i], "--frames") == 0 && (i + 1) < argc) { cfg.maxFrames = std::strtoull(argv[++i], nullptr, 10); }
    }
    PlatformerApp app;
    Matrix::Engine engine;
    if (!engine.initialize(cfg, &app)) return 1;
    (void)engine.run();
    engine.shutdown();
    return 0;
}
