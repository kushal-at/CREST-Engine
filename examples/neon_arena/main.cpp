#include "arena.hpp"

#include "matrix/core/engine.hpp"
#include "matrix/physics3d/physics3d.hpp"
#include "matrix/scene/scene.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace {

using namespace Matrix;
using namespace Neon;

constexpr Color cyan = Color::fromRgba8(119, 173, 166);
constexpr Color red = Color::fromRgba8(196, 80, 54);
constexpr Color violet = Color::fromRgba8(179, 155, 104);
constexpr Color gold = Color::fromRgba8(221, 161, 59);
constexpr Color white = Color::fromRgba8(224, 241, 250);
constexpr Color muted = Color::fromRgba8(127, 161, 187);
constexpr Color ink = Color::fromRgba8(8, 12, 22);
constexpr Color armor = Color::fromRgba8(103, 112, 105);
constexpr std::array<Vec2, 4> defaultPortals{{{-16, 8}, {16, 8}, {-16, -8}, {16, -8}}};
constexpr std::array cueNames{"pulse", "scatter", "hit", "break", "dash", "special",
                              "pickup", "upgrade", "boss", "pillar"};
constexpr float fixedStep = 1.0f / 60.0f;

Vec3 at(Vec2 p, float height = 0.0f) { return {p.x, height, p.y}; }

Color effectColor(Effect effect) {
    switch (effect) {
    case Effect::Pulse: case Effect::Dash: return cyan;
    case Effect::Scatter: case Effect::Special: case Effect::Pickup: case Effect::Upgrade: return violet;
    case Effect::Hit: return red;
    case Effect::Break: case Effect::Boss: case Effect::PillarBreak: return gold;
    }
    return white;
}

bool runSimulationSmoke(const std::vector<Pillar>& pillars, const std::array<Vec2, 4>& portals) {
    Arena game;
    game.start(pillars, portals);
    game.pilot.damage = 7.0f;
    game.pilot.magnet = 60.0f;
    game.pilot.maxShield = game.pilot.shield = 5000.0f;
    bool choseUpgrade = false;
    bool visitedBoss = false;
    bool reloaded = false;
    bool dashed = false;
    Controls input;
    for (int frame = 0; frame < 60 * 420 && game.mode != Mode::Victory && game.mode != Mode::Defeat; ++frame) {
        if (game.mode == Mode::Upgrade) {
            const auto pausedAt = game.elapsed;
            game.step(input, fixedStep);
            if (game.elapsed != pausedAt || game.cards[0] == game.cards[1] || game.cards[0] == game.cards[2] ||
                game.cards[1] == game.cards[2]) return false;
            game.chooseUpgrade(0);
            choseUpgrade = true;
        }
        const float t = game.elapsed * 0.55f;
        const Vec2 orbit{std::sin(t) * 5.0f, std::cos(t) * 3.0f};
        input.move = (orbit - game.pilot.position).clampLength(1.0f);
        input.dash = frame == 8;
        input.special = frame % 80 == 0;
        const auto nearest = std::min_element(game.enemies.begin(), game.enemies.end(), [&](const auto& a, const auto& b) {
            return Vec2::distanceSq(a.position, game.pilot.position) < Vec2::distanceSq(b.position, game.pilot.position);
        });
        input.fire = nearest != game.enemies.end();
        if (input.fire) input.aim = nearest->position - game.pilot.position;
        input.weapon = (frame < 160) ? 1 : 0;
        input.reload = (frame % 120 == 119);
        game.step(input, fixedStep);
        dashed |= game.pilot.dashDuration > 0.0f;
        reloaded |= game.pilot.reloadTime > 0.0f;
        visitedBoss |= game.wave == waveCount;
        game.cues.clear();
    }
    std::printf("Neon Arena smoke: wave=%d kills=%d upgrades=%d simulation=%.1fs\n",
                game.wave, game.kills, game.pilot.level - 1, static_cast<double>(game.elapsed));
    return game.mode == Mode::Victory && game.bossDefeated() && visitedBoss && choseUpgrade && reloaded && dashed;
}

Audio::SoundClip synthLoop(bool bass) {
    constexpr int samplesPerStep = 6000; // 120 BPM sixteenth note
    constexpr std::array<float, 16> notes{55, 55, 65.41f, 55, 82.41f, 55, 73.42f, 65.41f,
                                         49, 49, 58.27f, 49, 73.42f, 58.27f, 65.41f, 49};
    Audio::SoundClip clip;
    clip.samples.resize(notes.size() * samplesPerStep);
    for (std::size_t i = 0; i < notes.size(); ++i) {
        for (int sample = 0; sample < samplesPerStep; ++sample) {
            const float phase = static_cast<float>(sample) / static_cast<float>(samplesPerStep);
            const float hz = notes[i] * (bass ? 1.0f : (i % 4 == 0 ? 8.0f : 6.0f));
            const float cycle = Math::kTwoPi * hz * static_cast<float>(sample) / 48000.0f;
            const float envelope = std::min(1.0f, phase * 60.0f) * (1.0f - phase) * (1.0f - phase);
            clip.samples[i * samplesPerStep + static_cast<std::size_t>(sample)] =
                (std::sin(cycle) + 0.24f * std::sin(cycle * 2.0f)) * envelope * (bass ? 0.15f : 0.08f);
        }
    }
    return clip;
}

struct Options {
    std::filesystem::path art;
    std::filesystem::path scene;
    std::filesystem::path capture;
    bool smoke = false;
    bool offscreen = false;
    int benchmark = 0;
};

class NeonArenaApp final : public IApplication {
public:
    explicit NeonArenaApp(Options options) : options_(std::move(options)) {}

