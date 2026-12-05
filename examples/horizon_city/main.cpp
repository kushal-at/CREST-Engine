#include "car_audio_dsp.hpp"
#include "city_world.hpp"
#include "post_process.hpp"
#include "vehicle_physics.hpp"

#include "matrix/core/asset_pack.hpp"
#include "matrix/core/engine.hpp"
#include "matrix/physics3d/physics3d.hpp"
#include "matrix/platform/android_bridge.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/renderer2d.hpp"
#include "matrix/renderer3d/renderer3d.hpp"
#include "matrix/sound/sound_engine.hpp"
#include "matrix/ui/ui.hpp"
#include "matrix/ui/ui_font.hpp"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace Matrix;
using namespace HorizonCity;

constexpr float kPi = 3.14159265359f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kFixedStep = 1.0f / 60.0f;

enum class CameraMode : std::uint8_t {
    ChaseClose = 0,
    ChaseFar = 1,
    Hood = 2,
    CockpitInterior = 3,
    DroneOrbit = 4,
    Count
};

struct Options {
    bool smoke = false;
    bool profile = false;
    bool testCrash = false;
    bool touchHud = false;
    std::filesystem::path offscreenPath;
    int offscreenFrames = 40;
};

struct TouchHudLayout {
    RectF steerLeft{};
    RectF steerRight{};
    RectF brake{};
    RectF gas{};
    RectF handbrake{};
    RectF btnCam{};
    RectF btnCar{};
    RectF btnTime{};
    RectF btnRespawn{};
};

TouchHudLayout computeTouchHudLayout(float left, float top, float right, float bottom) noexcept {
    TouchHudLayout l{};
    const float btnW = 94.0f;
    const float btnH = 82.0f;
    const float gap = 14.0f;
    const float pad = 26.0f;

    l.steerLeft = {left + pad, bottom - pad - btnH, btnW, btnH};
    l.steerRight = {left + pad + btnW + gap, bottom - pad - btnH, btnW, btnH};

    l.gas = {right - pad - 94.0f, bottom - pad - 120.0f, 94.0f, 120.0f};
    l.brake = {l.gas.x - gap - 88.0f, bottom - pad - btnH, 88.0f, btnH};
    l.handbrake = {l.brake.x, l.brake.y - gap - 54.0f, 88.0f, 54.0f};

    const float utilW = 68.0f;
    const float utilH = 34.0f;
    l.btnCam = {right - pad - utilW, top + 24.0f, utilW, utilH};
    l.btnCar = {l.btnCam.x - 10.0f - utilW, top + 24.0f, utilW, utilH};
    l.btnTime = {l.btnCar.x - 10.0f - utilW, top + 24.0f, utilW, utilH};
    l.btnRespawn = {l.btnTime.x - 10.0f - utilW, top + 24.0f, utilW, utilH};
    return l;
}

bool rectContains(const RectF& r, Vec2 p) noexcept {
    return p.x >= r.x && p.x <= (r.x + r.width) && p.y >= r.y && p.y <= (r.y + r.height);
}

bool parseCliArgs(int argc, char** argv, Options& opt, EngineConfig& cfg) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--headless") {
            cfg.headless = true;
        } else if (arg == "--smoke") {
            opt.smoke = true;
            cfg.headless = true;
        } else if (arg == "--profile") {
            opt.profile = true;
        } else if (arg == "--touch-hud") {
            opt.touchHud = true;
        } else if (arg == "--test-crash") {
            opt.testCrash = true;
            cfg.headless = true;
        } else if (arg == "--frames" && i + 1 < argc) {
            cfg.maxFrames = static_cast<std::uint64_t>(std::max(1, std::atoi(argv[++i])));
        } else if (arg == "--offscreen" && i + 1 < argc) {
            opt.offscreenPath = argv[++i];
            cfg.headless = true;
        } else if (arg == "--offscreen-frames" && i + 1 < argc) {
            opt.offscreenFrames = std::max(1, std::atoi(argv[++i]));
        }
    }
    return true;
}

bool runCollisionStressTest() {
    RHI::DeviceDesc dev;
    dev.backend = RHI::BackendKind::Null;
    dev.width = 640;
    dev.height = 360;
    auto devRes = RHI::createRHIDevice(dev);
    if (!devRes) return false;
    auto rhi = std::move(devRes).value();
    Renderer3D renderer(*rhi);
    if (!renderer.initialize()) return false;
    auto physics = Physics3D::createPhysicsWorld3D();
    CityWorld city;
    if (!city.initialize(renderer, *physics, false)) return false;

    auto catalog = defaultVehicleCatalog();
    VehicleSim sim;
    // Test 1: High speed slam straight into Midtown KayKit building at ix=2, iz=2 (bx=225, bz=225 -> quad {208.5, 0, 208.5})
    sim.spawn(*physics, catalog[3], {208.5f, 0.25f, 175.0f}, 0.0f);
    std::printf("--- Crash Test 1: Midtown KayKit Building @ 208.5, 208.5 (contacts=%u) ---\n", physics->stats().contactCount);
    for (int f = 0; f < 300; ++f) {
        VehicleInput in;
        in.throttle = 1.0f;
        sim.step(*physics, in, kFixedStep);
        const auto& t = sim.telemetry();
        if (f % 20 == 19 || t.position.y < -0.3f || t.position.z > 212.0f) {
            std::printf("  f=%3d pos=(%.2f, %.2f, %.2f) spd=%.1f km/h grnd=%d contacts=%u\n",
                        f, t.position.x, t.position.y, t.position.z, t.speedKmh,
                        t.groundedAny ? 1 : 0, physics->stats().contactCount);
            if (t.position.y < -0.3f) { std::printf("  FELL BELOW WORLD!\n"); break; }
            if (t.position.z > 212.0f) { std::printf("  WENT THROUGH BUILDING!\n"); break; }
        }
    }

    // Test 2: Hit Downtown building at (-28.5, 28.5) from road (0, 28.5) going -X
    sim.spawn(*physics, catalog[3], {0.0f, 0.25f, 28.5f}, -kPi * 0.5f);
    std::printf("--- Crash Test 2: Downtown Building @ -28.5, 28.5 (dir -X) ---\n");
    for (int f = 0; f < 300; ++f) {
        VehicleInput in;
        in.throttle = 1.0f;
        sim.step(*physics, in, kFixedStep);
        const auto& t = sim.telemetry();
        if (f % 20 == 19 || t.position.y < -0.3f || t.position.x < -30.0f) {
            std::printf("  f=%3d pos=(%.2f, %.2f, %.2f) spd=%.1f km/h grnd=%d contacts=%u\n",
                        f, t.position.x, t.position.y, t.position.z, t.speedKmh,
                        t.groundedAny ? 1 : 0, physics->stats().contactCount);
            if (t.position.y < -0.3f) { std::printf("  FELL BELOW WORLD!\n"); break; }
            if (t.position.x < -30.0f) { std::printf("  WENT THROUGH BUILDING!\n"); break; }
        }
    }

    city.shutdown(renderer, *physics);
    renderer.shutdown();
    return true;
}

