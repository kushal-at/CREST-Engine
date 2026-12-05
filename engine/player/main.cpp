#include "matrix/audio/audio.hpp"
#include "matrix/core/asset_pack.hpp"
#include "matrix/core/engine.hpp"
#include "matrix/core/logger.hpp"
#include "matrix/physics2d/physics2d.hpp"
#include "matrix/physics3d/physics3d.hpp"
#include "matrix/platform/android_bridge.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/camera2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"
#include "matrix/renderer3d/camera3d.hpp"
#include "matrix/renderer3d/renderer3d.hpp"
#include "matrix/scene/scene.hpp"
#include "matrix/sound/sound_engine.hpp"
#include "matrix/tilemap/tilemap.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct ProjectLaunchConfig {
    std::string name = "CREST Game";
    std::string entryScene = "scenes/main.matrixscene";
    std::filesystem::path projectDir;
};

bool parseProjectFile(const std::filesystem::path& projectPath, ProjectLaunchConfig& out) {
    std::ifstream in(projectPath);
    if (!in.is_open()) {
        return false;
    }
    out.projectDir = projectPath.parent_path();
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.rfind("name=", 0) == 0) {
            out.name = line.substr(5);
        } else if (line.rfind("entry_scene=", 0) == 0) {
            out.entryScene = line.substr(12);
        }
    }
    return true;
}

class StandalonePlayerApp final : public Matrix::IApplication {
public:
    StandalonePlayerApp(std::vector<std::string> packs,
                        std::string scenePath,
                        std::string tilesPath,
                        std::filesystem::path baseDir,
                        bool loadSampleFallback)
        : packs_(std::move(packs)),
          scenePath_(std::move(scenePath)),
          tilesPath_(std::move(tilesPath)),
          baseDir_(std::move(baseDir)),
          loadSampleFallback_(loadSampleFallback) {}

    Matrix::Result<void> onInitialize(Matrix::Engine& engine) override {
        engine.input().bindAction("Quit", Matrix::InputBinding::fromKey(Matrix::KeyCode::Escape));

        for (const auto& pack : packs_) {
            auto mountRes = Matrix::AssetVFS::mountPackFile(pack);
            if (!mountRes) {
                return mountRes;
            }
        }

        if (!scenePath_.empty()) {
            // Try AssetVFS first, then project-relative disk path
            auto loadRes = scene_.loadTextFile(scenePath_);
            if (!loadRes && !baseDir_.empty()) {
                const auto diskCandidate = (baseDir_ / scenePath_).string();
                loadRes = scene_.loadTextFile(diskCandidate);
            }
            if (!loadRes) {
                return loadRes;
            }
        } else if (loadSampleFallback_) {
            buildSampleScene();
        }

        if (tilesPath_.empty() && !scenePath_.empty()) {
            std::filesystem::path companion = std::filesystem::path(scenePath_);
            companion.replace_extension(".matrixtiles");
            const std::filesystem::path baseCandidate =
                !baseDir_.empty() ? (baseDir_ / companion) : companion;
            if (std::filesystem::exists(companion)) {
                tilesPath_ = companion.string();
            } else if (std::filesystem::exists(baseCandidate)) {
                tilesPath_ = baseCandidate.string();
            }
        }
        if (!tilesPath_.empty()) {
            auto tileRes = Matrix::AssetVFS::readFile(tilesPath_, 16u * 1024u * 1024u);
            if (!tileRes && !baseDir_.empty()) {
                tileRes = Matrix::AssetVFS::readFile((baseDir_ / tilesPath_).string(), 16u * 1024u * 1024u);
            }
            if (tileRes) {
                std::string tileTxt(reinterpret_cast<const char*>(tileRes.value().data()), tileRes.value().size());
                if (tilemap_.deserializeFromText(tileTxt)) {
                    hasTilemap_ = true;
                }
            }
        }

        physics_ = Matrix::Physics2D::createPhysicsWorld2D();
        physics3d_ = Matrix::Physics3D::createPhysicsWorld3D();
        rebuildPhysics();

        (void)sound_.initialize(engine.config().headless);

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
        if (hasTilemap_ && !tilemap_.tilesetPath().empty()) {
            auto texRes = renderer_->loadTextureFromFile(tilemap_.tilesetPath());
            if ((!texRes || !texRes.value().isValid()) && !baseDir_.empty()) {
                texRes = renderer_->loadTextureFromFile((baseDir_ / tilemap_.tilesetPath()).string());
            }
            if (texRes && texRes.value().isValid()) {
                tilemapTileset_ = texRes.value();
            }
        }
        renderer3d_ = std::make_unique<Matrix::Renderer3D>(*rhi_);
        auto initRes3 = renderer3d_->initialize();
        if (!initRes3) {
            return initRes3;
        }
        camera_.setViewport(rhi_->swapchainWidth(), rhi_->swapchainHeight());
        camera3d_.setViewport(rhi_->swapchainWidth(), rhi_->swapchainHeight());
        return Matrix::Result<void>::ok();
    }