    Result<void> onInitialize(Engine& engine) override {
        if (auto loaded = scene_.loadTextFile(options_.scene.string()); !loaded) return loaded;
        scene_.updateTransforms();
        for (const auto entity : scene_.world().allAliveEntities()) {
            const auto* name = scene_.world().tryGet<ECS::NameComponent>(entity);
            const auto* transform = scene_.world().tryGet<ECS::Transform3D>(entity);
            if (!name || !transform) continue;
            if (auto* mesh = scene_.world().tryGet<ECS::MeshRenderer3DComponent>(entity)) {
                for (auto* path : {&mesh->meshPath, &mesh->albedoTexturePath}) {
                    if (path->starts_with("examples/neon_arena/art/")) {
                        *path = (options_.art / std::filesystem::path(*path).filename()).string();
                    }
                }
            }
            const auto pos = transform->worldPosition;
            if (name->name.starts_with("Pillar ") && scene_.world().tryGet<ECS::MeshRenderer3DComponent>(entity)) {
                const float radius = 0.5f * std::max(std::abs(transform->worldScale.x), std::abs(transform->worldScale.z));
                pillarEntities_.push_back(entity);
                layout_.push_back({{pos.x, pos.z}, radius});
            }
            for (std::size_t i = 0; i < portals_.size(); ++i) {
                if (name->name == "Portal " + std::to_string(i + 1)) portals_[i] = {pos.x, pos.z};
            }
        }
        if (options_.smoke && !runSimulationSmoke(layout_, portals_)) {
            return Result<void>::err(ErrorCode::InvalidState, "Neon Arena campaign smoke did not reach victory");
        }

        RHI::DeviceDesc device;
        device.width = engine.window() ? engine.window()->width() : engine.config().window.width;
        device.height = engine.window() ? engine.window()->height() : engine.config().window.height;
        device.nativeWindowHandle = engine.window() ? engine.window()->nativeHandle() : nullptr;
        device.backend = options_.offscreen ? RHI::BackendKind::Direct3D12 :
                       engine.config().headless ? RHI::BackendKind::Null : RHI::BackendKind::Auto;
        device.vsync = options_.benchmark == 0 && !engine.config().headless;
        auto created = RHI::createRHIDevice(device);
        if (!created) return Result<void>::err(created.error());
        rhi_ = std::move(created).value();
        renderer_ = std::make_unique<Renderer3D>(*rhi_);
        hud_ = std::make_unique<Renderer2D>(*rhi_);
        if (auto started = renderer_->initialize(); !started) return started;
        if (auto started = hud_->initialize(); !started) return started;

        constexpr std::array modelNames{"n01", "crawler", "sentinel", "juggernaut", "warden"};
        for (std::size_t i = 0; i < modelNames.size(); ++i) {
            const auto path = options_.art / (std::string(modelNames[i]) + ".glb");
            auto source = MeshBuilder::loadGlbFile(path.string());
            if (!source) return Result<void>::err(source.error());
            for (const auto& sub : source.value()) {
                auto uploaded = renderer_->createMesh(sub.geometry);
                if (!uploaded) return Result<void>::err(uploaded.error());
                const int foot = sub.nodeName == "left" ? -1 : sub.nodeName == "right" ? 1 : 0;
                models_[i].push_back({uploaded.value(), sub.baseColorFactor, foot});
            }
        }
        camera_.fovDegrees = 53.0f;
        camera_.pitchRadians = 1.25f;
        camera_.farPlane = 100.0f;
        if (const auto id = scene_.findByName("Arena camera"); !id.isNull()) {
            if (const auto* editorCamera = scene_.world().tryGet<ECS::Camera3DComponent>(id)) {
                camera_.fovDegrees = editorCamera->fovDegrees;
                camera_.pitchRadians = editorCamera->pitchRadians;
                camera_.yawRadians = editorCamera->yawRadians;
                camera_.nearPlane = editorCamera->nearPlane;
                camera_.farPlane = editorCamera->farPlane;
            }
            if (const auto* transform = scene_.world().tryGet<ECS::Transform3D>(id)) cameraHome_ = transform->worldPosition;
        }
        resize(device.width, device.height);
        Environment3D environment;
        environment.enableSkyDome = false;
        environment.skyHorizonColor = ink;
        environment.skyZenithColor = Color::fromRgba8(46, 69, 120);
        environment.fogDensity = 0.0f;
        environment.ambientIntensity = 0.54f;
        renderer_->setEnvironment(environment);

        if (!engine.config().headless) {
            if (auto started = sound_.initialize(); !started) return started;
            audioEnabled_ = true;
            startAudio();
        }
        if (options_.benchmark > 0) start(options_.benchmark);
        else if (options_.offscreen || options_.smoke) start();
        else toTitle();
        return Result<void>::ok();
    }

    void onEvent(Engine& engine, const PlatformEvent& event) override {
        if (event.type == PlatformEventType::WindowResized && event.data.resize.width > 0 &&
            event.data.resize.height > 0 && rhi_) {
            if (check(engine, rhi_->resizeSwapchain(event.data.resize.width, event.data.resize.height))) {
                resize(event.data.resize.width, event.data.resize.height);
            }
        }
        if (event.type == PlatformEventType::WindowFocusChanged && !event.data.focus.focused && game_.mode == Mode::Playing) {
            game_.togglePause();
            input_ = {};
        }
    }

