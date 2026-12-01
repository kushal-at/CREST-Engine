#include "matrix/audio/audio.hpp"
#include "matrix/core/asset_pack.hpp"
#include "matrix/core/clock.hpp"
#include "matrix/core/engine.hpp"
#include "matrix/core/logger.hpp"
#include "matrix/navigation/navigation.hpp"
#include "matrix/particles/particles.hpp"
#include "matrix/physics2d/physics2d.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/camera2d.hpp"
#include "matrix/renderer2d/lighting2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"
#include "matrix/renderer2d/texture.hpp"
#include "matrix/scene/scene.hpp"
#include "matrix/tilemap/tilemap.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace {

constexpr std::int32_t kMapWidth = 80;
constexpr std::int32_t kMapHeight = 80;
constexpr float kTileSize = 32.0f;
constexpr int kTargetCrystals = 18;
constexpr int kWispCount = 8;

enum TileId : std::uint16_t {
    TileWater = 1,
    TileSand = 2,
    TileGrass = 3,
    TileForest = 4,
    TileRock = 5,
    TileRuins = 6,
};

std::filesystem::path executableDirectory(const char* argv0) {
#if defined(_WIN32)
    wchar_t buf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return std::filesystem::path(buf).parent_path();
    }
#endif
    if (argv0 != nullptr && argv0[0] != '\0') {
        std::error_code ec;
        auto p = std::filesystem::weakly_canonical(std::filesystem::path(argv0), ec);
        if (!ec) {
            return p.parent_path();
        }
    }
    return std::filesystem::current_path();
}

float hash2D(std::int32_t ix, std::int32_t iy, std::uint64_t seed) noexcept {
    std::uint64_t h = seed ^ (static_cast<std::uint64_t>(static_cast<std::uint32_t>(ix)) * 0x9E3779B185EBCA87ULL);
    h ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(iy)) * 0xC2B2AE3D27D4EB4FULL;
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDULL;
    h ^= h >> 33;
    h *= 0xC4CEB9FE1A85EC53ULL;
    h ^= h >> 33;
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

float smoothNoise(float x, float y, std::uint64_t seed) noexcept {
    const std::int32_t ix = static_cast<std::int32_t>(std::floor(x));
    const std::int32_t iy = static_cast<std::int32_t>(std::floor(y));
    const float fx = x - static_cast<float>(ix);
    const float fy = y - static_cast<float>(iy);
    const float ux = fx * fx * (3.0f - 2.0f * fx);
    const float uy = fy * fy * (3.0f - 2.0f * fy);

    const float v00 = hash2D(ix, iy, seed);
    const float v10 = hash2D(ix + 1, iy, seed);
    const float v01 = hash2D(ix, iy + 1, seed);
    const float v11 = hash2D(ix + 1, iy + 1, seed);

    const float nx0 = v00 + (v10 - v00) * ux;
    const float nx1 = v01 + (v11 - v01) * ux;
    return nx0 + (nx1 - nx0) * uy;
}

float fbmNoise(float x, float y, std::uint64_t seed) noexcept {
    float sum = 0.0f;
    float amp = 0.55f;
    float freq = 1.0f;
    float norm = 0.0f;
    for (int oct = 0; oct < 4; ++oct) {
        sum += smoothNoise(x * freq, y * freq, seed + static_cast<std::uint64_t>(oct) * 1013ULL) * amp;
        norm += amp;
        amp *= 0.5f;
        freq *= 2.05f;
    }
    return sum / norm;
}

Matrix::ImageData buildHeroSpriteImage() {
    Matrix::ImageData img;
    img.width = 16;
    img.height = 16;
    img.rgbaPixels.resize(16u * 16u * 4u, 0u);
    auto setPx = [&](int x, int y, Matrix::Color c) {
        const std::size_t idx = (static_cast<std::size_t>(y) * 16u + static_cast<std::size_t>(x)) * 4u;
        img.rgbaPixels[idx + 0] = static_cast<std::uint8_t>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f);
        img.rgbaPixels[idx + 1] = static_cast<std::uint8_t>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f);
        img.rgbaPixels[idx + 2] = static_cast<std::uint8_t>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f);
        img.rgbaPixels[idx + 3] = static_cast<std::uint8_t>(std::clamp(c.a, 0.0f, 1.0f) * 255.0f);
    };
    const auto armor = Matrix::Color::fromRgba8(52, 196, 235);
    const auto darkArmor = Matrix::Color::fromRgba8(24, 92, 138);
    const auto visor = Matrix::Color::fromRgba8(255, 224, 110);
    const auto cloak = Matrix::Color::fromRgba8(220, 72, 92);
    for (int y = 2; y < 14; ++y) {
        for (int x = 3; x < 13; ++x) {
            const float dx = static_cast<float>(x) - 7.5f;
            const float dy = static_cast<float>(y) - 7.5f;
            if (dx * dx + dy * dy <= 34.0f) {
                setPx(x, y, (y < 6) ? armor : darkArmor);
            }
        }
    }
    for (int x = 5; x <= 10; ++x) {
        setPx(x, 5, visor);
        setPx(x, 6, visor);
    }
    for (int x = 4; x <= 11; ++x) {
        setPx(x, 12, cloak);
        setPx(x, 13, cloak);
    }
    return img;
}