bool runHeadlessSimulationSmoke() {
    auto physics = Physics3D::createPhysicsWorld3D();
    CityWorld city;
    // Empty offscreen Null device smoke just tests physics + audio + drivetrain cleanly without GPU stalls
    Physics3D::ColliderShape3D road;
    road.type = Physics3D::ShapeType3D::Box;
    road.halfExtents = {500.0f, 1.0f, 500.0f};
    road.layer = 1u;
    road.material.friction = 0.85f;
    Physics3D::RigidBody3DDesc rb;
    rb.type = Physics3D::BodyType3D::Static;
    rb.position = {0.0f, -1.15f, 0.0f};
    rb.shapes.push_back(road);
    (void)physics->createBody(rb);

    auto catalog = defaultVehicleCatalog();
    VehicleSim sim;
    sim.spawn(*physics, catalog[0], {0.0f, 0.25f, 0.0f}, 0.0f);

    float peakSpeedKmh = 0.0f;
    std::int32_t peakGear = 1;
    for (int f = 0; f < 60 * 10; ++f) {
        VehicleInput in;
        in.throttle = 1.0f;
        in.steer = (f > 240 && f < 300) ? 0.45f : 0.0f;
        in.handbrake = (f >= 480 && f < 520);
        sim.step(*physics, in, kFixedStep);
        const auto& t = sim.telemetry();
        peakSpeedKmh = std::max(peakSpeedKmh, t.speedKmh);
        peakGear = std::max(peakGear, t.gear);
    }

    // Verify real-time CarAudioDSP produces finite, modulated high-RPM waveform
    Audio::AudioEngine audio;
    if (!audio.initialize(true)) return false;
    CarAudioDSP dsp;
    dsp.attach(audio);
    dsp.telemetry.rpm.store(6400.0f, std::memory_order_relaxed);
    dsp.telemetry.throttle.store(0.95f, std::memory_order_relaxed);
    dsp.telemetry.speedMps.store(42.0f, std::memory_order_relaxed);
    dsp.telemetry.gear.store(peakGear, std::memory_order_relaxed);
    dsp.telemetry.turboBoost.store(0.85f, std::memory_order_relaxed);
    dsp.telemetry.tireSlip.store(0.55f, std::memory_order_relaxed);

    std::vector<float> buf(4096u * 2u, 0.0f);
    audio.mixStereoFrames(buf.data(), 4096u);
    double sumSq = 0.0;
    for (float s : buf) {
        if (!std::isfinite(s)) return false;
        sumSq += static_cast<double>(s) * static_cast<double>(s);
    }
    const double rms = std::sqrt(sumSq / static_cast<double>(buf.size()));
    dsp.detach(audio);
    audio.shutdown();

    std::printf("Horizon City smoke: peak_speed=%.1f km/h peak_gear=%d grounded=%d audio_rms=%.4f\n",
                peakSpeedKmh, peakGear, sim.telemetry().groundedAny ? 1 : 0, rms);
    return peakSpeedKmh > 95.0f && peakGear >= 3 && sim.telemetry().groundedAny && rms > 0.01 && rms < 1.2;
}

class HorizonCityApp final : public IApplication {
public:
    explicit HorizonCityApp(Options opt) : options_(std::move(opt)) {}

    Result<void> onInitialize(Engine& engine) override {
        catalog_ = defaultVehicleCatalog();
#if defined(__ANDROID__)
        touchHudActive_ = true;
#else
        touchHudActive_ = options_.touchHud;
#endif

        RHI::DeviceDesc dev;
        dev.width = engine.window() ? engine.window()->width() : engine.config().window.width;
        dev.height = engine.window() ? engine.window()->height() : engine.config().window.height;
        dev.nativeWindowHandle = engine.window() ? engine.window()->nativeHandle() : nullptr;
        const bool offscreenD3d12 = !options_.offscreenPath.empty();
        dev.backend = offscreenD3d12 ? RHI::BackendKind::Direct3D12
                                     : (engine.config().headless ? RHI::BackendKind::Null : RHI::BackendKind::Auto);
        dev.vsync = !engine.config().headless;

        auto devRes = RHI::createRHIDevice(dev);
        if (!devRes) return Result<void>::err(devRes.error());
        rhi_ = std::move(devRes).value();

        renderer_ = std::make_unique<Renderer3D>(*rhi_);
        hud_ = std::make_unique<Renderer2D>(*rhi_);
        post_ = std::make_unique<PostProcessPipeline>(*rhi_);

        const bool useHdrPost = (!engine.config().headless || offscreenD3d12);
        if (useHdrPost) {
            (void)renderer_->setColorTargetFormat(RHI::TextureFormat::RGBA16F);
        }
        if (auto r = renderer_->initialize(); !r) return r;
        if (auto r = hud_->initialize(); !r) return r;
        if (useHdrPost) {
            if (auto r = post_->initialize(dev.width, dev.height); !r) return r;
        }
        useHdrPost_ = useHdrPost;

        (void)fonts_.initializeDefaults(*hud_);

        physics_ = Physics3D::createPhysicsWorld3D();
        if (auto r = world_.initialize(*renderer_, *physics_, options_.smoke && !offscreenD3d12); !r) {
            return r;
        }

        // Load AssetEngine-rasterized HUD PNGs via mounted AssetVFS pack or filesystem
        auto loadHudOpt = [&](const char* p) -> Texture2D {
            auto r = hud_->loadTextureFromFile(p, RHI::FilterMode::Linear);
            return r ? r.value() : Texture2D{};
        };
        texDial_ = loadHudOpt("assets/hud/tachometer_dial.png");
        texNeedle_ = loadHudOpt("assets/hud/gauge_needle.png");
        texMinimapFrame_ = loadHudOpt("assets/hud/minimap_bezel.png");
        texCarChevron_ = loadHudOpt("assets/hud/car_chevron.png");
        texHeadlights_ = loadHudOpt("assets/hud/icon_headlights.png");
        texHandbrake_ = loadHudOpt("assets/hud/icon_handbrake.png");

        spawnCar(3, {0.0f, 0.25f, -45.0f}, 0.0f);
        world_.setAtmosphere(atmosphere_, *renderer_);
        if (rhi_) rhi_->waitIdle();

        if (!engine.config().headless) {
            if (auto sr = sound_.initialize(); sr.isOk()) {
                audioDsp_.attach(sound_.mixer());
                sound_.setRoomPreset(Sound::RoomPreset::Outdoors);
                sound_.mixer().setBusVolume(Audio::AudioBus::Master, 0.72f);
                if (!world_.foleyAmbientLoopPath().empty()) {
                    Audio::PlayParams lp;
                    lp.loop = true;
                    lp.volume = 0.08f;
                    lp.bus = Audio::AudioBus::SFX;
                    ambientVoice_ = sound_.playByUri(world_.foleyAmbientLoopPath(), lp);
                }
                if (!world_.foleyTurfClipPath().empty()) {
                    Audio::PlayParams tp;
                    tp.loop = true;
                    tp.volume = 0.0f;
                    tp.bus = Audio::AudioBus::SFX;
                    turfVoice_ = sound_.playByUri(world_.foleyTurfClipPath(), tp);
                }
                audioActive_ = true;
            }
        }

        resize(dev.width, dev.height);
        camera_.position = {0.0f, 2.2f, -52.0f};
        camera_.fovDegrees = 56.0f;
        camera_.nearPlane = 0.18f;
        camera_.farPlane = 950.0f;
        return Result<void>::ok();
    }

    void onEvent(Engine& engine, const PlatformEvent& event) override {
        if (event.type == PlatformEventType::WindowResized &&
            event.data.resize.width > 0 && event.data.resize.height > 0 && rhi_) {
            if (auto r = rhi_->resizeSwapchain(event.data.resize.width, event.data.resize.height); !r) {
                (void)check(engine, r);
                return;
            }
            resize(event.data.resize.width, event.data.resize.height);
        }
    }

    void onAppPause(Engine&) override {
        if (audioActive_) {
            audioDsp_.telemetry.muted.store(true, std::memory_order_relaxed);
            sound_.mixer().setBusVolume(Audio::AudioBus::Master, 0.0f);
        }
    }

    void onAppResume(Engine&) override {
        if (audioActive_) {
            audioDsp_.telemetry.muted.store(muted_, std::memory_order_relaxed);
            sound_.mixer().setBusVolume(Audio::AudioBus::Master, muted_ ? 0.0f : 0.72f);
        }
    }

    void onSurfaceCreated(Engine& engine,
                          void* nativeWindow,
                          std::uint32_t width,
                          std::uint32_t height) override {
        if (rhi_ && width > 0u && height > 0u) {
            if (auto r = rhi_->rebindNativeWindow(nativeWindow, width, height); !r) {
                (void)check(engine, r);
                return;
            }
            resize(width, height);
        }
    }

    void onSurfaceDestroyed(Engine&) override {
        if (rhi_) {
            rhi_->releaseNativeSurface();
        }
    }