    void onUpdate(Engine& engine, double dt) override {
        sceneTime_ += static_cast<float>(dt);
        if (engine.config().headless) {
            if (options_.benchmark > 0 || options_.offscreen || options_.smoke) {
                Controls demo;
                const float t = game_.elapsed;
                demo.move = {std::cos(t), std::sin(t)};
                demo.aim = {-0.7f, 1.0f};
                demo.fire = options_.offscreen;
                tickSimulation(demo, fixedStep);
            }
            return;
        }

        const auto& keys = engine.input();
        const auto pressed = [&](KeyCode key) { return keys.isKeyPressed(key); };
        if (pressed(KeyCode::F1)) profiler_ = !profiler_;
        if (pressed(KeyCode::F3)) collisionView_ = !collisionView_;
        if (pressed(KeyCode::F4)) lights_ = !lights_;
        if (pressed(KeyCode::F5)) effects_ = !effects_;
        if (pressed(KeyCode::F6)) shadows_ = !shadows_;
        if (pressed(KeyCode::Tab)) pilotStats_ = !pilotStats_;
        if (pressed(KeyCode::M)) {
            muted_ = !muted_;
            sound_.mixer().setBusVolume(Audio::AudioBus::Master, muted_ ? 0.0f : 0.62f);
        }

        const auto mode = game_.mode;
        if (pressed(KeyCode::Escape)) {
            if (mode == Mode::Title) engine.requestShutdown();
            else if (mode == Mode::Playing || mode == Mode::Paused) game_.togglePause();
            else if (mode != Mode::Upgrade) toTitle();
            input_ = {};
            return;
        }
        if (pressed(KeyCode::Backspace) && mode != Mode::Playing && mode != Mode::Title) {
            toTitle();
            return;
        }
        if (mode == Mode::Title && pressed(KeyCode::B)) start(48);
        if (pressed(KeyCode::Enter)) {
            if (mode == Mode::Title || mode == Mode::Victory || mode == Mode::Defeat) start();
            if (mode == Mode::Paused) game_.togglePause();
        }
        if (mode == Mode::Upgrade) {
            if (pressed(KeyCode::Num1)) game_.chooseUpgrade(0);
            if (pressed(KeyCode::Num2)) game_.chooseUpgrade(1);
            if (pressed(KeyCode::Num3)) game_.chooseUpgrade(2);
        }
        if (mode == Mode::Benchmark) {
            if (pressed(KeyCode::Up)) start(std::min(120, benchmarkCount_ + 12));
            if (pressed(KeyCode::Down)) start(std::max(12, benchmarkCount_ - 12));
        }
        if (mode != Mode::Playing && mode != Mode::Benchmark) {
            input_ = {};
            return;
        }

        const auto axis = [&](KeyCode positive, KeyCode negative) {
            return static_cast<float>(keys.isKeyDown(positive)) - static_cast<float>(keys.isKeyDown(negative));
        };
        input_.move = {axis(KeyCode::D, KeyCode::A), axis(KeyCode::W, KeyCode::S)};
        cursor_ = {keys.mouseX(), keys.mouseY()};
        Vec3 origin, direction;
        camera_.screenToWorldRay(cursor_, origin, direction);
        if (direction.y < -0.015f) {
            const Vec3 hit = origin + direction * ((0.63f - origin.y) / direction.y);
            input_.aim = Vec2{hit.x, hit.z} - game_.pilot.position;
        }
        input_.fire = keys.isMouseButtonDown(MouseButton::Left);
        input_.dash |= pressed(KeyCode::Space);
        input_.special |= pressed(KeyCode::Q) || keys.isMouseButtonPressed(MouseButton::Right);
        input_.reload |= pressed(KeyCode::R);
        if (pressed(KeyCode::Num1)) input_.weapon = 0;
        if (pressed(KeyCode::Num2)) input_.weapon = 1;
    }

    void onFixedUpdate(Engine& engine, double dt) override {
        if (engine.config().headless) return;
        tickSimulation(input_, static_cast<float>(dt));
        input_.dash = input_.reload = input_.special = false;
        input_.weapon = -1;
    }

    void onRender(Engine& engine, double) override {
        if (failed_) return;
        const auto begin = std::chrono::steady_clock::now();
        if (!check(engine, rhi_->beginFrame())) return;
        renderer_->beginPass(camera_);
        drawWorld();
        const bool worldOk = check(engine, renderer_->endPass());
        if (worldOk) {
            RHI::RenderPassDesc overlay;
            overlay.clear = false;
            hud_->beginPass(hudCamera_, SortMode::LayerAndDepth, overlay);
            drawOverlay();
            check(engine, hud_->endPass());
        }
        if (!check(engine, rhi_->endFrame()) || failed_) return;
        ++renderedFrames_;
        const auto drawEnd = std::chrono::steady_clock::now();
        renderCpuMs_ = std::chrono::duration<double, std::milli>(drawEnd - begin).count();
        if (game_.mode == Mode::Benchmark) recordBenchmark(engine.stats().lastRawDeltaSeconds);
        if (options_.offscreen && renderedFrames_ == 100) {
            if (!captureFrame()) failed_ = true;
            engine.requestShutdown();
        }
    }

    void onShutdown(Engine&) noexcept override {
        if (rhi_) rhi_->waitIdle();
        if (options_.benchmark > 0 && benchmarkSamples_ > 0) {
            summarizeBenchmark();
            const auto& stats = renderer_->stats();
            std::printf("Neon Arena benchmark: adapter=%s enemies=%zu frames=%zu mean_fps=%.1f 1%%_low_fps=%.1f "
                        "render_cpu_ms=%.2f gpu_ms=%.2f physics_ms=%.3f draws=%llu triangles=%llu gpu_mib=%.1f\n",
                        rhi_->adapterName(), game_.enemies.size(), benchmarkSamples_, meanFps_, lowFps_, renderCpuMs_,
                        rhi_->stats().gpuFrameTimeMs, debrisWorld_->stats().lastStepMs,
                        static_cast<unsigned long long>(stats.drawCalls + stats.shadowDrawCalls + hud_->stats().drawCalls),
                        static_cast<unsigned long long>(stats.trianglesSubmitted),
                        static_cast<double>(rhi_->stats().gpuMemoryBytes) / (1024.0 * 1024.0));
        }
        sound_.shutdown();
        scene_.clearCache3D();
        if (hud_) hud_->shutdown();
        if (renderer_) {
            for (auto& model : models_) for (auto& surface : model) renderer_->destroyMesh(surface.mesh);
            renderer_->shutdown();
        }
    }

    [[nodiscard]] bool succeeded() const {
        return !failed_ && (!options_.offscreen || captured_) &&
               (!options_.smoke || (renderedFrames_ > 0 && renderer_->stats().drawCalls > 0));
    }

private:
    bool check(Engine& engine, const Result<void>& result) {
        if (result) return true;
        std::fprintf(stderr, "Neon Arena render: %s\n", result.error().message.c_str());
        failed_ = true;
        engine.requestShutdown();
        return false;
    }

    void resize(std::uint32_t width, std::uint32_t height) {
        camera_.setViewport(width, height);
        const float fit = std::max(1.0f, 1.72f / camera_.aspectRatio());
        camera_.position = cameraHome_ * fit;
        hudCamera_.setViewport(width, height);
        hudCamera_.zoom = std::max(0.05f, std::min(static_cast<float>(width) / 1280.0f,
                                                  static_cast<float>(height) / 720.0f));
    }