Matrix::ImageData buildCrystalSpriteImage() {
    Matrix::ImageData img;
    img.width = 16;
    img.height = 16;
    img.rgbaPixels.resize(16u * 16u * 4u, 0u);
    auto setPx = [&](int x, int y, std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
        const std::size_t idx = (static_cast<std::size_t>(y) * 16u + static_cast<std::size_t>(x)) * 4u;
        img.rgbaPixels[idx + 0] = r;
        img.rgbaPixels[idx + 1] = g;
        img.rgbaPixels[idx + 2] = b;
        img.rgbaPixels[idx + 3] = a;
    };
    for (int y = 1; y < 15; ++y) {
        for (int x = 1; x < 15; ++x) {
            const int md = std::abs(x - 7) + std::abs(y - 7);
            if (md <= 5) {
                const bool core = (md <= 2);
                setPx(x, y, core ? 215u : 70u, core ? 255u : 225u, 255u, 255u);
            }
        }
    }
    return img;
}

Matrix::ImageData buildWispSpriteImage() {
    Matrix::ImageData img;
    img.width = 16;
    img.height = 16;
    img.rgbaPixels.resize(16u * 16u * 4u, 0u);
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            const float dx = static_cast<float>(x) - 7.5f;
            const float dy = static_cast<float>(y) - 7.5f;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d <= 6.8f) {
                const std::size_t idx = (static_cast<std::size_t>(y) * 16u + static_cast<std::size_t>(x)) * 4u;
                const bool eye = (y == 6 || y == 7) && (x == 5 || x == 10);
                img.rgbaPixels[idx + 0] = eye ? 255u : 210u;
                img.rgbaPixels[idx + 1] = eye ? 240u : 55u;
                img.rgbaPixels[idx + 2] = eye ? 120u : 135u;
                img.rgbaPixels[idx + 3] = static_cast<std::uint8_t>(std::clamp((1.0f - d / 7.2f) * 2.1f, 0.2f, 1.0f) * 255.0f);
            }
        }
    }
    return img;
}

Matrix::ImageData buildTilesetImage() {
    // 4x2 tileset (each cell 16x16 => 64x32 total). Tile IDs 0..7 map to slots 0..7.
    Matrix::ImageData img;
    img.width = 64;
    img.height = 32;
    img.rgbaPixels.resize(64u * 32u * 4u, 255u);

    auto fillCell = [&](int col, int row, Matrix::Color base, Matrix::Color accent, int patternKind) {
        for (int py = 0; py < 16; ++py) {
            for (int px = 0; px < 16; ++px) {
                const int gx = col * 16 + px;
                const int gy = row * 16 + py;
                const float h = hash2D(gx, gy, 777ULL + static_cast<std::uint64_t>(col * 31 + row));
                bool useAccent = false;
                if (patternKind == 1) { // Water ripples
                    useAccent = ((py % 4 == 1) && ((px + py) % 5 < 2));
                } else if (patternKind == 2) { // Pebbles / sand
                    useAccent = (h > 0.82f);
                } else if (patternKind == 3) { // Grass blades
                    useAccent = (h > 0.78f && (px % 2 == 0));
                } else if (patternKind == 4) { // Forest canopy flecks
                    const int dx = px - 8;
                    const int dy = py - 8;
                    useAccent = (dx * dx + dy * dy < 36) || (h > 0.85f);
                } else if (patternKind == 5) { // Rock ridges
                    useAccent = (px == 0 || py == 0 || ((px + py) % 7 == 0 && h > 0.45f));
                } else if (patternKind == 6) { // Ruins stone tiles
                    useAccent = (px == 0 || py == 0 || px == 15 || py == 15 || (px == 8 && py < 8));
                }
                const Matrix::Color chosen = useAccent ? accent : base;
                const float jitter = (h - 0.5f) * 0.06f;
                const std::size_t idx = (static_cast<std::size_t>(gy) * 64u + static_cast<std::size_t>(gx)) * 4u;
                img.rgbaPixels[idx + 0] = static_cast<std::uint8_t>(std::clamp(chosen.r + jitter, 0.0f, 1.0f) * 255.0f);
                img.rgbaPixels[idx + 1] = static_cast<std::uint8_t>(std::clamp(chosen.g + jitter, 0.0f, 1.0f) * 255.0f);
                img.rgbaPixels[idx + 2] = static_cast<std::uint8_t>(std::clamp(chosen.b + jitter, 0.0f, 1.0f) * 255.0f);
                img.rgbaPixels[idx + 3] = 255u;
            }
        }
    };

    fillCell(0, 0, Matrix::Color::black(), Matrix::Color::black(), 0);
    fillCell(1, 0, Matrix::Color::fromRgba8(28, 72, 138), Matrix::Color::fromRgba8(58, 122, 198), 1);   // 1: Water
    fillCell(2, 0, Matrix::Color::fromRgba8(194, 172, 112), Matrix::Color::fromRgba8(216, 195, 136), 2); // 2: Sand
    fillCell(3, 0, Matrix::Color::fromRgba8(58, 132, 74), Matrix::Color::fromRgba8(84, 166, 92), 3);     // 3: Grass
    fillCell(0, 1, Matrix::Color::fromRgba8(36, 92, 54), Matrix::Color::fromRgba8(24, 68, 40), 4);       // 4: Forest
    fillCell(1, 1, Matrix::Color::fromRgba8(92, 96, 112), Matrix::Color::fromRgba8(130, 136, 154), 5);   // 5: Rock
    fillCell(2, 1, Matrix::Color::fromRgba8(116, 122, 138), Matrix::Color::fromRgba8(74, 80, 96), 6);    // 6: Ruins
    fillCell(3, 1, Matrix::Color::white(), Matrix::Color::white(), 0);
    return img;
}

bool writeBinaryFile(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary);
    if (!out.is_open()) {
        return false;
    }
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