    void onEvent(Matrix::Engine& /*engine*/, const Matrix::PlatformEvent& ev) override {
        if (ev.type == Matrix::PlatformEventType::WindowResized && rhi_) {
            (void)rhi_->resizeSwapchain(ev.data.resize.width, ev.data.resize.height);
            camera_.setViewport(ev.data.resize.width, ev.data.resize.height);
            camera3d_.setViewport(ev.data.resize.width, ev.data.resize.height);
        }
    }

    void onFixedUpdate(Matrix::Engine& /*engine*/, double fixedDt) override {
        if (physics_) {
            physics_->step(static_cast<float>(fixedDt));
            for (const auto e : scene_.world().allAliveEntities()) {
                auto* tr = scene_.world().tryGet<Matrix::ECS::Transform2D>(e);
                const auto* rb = scene_.world().tryGet<Matrix::Physics2D::RigidBody2DComponent>(e);
                if (tr == nullptr || rb == nullptr || rb->type == Matrix::Physics2D::BodyType::Static) {
                    continue;
                }
                if (physics_->isBodyValid(rb->runtimeHandle)) {
                    tr->position = physics_->position(rb->runtimeHandle);
                    tr->rotationRadians = physics_->rotation(rb->runtimeHandle);
                }
            }
        }
        if (physics3d_) {
            physics3d_->step(static_cast<float>(fixedDt));
            for (const auto e : scene_.world().allAliveEntities()) {
                auto* tr3 = scene_.world().tryGet<Matrix::ECS::Transform3D>(e);
                const auto* rb3 = scene_.world().tryGet<Matrix::Physics3D::RigidBody3DComponent>(e);
                if (tr3 == nullptr || rb3 == nullptr || rb3->type == Matrix::Physics3D::BodyType3D::Static) {
                    continue;
                }
                if (physics3d_->isBodyValid(rb3->runtimeHandle)) {
                    tr3->position = physics3d_->position(rb3->runtimeHandle);
                    tr3->rotation = physics3d_->rotation(rb3->runtimeHandle);
                }
            }
        }
        scene_.updateTransforms();
    }

    void onUpdate(Matrix::Engine& engine, double dt) override {
        elapsedSeconds_ += dt;
        scene_.updateAnimations(static_cast<float>(dt));
        scene_.updateAudio(sound_, static_cast<float>(dt));
        if (engine.input().isActionPressed("Quit")) {
            engine.requestShutdown();
        }
    }

    void onRender(Matrix::Engine& /*engine*/, double /*alpha*/) override {
        scene_.updateTransforms();
        if (scene_.has3DContent() && renderer3d_) {
            for (const auto e : scene_.world().allAliveEntities()) {
                const auto* cam3 = scene_.world().tryGet<Matrix::ECS::Camera3DComponent>(e);
                const auto* tr3 = scene_.world().tryGet<Matrix::ECS::Transform3D>(e);
                if (cam3 != nullptr && cam3->primary && tr3 != nullptr) {
                    camera3d_.position = tr3->worldPosition;
                    camera3d_.fovDegrees = cam3->fovDegrees;
                    camera3d_.nearPlane = cam3->nearPlane;
                    camera3d_.farPlane = cam3->farPlane;
                    camera3d_.yawRadians = cam3->yawRadians;
                    camera3d_.pitchRadians = cam3->pitchRadians;
                    break;
                }
            }
            renderer3d_->beginScene(camera3d_);
            scene_.render3D(*renderer3d_);
            (void)renderer3d_->endScene();
            return;
        }
        if (!renderer_) {
            return;
        }
        for (const auto e : scene_.world().allAliveEntities()) {
            const auto* cam = scene_.world().tryGet<Matrix::ECS::CameraComponent>(e);
            const auto* tr = scene_.world().tryGet<Matrix::ECS::Transform2D>(e);
            if (cam != nullptr && cam->primary && tr != nullptr) {
                camera_.position = tr->worldPosition;
                camera_.zoom = std::clamp(cam->zoom, 0.1f, 8.0f);
                break;
            }
        }
        renderer_->beginScene(camera_, Matrix::SortMode::LayerAndTexture);
        if (hasTilemap_) {
            tilemap_.render(*renderer_, camera_, tilemapTileset_,
                            tilemap_.tilesetCols(), elapsedSeconds_, -10, tilemap_.tilesetRows());
        }
        scene_.render(*renderer_);
        (void)renderer_->endScene();
    }