    void start(int count = 0) {
        for (const auto id : pillarEntities_) scene_.world().tryGet<ECS::MeshRenderer3DComponent>(id)->visible = true;
        game_.start(layout_, portals_, count);
        debris_.clear();
        debrisWorld_ = Physics3D::createPhysicsWorld3D();
        Physics3D::RigidBody3DDesc deck;
        deck.type = Physics3D::BodyType3D::Static;
        deck.position.y = -0.5f;
        Physics3D::ColliderShape3D floor;
        floor.halfExtents = {arenaHalfSize.x + 2.0f, 0.5f, arenaHalfSize.y + 2.0f};
        deck.shapes.push_back(floor);
        (void)debrisWorld_->createBody(deck);
        if (count > 0) {
            for (const auto portal : portals_) spawnDebris(portal, 12, true);
        }
        benchmarkCount_ = count;
        benchmarkSamples_ = benchmarkIndex_ = benchmarkRendered_ = 0;
        meanFps_ = lowFps_ = 0.0;
        input_ = {};
    }

    void toTitle() {
        start();
        game_.mode = Mode::Title;
    }

    void spawnDebris(Vec2 position, int count, bool persist = false) {
        for (int i = 0; i < count; ++i) {
            const float angle = static_cast<float>(i) * (Math::kTwoPi / static_cast<float>(count));
            const Vec2 direction{std::cos(angle), std::sin(angle)};
            const float radius = 0.11f + static_cast<float>(i % 3) * 0.045f;
            Physics3D::RigidBody3DDesc body;
            body.position = at(position + direction * 0.56f, 0.5f + static_cast<float>(i % 4) * 0.27f);
            body.linearVelocity = at(direction * 3.1f, 2.0f + static_cast<float>(i % 3));
            body.angularVelocity = {3.0f * direction.y, 2.0f, 3.0f * direction.x};
            body.allowSleep = !persist;
            Physics3D::ColliderShape3D shape;
            shape.halfExtents = {radius, radius, radius};
            shape.material.restitution = 0.47f;
            body.shapes.push_back(shape);
            debris_.push_back({debrisWorld_->createBody(body), radius * 2.0f, persist ? -1.0f : 4.2f});
        }
    }

    void tickSimulation(const Controls& controls, float dt) {
        const bool active = game_.mode == Mode::Playing || game_.mode == Mode::Benchmark;
        game_.step(controls, dt);
        if (active) {
            for (const auto& cue : game_.cues) {
                if (cue.effect == Effect::PillarBreak) spawnDebris(cue.position, 9);
            }
            debrisWorld_->step(dt);
            std::erase_if(debris_, [&](Debris& piece) {
                if (piece.life < 0.0f) {
                    const auto pos = debrisWorld_->position(piece.body);
                    if (pos.y < -2.0f) {
                        debrisWorld_->setPosition(piece.body, {std::clamp(pos.x, -17.0f, 17.0f), 2.0f,
                                                              std::clamp(pos.z, -9.0f, 9.0f)});
                        debrisWorld_->setVelocity(piece.body, {});
                    }
                    return false;
                }
                piece.life = std::max(0.0f, piece.life - dt);
                if (piece.life > 0.0f) return false;
                debrisWorld_->destroyBody(piece.body);
                return true;
            });
        }
        if (audioEnabled_) playAudio(dt);
        game_.cues.clear();
    }

    void startAudio() {
        using Sound::SfxPreset;
        constexpr std::array presets{SfxPreset::Laser, SfxPreset::PlasmaCharge, SfxPreset::ShieldHit,
            SfxPreset::Explosion, SfxPreset::Whoosh, SfxPreset::Teleport, SfxPreset::Coin,
            SfxPreset::Powerup, SfxPreset::Thunder, SfxPreset::MetalClang};
        for (std::size_t i = 0; i < presets.size(); ++i) {
            sound_.createPresetCue(cueNames[i], presets[i], 3u, 2189u + static_cast<std::uint32_t>(i), 0.09f);
        }
        auto& mixer = sound_.mixer();
        mixer.setBusVolume(Audio::AudioBus::Master, 0.62f);
        Audio::PlayParams loop;
        loop.bus = Audio::AudioBus::Music;
        loop.loop = true;
        loop.fadeInSeconds = 1.0f;
        loop.volume = 0.38f;
        (void)mixer.play(mixer.registerClip(synthLoop(true)), loop);
        loop.volume = 0.0f;
        leadMusic_ = mixer.play(mixer.registerClip(synthLoop(false)), loop);
    }

    void playAudio(float dt) {
        auto& mixer = sound_.mixer();
        mixer.setListener3D(at(game_.pilot.position, 0.6f));
        const bool fighting = game_.mode == Mode::Playing;
        leadVolume_ = Math::damp(leadVolume_, fighting ? 0.15f + 0.12f * static_cast<float>(game_.wave) : 0.0f, 2.0f, dt);
        if (++musicTick_ % 6 == 0) mixer.updateVoice(leadMusic_, 1.0f, leadVolume_);
        for (const auto& cue : game_.cues) {
            (void)sound_.playCue3D(cueNames[static_cast<std::size_t>(cue.effect)], at(cue.position, 0.6f), 0.52f, 32.0f);
        }
    }

    void part(Mesh3D mesh, Vec3 position, Vec3 scale, Color color, Quat rotation,
              float glow, bool cast) {
        MeshDrawDesc draw;
        draw.mesh = mesh;
        draw.model = Math3D::trs(position, rotation, scale);
        draw.material.albedoColor = color;
        draw.material.emissiveColor = color;
        draw.material.emissiveIntensity = 0.0f;
        (void)glow;
        draw.material.metallic = 0.12f;
        draw.material.roughness = 0.87f;
        draw.castShadows = cast;
        renderer_->submitMesh(draw);
    }

    void part(Mesh3D mesh, Vec3 position, Vec3 scale, Color color, float yaw = 0.0f,
              float glow = 0.0f, bool cast = true) {
        part(mesh, position, scale, color, Quat::fromAxisAngle({0, 1, 0}, yaw), glow, cast);
    }