    void onUpdate(Engine& engine, double dt) override {
        const float fdt = static_cast<float>(std::min(dt, 0.1));
        worldTime_ += fdt;

        if (engine.config().headless) {
            pendingInput_ = {};
            pendingInput_.throttle = 0.85f;
            pendingInput_.steer = (worldTime_ > 0.35f && worldTime_ < 0.85f) ? 0.25f : 0.0f;
            lastUpdateDt_ = fdt;
            return;
        }

        const auto& inp = engine.input();
        if (inp.hasAnyTouchInput()) {
            touchHudActive_ = true;
        }
        const auto pressed = [&](KeyCode k) { return inp.isKeyPressed(k); };

        if (pressed(KeyCode::Escape)) {
            engine.requestShutdown();
            return;
        }
        if (pressed(KeyCode::F1)) showHelp_ = !showHelp_;
        if (pressed(KeyCode::F2)) showMinimalHud_ = !showMinimalHud_;
        if (pressed(KeyCode::F3)) showPhysicsDebug_ = !showPhysicsDebug_;
        if (pressed(KeyCode::M)) {
            muted_ = !muted_;
            audioDsp_.telemetry.muted.store(muted_, std::memory_order_relaxed);
            sound_.mixer().setBusVolume(Audio::AudioBus::Master, muted_ ? 0.0f : 0.72f);
        }

        // Atmosphere / Time-of-Day Switching
        if (pressed(KeyCode::Num1)) setAtmosphere(AtmospherePreset::GoldenSunset);
        if (pressed(KeyCode::Num2)) setAtmosphere(AtmospherePreset::CrispNoon);
        if (pressed(KeyCode::Num3)) setAtmosphere(AtmospherePreset::MidnightRain);
        if (pressed(KeyCode::Num4)) setAtmosphere(AtmospherePreset::MorningMist);
        if (pressed(KeyCode::T)) {
            const int nxt = (static_cast<int>(atmosphere_) + 1) % static_cast<int>(AtmospherePreset::Count);
            setAtmosphere(static_cast<AtmospherePreset>(nxt));
        }

        // Switch 5 Cars Live (Tab / Num6..0 or N/B)
        if (pressed(KeyCode::Tab) || pressed(KeyCode::N)) {
            switchCar((activeCarIdx_ + 1) % 5);
        } else if (pressed(KeyCode::B)) {
            switchCar((activeCarIdx_ + 4) % 5);
        } else if (pressed(KeyCode::F6)) {
            switchCar(0);
        } else if (pressed(KeyCode::F7)) {
            switchCar(1);
        } else if (pressed(KeyCode::F8)) {
            switchCar(2);
        } else if (pressed(KeyCode::F9)) {
            switchCar(3);
        } else if (pressed(KeyCode::F10)) {
            switchCar(4);
        }

        if (pressed(KeyCode::C)) {
            const int nxt = (static_cast<int>(camMode_) + 1) % static_cast<int>(CameraMode::Count);
            camMode_ = static_cast<CameraMode>(nxt);
        }
        if (pressed(KeyCode::V)) {
            sprintActive_ = !sprintActive_;
            if (sprintActive_) {
                checkpointIdx_ = 0;
                sprintElapsed_ = 0.0f;
            }
        }
        if (pressed(KeyCode::R)) {
            float respawnYaw = 0.0f;
            const Vec3 pos = world_.nearestRoadRespawn(vehicle_.telemetry().position, respawnYaw);
            vehicle_.resetAt(*physics_, pos, respawnYaw);
        }

        // Drone camera mouse orbit / zoom
        if (camMode_ == CameraMode::DroneOrbit || inp.isMouseButtonDown(MouseButton::Right)) {
            if (inp.isMouseButtonDown(MouseButton::Left) || inp.isMouseButtonDown(MouseButton::Right)) {
                orbitYawOffset_ += inp.mouseDeltaX() * 0.0055f;
                orbitPitch_ = std::clamp(orbitPitch_ + inp.mouseDeltaY() * 0.0045f, 0.05f, 1.15f);
            }
            if (std::abs(inp.scrollDeltaY()) > 0.01f) {
                orbitDist_ = std::clamp(orbitDist_ - inp.scrollDeltaY() * 0.7f, 3.2f, 22.0f);
            }
        } else {
            orbitYawOffset_ = 0.0f;
        }

        pendingInput_.throttle = (inp.isKeyDown(KeyCode::W) || inp.isKeyDown(KeyCode::Up)) ? 1.0f : 0.0f;
        pendingInput_.brake = (inp.isKeyDown(KeyCode::S) || inp.isKeyDown(KeyCode::Down)) ? 1.0f : 0.0f;
        const float right = (inp.isKeyDown(KeyCode::D) || inp.isKeyDown(KeyCode::Right)) ? 1.0f : 0.0f;
        const float left = (inp.isKeyDown(KeyCode::A) || inp.isKeyDown(KeyCode::Left)) ? 1.0f : 0.0f;
        pendingInput_.steer = right - left;
        pendingInput_.handbrake = inp.isKeyDown(KeyCode::Space);
        pendingInput_.hornDown = inp.isKeyDown(KeyCode::H);
        pendingInput_.shiftUpPressed |= pressed(KeyCode::E) || pressed(KeyCode::LeftShift) ||
                                        inp.isGamepadButtonPressed(GamepadButton::RightBumper);
        pendingInput_.shiftDownPressed |= pressed(KeyCode::Q) || pressed(KeyCode::LeftControl) ||
                                          inp.isGamepadButtonPressed(GamepadButton::LeftBumper);
        pendingInput_.toggleManualPressed |= pressed(KeyCode::G) ||
                                             inp.isGamepadButtonPressed(GamepadButton::Back);
        pendingInput_.toggleHeadlightsPressed |= pressed(KeyCode::L);

        // Controller / Gamepad analog inputs (Bluetooth / USB controllers on Android & Windows)
        if (inp.hasGamepadInput()) {
            const float gpRt = inp.gamepadAxis(GamepadAxis::RightTrigger);
            const float gpLt = inp.gamepadAxis(GamepadAxis::LeftTrigger);
            const float gpSteer = inp.gamepadAxis(GamepadAxis::LeftX);
            if (gpRt > 0.05f || inp.isGamepadButtonDown(GamepadButton::A)) {
                pendingInput_.throttle = std::max(pendingInput_.throttle,
                                                  std::max(gpRt, inp.isGamepadButtonDown(GamepadButton::A) ? 1.0f : 0.0f));
            }
            if (gpLt > 0.05f || inp.isGamepadButtonDown(GamepadButton::X)) {
                pendingInput_.brake = std::max(pendingInput_.brake,
                                               std::max(gpLt, inp.isGamepadButtonDown(GamepadButton::X) ? 1.0f : 0.0f));
            }
            if (std::abs(gpSteer) > 0.05f) {
                pendingInput_.steer = gpSteer;
            }
            if (inp.isGamepadButtonDown(GamepadButton::B)) {
                pendingInput_.handbrake = true;
            }
            if (inp.isGamepadButtonPressed(GamepadButton::Y)) {
                camMode_ = static_cast<CameraMode>((static_cast<int>(camMode_) + 1) %
                                                   static_cast<int>(CameraMode::Count));
            }
        }

        // Virtual Touch Driving HUD (multi-touch on Android + desktop `--touch-hud` preview)
        touchSteerLDown_ = false;
        touchSteerRDown_ = false;
        touchBrakeDown_ = false;
        touchGasDown_ = false;
        touchHandbrakeDown_ = false;
        if (touchHudActive_) {
            const Vec2 tl = hudCam_.screenToWorld({0.0f, 0.0f});
            const TouchHudLayout tlLayout = computeTouchHudLayout(tl.x, tl.y, -tl.x, -tl.y);
            auto applyPointer = [&](Vec2 screenPt, bool justPressed) {
                const Vec2 wp = hudCam_.screenToWorld(screenPt);
                if (rectContains(tlLayout.steerLeft, wp)) {
                    touchSteerLDown_ = true;
                } else if (rectContains(tlLayout.steerRight, wp)) {
                    touchSteerRDown_ = true;
                } else if (rectContains(tlLayout.gas, wp)) {
                    touchGasDown_ = true;
                } else if (rectContains(tlLayout.brake, wp)) {
                    touchBrakeDown_ = true;
                } else if (rectContains(tlLayout.handbrake, wp)) {
                    touchHandbrakeDown_ = true;
                } else if (justPressed) {
                    if (rectContains(tlLayout.btnCam, wp)) {
                        camMode_ = static_cast<CameraMode>((static_cast<int>(camMode_) + 1) %
                                                           static_cast<int>(CameraMode::Count));
                    } else if (rectContains(tlLayout.btnCar, wp)) {
                        switchCar((activeCarIdx_ + 1) % 5);
                    } else if (rectContains(tlLayout.btnTime, wp)) {
                        const int nxt = (static_cast<int>(atmosphere_) + 1) %
                                        static_cast<int>(AtmospherePreset::Count);
                        setAtmosphere(static_cast<AtmospherePreset>(nxt));
                    } else if (rectContains(tlLayout.btnRespawn, wp)) {
                        float respawnYaw = 0.0f;
                        const Vec3 pos = world_.nearestRoadRespawn(vehicle_.telemetry().position, respawnYaw);
                        vehicle_.resetAt(*physics_, pos, respawnYaw);
                    }
                }
            };

            for (const auto& tp : inp.touches()) {
                if (tp.active) {
                    applyPointer({tp.x, tp.y}, tp.pressedThisFrame);
                }
            }
            if (inp.isMouseButtonDown(MouseButton::Left)) {
                applyPointer({inp.mouseX(), inp.mouseY()},
                             inp.isMouseButtonPressed(MouseButton::Left));
            }
            if (touchGasDown_) pendingInput_.throttle = 1.0f;
            if (touchBrakeDown_) pendingInput_.brake = 1.0f;
            if (touchSteerRDown_ || touchSteerLDown_) {
                pendingInput_.steer = (touchSteerRDown_ ? 1.0f : 0.0f) - (touchSteerLDown_ ? 1.0f : 0.0f);
            }
            if (touchHandbrakeDown_) pendingInput_.handbrake = true;
        }

        lastUpdateDt_ = fdt;
        if (sprintActive_) {
            sprintElapsed_ += fdt;
        }
    }