    void onShutdown(Matrix::Engine& /*engine*/) noexcept override {
        scene_.clearTextureCache();
        scene_.clearCache3D();
        if (renderer_) {
            renderer_->destroyTexture(tilemapTileset_);
        }
        tilemapTileset_ = {};
        if (renderer3d_) {
            renderer3d_->shutdown();
            renderer3d_.reset();
        }
        if (renderer_) {
            renderer_->shutdown();
            renderer_.reset();
        }
        rhi_.reset();
        sound_.shutdown();
        Matrix::AssetVFS::clearMounts();
    }

    [[nodiscard]] std::size_t entityCount() const { return scene_.world().aliveCount(); }

private:
    void buildSampleScene() {
        auto cam = scene_.createEntity("MainCamera");
        scene_.world().add<Matrix::ECS::CameraComponent>(cam, Matrix::ECS::CameraComponent{});
        auto player = scene_.createEntity("Player");
        scene_.world().get<Matrix::ECS::Transform2D>(player).position = {0.0f, -80.0f};
        scene_.world().add<Matrix::ECS::SpriteComponent>(
            player, Matrix::ECS::SpriteComponent{{48.0f, 48.0f}, {0.5f, 0.5f}, Matrix::Color::cyan(), 1, 0.0f, "", true});
        Matrix::Physics2D::RigidBody2DComponent rb;
        rb.type = Matrix::Physics2D::BodyType::Dynamic;
        rb.halfExtents = {24.0f, 24.0f};
        scene_.world().add<Matrix::Physics2D::RigidBody2DComponent>(player, rb);
    }

    void rebuildPhysics() {
        scene_.updateTransforms();
        for (const auto e : scene_.world().allAliveEntities()) {
            const auto* tr = scene_.world().tryGet<Matrix::ECS::Transform2D>(e);
            auto* rb = scene_.world().tryGet<Matrix::Physics2D::RigidBody2DComponent>(e);
            if (tr == nullptr || rb == nullptr) {
                continue;
            }
            Matrix::Physics2D::RigidBodyDesc desc;
            desc.type = rb->type;
            desc.position = tr->worldPosition;
            desc.rotationRadians = tr->worldRotationRadians;
            desc.gravityScale = rb->gravityScale;
            desc.fixedRotation = rb->fixedRotation;
            Matrix::Physics2D::ColliderShape2D shape;
            shape.type = rb->shape;
            shape.halfExtents = {
                std::max(1.0f, rb->halfExtents.x * std::abs(tr->worldScale.x)),
                std::max(1.0f, rb->halfExtents.y * std::abs(tr->worldScale.y)),
            };
            shape.radius = std::max(1.0f, rb->circleRadius * std::max(std::abs(tr->worldScale.x), std::abs(tr->worldScale.y)));
            shape.halfHeight = shape.halfExtents.y;
            shape.material.friction = rb->friction;
            shape.material.restitution = rb->restitution;
            shape.isTrigger = rb->isTrigger;
            desc.shapes.push_back(shape);
            rb->runtimeHandle = physics_->createBody(desc);
        }
        for (const auto e : scene_.world().allAliveEntities()) {
            const auto* tr3 = scene_.world().tryGet<Matrix::ECS::Transform3D>(e);
            auto* rb3 = scene_.world().tryGet<Matrix::Physics3D::RigidBody3DComponent>(e);
            if (tr3 == nullptr || rb3 == nullptr) {
                continue;
            }
            Matrix::Physics3D::RigidBody3DDesc desc;
            desc.type = rb3->type;
            desc.position = tr3->worldPosition;
            desc.rotation = tr3->worldRotation;
            desc.gravityScale = rb3->gravityScale;
            desc.fixedRotation = rb3->fixedRotation;
            Matrix::Physics3D::ColliderShape3D shape;
            shape.type = rb3->shape;
            shape.halfExtents = {
                std::max(0.05f, rb3->halfExtents.x * std::abs(tr3->worldScale.x)),
                std::max(0.05f, rb3->halfExtents.y * std::abs(tr3->worldScale.y)),
                std::max(0.05f, rb3->halfExtents.z * std::abs(tr3->worldScale.z)),
            };
            shape.radius = std::max(0.05f, rb3->radius);
            shape.halfHeight = std::max(0.05f, rb3->halfHeight);
            shape.material.friction = rb3->friction;
            shape.material.restitution = rb3->restitution;
            shape.isTrigger = rb3->isTrigger;
            desc.shapes.push_back(shape);
            rb3->runtimeHandle = physics3d_->createBody(desc);
        }
    }