    void worldRing(Vec2 center, float radius, Color color, float height = 0.06f) {
        constexpr int segments = 32;
        Vec3 from = at(center + Vec2{radius, 0.0f}, height);
        for (int i = 1; i <= segments; ++i) {
            const float a = static_cast<float>(i) * Math::kTwoPi / static_cast<float>(segments);
            const Vec3 to = at(center + Vec2{std::cos(a), std::sin(a)} * radius, height);
            renderer_->drawLine3D(from, to, color);
            from = to;
        }
    }

    void drawWorld() {
        for (std::size_t i = 0; i < pillarEntities_.size(); ++i) {
            scene_.world().tryGet<ECS::MeshRenderer3DComponent>(pillarEntities_[i])->visible = game_.pillars[i].hp > 0.0f;
        }
        scene_.render3D(*renderer_);
        DirectionalLight3D sun = renderer_->sunLight();
        sun.castShadows = shadows_;
        sun.shadowOrthoRadius = 31.0f;
        renderer_->setSunLight(sun);
        if (!lights_) renderer_->clearPointLights();
        for (const auto& pillar : game_.pillars) {
            if (pillar.hp > 0.0f) {
                if (collisionView_) worldRing(pillar.position, pillar.radius, gold, 0.45f);
            } else part(renderer_->cylinderMesh(), at(pillar.position, 0.08f),
                        {pillar.radius * 2.0f, 0.16f, pillar.radius * 2.0f}, armor, 0.0f, 0.0f, false);
        }
        for (const auto& ring : game_.rings) {
            const float progress = ring.age / ring.duration;
            const bool warning = ring.effect == Effect::Boss;
            worldRing(ring.center, ring.radius * (warning ? 1.0f : 0.2f + 0.8f * progress), effectColor(ring.effect));
            if (warning) worldRing(ring.center, ring.radius * (0.18f + 0.82f * progress), gold);
        }
        for (const auto& crystal : game_.crystals) {
            const float bob = 0.34f + 0.16f * std::sin(sceneTime_ * 5.0f + crystal.position.x);
            part(renderer_->cubeMesh(), at(crystal.position, bob), {0.22f, 0.43f, 0.22f}, violet, sceneTime_ * 2.5f, 1.1f, false);
        }

        const Pilot& pilot = game_.pilot;
        if (game_.mode != Mode::Defeat) {
            const float facing = std::atan2(pilot.aim.x, pilot.aim.y);
            drawModel(0, pilot.position, facing, 1.30f, 0.0f, input_.move.length(), pilot.damageFlash > 0.1f);
            if (collisionView_) worldRing(pilot.position, 0.52f, cyan);
        }

        for (const auto& enemy : game_.enemies) drawEnemy(enemy);
        for (const auto& piece : debris_) {
            const auto pos = debrisWorld_->position(piece.body);
            if (pos.y >= -1.0f) {
                part(renderer_->cubeMesh(), pos, {piece.size, piece.size, piece.size}, armor,
                     debrisWorld_->rotation(piece.body), 0.0f, true);
            }
        }
        for (const auto& shot : game_.shots) {
            if (collisionView_) worldRing(shot.position, 0.12f, gold, 0.24f);
        }
    }

    struct Surface { Mesh3D mesh; Color paint; int foot; };
    std::array<std::vector<Surface>, 5> models_;

    void drawModel(std::size_t model, Vec2 position, float yaw, float scale, float hover, float gait, bool hit) {
        const auto transform = Math3D::trs(at(position, hover), Quat::fromAxisAngle({0,1,0}, yaw),
                                           {scale, scale, scale});
        for (const auto& surface : models_[model]) {
            const float stride = std::sin(game_.elapsed * 12.0f + position.x * 0.3f) *
                                 static_cast<float>(surface.foot) * gait;
            MeshDrawDesc draw;
            draw.mesh = surface.mesh;
            draw.model = transform * Math3D::translation({0, std::max(0.0f, stride) * 0.13f, stride * 0.16f});
            draw.material.albedoColor = hit ? Color::fromRgba8(216,155,111) : surface.paint;
            draw.material.roughness = 0.83f;
            draw.material.metallic = 0.16f;
            draw.material.doubleSided = true;
            renderer_->submitMesh(draw);
        }
    }

    void drawEnemy(const Enemy& enemy) {
        const auto index = static_cast<std::size_t>(enemy.type) + 1;
        const float hover = enemy.type == EnemyType::Sentinel ? 0.61f + 0.12f * std::sin(game_.elapsed * 5.0f) : 0.0f;
        const float radius = enemyRadius(enemy.type);
        drawModel(index, enemy.position, std::atan2(enemy.facing.x, enemy.facing.y), radius * 1.55f,
                  hover, enemy.windup > 0.0f ? 0.0f : 1.0f, enemy.flash > 0.0f);
        if (collisionView_) worldRing(enemy.position, radius, gold, 0.10f);
    }

    void drawOverlay();
    void drawEffects();
    void drawHud(float left, float top, float right, float bottom);
    void drawMenu();
    void panel(RectF rect, Color border, std::int16_t layer = 10);
    void text(std::string_view label, Vec2 position, float size, Color color = white, std::int16_t layer = 15);
    void centered(std::string_view label, float x, float y, float size, Color color = white, std::int16_t layer = 15);
    void meter(RectF rect, float fraction, Color color);
    void recordBenchmark(double dt);
    void summarizeBenchmark();
    bool captureFrame();