    void onFixedUpdate(Engine&, double dt) override {
        const auto t0 = std::chrono::steady_clock::now();
        const float fdt = static_cast<float>(dt);
        vehicle_.step(*physics_, pendingInput_, fdt);
        pendingInput_.shiftUpPressed = false;
        pendingInput_.shiftDownPressed = false;
        pendingInput_.toggleManualPressed = false;
        pendingInput_.toggleHeadlightsPressed = false;

        world_.updateTraffic(*physics_, vehicle_.telemetry().position, fdt);
        world_.updateEffects(vehicle_.telemetry(), vehicle_.wheels(), fdt);
        const auto t1 = std::chrono::steady_clock::now();
        profFixedMs_ += std::chrono::duration<double, std::milli>(t1 - t0).count();

        if (sprintActive_ && !world_.checkpoints().empty()) {
            const Vec3 cp = world_.checkpoints()[static_cast<std::size_t>(checkpointIdx_)];
            const Vec3 dp = vehicle_.telemetry().position - cp;
            if (dp.x * dp.x + dp.z * dp.z < 12.0f * 12.0f) {
                ++checkpointIdx_;
                if (audioActive_) {
                    (void)sound_.playPreset(Sound::SfxPreset::Coin);
                }
                if (checkpointIdx_ >= static_cast<int>(world_.checkpoints().size())) {
                    lastLapTime_ = sprintElapsed_;
                    if (bestLapTime_ <= 0.0f || sprintElapsed_ < bestLapTime_) {
                        bestLapTime_ = sprintElapsed_;
                    }
                    checkpointIdx_ = 0;
                    sprintElapsed_ = 0.0f;
                }
            }
        }

        // Sync Lock-Free Audio Telemetry Snapshot
        const auto& tel = vehicle_.telemetry();
        const auto& sp = vehicle_.spec();
        audioDsp_.telemetry.rpm.store(tel.rpm, std::memory_order_relaxed);
        audioDsp_.telemetry.idleRpm.store(sp.idleRpm, std::memory_order_relaxed);
        audioDsp_.telemetry.redlineRpm.store(sp.redlineRpm, std::memory_order_relaxed);
        audioDsp_.telemetry.throttle.store(tel.throttle, std::memory_order_relaxed);
        audioDsp_.telemetry.load.store(tel.load, std::memory_order_relaxed);
        audioDsp_.telemetry.speedMps.store(tel.speedMps, std::memory_order_relaxed);
        audioDsp_.telemetry.turboBoost.store(tel.turboBoost, std::memory_order_relaxed);
        audioDsp_.telemetry.tireSlip.store(tel.tireSlipMax, std::memory_order_relaxed);
        audioDsp_.telemetry.tireLoad.store(tel.groundedAny ? 1.0f : 0.0f, std::memory_order_relaxed);
        audioDsp_.telemetry.onTurf.store(tel.surfaceTurfBlend, std::memory_order_relaxed);
        audioDsp_.telemetry.gear.store(tel.gear, std::memory_order_relaxed);
        audioDsp_.telemetry.cylinders.store(sp.cylinders, std::memory_order_relaxed);
        audioDsp_.telemetry.shiftCounter.store(tel.shiftSerial, std::memory_order_relaxed);
        audioDsp_.telemetry.bovCounter.store(tel.bovSerial, std::memory_order_relaxed);
        audioDsp_.telemetry.popCounter.store(tel.popSerial, std::memory_order_relaxed);
        audioDsp_.telemetry.limiterActive.store(tel.limiterActive, std::memory_order_relaxed);
        audioDsp_.telemetry.cabinInterior.store(camMode_ == CameraMode::CockpitInterior, std::memory_order_relaxed);
        audioDsp_.telemetry.hornActive.store(pendingInput_.hornDown, std::memory_order_relaxed);

        if (audioActive_) {
            sound_.mixer().setListener3D(camera_.position, camera_.forward(), camera_.up());
            if (turfVoice_.isValid()) {
                const float tvVol = std::clamp(tel.surfaceTurfBlend * (tel.speedMps / 16.0f) * 0.55f, 0.0f, 0.55f);
                const float tvPitch = std::clamp(0.75f + tel.speedMps * 0.025f, 0.75f, 1.55f);
                sound_.mixer().updateVoice(turfVoice_, tvPitch, tvVol);
            }
            if (ambientVoice_.isValid()) {
                const float ambVol = (atmosphere_ == AtmospherePreset::MidnightRain) ? 0.14f : 0.06f;
                sound_.mixer().updateVoice(ambientVoice_, 1.0f, ambVol);
            }
            sound_.update(fdt);
        }
    }

    void onRender(Engine& engine, double fixedAlpha) override {
        if (failed_) return;
        const float alpha = static_cast<float>(std::clamp(fixedAlpha, 0.0, 1.0));
        updateCamera(lastUpdateDt_, alpha);

        using Clk = std::chrono::steady_clock;
        auto msSince = [](Clk::time_point a, Clk::time_point b) {
            return std::chrono::duration<double, std::milli>(b - a).count();
        };
        const auto tBegin = Clk::now();
        if (!check(engine, rhi_->beginFrame())) return;
        const auto tBeginRhi = Clk::now();

        Environment3D env = renderer_->environment();
        env.timeSeconds = worldTime_;
        renderer_->setEnvironment(env);

        RHI::RenderPassDesc passDesc;
        if (useHdrPost_ && post_->isInitialized()) {
            passDesc.renderTarget = post_->hdrSceneTarget();
        }
        renderer_->beginPass(camera_, passDesc);
        const auto tWorld0 = Clk::now();
        world_.renderWorld(*renderer_,
                           camera_,
                           atmosphere_,
                           vehicle_,
                           activeCarIdx_,
                           camMode_ == CameraMode::CockpitInterior,
                           worldTime_,
                           alpha);
        if (sprintActive_ && !world_.checkpoints().empty()) {
            const Vec3 cp = world_.checkpoints()[static_cast<std::size_t>(checkpointIdx_)];
            world_.renderCheckpointGate(*renderer_, cp, worldTime_);
        }
        if (showPhysicsDebug_) {
            physics_->debugDraw(*renderer_);
        }
        const auto tWorld1 = Clk::now();
        if (!check(engine, renderer_->endPass())) return;
        const auto t3dEnd = Clk::now();

        if (useHdrPost_ && post_->isInitialized()) {
            PostProcessSettings pp;
            pp.exposure = (atmosphere_ == AtmospherePreset::MidnightRain) ? 1.24f : 1.06f;
            pp.bloomThreshold = (atmosphere_ == AtmospherePreset::MidnightRain) ? 0.85f : 1.08f;
            pp.bloomIntensity = (atmosphere_ == AtmospherePreset::MidnightRain) ? 0.58f : 0.36f;
            pp.vignetteStrength = 0.22f;
            pp.fxaaStrength = 0.85f;
            if (!check(engine, post_->executeComposite(pp))) return;
        }
        const auto tPostEnd = Clk::now();

        if (!options_.smoke || !options_.offscreenPath.empty()) {
            RHI::RenderPassDesc overlay;
            overlay.clear = false;
            hud_->beginPass(hudCam_, SortMode::LayerAndDepth, overlay);
            drawHudOverlay(engine, alpha);
            if (!check(engine, hud_->endPass())) return;
        }
        const auto tHudEnd = Clk::now();

        if (!check(engine, rhi_->endFrame())) return;
        const auto tEndRhi = Clk::now();
        ++renderedFrames_;

        if (options_.profile && renderedFrames_ > 2) {
            ++profSamples_;
            const double thisMs = msSince(tBegin, tEndRhi);
            const double gapMs = hasLastEnd_ ? msSince(lastFrameEnd_, tBegin) : 0.0;
            profMaxMs_ = std::max(profMaxMs_, thisMs);
            profGapMs_ += gapMs;
            profMaxGapMs_ = std::max(profMaxGapMs_, gapMs);
            profWaitMs_ += msSince(tBegin, tBeginRhi);
            profWorldMs_ += msSince(tWorld0, tWorld1);
            prof3dEndMs_ += msSince(tWorld1, t3dEnd);
            profPostMs_ += msSince(t3dEnd, tPostEnd);
            profHudMs_ += msSince(tPostEnd, tHudEnd);
            profEndRhiMs_ += msSince(tHudEnd, tEndRhi);
            profTotalMs_ += thisMs;
        }
        lastFrameEnd_ = tEndRhi;
        hasLastEnd_ = true;

        if (!options_.offscreenPath.empty() && static_cast<int>(renderedFrames_) >= options_.offscreenFrames) {
            if (!captureScreenshot(options_.offscreenPath)) {
                failed_ = true;
            } else {
                captured_ = true;
            }
            engine.requestShutdown();
        }
    }