    std::vector<std::string> packs_;
    std::string scenePath_;
    std::string tilesPath_;
    std::filesystem::path baseDir_;
    bool loadSampleFallback_ = false;
    bool hasTilemap_ = false;
    double elapsedSeconds_ = 0.0;

    Matrix::Scene scene_{"PlayerScene"};
    Matrix::Tilemap::TileMap tilemap_{32.0f, 32.0f, Matrix::Tilemap::MapProjection::Orthogonal};
    Matrix::Texture2D tilemapTileset_{};
    std::unique_ptr<Matrix::Physics2D::IPhysicsWorld2D> physics_;
    std::unique_ptr<Matrix::Physics3D::IPhysicsWorld3D> physics3d_;
    Matrix::Sound::SoundEngine sound_;
    std::unique_ptr<Matrix::RHI::IRHIDevice> rhi_;
    std::unique_ptr<Matrix::Renderer2D> renderer_;
    std::unique_ptr<Matrix::Renderer3D> renderer3d_;
    Matrix::Camera2D camera_;
    Matrix::Camera3D camera3d_;
};

} // namespace

static int matrixPlayerMain(int argc, char** argv) {
    bool headless = false;
    std::uint64_t maxFrames = 0;
    std::string projectPath;
    std::string scenePath;
    std::string tilesPath;
    std::vector<std::string> packs;
    bool sample = false;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--headless") == 0) {
            headless = true;
            if (maxFrames == 0) {
                maxFrames = 60;
            }
        } else if (std::strcmp(argv[i], "--sample") == 0) {
            sample = true;
        } else if (std::strcmp(argv[i], "--frames") == 0 && (i + 1) < argc) {
            maxFrames = static_cast<std::uint64_t>(std::strtoull(argv[++i], nullptr, 10));
        } else if (std::strcmp(argv[i], "--project") == 0 && (i + 1) < argc) {
            projectPath = argv[++i];
        } else if (std::strcmp(argv[i], "--scene") == 0 && (i + 1) < argc) {
            scenePath = argv[++i];
        } else if (std::strcmp(argv[i], "--tiles") == 0 && (i + 1) < argc) {
            tilesPath = argv[++i];
        } else if (std::strcmp(argv[i], "--pack") == 0 && (i + 1) < argc) {
            packs.emplace_back(argv[++i]);
        }
    }

    ProjectLaunchConfig launchCfg;
    if (!projectPath.empty()) {
        const std::filesystem::path pPath(projectPath);
        if (!parseProjectFile(pPath, launchCfg)) {
            MATRIX_LOG_ERROR("Player", "Failed to read .matrixproject: " + projectPath);
            return 1;
        }
        if (scenePath.empty()) {
            scenePath = launchCfg.entryScene;
        }
        const std::filesystem::path autoPack = launchCfg.projectDir / "game.matrixpack";
        if (std::filesystem::exists(autoPack)) {
            packs.push_back(autoPack.string());
        }
    }
#if defined(__ANDROID__)
    if (packs.empty() && Matrix::AssetVFS::exists("game.matrixpack")) {
        packs.push_back("game.matrixpack");
    }
    if (scenePath.empty() && Matrix::AssetVFS::exists("scenes/main.matrixscene")) {
        scenePath = "scenes/main.matrixscene";
    }
    if (tilesPath.empty() && Matrix::AssetVFS::exists("scenes/tiles.matrixtiles")) {
        tilesPath = "scenes/tiles.matrixtiles";
    }
#endif

    StandalonePlayerApp app(std::move(packs), std::move(scenePath), std::move(tilesPath), launchCfg.projectDir, sample);
    Matrix::EngineConfig cfg;
    cfg.appName = launchCfg.name;
    cfg.window.title = "CREST Player [Matrix 2D/3D] - " + launchCfg.name;
    cfg.headless = headless;
    cfg.maxFrames = maxFrames;
    cfg.pacing.targetFps = headless ? 0u : 60u;

    Matrix::Engine engine;
    if (auto initRes = engine.initialize(cfg, &app); !initRes) {
        MATRIX_LOG_ERROR("Player", initRes.error().message);
        return 1;
    }
    if (auto runRes = engine.run(); !runRes) {
        MATRIX_LOG_ERROR("Player", runRes.error().message);
        engine.shutdown();
        return 1;
    }
    const std::string exitMsg = "Player exited cleanly | entities=" + std::to_string(app.entityCount()) +
                                " frames=" + std::to_string(engine.stats().totalFrames);
    MATRIX_LOG_INFO("Player", exitMsg);
    engine.shutdown();
    return 0;
}

#if !defined(__ANDROID__)
int main(int argc, char** argv) {
    return matrixPlayerMain(argc, argv);
}
#endif

MATRIX_DEFINE_ANDROID_MAIN(matrixPlayerMain)