    Options options_;
    struct Debris { Physics3D::BodyHandle3D body; float size; float life; };
    std::unique_ptr<RHI::IRHIDevice> rhi_;
    std::unique_ptr<Renderer3D> renderer_;
    std::unique_ptr<Renderer2D> hud_;
    Scene scene_;
    std::unique_ptr<Physics3D::IPhysicsWorld3D> debrisWorld_;
    std::vector<Debris> debris_;
    Sound::SoundEngine sound_;
    Audio::VoiceHandle leadMusic_{};
    Camera3D camera_;
    Camera2D hudCamera_;
    Vec3 cameraHome_{0, 30, -10};
    Arena game_;
    Controls input_;
    std::vector<ECS::EntityId> pillarEntities_;
    std::vector<Pillar> layout_;
    std::array<Vec2, 4> portals_ = defaultPortals;
    std::array<double, 600> benchmarkTimes_{};
    std::size_t benchmarkSamples_ = 0;
    std::size_t benchmarkIndex_ = 0;
    std::size_t benchmarkRendered_ = 0;
    int benchmarkCount_ = 0;
    int renderedFrames_ = 0;
    std::uint32_t musicTick_ = 0;
    float leadVolume_ = 0.0f;
    float sceneTime_ = 0.0f;
    double meanFps_ = 0.0;
    double lowFps_ = 0.0;
    double renderCpuMs_ = 0.0;
    Vec2 cursor_{};
    bool profiler_ = false;
    bool pilotStats_ = false;
    bool collisionView_ = false;
    bool lights_ = true;
    bool effects_ = true;
    bool shadows_ = true;
    bool muted_ = false;
    bool audioEnabled_ = false;
    bool failed_ = false;
    bool captured_ = false;
};

void NeonArenaApp::panel(RectF rect, Color border, std::int16_t layer) {
    SdfBoxDesc box;
    box.rect = rect;
    box.radii = CornerRadii::all(1.0f);
    box.chamferCorners = true;
    box.fillTop = Color::fromRgba8(16, 27, 45, 248);
    box.fillBottom = box.fillTop;
    box.borderColor = border.withAlpha(0.54f);
    box.borderThickness = 1.0f;
    box.layer = layer;
    hud_->drawSdfBox(box);
}

void NeonArenaApp::text(std::string_view label, Vec2 position, float size, Color color, std::int16_t layer) {
    hud_->drawText(label, position, size, color, layer);
}

void NeonArenaApp::centered(std::string_view label, float x, float y, float size, Color color, std::int16_t layer) {
    const auto width = Renderer2D::measureText(label, size).x;
    text(label, {x - width * 0.5f, y}, size, color, layer);
}

void NeonArenaApp::meter(RectF rect, float fraction, Color color) {
    hud_->drawQuad(rect.center(), rect.size(), Color::fromRgba8(33, 46, 65), 0.0f, 13);
    rect.width *= Math::clamp01(fraction);
    if (rect.width > 0.0f) hud_->drawQuad(rect.center(), rect.size(), color, 0.0f, 14);
}

void NeonArenaApp::drawEffects() {
    const auto project = [&](Vec2 world, float height, Vec2& pixel) {
        if (!camera_.worldToScreen(at(world, height), pixel)) return false;
        pixel = hudCamera_.screenToWorld(pixel);
        return true;
    };
    for (const auto& shot : game_.shots) {
        Vec2 tip, tail;
        const Color tint = shot.hostile ? red : cyan;
        const float length = shot.hostile ? 0.33f : 0.98f;
        if (project(shot.position, 0.63f, tip) && project(shot.position - shot.velocity.normalized() * length, 0.63f, tail)) {

            hud_->drawLine(tail, tip, 3.2f, tint, 2);
            hud_->drawQuad(tip, {3.3f, 3.3f}, white, Math::kPi * 0.25f, 3);
        }
    }
    if (effects_) {
        for (const auto& spark : game_.sparks) {
            Vec2 tip, tail;
            if (project(spark.position, 0.42f, tip) && project(spark.position - spark.velocity * 0.048f, 0.42f, tail)) {
                const float opacity = Math::clamp01(spark.life * 3.5f);
                hud_->drawLine(tail, tip, 3.0f, effectColor(spark.effect).withAlpha(opacity), 2);
            }
        }
    }
}