    void onShutdown(Engine&) noexcept override {
        if (options_.profile && profSamples_ > 0 && rhi_ && renderer_) {
            const double n = static_cast<double>(profSamples_);
            const auto rs = renderer_->stats();
            const auto hs = rhi_->stats();
            std::printf("PROFILE GPU='%s' samples=%d total=%.2fms (max=%.2fms) gap=%.2fms (maxGap=%.2fms) | fixed=%.2fms wait=%.2fms world=%.2fms r3d=%.2fms post=%.2fms hud=%.2fms end=%.2fms | gpu=%.2fms rhiDraws=%llu r3dDraws=%llu shadDraws=%llu tris=%llu texBinds=%llu\n",
                        rhi_->adapterName(), profSamples_, profTotalMs_ / n, profMaxMs_,
                        profGapMs_ / n, profMaxGapMs_,
                        profFixedMs_ / n, profWaitMs_ / n, profWorldMs_ / n,
                        prof3dEndMs_ / n, profPostMs_ / n, profHudMs_ / n, profEndRhiMs_ / n,
                        hs.gpuFrameTimeMs,
                        static_cast<unsigned long long>(hs.drawCalls),
                        static_cast<unsigned long long>(rs.drawCalls),
                        static_cast<unsigned long long>(rs.shadowDrawCalls),
                        static_cast<unsigned long long>(rs.trianglesSubmitted),
                        static_cast<unsigned long long>(hs.textureBinds));
        }
        if (rhi_) rhi_->waitIdle();
        if (audioActive_) {
            audioDsp_.detach(sound_.mixer());
            sound_.shutdown();
            audioActive_ = false;
        }
        vehicle_.destroy(*physics_);
        world_.shutdown(*renderer_, *physics_);
        if (hud_) {
            hud_->destroyTexture(texDial_);
            hud_->destroyTexture(texNeedle_);
            hud_->destroyTexture(texMinimapFrame_);
            hud_->destroyTexture(texCarChevron_);
            hud_->destroyTexture(texHeadlights_);
            hud_->destroyTexture(texHandbrake_);
            fonts_.shutdown(hud_.get());
            hud_->shutdown();
        }
        if (post_) post_->shutdown();
        if (renderer_) renderer_->shutdown();
    }

    [[nodiscard]] bool succeeded() const noexcept {
        return !failed_ && (options_.offscreenPath.empty() || captured_);
    }

private:
    bool check(Engine& engine, const Result<void>& res) {
        if (res) return true;
        std::fprintf(stderr, "Horizon City error: %s\n", res.error().message.c_str());
        failed_ = true;
        engine.requestShutdown();
        return false;
    }

    void resize(std::uint32_t w, std::uint32_t h) {
        camera_.setViewport(w, h);
        hudCam_.setViewport(w, h);
        hudCam_.zoom = std::max(0.5f, std::min(static_cast<float>(w) / 1600.0f, static_cast<float>(h) / 900.0f));
        if (useHdrPost_ && post_ && post_->isInitialized()) {
            (void)post_->resize(w, h);
        }
    }

    void setAtmosphere(AtmospherePreset preset) noexcept {
        atmosphere_ = preset;
        if (renderer_) world_.setAtmosphere(preset, *renderer_);
    }

    void spawnCar(int idx, Vec3 pos, float yaw) {
        activeCarIdx_ = std::clamp(idx, 0, 4);
        vehicle_.spawn(*physics_, catalog_[static_cast<std::size_t>(activeCarIdx_)], pos, yaw);
        const auto& vis = world_.carVisual(activeCarIdx_);
        vehicle_.calibrateFromWheelHubs(vis.wheelHubs, vis.measuredWheelRadius);
    }

    void switchCar(int idx) {
        const auto& tel = vehicle_.telemetry();
        const Vec3 pos{tel.position.x, std::max(0.25f, tel.position.y + 0.15f), tel.position.z};
        const float yaw = tel.rotation.toEulerRadians().y;
        const bool wasManual = tel.manualTransmission;
        spawnCar(idx, pos, yaw);
        (void)wasManual;
    }

    void updateCamera(float dt, float renderAlpha) {
        const auto& tel = vehicle_.telemetry();
        const Vec3 carPos = vehicle_.interpolatedPosition(renderAlpha);
        const Quat carRot = vehicle_.interpolatedRotation(renderAlpha);
        const Vec3 fwd = carRot.rotate({0.0f, 0.0f, 1.0f}).normalized({0, 0, 1});
        const float speedKmh = tel.speedKmh;

        if (camMode_ == CameraMode::CockpitInterior) {
            const auto& vis = world_.carVisual(activeCarIdx_);
            const Vec3 eye = carPos + carRot.rotate(vis.cockpitEyeLocal);
            const Vec3 target = eye + fwd * 30.0f + Vec3{0.0f, -0.45f, 0.0f};
            camera_.position = eye;
            const Vec3 d = (target - eye).normalized({0, 0, 1});
            camera_.yawRadians = std::atan2(d.x, d.z);
            camera_.pitchRadians = std::asin(std::clamp(-d.y, -0.95f, 0.95f));
            camera_.fovDegrees = 68.0f;
            return;
        }

        if (camMode_ == CameraMode::Hood) {
            const auto& vis = world_.carVisual(activeCarIdx_);
            const Vec3 eye = carPos + carRot.rotate(vis.hoodEyeLocal);
            camera_.position = eye;
            camera_.yawRadians = std::atan2(fwd.x, fwd.z);
            camera_.pitchRadians = 0.03f;
            camera_.fovDegrees = 64.0f + std::clamp(speedKmh / 240.0f, 0.0f, 1.0f) * 10.0f;
            return;
        }

        float dist = 6.9f;
        float height = 1.72f;
        float fov = 56.0f + std::clamp(speedKmh / 240.0f, 0.0f, 1.0f) * 14.0f;
        Vec3 camBackDir = -Vec3{fwd.x, 0.0f, fwd.z}.normalized({0, 0, -1});

        if (camMode_ == CameraMode::ChaseFar) {
            dist = 9.4f;
            height = 2.65f;
        } else if (camMode_ == CameraMode::DroneOrbit) {
            dist = orbitDist_;
            height = std::sin(orbitPitch_) * orbitDist_ + 0.8f;
            const float carYaw = std::atan2(fwd.x, fwd.z) + orbitYawOffset_;
            camBackDir = {-std::sin(carYaw), 0.0f, -std::cos(carYaw)};
        } else {
            dist += std::clamp(speedKmh / 260.0f, 0.0f, 1.0f) * 1.1f;
        }

        const Vec3 pivot = carPos + Vec3{0.0f, 1.02f, 0.0f};
        Vec3 desiredPos = pivot + camBackDir * dist + Vec3{0.0f, height, 0.0f};

        // Raycast camera-to-pivot protection so buildings never occlude player car
        const Vec3 arm = desiredPos - pivot;
        const float armLen = arm.length();
        if (armLen > 0.5f) {
            const auto camHit = physics_->raycast(pivot, arm / armLen, armLen, VehicleSim::kWorldRayMask, vehicle_.bodyHandle());
            if (camHit.hit && camHit.distance > 1.2f) {
                desiredPos = pivot + (arm / armLen) * (camHit.distance - 0.35f);
            }
        }

        const float lookAhead = 9.0f;
        if (!camInitialized_) {
            smoothCamPos_ = desiredPos;
            smoothCamLook_ = pivot + fwd * lookAhead;
            camInitialized_ = true;
        } else {
            const float safeDt = std::max(0.001f, dt);
            const float lerpPos = 1.0f - std::exp(-16.0f * safeDt);
            const float lerpLook = 1.0f - std::exp(-22.0f * safeDt);
            smoothCamPos_ = Vec3::lerp(smoothCamPos_, desiredPos, lerpPos);
            smoothCamLook_ = Vec3::lerp(smoothCamLook_, pivot + fwd * lookAhead, lerpLook);
        }

        camera_.position = smoothCamPos_;
        const Vec3 lookDir = (smoothCamLook_ - smoothCamPos_).normalized({0, 0, 1});
        camera_.yawRadians = std::atan2(lookDir.x, lookDir.z);
        camera_.pitchRadians = std::asin(std::clamp(-lookDir.y, -0.95f, 0.95f));
        camera_.fovDegrees = fov;
    }