int exportGeneratedAssets(const std::filesystem::path& projectRoot) {
    const auto heroPng = Matrix::ImageLoader::encodePng(buildHeroSpriteImage());
    const auto crystalPng = Matrix::ImageLoader::encodePng(buildCrystalSpriteImage());
    const auto wispPng = Matrix::ImageLoader::encodePng(buildWispSpriteImage());
    const auto tilesetPng = Matrix::ImageLoader::encodePng(buildTilesetImage());
    if (!heroPng || !crystalPng || !wispPng || !tilesetPng) {
        return 1;
    }
    if (!writeBinaryFile(projectRoot / "assets/hero.png", heroPng.value()) ||
        !writeBinaryFile(projectRoot / "assets/crystal.png", crystalPng.value()) ||
        !writeBinaryFile(projectRoot / "assets/wisp.png", wispPng.value()) ||
        !writeBinaryFile(projectRoot / "assets/tileset.png", tilesetPng.value())) {
        return 1;
    }

    Matrix::Scene metaScene("ProceduralWorldTemplate");
    auto cam = metaScene.createEntity("MainCamera");
    metaScene.world().add<Matrix::ECS::CameraComponent>(cam, Matrix::ECS::CameraComponent{1.25f, true, false});
    auto spawner = metaScene.createEntity("SanctuaryBeacon");
    auto& sp = metaScene.world().add<Matrix::ECS::SpriteComponent>(spawner, Matrix::ECS::SpriteComponent{});
    sp.texturePath = "assets/crystal.png";
    sp.size = {28.0f, 28.0f};
    if (!metaScene.saveTextFile((projectRoot / "scenes/world_template.matrixscene").string())) {
        return 1;
    }
    return 0;
}

struct CrystalNode {
    Matrix::Vec2 position{};
    bool collected = false;
    float bobPhase = 0.0f;
};

struct ShadowWisp {
    Matrix::Vec2 position{};
    Matrix::Vec2 velocity{};
    Matrix::Vec2 patrolTarget{};
    std::vector<Matrix::Vec2> path;
    std::size_t pathIndex = 0;
    float repathTimer = 0.0f;
};

class ProceduralWorldGame final : public Matrix::IApplication {
public:
    ProceduralWorldGame(std::filesystem::path exeDir, std::uint64_t initialSeed)
        : exeDir_(std::move(exeDir)), worldSeed_(initialSeed) {}

    Matrix::Result<void> onInitialize(Matrix::Engine& engine) override {
        engine.input().bindAction("Quit", Matrix::InputBinding::fromKey(Matrix::KeyCode::Escape));
        engine.input().bindAction("Dash", Matrix::InputBinding::fromKey(Matrix::KeyCode::Space));
        engine.input().bindAction("Regen", Matrix::InputBinding::fromKey(Matrix::KeyCode::G));
        engine.input().bindAction("Torch", Matrix::InputBinding::fromKey(Matrix::KeyCode::L));

        // Mount game.matrixpack if co-located next to the executable or cwd
        const std::filesystem::path exePack = exeDir_ / "game.matrixpack";
        if (std::filesystem::exists(exePack)) {
            (void)Matrix::AssetVFS::mountPackFile(exePack.string());
        } else if (std::filesystem::exists("game.matrixpack")) {
            (void)Matrix::AssetVFS::mountPackFile("game.matrixpack");
        }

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
        if (auto res = renderer_->initialize(); !res) {
            return res;
        }

        loadGameTextures();
        (void)audio_.initialize(engine.config().headless);
        sfxPickup_ = audio_.createTone(660.0f, 0.16f, 0.35f, false);
        sfxDash_ = audio_.createTone(260.0f, 0.12f, 0.28f, true);
        sfxHurt_ = audio_.createTone(135.0f, 0.22f, 0.40f, true);
        sfxWin_ = audio_.createTone(880.0f, 0.45f, 0.35f, false);

        registerTileDefinitions();
        setupParticleEmitter();

        worldCam_.setViewport(rhi_->swapchainWidth(), rhi_->swapchainHeight());
        worldCam_.zoom = 1.35f;
        hudCam_.setViewport(rhi_->swapchainWidth(), rhi_->swapchainHeight());

        generateWorld(worldSeed_);
        return Matrix::Result<void>::ok();
    }

    void onEvent(Matrix::Engine& /*engine*/, const Matrix::PlatformEvent& ev) override {
        if (ev.type == Matrix::PlatformEventType::WindowResized && rhi_) {
            (void)rhi_->resizeSwapchain(ev.data.resize.width, ev.data.resize.height);
            worldCam_.setViewport(ev.data.resize.width, ev.data.resize.height);
            hudCam_.setViewport(ev.data.resize.width, ev.data.resize.height);
        }
    }