void NeonArenaApp::drawHud(float left, float top, float right, float bottom) {
    const Pilot& pilot = game_.pilot;
    const auto& weapon = weapons[static_cast<std::size_t>(pilot.weapon)];
    char label[160];
    panel({left, top, 270, 90}, cyan);
    text("N-01 / INTEGRITY", {left + 15, top + 13}, 1.75f, cyan);
    std::snprintf(label, sizeof(label), "HULL %03.0F", static_cast<double>(pilot.hp));
    text(label, {left + 15, top + 38}, 1.12f);
    meter({left + 91, top + 39, 161, 7}, pilot.hp / 100.0f, red);
    std::snprintf(label, sizeof(label), "SHLD %03.0F", static_cast<double>(pilot.shield));
    text(label, {left + 15, top + 59}, 1.12f);
    meter({left + 91, top + 60, 161, 7}, pilot.shield / pilot.maxShield, cyan);

    panel({-155, top, 310, 62}, violet);
    if (game_.mode == Mode::Benchmark) {
        centered("BENCHMARK / THE GRID", 0, top + 12, 1.9f, violet);
        centered("UP / DOWN  ENEMY COUNT", 0, top + 38, 1.18f, muted);
    } else {
        std::snprintf(label, sizeof(label), "WAVE %02d / %02d", game_.wave, waveCount);
        centered(label, 0, top + 10, 2.35f, (game_.wave == waveCount) ? gold : white);
        const auto threats = static_cast<int>(game_.enemies.size()) + game_.awaitingSpawn();
        if (game_.intermission() > 0.0f) std::snprintf(label, sizeof(label), "CLEAR / NEXT WAVE IN %.0FS", std::ceil(3.5 - game_.intermission()));
        else std::snprintf(label, sizeof(label), "%02d HOSTILES REMAINING", threats);
        centered(label, 0, top + 39, 1.20f, muted);
    }

    panel({right - 241, top, 241, 90}, violet);
    const int time = static_cast<int>(game_.elapsed);
    std::snprintf(label, sizeof(label), "%02d:%02d     SCORE %06d", time / 60, time % 60, game_.score);
    text(label, {right - 226, top + 14}, 1.45f);
    std::snprintf(label, sizeof(label), "LVL %02d    ENERGY %03d", pilot.level, pilot.energy);
    text(label, {right - 226, top + 40}, 1.35f, violet);
    meter({right - 226, top + 64, 211, 7}, static_cast<float>(pilot.xp) / static_cast<float>(game_.nextLevelXp()), violet);

    panel({left, bottom - 75, 275, 75}, cyan);
    text(weapon.name, {left + 14, bottom - 63}, 1.63f, cyan);
    if (pilot.reloadTime > 0.0f) std::snprintf(label, sizeof(label), "RELOADING");
    else std::snprintf(label, sizeof(label), "%02d / %02d", pilot.ammo[static_cast<std::size_t>(pilot.weapon)], weapon.capacity);
    text(label, {left + 14, bottom - 38}, 1.85f);
    text("1 / 2 SWITCH    R RELOAD", {left + 105, bottom - 32}, 1.0f, muted);

    panel({right - 275, bottom - 75, 275, 75}, violet);
    text("SPACE / DASH", {right - 260, bottom - 63}, 1.2f, cyan);
    text("Q / EMP", {right - 260, bottom - 34}, 1.2f, violet);
    meter({right - 158, bottom - 59, 143, 6}, 1.0f - pilot.dashCooldown / pilot.dashRate, cyan);
    meter({right - 158, bottom - 30, 143, 6}, 1.0f - pilot.specialCooldown / 12.0f, violet);

    for (const auto& enemy : game_.enemies) {
        if (enemy.type != EnemyType::Warden) continue;
        panel({-194, bottom - 69, 388, 64}, gold);
        centered("THE WARDEN", 0, bottom - 57, 1.85f, gold);
        meter({-176, bottom - 28, 352, 8}, enemy.hp / bossHealth, gold);
        break;
    }

    if (profiler_ || game_.mode == Mode::Benchmark) {
        const auto& stats = renderer_->stats();
        panel({left, top + 102, 270, 114}, muted);
        std::snprintf(label, sizeof(label), "CPU RENDER %.2F MS / GPU %.2F MS", renderCpuMs_, rhi_->stats().gpuFrameTimeMs);
        text(label, {left + 12, top + 114}, 1.04f);
        std::snprintf(label, sizeof(label), "%zu ENEMIES / %llu DRAWS / %llu TRIS", game_.enemies.size(),
                      static_cast<unsigned long long>(stats.drawCalls + stats.shadowDrawCalls),
                      static_cast<unsigned long long>(stats.trianglesSubmitted));
        text(label, {left + 12, top + 135}, 1.04f, muted);
        std::snprintf(label, sizeof(label), "%.0F AVG FPS / %.0F 1%% LOW", meanFps_, lowFps_);
        text(game_.mode == Mode::Benchmark ? label : "F3 COLLIDERS  F4 LIGHTS  F6 SHADOWS",
             {left + 12, top + 156}, 1.04f, muted);
        const auto physics = debrisWorld_->stats();
        std::snprintf(label, sizeof(label), "%u PHYSICS BODIES / %.3F MS", physics.bodyCount, physics.lastStepMs);
        text(label, {left + 12, top + 177}, 1.04f, muted);
        text("F5 PARTICLES / M AUDIO", {left + 12, top + 198}, 1.04f, muted);
    }

    if (pilotStats_ && game_.mode == Mode::Playing) {
        panel({right - 241, top + 102, 241, 106}, cyan);
        text("N-01 / CURRENT BUILD", {right - 226, top + 116}, 1.22f, cyan);
        std::snprintf(label, sizeof(label), "DMG %.2FX   RATE %.2FX", static_cast<double>(pilot.damage),
                      static_cast<double>(pilot.attackSpeed));
        text(label, {right - 226, top + 144}, 1.22f);
        std::snprintf(label, sizeof(label), "MAGNET %.1F   SHOTS +%d", static_cast<double>(pilot.magnet), pilot.extraProjectiles);
        text(label, {right - 226, top + 173}, 1.22f);
    }
}

void NeonArenaApp::drawMenu() {
    const auto mode = game_.mode;
    if (mode == Mode::Playing || mode == Mode::Benchmark) return;
    const auto bounds = hudCamera_.screenToWorld({static_cast<float>(hudCamera_.viewportWidth),
                                                  static_cast<float>(hudCamera_.viewportHeight)});
    hud_->drawQuad({}, bounds * 2.0f, Color::fromRgba8(5, 9, 19, 164), 0.0f, 20);

    if (mode == Mode::Upgrade) {
        centered("LEVEL UP", 0, -152, 4.5f, violet, 25);
        centered("SELECT ONE UPGRADE", 0, -96, 1.7f, white, 25);
        for (std::size_t i = 0; i < game_.cards.size(); ++i) {
            const auto& card = upgrades[game_.cards[i]];
            const float x = (static_cast<float>(i) - 1.0f) * 245.0f;
            panel({x - 114, -51, 228, 165}, i == 1 ? cyan : violet, 23);
            centered(std::to_string(i + 1), x, -33, 2.1f, cyan, 25);
            centered(card.name, x, 14, 1.57f, white, 25);
            centered(card.description, x, 48, 1.21f, violet, 25);
        }
        centered("PRESS 1, 2 OR 3", 0, 140, 1.4f, muted, 25);
        return;
    }

    panel({-334, -196, 668, 392}, cyan, 23);
    hud_->drawLine({-299, -142}, {299, -142}, 1.4f, cyan.withAlpha(0.4f), 24);
    centered("CREST ENGINE // THE GRID", 0, -172, 1.8f, cyan, 25);
    if (mode == Mode::Title) {

        centered("NEON ARENA", 0, -119, 6.5f, white, 25);
        centered("ENTER THE SIMULATION. SURVIVE THE SWARM.", 0, -36, 1.55f, muted, 25);
        panel({-184, 12, 368, 56}, violet, 24);
        centered("ENTER  /  BEGIN SIMULATION", 0, 31, 1.83f, cyan, 25);
        centered("B   BENCHMARK     ESC   EXIT", 0, 91, 1.55f, white, 25);
        centered("WASD MOVE    MOUSE AIM    LMB FIRE    SPACE DASH", 0, 144, 1.33f, muted, 25);
    } else if (mode == Mode::Paused) {
        centered("SIMULATION PAUSED", 0, -95, 3.7f, white, 25);
        centered("ENTER OR ESC   RESUME", 0, 19, 2.0f, cyan, 25);
        centered("BACKSPACE   RETURN TO TITLE", 0, 73, 1.55f, muted, 25);
    } else {
        const bool won = mode == Mode::Victory;
        centered(won ? "WARDEN ELIMINATED" : "N-01 SIGNAL LOST", 0, -100, 3.7f, won ? gold : red, 25);
        char summary[128];
        std::snprintf(summary, sizeof(summary), "WAVE %02d   KILLS %03d   SCORE %06d", game_.wave, game_.kills, game_.score);
        centered(summary, 0, -20, 1.65f, white, 25);
        centered("ENTER   RUN AGAIN", 0, 50, 1.9f, cyan, 25);
        centered("BACKSPACE   RETURN TO TITLE", 0, 102, 1.52f, muted, 25);
    }
}