    void drawHudOverlay(Engine& engine, float renderAlpha) {
        const Vec2 tl = hudCam_.screenToWorld({0.0f, 0.0f});
        const float left = tl.x;
        const float top = tl.y;
        const float right = -tl.x;
        const float bottom = -tl.y;
        const float sw = right - left;
        const float sh = bottom - top;
        const auto& tel = vehicle_.telemetry();
        const auto& sp = vehicle_.spec();
        const Vec3 renderPos = vehicle_.interpolatedPosition(renderAlpha);
        const Quat renderRot = vehicle_.interpolatedRotation(renderAlpha);

        auto pt = [&](float xFromLeft, float yFromTop) -> Vec2 {
            return {left + xFromLeft, top + yFromTop};
        };

        // Quiet graphite palette (unslop: one neutral ramp, warm ivory text, restrained crimson accent)
        const Color cSurface = Color::fromRgba8(17, 19, 23, 206);
        const Color cHairline = Color::fromRgba8(242, 240, 235, 30);
        const Color cTextPrimary = Color::fromRgba8(242, 240, 235);
        const Color cTextSecondary = Color::fromRgba8(162, 166, 176);
        const Color cAccentRed = Color::fromRgba8(225, 59, 48);

        // 1. Top-Left Vehicle & District Identity (quiet, zero neon border)
        {
            const std::string district = world_.districtNameAt(renderPos);
            SdfBoxDesc bar;
            bar.rect = {left + 24.0f, top + 24.0f, 320.0f, 52.0f};
            bar.radii = CornerRadii::all(8.0f);
            bar.fillTop = cSurface;
            bar.fillBottom = cSurface;
            bar.borderColor = cHairline;
            bar.borderThickness = 1.0f;
            bar.layer = 10;
            hud_->drawSdfBox(bar);

            if (fonts_.isValid()) {
                fonts_.heading.draw(*hud_, sp.displayName, pt(36.0f, 28.0f), cTextPrimary, 11);
                fonts_.caption.draw(*hud_, district + "  /  " + CityWorld::atmosphereName(atmosphere_),
                                    pt(36.0f, 50.0f), cTextSecondary, 11);
            }
        }

        // 2. Top-Right Quiet Mode Strip (hidden when mobile touch buttons occupy top-right)
        if (!showMinimalHud_ && !touchHudActive_ && fonts_.isValid()) {
            const char* modeStr = tel.manualTransmission ? "Manual (E/Q)" : "Auto (G = Manual)";
            char topRightBuf[128]{};
            if (showPhysicsDebug_) {
                const float fps = static_cast<float>(1000.0 / std::max(0.25, engine.stats().averageFrameMs));
                std::snprintf(topRightBuf, sizeof(topRightBuf), "%.0f FPS / %zu chunks / %s",
                              fps, world_.chunkCount(), modeStr);
            } else {
                std::snprintf(topRightBuf, sizeof(topRightBuf), "%s  /  F1 Controls", modeStr);
            }
            const float stripW = showPhysicsDebug_ ? 340.0f : 260.0f;
            SdfBoxDesc infoBar;
            infoBar.rect = {right - (stripW + 24.0f), top + 24.0f, stripW, 32.0f};
            infoBar.radii = CornerRadii::all(8.0f);
            infoBar.fillTop = cSurface;
            infoBar.fillBottom = cSurface;
            infoBar.borderColor = cHairline;
            infoBar.borderThickness = 1.0f;
            infoBar.layer = 10;
            hud_->drawSdfBox(infoBar);
            fonts_.caption.drawAligned(*hud_, topRightBuf,
                                       {right - (stripW + 12.0f), top + 24.0f, stripW - 24.0f, 32.0f},
                                       UI::FontHAlign::Right, UI::FontVAlign::Center,
                                       cTextSecondary, 11);
        }

        // Sprint Time-Trial Banner
        if (sprintActive_ && fonts_.isValid()) {
            char spBuf[128]{};
            std::snprintf(spBuf, sizeof(spBuf), "Checkpoint %d/%zu   %.2fs   Best %.2fs",
                          checkpointIdx_ + 1, world_.checkpoints().size(), sprintElapsed_, bestLapTime_);
            fonts_.heading.drawAligned(*hud_, spBuf, {-220.0f, top + 24.0f, 440.0f, 32.0f},
                                       UI::FontHAlign::Center, UI::FontVAlign::Center,
                                       cTextPrimary, 11);
        }

        if (showMinimalHud_) return;

        // 3. Architectural Street Map (bottom-left on desktop; tucked below top-left card in touch mode)
        {
            const float mapSize = touchHudActive_ ? 142.0f : 184.0f;
            const Vec2 mapCenter = touchHudActive_
                ? pt(24.0f + mapSize * 0.5f, 88.0f + mapSize * 0.5f)
                : pt(24.0f + mapSize * 0.5f, sh - (24.0f + mapSize * 0.5f));
            if (texMinimapFrame_.isValid()) {
                SpriteDesc mf;
                mf.texture = texMinimapFrame_;
                mf.position = mapCenter;
                mf.size = {mapSize + 16.0f, mapSize + 16.0f};
                mf.layer = 10;
                hud_->drawSprite(mf);
            }

            // World-to-minimap transform centered on player rotated to car heading
            const float mapScale = 0.25f;
            const Vec3 pFwd = renderRot.rotate({0, 0, 1});
            const float heading = std::atan2(pFwd.x, pFwd.z);
            const float cH = std::cos(heading);
            const float sH = std::sin(heading);
            auto toMap = [&](float wx, float wz) -> Vec2 {
                const float dx = wx - renderPos.x;
                const float dz = wz - renderPos.z;
                const float rx = (dx * cH - dz * sH) * mapScale;
                const float rz = (dx * sH + dz * cH) * mapScale;
                return {mapCenter.x + rx, mapCenter.y - rz};
            };

            const float halfM = mapSize * 0.43f;
            auto clampBox = [&](Vec2 qPt) -> Vec2 {
                return {std::clamp(qPt.x, mapCenter.x - halfM, mapCenter.x + halfM),
                        std::clamp(qPt.y, mapCenter.y - halfM, mapCenter.y + halfM)};
            };

            for (const auto& r : world_.roadLines()) {
                const Vec2 p0 = toMap(r.x0, r.z0);
                const Vec2 p1 = toMap(r.x1, r.z1);
                float t0 = 0.0f, t1 = 1.0f;
                const float dx = p1.x - p0.x, dy = p1.y - p0.y;
                auto clipEdge = [&](float p, float q) -> bool {
                    if (std::abs(p) < 1e-6f) return q >= 0.0f;
                    const float rr = q / p;
                    if (p < 0.0f) { if (rr > t1) return false; if (rr > t0) t0 = rr; }
                    else { if (rr < t0) return false; if (rr < t1) t1 = rr; }
                    return true;
                };
                if (clipEdge(-dx, p0.x - (mapCenter.x - halfM)) &&
                    clipEdge( dx, (mapCenter.x + halfM) - p0.x) &&
                    clipEdge(-dy, p0.y - (mapCenter.y - halfM)) &&
                    clipEdge( dy, (mapCenter.y + halfM) - p0.y)) {
                    const Vec2 ca{p0.x + dx * t0, p0.y + dy * t0};
                    const Vec2 cb{p0.x + dx * t1, p0.y + dy * t1};
                    hud_->drawLine(ca, cb, 2.5f, Color::fromRgba8(92, 98, 110, 195), 11);
                }
            }

            for (const auto& tv : world_.traffic()) {
                const Vec2 mp = toMap(tv.position.x, tv.position.z);
                if (std::abs(mp.x - mapCenter.x) <= halfM && std::abs(mp.y - mapCenter.y) <= halfM) {
                    hud_->drawCircle(mp, 2.2f, Color::fromRgba8(224, 178, 96, 210), 8, 12);
                }
            }

            if (sprintActive_ && !world_.checkpoints().empty()) {
                const Vec3 cp = world_.checkpoints()[static_cast<std::size_t>(checkpointIdx_)];
                const Vec2 cpPt = clampBox(toMap(cp.x, cp.z));
                hud_->drawCircle(cpPt, 4.5f, cAccentRed, 12, 13);
            }

            if (texCarChevron_.isValid()) {
                SpriteDesc cd;
                cd.texture = texCarChevron_;
                cd.position = mapCenter;
                cd.size = {16.0f, 16.0f};
                cd.layer = 14;
                hud_->drawSprite(cd);
            }
        }

        // 4. Analog-Modern Motorsport Tachometer Cluster (bottom-right desktop; bottom-center in touch mode)
        {
            const float dialSize = touchHudActive_ ? 168.0f : 228.0f;
            const float dialScale = dialSize / 228.0f;
            const Vec2 dialCenter = touchHudActive_
                ? pt(sw * 0.5f, sh - (18.0f + dialSize * 0.5f))
                : pt(sw - (24.0f + dialSize * 0.5f), sh - (24.0f + dialSize * 0.5f));

            if (texDial_.isValid()) {
                SpriteDesc dial;
                dial.texture = texDial_;
                dial.position = dialCenter;
                dial.size = {dialSize, dialSize};
                dial.layer = 10;
                hud_->drawSprite(dial);
            }

            const float rpmFracDial = std::clamp(tel.rpm / 9000.0f, 0.0f, 1.0f);
            const float redlineDialFrac = std::clamp(sp.redlineRpm / 9000.0f, 0.1f, 1.0f);
            SdfRingDesc rpmArc;
            rpmArc.center = dialCenter;
            rpmArc.radius = 93.0f * dialScale;
            rpmArc.thickness = 3.5f * dialScale;
            rpmArc.startAngleRad = 135.0f * kDegToRad;
            rpmArc.endAngleRad = (135.0f + rpmFracDial * 270.0f) * kDegToRad;
            rpmArc.fillColor = (rpmFracDial >= redlineDialFrac * 0.90f) ? cAccentRed : cTextPrimary;
            rpmArc.trackColor = Color::fromRgba8(40, 44, 54, 100);
            rpmArc.roundedCaps = false;
            rpmArc.layer = 11;
            hud_->drawSdfRing(rpmArc);

            if (fonts_.isValid()) {
                for (int n = 0; n <= 9; ++n) {
                    const float deg = 135.0f + (static_cast<float>(n) / 9.0f) * 270.0f;
                    const float rad = deg * kDegToRad;
                    const Vec2 numCenter{dialCenter.x + std::cos(rad) * (72.0f * dialScale),
                                         dialCenter.y + std::sin(rad) * (72.0f * dialScale)};
                    char nb[4]{};
                    std::snprintf(nb, sizeof(nb), "%d", n);
                    const Color nc = (n >= 8) ? cAccentRed : Color::fromRgba8(204, 206, 212);
                    fonts_.caption.drawAligned(*hud_, nb, {numCenter.x - 10.0f, numCenter.y - 10.0f, 20.0f, 20.0f},
                                               UI::FontHAlign::Center, UI::FontVAlign::Center, nc, 11);
                }
            }

            if (texNeedle_.isValid()) {
                SpriteDesc nd;
                nd.texture = texNeedle_;
                nd.position = dialCenter;
                nd.size = {164.0f * dialScale, 164.0f * dialScale};
                nd.rotationRadians = (-135.0f + rpmFracDial * 270.0f) * kDegToRad;
                nd.layer = 12;
                hud_->drawSprite(nd);
            }

            if (fonts_.isValid()) {
                char spdStr[16]{};
                std::snprintf(spdStr, sizeof(spdStr), "%03d", static_cast<int>(std::round(tel.speedKmh)));
                fonts_.display.drawAligned(*hud_, spdStr, {dialCenter.x - 56.0f, dialCenter.y + 6.0f * dialScale, 112.0f, 36.0f},
                                           UI::FontHAlign::Center, UI::FontVAlign::Center,
                                           cTextPrimary, 13);
                fonts_.caption.drawAligned(*hud_, "km/h", {dialCenter.x - 36.0f, dialCenter.y + 40.0f * dialScale, 72.0f, 16.0f},
                                           UI::FontHAlign::Center, UI::FontVAlign::Center,
                                           cTextSecondary, 13);

                const char* gearText = (tel.gear < 0) ? "R" : (tel.gear == 0 ? "N" : nullptr);
                char gBuf[16]{};
                if (!gearText) std::snprintf(gBuf, sizeof(gBuf), "%d", tel.gear);
                const Color gearCol = tel.shiftLightOn ? cAccentRed : cTextPrimary;
                fonts_.heading.drawAligned(*hud_, gearText ? gearText : gBuf,
                                           {dialCenter.x - 24.0f, dialCenter.y + 60.0f * dialScale, 48.0f, 28.0f},
                                           UI::FontHAlign::Center, UI::FontVAlign::Center, gearCol, 13);
            }

            if (sp.hasTurbo) {
                const float bFrac = std::clamp(tel.turboBoost, 0.0f, 1.0f);
                SdfBoxDesc boostTrack;
                boostTrack.rect = {dialCenter.x - 196.0f, dialCenter.y + 88.0f, 68.0f, 4.0f};
                boostTrack.radii = CornerRadii::all(2.0f);
                boostTrack.fillTop = Color::fromRgba8(40, 44, 52, 180);
                boostTrack.fillBottom = boostTrack.fillTop;
                boostTrack.layer = 11;
                hud_->drawSdfBox(boostTrack);
                if (bFrac > 0.03f) {
                    SdfBoxDesc boostFill = boostTrack;
                    boostFill.rect.width = std::max(4.0f, 68.0f * bFrac);
                    boostFill.fillTop = cTextPrimary;
                    boostFill.fillBottom = cTextPrimary;
                    boostFill.layer = 12;
                    hud_->drawSdfBox(boostFill);
                }
            }

            if (texHeadlights_.isValid() && tel.headlightsOn) {
                SpriteDesc hl;
                hl.texture = texHeadlights_;
                hl.position = {dialCenter.x - 140.0f, dialCenter.y + 68.0f};
                hl.size = {20.0f, 20.0f};
                hl.layer = 12;
                hud_->drawSprite(hl);
            }
            if (texHandbrake_.isValid() && tel.handbrakeEngaged) {
                SpriteDesc hb;
                hb.texture = texHandbrake_;
                hb.position = {dialCenter.x - 172.0f, dialCenter.y + 68.0f};
                hb.size = {20.0f, 20.0f};
                hb.layer = 12;
                hud_->drawSprite(hb);
            }
        }

        // 5. Controls Drawer (F1) — clean graphite sheet with aligned rows
        if (showHelp_ && fonts_.isValid()) {
            SdfBoxDesc helpBox;
            helpBox.rect = {left + 24.0f, top + 84.0f, 432.0f, 200.0f};
            helpBox.radii = CornerRadii::all(8.0f);
            helpBox.fillTop = Color::fromRgba8(17, 19, 23, 234);
            helpBox.fillBottom = helpBox.fillTop;
            helpBox.borderColor = cHairline;
            helpBox.borderThickness = 1.0f;
            helpBox.layer = 15;
            hud_->drawSdfBox(helpBox);

            const std::array<const char*, 7> lines = {
                "W / S or Up / Down       Throttle, brake & reverse",
                "A / D or Left / Right    Steer   |   Space: Handbrake",
                "G                        Toggle auto / manual (E / Q)",
                "Tab / N / B  (F6..F10)   Switch between 5 cars",
                "1..4 or T                Sunset, noon, rain, mist",
                "C                        Cycle 5 cameras   |   Mouse: Orbit",
                "V / R / H / L / F3       Sprint / respawn / horn / lights / debug",
            };
            for (std::size_t li = 0; li < lines.size(); ++li) {
                fonts_.caption.draw(*hud_, lines[li], pt(40.0f, 96.0f + static_cast<float>(li) * 24.0f),
                                    cTextSecondary, 16);
            }
        }

        // 6. Mobile Touch Driving Controls (matte graphite tactile controls)
        if (touchHudActive_) {
            const TouchHudLayout tlLayout = computeTouchHudLayout(left, top, right, bottom);
            auto drawTouchPad = [&](const RectF& rect, const char* label, bool active, bool accent = false) {
                SdfBoxDesc box;
                box.rect = rect;
                box.radii = CornerRadii::all(10.0f);
                box.fillTop = active
                    ? (accent ? Color::fromRgba8(225, 59, 48, 225) : Color::fromRgba8(48, 54, 64, 228))
                    : Color::fromRgba8(17, 19, 23, 208);
                box.fillBottom = box.fillTop;
                box.borderColor = active ? cTextPrimary : cHairline;
                box.borderThickness = active ? 1.5f : 1.0f;
                box.layer = 14;
                hud_->drawSdfBox(box);
                if (fonts_.isValid()) {
                    fonts_.heading.drawAligned(*hud_, label, rect,
                                               UI::FontHAlign::Center, UI::FontVAlign::Center,
                                               cTextPrimary, 15);
                }
            };
            drawTouchPad(tlLayout.steerLeft, "<", touchSteerLDown_);
            drawTouchPad(tlLayout.steerRight, ">", touchSteerRDown_);
            drawTouchPad(tlLayout.brake, "BRK", touchBrakeDown_, true);
            drawTouchPad(tlLayout.gas, "GAS", touchGasDown_, false);
            drawTouchPad(tlLayout.handbrake, "HB", touchHandbrakeDown_, true);

            auto drawUtilPill = [&](const RectF& rect, const char* label) {
                SdfBoxDesc box;
                box.rect = rect;
                box.radii = CornerRadii::all(8.0f);
                box.fillTop = cSurface;
                box.fillBottom = cSurface;
                box.borderColor = cHairline;
                box.borderThickness = 1.0f;
                box.layer = 14;
                hud_->drawSdfBox(box);
                if (fonts_.isValid()) {
                    fonts_.caption.drawAligned(*hud_, label, rect,
                                               UI::FontHAlign::Center, UI::FontVAlign::Center,
                                               cTextSecondary, 15);
                }
            };
            drawUtilPill(tlLayout.btnCam, "CAM");
            drawUtilPill(tlLayout.btnCar, "CAR");
            drawUtilPill(tlLayout.btnTime, "SKY");
            drawUtilPill(tlLayout.btnRespawn, "RST");
        }
    }