    void onFixedUpdate(Matrix::Engine& engine, double fixedDt) override {
        const float dt = static_cast<float>(fixedDt);
        elapsed_ += fixedDt;

        if (engine.input().isActionPressed("Quit")) {
            engine.requestShutdown();
            return;
        }
        if (engine.input().isActionPressed("Torch")) {
            torchEnabled_ = !torchEnabled_;
        }
        if (engine.input().isActionPressed("Regen")) {
            worldSeed_ = (worldSeed_ * 6364136223846793005ULL) + 1442695040888963407ULL;
            generateWorld(worldSeed_);
            audio_.play(sfxWin_, {Matrix::Audio::AudioBus::UI, 0.35f});
            return;
        }

        if (engine.input().isKeyDown(Matrix::KeyCode::Q)) {
            worldCam_.zoom = std::max(0.6f, worldCam_.zoom - 0.9f * dt);
        }
        if (engine.input().isKeyDown(Matrix::KeyCode::E)) {
            worldCam_.zoom = std::min(2.6f, worldCam_.zoom + 0.9f * dt);
        }

        // Player movement vector
        Matrix::Vec2 moveDir{0.0f, 0.0f};
        if (engine.input().isKeyDown(Matrix::KeyCode::W) || engine.input().isKeyDown(Matrix::KeyCode::Up)) moveDir.y -= 1.0f;
        if (engine.input().isKeyDown(Matrix::KeyCode::S) || engine.input().isKeyDown(Matrix::KeyCode::Down)) moveDir.y += 1.0f;
        if (engine.input().isKeyDown(Matrix::KeyCode::A) || engine.input().isKeyDown(Matrix::KeyCode::Left)) moveDir.x -= 1.0f;
        if (engine.input().isKeyDown(Matrix::KeyCode::D) || engine.input().isKeyDown(Matrix::KeyCode::Right)) moveDir.x += 1.0f;
        const float mLen = std::sqrt(moveDir.x * moveDir.x + moveDir.y * moveDir.y);
        if (mLen > 1e-4f) {
            moveDir = moveDir / mLen;
            facingDir_ = moveDir;
        }

        const bool sprinting = (engine.input().isKeyDown(Matrix::KeyCode::LeftShift) ||
                                engine.input().isKeyDown(Matrix::KeyCode::RightShift)) && stamina_ > 5.0f;
        const float maxSpeed = sprinting ? 290.0f : 210.0f;
        if (sprinting && mLen > 0.1f) {
            stamina_ = std::max(0.0f, stamina_ - 28.0f * dt);
        } else {
            stamina_ = std::min(100.0f, stamina_ + 22.0f * dt);
        }

        if (engine.input().isActionPressed("Dash") && dashCooldown_ <= 0.0f && stamina_ >= 25.0f) {
            stamina_ -= 25.0f;
            dashCooldown_ = 0.65f;
            invulnTimer_ = std::max(invulnTimer_, 0.25f);
            phys_->applyImpulse(playerBody_, facingDir_ * 420.0f);
            emitBurstAt(phys_->position(playerBody_), Matrix::Color::cyan(), 18u);
            audio_.play(sfxDash_, {Matrix::Audio::AudioBus::SFX, 0.45f});
        }
        dashCooldown_ = std::max(0.0f, dashCooldown_ - dt);
        invulnTimer_ = std::max(0.0f, invulnTimer_ - dt);

        Matrix::Vec2 curVel = phys_->velocity(playerBody_);
        const Matrix::Vec2 targetVel = moveDir * maxSpeed;
        const float accelBlend = std::clamp(12.0f * dt, 0.0f, 1.0f);
        curVel.x += (targetVel.x - curVel.x) * accelBlend;
        curVel.y += (targetVel.y - curVel.y) * accelBlend;
        phys_->setVelocity(playerBody_, curVel);

        phys_->step(dt);

        const Matrix::Vec2 pPos = phys_->position(playerBody_);
        audio_.setListenerPosition(pPos);

        // Crystal pickups
        for (auto& c : crystals_) {
            if (c.collected) {
                continue;
            }
            const Matrix::Vec2 d = c.position - pPos;
            if ((d.x * d.x + d.y * d.y) <= 28.0f * 28.0f) {
                c.collected = true;
                ++crystalsCollected_;
                ++totalScore_;
                hp_ = std::min(100, hp_ + 10);
                emitBurstAt(c.position, Matrix::Color::fromRgba8(90, 255, 245), 24u);
                Matrix::Audio::PlayParams ap;
                ap.bus = Matrix::Audio::AudioBus::SFX;
                ap.volume = 0.65f;
                ap.pitch = 0.85f + 0.05f * static_cast<float>(crystalsCollected_);
                ap.spatial = true;
                ap.position = c.position;
                audio_.play(sfxPickup_, ap);
                if (crystalsCollected_ >= static_cast<int>(crystals_.size())) {
                    worldCleared_ = true;
                    audio_.play(sfxWin_, {Matrix::Audio::AudioBus::UI, 0.7f});
                }
            }
        }

        // Shadow Wisp A* pursuit & hazard contact
        for (auto& w : wisps_) {
            const Matrix::Vec2 toPlayer = pPos - w.position;
            const float distSq = toPlayer.x * toPlayer.x + toPlayer.y * toPlayer.y;
            w.repathTimer -= dt;
            if (w.repathTimer <= 0.0f) {
                w.repathTimer = (distSq < 420.0f * 420.0f) ? 0.35f : 1.5f;
                const Matrix::Vec2 goal = (distSq < 420.0f * 420.0f) ? pPos : w.patrolTarget;
                w.path = navGrid_.findWorldPath(w.position, goal, true);
                w.pathIndex = (w.path.size() > 1u) ? 1u : 0u;
            }
            Matrix::Vec2 steerTarget = (w.pathIndex < w.path.size()) ? w.path[w.pathIndex] : pPos;
            const Matrix::Vec2 toWp = steerTarget - w.position;
            if ((toWp.x * toWp.x + toWp.y * toWp.y) < 16.0f * 16.0f && (w.pathIndex + 1u) < w.path.size()) {
                ++w.pathIndex;
                steerTarget = w.path[w.pathIndex];
            }
            const float speed = (distSq < 420.0f * 420.0f) ? 115.0f : 65.0f;
            const Matrix::Vec2 desired = Matrix::Navigation::Steering::seek(w.position, w.velocity, steerTarget, speed);
            w.velocity = desired;
            const Matrix::Vec2 nextPos = w.position + w.velocity * dt;
            const auto tileCoord = navGrid_.worldToGrid(nextPos);
            if (!navGrid_.isBlocked(tileCoord.x, tileCoord.y)) {
                w.position = nextPos;
            } else {
                w.repathTimer = 0.0f;
            }

            if (distSq <= 24.0f * 24.0f && invulnTimer_ <= 0.0f) {
                invulnTimer_ = 0.9f;
                hp_ = std::max(0, hp_ - 15);
                screenFx_.triggerShake(0.25f, 8.0f);
                const float dLen = std::max(1.0f, std::sqrt(distSq));
                phys_->applyImpulse(playerBody_, (pPos - w.position) * (320.0f / dLen));
                emitBurstAt(pPos, Matrix::Color::fromRgba8(255, 80, 90), 20u);
                audio_.play(sfxHurt_, {Matrix::Audio::AudioBus::SFX, 0.7f});
                if (hp_ <= 0) {
                    // Respawn cleanly in central sanctuary with fresh seed
                    generateWorld(worldSeed_);
                    return;
                }
            }
        }

        particles_.update(dt);
    }