void NeonArenaApp::drawOverlay() {
    drawEffects();
    const auto corner = hudCamera_.screenToWorld({0, 0});
    if (game_.mode != Mode::Title) drawHud(corner.x + 17, corner.y + 17, -corner.x - 17, -corner.y - 17);
    if (game_.mode == Mode::Playing && (cursor_.x != 0.0f || cursor_.y != 0.0f)) {
        const auto p = hudCamera_.screenToWorld(cursor_);
        constexpr std::array<Vec2, 4> directions{{{1, 0}, {-1, 0}, {0, 1}, {0, -1}}};
        for (const auto direction : directions) hud_->drawLine(p + direction * 5.0f, p + direction * 13.0f, 1.65f, cyan, 8);
    }
    drawMenu();
}

void NeonArenaApp::recordBenchmark(double dt) {
    ++benchmarkRendered_;
    if (benchmarkRendered_ <= 10 || dt <= 0.0) return;
    benchmarkTimes_[benchmarkIndex_] = dt;
    benchmarkIndex_ = (benchmarkIndex_ + 1) % benchmarkTimes_.size();
    benchmarkSamples_ = std::min(benchmarkSamples_ + 1, benchmarkTimes_.size());
    if (benchmarkRendered_ % 30 == 0) summarizeBenchmark();
}

void NeonArenaApp::summarizeBenchmark() {
    if (benchmarkSamples_ == 0) return;
    auto sorted = benchmarkTimes_;
    const auto end = sorted.begin() + static_cast<std::ptrdiff_t>(benchmarkSamples_);
    std::sort(sorted.begin(), end);
    double total = 0.0;
    for (auto i = sorted.begin(); i != end; ++i) total += *i;
    const auto slowCount = std::max<std::size_t>(1, (benchmarkSamples_ + 99) / 100);
    double slowTotal = 0.0;
    for (std::size_t i = benchmarkSamples_ - slowCount; i < benchmarkSamples_; ++i) slowTotal += sorted[i];
    meanFps_ = static_cast<double>(benchmarkSamples_) / total;
    lowFps_ = static_cast<double>(slowCount) / slowTotal;
}

bool NeonArenaApp::captureFrame() {
    std::vector<std::uint8_t> pixels;
    std::uint32_t width = 0, height = 0;
    const auto read = rhi_->readbackBackbuffer(pixels, width, height);
    if (!read || pixels.size() != static_cast<std::size_t>(width) * height * 4 || pixels.size() < 4) return false;
    std::size_t changed = 0;
    for (std::size_t i = 0; i < pixels.size(); i += 4) {
        if (pixels[i] != pixels[0] || pixels[i + 1] != pixels[1] || pixels[i + 2] != pixels[2]) ++changed;
    }
    if (changed < static_cast<std::size_t>(width) * height / 10) return false;
    if (!options_.capture.empty()) {
        std::ofstream file(options_.capture, std::ios::binary);
        file << "P6\n" << width << ' ' << height << "\n255\n";
        for (std::size_t i = 0; i < pixels.size(); i += 4) file.write(reinterpret_cast<const char*>(pixels.data() + i), 3);
        if (!file) return false;
    }
    std::printf("Neon Arena D3D12 readback: %ux%u, %zu non-background pixels\n", width, height, changed);
    captured_ = true;
    return true;
}

} // namespace

int main(int argc, char** argv) {
    Matrix::EngineConfig config;
    config.appName = "NEON ARENA";
    config.window.width = 1280;
    config.window.height = 720;
    config.pacing.fixedDeltaSeconds = fixedStep;
    Options options;
    options.scene = std::filesystem::absolute(argv[0]).parent_path() / "neon_arena" / "grid.matrixscene";
    options.art = options.scene.parent_path() / "art";
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--headless") config.headless = true;
        else if (arg == "--smoke") options.smoke = config.headless = true;
        else if (arg == "--offscreen-check") options.offscreen = config.headless = true;
        else if (arg == "--frames" && i + 1 < argc) config.maxFrames = std::strtoull(argv[++i], nullptr, 10);
        else if (arg == "--scene" && i + 1 < argc) options.scene = argv[++i];
        else if (arg == "--capture" && i + 1 < argc) options.capture = argv[++i];
        else if (arg == "--benchmark" && i + 1 < argc) {
            options.benchmark = static_cast<int>(std::clamp(std::strtol(argv[++i], nullptr, 10), 12L, 120L));
        } else {
            std::fprintf(stderr, "Usage: crest_neon_arena [--scene FILE] [--headless] [--frames N] [--smoke]\n"
                                 "                       [--benchmark COUNT] [--offscreen-check [--capture FILE.ppm]]\n");
            return arg == "--help" ? 0 : 2;
        }
    }
    if (config.headless || options.benchmark > 0) config.pacing.targetFps = 0;
    if (options.offscreen) config.maxFrames = 100;
    else if (config.headless && config.maxFrames == 0) config.maxFrames = options.smoke ? 4u : 600u;
    NeonArenaApp app(std::move(options));
    Matrix::Engine engine;
    const auto initialized = engine.initialize(config, &app);
    if (!initialized) {
        std::fprintf(stderr, "%s\n", initialized.error().message.c_str());
        return 1;
    }
    const auto result = engine.run();
    const bool ok = result && app.succeeded();
    if (!result) std::fprintf(stderr, "%s\n", result.error().message.c_str());
    engine.shutdown();
    return ok ? 0 : 1;
}