    bool captureScreenshot(const std::filesystem::path& path) {
        std::uint32_t w = 0, h = 0;
        std::vector<std::uint8_t> rgba;
        if (!rhi_->readbackBackbuffer(rgba, w, h) || w == 0 || h == 0) {
            return false;
        }
        std::error_code ec;
        if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out << "P6\n" << w << ' ' << h << "\n255\n";
        std::vector<std::uint8_t> rgb(static_cast<std::size_t>(w) * h * 3u);
        for (std::size_t i = 0; i < static_cast<std::size_t>(w) * h; ++i) {
            rgb[i * 3u + 0u] = rgba[i * 4u + 0u];
            rgb[i * 3u + 1u] = rgba[i * 4u + 1u];
            rgb[i * 3u + 2u] = rgba[i * 4u + 2u];
        }
        out.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
        return out.good();
    }

    Options options_{};
    std::unique_ptr<RHI::IRHIDevice> rhi_;
    std::unique_ptr<Renderer3D> renderer_;
    std::unique_ptr<Renderer2D> hud_;
    std::unique_ptr<PostProcessPipeline> post_;
    std::unique_ptr<Physics3D::IPhysicsWorld3D> physics_;
    UI::UIFontSet fonts_{};

    Sound::SoundEngine sound_;
    CarAudioDSP audioDsp_;
    Audio::VoiceHandle ambientVoice_{};
    Audio::VoiceHandle turfVoice_{};
    bool audioActive_ = false;
    bool muted_ = false;