    void onRender(Matrix::Engine& /*engine*/, double alpha) override {
        const float a = static_cast<float>(alpha);
        const Matrix::Vec2 playerPos = phys_->interpolatedPosition(playerBody_, a);
        const Matrix::Vec2 shake = screenFx_.updateShakeOffset(1.0f / 60.0f, ++frameIdx_);
        worldCam_.position = {
            worldCam_.position.x + (playerPos.x - worldCam_.position.x) * 0.14f + shake.x,
            worldCam_.position.y + (playerPos.y - worldCam_.position.y) * 0.14f + shake.y,
        };

        // Pass 1: World tiles, crystals, wisps, hero, particles
        renderer_->beginScene(worldCam_, Matrix::SortMode::LayerAndTexture);
        tilemap_.render(*renderer_, worldCam_, tilesetTex_, 4u, elapsed_, -5);

        for (const auto& c : crystals_) {
            if (c.collected) {
                continue;
            }
            Matrix::SpriteDesc cs;
            cs.texture = crystalTex_;
            cs.position = {c.position.x, c.position.y + std::sin(static_cast<float>(elapsed_) * 3.2f + c.bobPhase) * 3.5f};
            cs.size = {24.0f, 24.0f};
            cs.rotationRadians = static_cast<float>(elapsed_) * 1.6f + c.bobPhase;
            cs.layer = 1;
            renderer_->drawSprite(cs);
        }

        for (const auto& w : wisps_) {
            Matrix::SpriteDesc ws;
            ws.texture = wispTex_;
            ws.position = w.position;
            ws.size = {26.0f, 26.0f};
            ws.layer = 2;
            renderer_->drawSprite(ws);
        }

        Matrix::SpriteDesc heroSprite;
        heroSprite.texture = heroTex_;
        heroSprite.position = playerPos;
        heroSprite.size = {28.0f, 28.0f};
        heroSprite.color = (invulnTimer_ > 0.0f && (static_cast<int>(elapsed_ * 20.0) & 1))
                               ? Matrix::Color::fromRgba8(255, 110, 110)
                               : Matrix::Color::white();
        heroSprite.layer = 3;
        renderer_->drawSprite(heroSprite);

        particles_.render(*renderer_);

        // Lighting overlay
        lighting_.lights.clear();
        lighting_.ambientColor = {0.06f, 0.08f, 0.15f, torchEnabled_ ? 0.36f : 0.22f};
        if (torchEnabled_) {
            lighting_.lights.push_back({playerPos, 240.0f, Matrix::Color::amber(), 0.78f});
        }
        for (const auto& c : crystals_) {
            if (!c.collected) {
                lighting_.lights.push_back({c.position, 110.0f, Matrix::Color::cyan(), 0.55f});
            }
        }
        for (const auto& w : wisps_) {
            lighting_.lights.push_back({w.position, 85.0f, Matrix::Color::fromRgba8(230, 80, 180), 0.45f});
        }
        lighting_.renderLightsOverlay(*renderer_, worldCam_, 15);
        (void)renderer_->endScene();

        // Screen-space HUD + Live Procedural Minimap
        drawHud(playerPos);
    }

    void onShutdown(Matrix::Engine& /*engine*/) noexcept override {
        if (renderer_) {
            renderer_->destroyTexture(heroTex_);
            renderer_->destroyTexture(crystalTex_);
            renderer_->destroyTexture(wispTex_);
            renderer_->destroyTexture(tilesetTex_);
            renderer_->shutdown();
            renderer_.reset();
        }
        rhi_.reset();
        audio_.shutdown();
        Matrix::AssetVFS::clearMounts();
    }

    [[nodiscard]] int crystalsCollected() const noexcept { return crystalsCollected_; }

private:
    void loadGameTextures() {
        auto loadOrFallback = [&](const char* path, const Matrix::ImageData& fallbackImg) {
            auto res = renderer_->loadTextureFromFile(path, Matrix::RHI::FilterMode::Nearest);
            if (res) {
                return res.value();
            }
            return renderer_->createTextureFromRgba(
                fallbackImg.width, fallbackImg.height, fallbackImg.rgbaPixels.data(), Matrix::RHI::FilterMode::Nearest)
                .value();
        };
        heroTex_ = loadOrFallback("assets/hero.png", buildHeroSpriteImage());
        crystalTex_ = loadOrFallback("assets/crystal.png", buildCrystalSpriteImage());
        wispTex_ = loadOrFallback("assets/wisp.png", buildWispSpriteImage());
        tilesetTex_ = loadOrFallback("assets/tileset.png", buildTilesetImage());
    }

    void registerTileDefinitions() {
        tilemap_.registerTile({TileWater, true, false, 1, 0.0f, Matrix::Color::white()});
        tilemap_.registerTile({TileSand, false, false, 1, 0.0f, Matrix::Color::white()});
        tilemap_.registerTile({TileGrass, false, false, 1, 0.0f, Matrix::Color::white()});
        tilemap_.registerTile({TileForest, false, false, 1, 0.0f, Matrix::Color::white()});
        tilemap_.registerTile({TileRock, true, false, 1, 0.0f, Matrix::Color::white()});
        tilemap_.registerTile({TileRuins, false, false, 1, 0.0f, Matrix::Color::white()});
    }