    CityWorld world_;
    std::array<VehicleSpec, 5> catalog_{};
    VehicleSim vehicle_;
    VehicleInput pendingInput_{};
    int activeCarIdx_ = 0;

    AtmospherePreset atmosphere_ = AtmospherePreset::GoldenSunset;
    CameraMode camMode_ = CameraMode::ChaseClose;
    Camera3D camera_{};
    Camera2D hudCam_{};
    bool camInitialized_ = false;
    Vec3 smoothCamPos_{};
    Vec3 smoothCamLook_{};
    float orbitYawOffset_ = 0.0f;
    float orbitPitch_ = 0.25f;
    float orbitDist_ = 6.8f;

    bool useHdrPost_ = false;
    bool touchHudActive_ = false;
    bool touchSteerLDown_ = false;
    bool touchSteerRDown_ = false;
    bool touchBrakeDown_ = false;
    bool touchGasDown_ = false;
    bool touchHandbrakeDown_ = false;
    bool showHelp_ = false;
    bool showMinimalHud_ = false;
    bool showPhysicsDebug_ = false;
    bool sprintActive_ = false;
    int checkpointIdx_ = 0;
    float sprintElapsed_ = 0.0f;
    float lastLapTime_ = 0.0f;
    float bestLapTime_ = 0.0f;

    Texture2D texDial_{};
    Texture2D texNeedle_{};
    Texture2D texMinimapFrame_{};
    Texture2D texCarChevron_{};
    Texture2D texHeadlights_{};
    Texture2D texHandbrake_{};

    float worldTime_ = 0.0f;
    float lastUpdateDt_ = 1.0f / 60.0f;
    std::uint64_t renderedFrames_ = 0;
    int profSamples_ = 0;
    double profFixedMs_ = 0.0;
    double profWaitMs_ = 0.0;
    double profWorldMs_ = 0.0;
    double prof3dEndMs_ = 0.0;
    double profPostMs_ = 0.0;
    double profHudMs_ = 0.0;
    double profEndRhiMs_ = 0.0;
    double profTotalMs_ = 0.0;
    double profMaxMs_ = 0.0;
    double profGapMs_ = 0.0;
    double profMaxGapMs_ = 0.0;
    std::chrono::steady_clock::time_point lastFrameEnd_{};
    bool hasLastEnd_ = false;
    bool failed_ = false;
    bool captured_ = false;
};

} // namespace

static int crestHorizonCityMain(int argc, char** argv) {
    Options opt;
    EngineConfig cfg;
    cfg.appName = "CREST Horizon City";
    cfg.logLevel = LogLevel::Warn;
    cfg.window.title = "CREST Horizon City — Open-World Drive";
    cfg.window.width = 1600;
    cfg.window.height = 900;
    cfg.window.highDpi = true;
    cfg.pacing.fixedDeltaSeconds = kFixedStep;
    parseCliArgs(argc, argv, opt, cfg);
    if (!opt.offscreenPath.empty()) {
        std::error_code ec;
        opt.offscreenPath = std::filesystem::absolute(opt.offscreenPath, ec);
    }

#if defined(_WIN32)
    {
        wchar_t exeBuf[4096]{};
        const DWORD len = GetModuleFileNameW(nullptr, exeBuf, static_cast<DWORD>(std::size(exeBuf)));
        if (len > 0 && len < std::size(exeBuf)) {
            const std::filesystem::path exeDir = std::filesystem::path(exeBuf).parent_path();
            std::error_code ec;
            if (std::filesystem::exists(exeDir / "horizon_hud.matrixpack", ec) ||
                std::filesystem::exists(exeDir / "assets", ec)) {
                std::filesystem::current_path(exeDir, ec);
            }
        }
    }
#endif

    if (opt.testCrash) {
        return runCollisionStressTest() ? 0 : 1;
    }

    if (opt.smoke && opt.offscreenPath.empty()) {
        if (!runHeadlessSimulationSmoke()) {
            std::fprintf(stderr, "Horizon City smoke failed\n");
            return 1;
        }
        return 0;
    }

    HorizonCityApp app(opt);
    Engine engine;
    if (auto init = engine.initialize(cfg, &app); !init) {
        std::fprintf(stderr, "Horizon City init failed: %s\n", init.error().message.c_str());
        return 1;
    }
    if (auto runRes = engine.run(); !runRes) {
        std::fprintf(stderr, "Horizon City run failed: %s\n", runRes.error().message.c_str());
        return 1;
    }
    return app.succeeded() ? 0 : 1;
}

#if !defined(__ANDROID__)
int main(int argc, char** argv) {
    return crestHorizonCityMain(argc, argv);
}
#endif

MATRIX_DEFINE_ANDROID_MAIN(crestHorizonCityMain)