    void setupParticleEmitter() {
        Matrix::Particles::ParticleEmitterConfig pc;
        pc.shape = Matrix::Particles::EmissionShape::Circle;
        pc.shapeRadius = 10.0f;
        pc.emissionRate = 0.0f;
        pc.minSpeed = 40.0f;
        pc.maxSpeed = 160.0f;
        pc.minLife = 0.25f;
        pc.maxLife = 0.55f;
        pc.startSize = 7.0f;
        pc.endSize = 1.5f;
        pc.gravity = {0.0f, 0.0f};
        pc.layer = 6;
        particles_.setConfig(pc);
    }

    void emitBurstAt(Matrix::Vec2 pos, Matrix::Color col, std::uint32_t count) {
        auto cfg = particles_.config();
        cfg.position = pos;
        cfg.startColor = col;
        cfg.endColor = {col.r, col.g, col.b, 0.0f};
        particles_.setConfig(cfg);
        particles_.burst(count);
    }

    const char* biomeName(std::uint16_t tid) const noexcept {
        switch (tid) {
        case TileWater: return "DEEP WATER";
        case TileSand: return "SAND SHORE";
        case TileGrass: return "MEADOW";
        case TileForest: return "ANCIENT FOREST";
        case TileRock: return "MOUNTAIN";
        case TileRuins: return "SANCTUARY";
        default: return "UNKNOWN";
        }
    }

    Matrix::Color minimapColor(std::uint16_t tid) const noexcept {
        switch (tid) {
        case TileWater: return Matrix::Color::fromRgba8(32, 82, 158);
        case TileSand: return Matrix::Color::fromRgba8(198, 176, 114);
        case TileGrass: return Matrix::Color::fromRgba8(64, 146, 82);
        case TileForest: return Matrix::Color::fromRgba8(36, 98, 56);
        case TileRock: return Matrix::Color::fromRgba8(105, 112, 128);
        case TileRuins: return Matrix::Color::fromRgba8(136, 142, 160);
        default: return Matrix::Color::black();
        }
    }

    void generateWorld(std::uint64_t seed) {
        tilemap_ = Matrix::Tilemap::TileMap{kTileSize, kTileSize, Matrix::Tilemap::MapProjection::Orthogonal};
        registerTileDefinitions();
        navGrid_ = Matrix::Navigation::NavGrid(static_cast<std::uint32_t>(kMapWidth),
                                               static_cast<std::uint32_t>(kMapHeight),
                                               kTileSize);
        phys_ = Matrix::Physics2D::createPhysicsWorld2D({{0.0f, 0.0f}, 6, 2, 1.0f});
        crystals_.clear();
        wisps_.clear();
        particles_.clear();
        crystalsCollected_ = 0;
        worldCleared_ = false;
        hp_ = 100;
        stamina_ = 100.0f;

        const std::int32_t cx = kMapWidth / 2;
        const std::int32_t cy = kMapHeight / 2;

        for (std::int32_t y = 0; y < kMapHeight; ++y) {
            for (std::int32_t x = 0; x < kMapWidth; ++x) {
                const float nx = static_cast<float>(x) * 0.075f;
                const float ny = static_cast<float>(y) * 0.075f;
                const float elev = fbmNoise(nx, ny, seed);
                const float moist = fbmNoise(nx + 41.3f, ny - 19.7f, seed ^ 0x55AA55AAULL);

                const float edgeDistX = static_cast<float>(std::min(x, kMapWidth - 1 - x)) / 6.0f;
                const float edgeDistY = static_cast<float>(std::min(y, kMapHeight - 1 - y)) / 6.0f;
                const float borderFalloff = std::clamp(std::min(edgeDistX, edgeDistY), 0.0f, 1.0f);
                const float finalElev = elev * (0.35f + 0.65f * borderFalloff);

                std::uint16_t tid = TileGrass;
                const int dCenter = std::abs(x - cx) + std::abs(y - cy);
                if (x == 0 || y == 0 || x == kMapWidth - 1 || y == kMapHeight - 1) {
                    tid = TileRock;
                } else if (dCenter <= 5) {
                    tid = TileRuins;
                } else if (finalElev < 0.36f) {
                    tid = TileWater;
                } else if (finalElev < 0.43f) {
                    tid = TileSand;
                } else if (finalElev > 0.69f) {
                    tid = TileRock;
                } else if (moist > 0.52f) {
                    tid = TileForest;
                }

                tilemap_.setTile(x, y, tid);
                const bool blocked = (tid == TileWater || tid == TileRock);
                navGrid_.setBlocked(x, y, blocked);
            }
        }

        // Merge horizontal solid runs into Physics2D static box colliders
        for (std::int32_t y = 0; y < kMapHeight; ++y) {
            std::int32_t runStart = -1;
            for (std::int32_t x = 0; x <= kMapWidth; ++x) {
                const bool solid = (x < kMapWidth) && tilemap_.isSolid(x, y);
                if (solid && runStart < 0) {
                    runStart = x;
                } else if (!solid && runStart >= 0) {
                    const std::int32_t runLen = x - runStart;
                    const float minX = static_cast<float>(runStart) * kTileSize;
                    const float w = static_cast<float>(runLen) * kTileSize;
                    Matrix::Physics2D::RigidBodyDesc wall;
                    wall.type = Matrix::Physics2D::BodyType::Static;
                    wall.position = {minX + w * 0.5f, static_cast<float>(y) * kTileSize + kTileSize * 0.5f};
                    wall.shapes.push_back({Matrix::Physics2D::ShapeType::Box, {}, {w * 0.5f, kTileSize * 0.5f}});
                    (void)phys_->createBody(wall);
                    runStart = -1;
                }
            }
        }

        // Player body in sanctuary center
        const Matrix::Vec2 spawnPos{static_cast<float>(cx) * kTileSize + kTileSize * 0.5f,
                                    static_cast<float>(cy) * kTileSize + kTileSize * 0.5f};
        Matrix::Physics2D::RigidBodyDesc pDesc;
        pDesc.type = Matrix::Physics2D::BodyType::Dynamic;
        pDesc.position = spawnPos;
        pDesc.gravityScale = 0.0f;
        pDesc.fixedRotation = true;
        Matrix::Physics2D::ColliderShape2D pShape;
        pShape.type = Matrix::Physics2D::ShapeType::Circle;
        pShape.radius = 12.0f;
        pShape.material.friction = 0.05f;
        pDesc.shapes.push_back(pShape);
        playerBody_ = phys_->createBody(pDesc);
        worldCam_.position = spawnPos;

        Matrix::Navigation::DeterministicRng rng(seed ^ 0xA5A5A5A512345678ULL);
        auto pickWalkableTile = [&](int minDistFromSpawn) -> Matrix::Vec2 {
            for (int attempt = 0; attempt < 400; ++attempt) {
                const int tx = rng.rangeInt(2, kMapWidth - 3);
                const int ty = rng.rangeInt(2, kMapHeight - 3);
                if (!navGrid_.isBlocked(tx, ty) &&
                    (std::abs(tx - cx) + std::abs(ty - cy)) >= minDistFromSpawn) {
                    return navGrid_.gridToWorld({tx, ty});
                }
            }
            return spawnPos + Matrix::Vec2{96.0f, 0.0f};
        };

        for (int i = 0; i < kTargetCrystals; ++i) {
            crystals_.push_back({pickWalkableTile(6), false, rng.nextFloat01() * 6.28f});
        }
        for (int i = 0; i < kWispCount; ++i) {
            const Matrix::Vec2 wp = pickWalkableTile(12);
            wisps_.push_back({wp, {0.0f, 0.0f}, pickWalkableTile(8), {}, 0, rng.nextFloat01() * 0.5f});
        }
    }

    void drawHud(Matrix::Vec2 playerPos) {
        const float w = static_cast<float>(rhi_->swapchainWidth());
        const float h = static_cast<float>(rhi_->swapchainHeight());
        const float left = -w * 0.5f;
        const float top = -h * 0.5f;

        renderer_->beginScene(hudCam_, Matrix::SortMode::LayerAndDepth);

        // Top-left status card
        renderer_->drawQuad({left + 210.0f, top + 64.0f}, {400.0f, 108.0f},
                            Matrix::Color::fromRgba8(12, 16, 26, 215), 0.0f, 20);
        renderer_->drawRectOutline({left + 10.0f, top + 10.0f, 400.0f, 108.0f}, 2.0f,
                                   Matrix::Color::fromRgba8(65, 185, 225, 220), 21);

        char line1[128];
        std::snprintf(line1, sizeof(line1), "CREST PROCEDURAL WORLD | SEED %llu",
                      static_cast<unsigned long long>(worldSeed_ % 1000000ULL));
        renderer_->drawText(line1, {left + 22.0f, top + 20.0f}, 1.7f, Matrix::Color::cyan(), 22);

        const auto tileUnder = tilemap_.worldToTile(playerPos);
        const char* bName = biomeName(tilemap_.getTile(tileUnder.first, tileUnder.second));
        char line2[128];
        std::snprintf(line2, sizeof(line2), "CRYSTALS: %d/%d  SCORE: %d  BIOME: %s",
                      crystalsCollected_, static_cast<int>(crystals_.size()), totalScore_, bName);
        renderer_->drawText(line2, {left + 22.0f, top + 44.0f}, 1.5f, Matrix::Color::white(), 22);

        // HP & Stamina bars
        renderer_->drawQuad({left + 122.0f, top + 74.0f}, {200.0f, 12.0f},
                            Matrix::Color::fromRgba8(40, 20, 24, 220), 0.0f, 22);
        const float hpW = 200.0f * (static_cast<float>(hp_) / 100.0f);
        if (hpW > 0.5f) {
            renderer_->drawQuad({left + 22.0f + hpW * 0.5f, top + 74.0f}, {hpW, 12.0f},
                                Matrix::Color::fromRgba8(230, 75, 95), 0.0f, 23);
        }
        renderer_->drawText("HP", {left + 230.0f, top + 68.0f}, 1.5f, Matrix::Color::white(), 23);

        renderer_->drawQuad({left + 122.0f, top + 96.0f}, {200.0f, 10.0f},
                            Matrix::Color::fromRgba8(20, 32, 42, 220), 0.0f, 22);
        const float stamW = 200.0f * (stamina_ / 100.0f);
        if (stamW > 0.5f) {
            renderer_->drawQuad({left + 22.0f + stamW * 0.5f, top + 96.0f}, {stamW, 10.0f},
                                Matrix::Color::fromRgba8(75, 225, 210), 0.0f, 23);
        }
        renderer_->drawText("DASH", {left + 230.0f, top + 90.0f}, 1.5f, Matrix::Color::white(), 23);

        if (worldCleared_) {
            renderer_->drawText("ALL CRYSTALS COLLECTED! PRESS [G] FOR NEW WORLD SEED",
                                {left + 22.0f, top + 130.0f}, 1.8f, Matrix::Color::amber(), 24);
        }

        // Top-right 80x80 procedural minimap (2px per tile -> 160x160)
        const float mapW = static_cast<float>(kMapWidth) * 2.0f;
        const float mapH = static_cast<float>(kMapHeight) * 2.0f;
        const float mapX = (w * 0.5f) - mapW - 14.0f;
        const float mapY = top + 14.0f;
        renderer_->drawQuad({mapX + mapW * 0.5f, mapY + mapH * 0.5f}, {mapW + 6.0f, mapH + 6.0f},
                            Matrix::Color::fromRgba8(10, 14, 22, 225), 0.0f, 20);
        for (std::int32_t y = 0; y < kMapHeight; y += 2) {
            for (std::int32_t x = 0; x < kMapWidth; x += 2) {
                const Matrix::Color mc = minimapColor(tilemap_.getTile(x, y));
                renderer_->drawQuad({mapX + static_cast<float>(x) * 2.0f + 2.0f,
                                     mapY + static_cast<float>(y) * 2.0f + 2.0f},
                                    {4.0f, 4.0f}, mc, 0.0f, 21);
            }
        }
        for (const auto& c : crystals_) {
            if (c.collected) continue;
            const auto tc = tilemap_.worldToTile(c.position);
            renderer_->drawQuad({mapX + static_cast<float>(tc.first) * 2.0f,
                                 mapY + static_cast<float>(tc.second) * 2.0f},
                                {4.0f, 4.0f}, Matrix::Color::cyan(), 0.0f, 22);
        }
        const auto ptc = tilemap_.worldToTile(playerPos);
        renderer_->drawQuad({mapX + static_cast<float>(ptc.first) * 2.0f,
                             mapY + static_cast<float>(ptc.second) * 2.0f},
                            {5.0f, 5.0f}, Matrix::Color::white(), 0.0f, 23);

        renderer_->drawText("WASD:MOVE  SHIFT:SPRINT  SPACE:DASH  L:TORCH  G:NEW SEED  Q/E:ZOOM  ESC:QUIT",
                            {left + 16.0f, (h * 0.5f) - 24.0f}, 1.4f, Matrix::Color::fromRgba8(190, 210, 235), 24);

        (void)renderer_->endScene();
    }

    std::filesystem::path exeDir_;
    std::uint64_t worldSeed_ = 0x20261201ULL;

    std::unique_ptr<Matrix::RHI::IRHIDevice> rhi_;
    std::unique_ptr<Matrix::Renderer2D> renderer_;
    std::unique_ptr<Matrix::Physics2D::IPhysicsWorld2D> phys_;
    Matrix::Physics2D::BodyHandle playerBody_{};
    Matrix::Tilemap::TileMap tilemap_{kTileSize, kTileSize, Matrix::Tilemap::MapProjection::Orthogonal};
    Matrix::Navigation::NavGrid navGrid_{static_cast<std::uint32_t>(kMapWidth),
                                         static_cast<std::uint32_t>(kMapHeight),
                                         kTileSize};

    Matrix::Audio::AudioEngine audio_;
    Matrix::Audio::SoundHandle sfxPickup_{};
    Matrix::Audio::SoundHandle sfxDash_{};
    Matrix::Audio::SoundHandle sfxHurt_{};
    Matrix::Audio::SoundHandle sfxWin_{};

    Matrix::Particles::ParticleEmitter particles_;
    Matrix::Lighting2D lighting_;
    Matrix::ScreenEffects2D screenFx_;

    Matrix::Texture2D heroTex_{};
    Matrix::Texture2D crystalTex_{};
    Matrix::Texture2D wispTex_{};
    Matrix::Texture2D tilesetTex_{};

    Matrix::Camera2D worldCam_;
    Matrix::Camera2D hudCam_;

    std::vector<CrystalNode> crystals_;
    std::vector<ShadowWisp> wisps_;
    Matrix::Vec2 facingDir_{1.0f, 0.0f};
    double elapsed_ = 0.0;
    std::uint64_t frameIdx_ = 0;
    int hp_ = 100;
    float stamina_ = 100.0f;
    float dashCooldown_ = 0.0f;
    float invulnTimer_ = 0.0f;
    int crystalsCollected_ = 0;
    int totalScore_ = 0;
    bool torchEnabled_ = true;
    bool worldCleared_ = false;
};

} // namespace

int main(int argc, char** argv) {
    bool headless = false;
    std::uint64_t maxFrames = 0;
    std::uint64_t seed = Matrix::Clock::nowNanoseconds() ^ 0x9E3779B97F4A7C15ULL;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--export-assets") == 0 && (i + 1) < argc) {
            return exportGeneratedAssets(std::filesystem::path(argv[++i]));
        } else if (std::strcmp(argv[i], "--headless") == 0) {
            headless = true;
            if (maxFrames == 0) {
                maxFrames = 120;
            }
        } else if (std::strcmp(argv[i], "--frames") == 0 && (i + 1) < argc) {
            maxFrames = static_cast<std::uint64_t>(std::strtoull(argv[++i], nullptr, 10));
        } else if (std::strcmp(argv[i], "--seed") == 0 && (i + 1) < argc) {
            seed = static_cast<std::uint64_t>(std::strtoull(argv[++i], nullptr, 10));
        }
    }

    Matrix::EngineConfig cfg;
    cfg.appName = "Game1Test - Procedural World";
    cfg.window.title = "Matrix Engine :: Procedural World (game1Test)";
    cfg.window.width = 1280;
    cfg.window.height = 720;
    cfg.headless = headless;
    cfg.logToConsole = headless;
    cfg.maxFrames = maxFrames;
    cfg.pacing.targetFps = headless ? 0u : 60u;

    ProceduralWorldGame game(executableDirectory(argc > 0 ? argv[0] : nullptr), seed);
    Matrix::Engine engine;
    if (auto initRes = engine.initialize(cfg, &game); !initRes) {
        MATRIX_LOG_ERROR("Game1Test", initRes.error().message);
        return 1;
    }
    if (auto runRes = engine.run(); !runRes) {
        MATRIX_LOG_ERROR("Game1Test", runRes.error().message);
        engine.shutdown();
        return 1;
    }
    engine.shutdown();
    return 0;
}
