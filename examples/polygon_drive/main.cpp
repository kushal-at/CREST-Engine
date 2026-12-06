#include "beam_vehicle.hpp"
#include "drive_audio.hpp"
#include "open_world.hpp"
#include "yellow_ui.hpp"

#include "matrix/audio/audio.hpp"
#include "matrix/core/engine.hpp"
#include "matrix/input/input_system.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/camera2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"
#include "matrix/renderer2d/texture.hpp"
#include "matrix/renderer3d/camera3d.hpp"
#include "matrix/renderer3d/renderer3d.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr float kPi = 3.14159265358979323846f;

float clampf(float v, float lo, float hi) noexcept {
    return std::max(lo, std::min(hi, v));
}

float lerpf(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

Matrix::Vec3 rotateByQuat(const Matrix::Quat& q, const Matrix::Vec3& v) noexcept {
    const Matrix::Vec3 qv{q.x, q.y, q.z};
    const Matrix::Vec3 t = Matrix::Vec3::cross(qv, v) * 2.0f;
    return v + t * q.w + Matrix::Vec3::cross(qv, t);
}

bool runHeadlessSmoke() {
    std::atomic<float> prog{0.0f};
    std::string status;
    std::atomic<bool> lock{false};

    PolygonDrive::OpenWorld world;
    world.buildCpuWorldAsync(prog, status, lock);

    const auto catalog = PolygonDrive::buildVehicleCatalog();
    PolygonDrive::BeamVehicleSim sim;
    sim.configure(catalog[0], world.spawnPosition(), world.spawnYaw());

    std::vector<PolygonDrive::CrashImpulseEvent> crashes;
    const auto groundFn = [&](float x, float z, float refY) {
        return world.sampleGround(x, z, refY);
    };
    const auto obsFn = [&](float cx, float cz, float radius, std::vector<const PolygonDrive::SolidObstacle*>& out) {
        world.queryObstacles(cx, cz, radius, out);
    };

    float peakSpeed = 0.0f;
    int peakGear = 1;
    bool everFellThrough = false;
    for (int f = 0; f < 240; ++f) {
        PolygonDrive::VehicleControls ctrl{};
        ctrl.throttle = 1.0f;
        ctrl.steer = (f > 140) ? 0.25f : 0.0f;
        sim.step(1.0f / 60.0f, ctrl, groundFn, obsFn, &world.dynamicProps(), &crashes);
        const auto& t = sim.telemetry();
        peakSpeed = std::max(peakSpeed, t.speedKmh);
        peakGear = std::max(peakGear, t.gear);
        const auto gs = world.sampleGround(t.position.x, t.position.z, t.position.y);
        if (t.position.y < gs.height - 0.5f) {
            everFellThrough = true;
        }
    }

    // Verify 48 kHz audio DSP produces clean non-silent output
    PolygonDrive::DriveAudioDSP dsp;
    dsp.telemetry.rpm.store(5400.0f);
    dsp.telemetry.throttle.store(0.85f);
    dsp.telemetry.load.store(0.85f);
    std::array<float, 1024> stereoBuf{};
    PolygonDrive::DriveAudioDSP::streamCallback(stereoBuf.data(), 512, 48000, &dsp);
    double sumSq = 0.0;
    for (float s : stereoBuf) sumSq += static_cast<double>(s) * static_cast<double>(s);
    const double rms = std::sqrt(sumSq / static_cast<double>(stereoBuf.size()));

    std::printf("Polygon Drive 3D smoke: obstacles=%zu traffic=%zu peak_kmh=%.1f peak_gear=%d fell_through=%d audio_rms=%.4f\n",
                world.obstacles().size(),
                world.traffic().size(),
                peakSpeed,
                peakGear,
                everFellThrough ? 1 : 0,
                rms);

    return peakSpeed > 55.0f && !everFellThrough && rms > 0.01;
}

class PolygonDriveApp final : public Matrix::IApplication {
public:
    explicit PolygonDriveApp(std::string captureDir = {}) : captureDir_(std::move(captureDir)) {}
    Matrix::Result<void> onInitialize(Matrix::Engine& engine) override {
        auto* win = engine.window();
        Matrix::RHI::DeviceDesc rhiDesc{};
        rhiDesc.backend = Matrix::RHI::BackendKind::Auto;
        rhiDesc.nativeWindowHandle = win ? win->nativeHandle() : nullptr;
        rhiDesc.width = win ? win->width() : 1440u;
        rhiDesc.height = win ? win->height() : 810u;
        rhiDesc.vsync = true;

        auto devRes = Matrix::RHI::createRHIDevice(rhiDesc);
        if (!devRes.isOk()) {
            return Matrix::Result<void>::err(devRes.error());
        }
        device_ = std::move(devRes.value());

        renderer3d_ = std::make_unique<Matrix::Renderer3D>(*device_);
        if (auto r = renderer3d_->initialize(); !r) return r;

        renderer2d_ = std::make_unique<Matrix::Renderer2D>(*device_);
        if (auto r = renderer2d_->initialize(); !r) return r;

        yellowUi_.initialize(*renderer2d_);

        if (audio_.initialize(false).isOk()) {
            audioReady_ = true;
            audioDsp_.attach(audio_);
        }

        catalog_ = PolygonDrive::buildVehicleCatalog();

        // Start asynchronous asset & world generation on worker thread during CREST dark-grey splash
        splashStart_ = std::chrono::steady_clock::now();
        loadThread_ = std::thread([this]() {
            world_.buildCpuWorldAsync(loadProgress_, loadStatus_, statusLock_);
            cpuLoadDone_.store(true, std::memory_order_release);
        });

        return Matrix::Result<void>::ok();
    }

    void onEvent(Matrix::Engine& /*engine*/, const Matrix::PlatformEvent& ev) override {
        if (ev.type == Matrix::PlatformEventType::WindowResized && device_) {
            (void)device_->resizeSwapchain(ev.data.resize.width, ev.data.resize.height);
        } else if (ev.type == Matrix::PlatformEventType::MouseMoved) {
            mouseX_ = ev.data.mouseMove.x;
            mouseY_ = ev.data.mouseMove.y;
        } else if (ev.type == Matrix::PlatformEventType::MouseButtonDown && ev.data.mouseButton.button == Matrix::MouseButton::Left) {
            mouseDown_ = true;
            mouseJustPressed_ = true;
        } else if (ev.type == Matrix::PlatformEventType::MouseButtonUp && ev.data.mouseButton.button == Matrix::MouseButton::Left) {
            mouseDown_ = false;
        }
    }

    void onUpdate(Matrix::Engine& engine, double dt) override {
        const float fdt = clampf(static_cast<float>(dt), 0.001f, 0.05f);
        worldTime_ += fdt;
        fpsSmoothed_ = lerpf(fpsSmoothed_, 1.0f / std::max(0.001f, fdt), 0.08f);

        auto& input = engine.input();
        if (input.isKeyPressed(Matrix::KeyCode::Escape)) {
            if (screen_ == PolygonDrive::GameScreen::Playing) {
                screen_ = PolygonDrive::GameScreen::Paused;
            } else if (screen_ == PolygonDrive::GameScreen::Paused) {
                screen_ = PolygonDrive::GameScreen::Playing;
            } else if (screen_ == PolygonDrive::GameScreen::Garage || screen_ == PolygonDrive::GameScreen::Options) {
                screen_ = PolygonDrive::GameScreen::TitleMenu;
            }
        }

        auto* win = engine.window();
        const std::uint32_t curW = (win && win->width() > 0) ? win->width() : 1u;
        const std::uint32_t curH = (win && win->height() > 0) ? win->height() : 1u;
        if (device_ && (device_->swapchainWidth() != curW || device_->swapchainHeight() != curH)) {
            (void)device_->resizeSwapchain(curW, curH);
        }
        camera_.setViewport(curW, curH);

        // Complete background loading transition
        if (screen_ == PolygonDrive::GameScreen::SplashLoading) {
            const float elapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - splashStart_).count();
            const float minWait = captureDir_.empty() ? 1.25f : 0.35f;
            if (cpuLoadDone_.load(std::memory_order_acquire) && elapsed >= minWait &&
                (captureDir_.empty() || captureSplashDone_)) {
                if (loadThread_.joinable()) {
                    loadThread_.join();
                }
                if (auto up = world_.uploadToGpu(*renderer3d_); !up) {
                    engine.requestShutdown();
                    return;
                }
                vehicle_.configure(catalog_[static_cast<std::size_t>(settings_.selectedCarIdx)],
                                   world_.spawnPosition(), world_.spawnYaw());
                camPos_ = world_.spawnPosition() + Matrix::Vec3{0.0f, 3.2f, -7.5f};
                camTarget_ = world_.spawnPosition() + Matrix::Vec3{0.0f, 1.2f, 4.0f};
                camera_.position = camPos_;
                const Matrix::Vec3 look = (camTarget_ - camPos_).normalized({0.0f, 0.0f, 1.0f});
                camera_.yawRadians = std::atan2(look.x, look.z);
                camera_.pitchRadians = -std::atan2(look.y, std::sqrt(look.x * look.x + look.z * look.z));
                camera_.fovDegrees = 62.0f;
                screen_ = PolygonDrive::GameScreen::TitleMenu;
            }
            mouseJustPressed_ = false;
            return;
        }

        if (!captureDir_.empty() && captureTitleDone_ && screen_ == PolygonDrive::GameScreen::TitleMenu) {
            screen_ = PolygonDrive::GameScreen::Playing;
            captureDriveFrames_ = 0;
        }

        // Handle UI actions
        if (pendingAction_.quitGame) {
            engine.requestShutdown();
            return;
        }
        if (pendingAction_.carChanged) {
            const auto pos = vehicle_.telemetry().position;
            const auto fwd = rotateByQuat(vehicle_.telemetry().rotation, Matrix::Vec3{0.0f, 0.0f, 1.0f});
            const float yaw = std::atan2(fwd.x, fwd.z);
            vehicle_.configure(catalog_[static_cast<std::size_t>(settings_.selectedCarIdx)], pos, yaw);
        }
        if (pendingAction_.repairCar) {
            vehicle_.repairAllDamage();
        }
        if (pendingAction_.resetCar) {
            float yaw = 0.0f;
            const Matrix::Vec3 roadPos = world_.nearestRoadRespawn(vehicle_.telemetry().position, yaw);
            vehicle_.resetAt(roadPos, yaw);
        }

        if (screen_ == PolygonDrive::GameScreen::Playing) {
            if (input.isKeyPressed(Matrix::KeyCode::C)) {
                settings_.cameraMode = (settings_.cameraMode + 1) % 4;
            }
            if (input.isKeyPressed(Matrix::KeyCode::F1)) {
                settings_.showControlsBar = !settings_.showControlsBar;
            }
            if (input.isKeyPressed(Matrix::KeyCode::R)) {
                float yaw = 0.0f;
                const Matrix::Vec3 roadPos = world_.nearestRoadRespawn(vehicle_.telemetry().position, yaw);
                vehicle_.resetAt(roadPos, yaw);
            }
            if (input.isKeyPressed(Matrix::KeyCode::T)) {
                vehicle_.repairAllDamage();
            }

            PolygonDrive::VehicleControls ctrl{};
            ctrl.throttle = (input.isKeyDown(Matrix::KeyCode::W) || input.isKeyDown(Matrix::KeyCode::Up) || !captureDir_.empty()) ? 1.0f : 0.0f;
            ctrl.brake = (input.isKeyDown(Matrix::KeyCode::S) || input.isKeyDown(Matrix::KeyCode::Down)) ? 1.0f : 0.0f;
            const float left = (input.isKeyDown(Matrix::KeyCode::A) || input.isKeyDown(Matrix::KeyCode::Left)) ? -1.0f : 0.0f;
            const float right = (input.isKeyDown(Matrix::KeyCode::D) || input.isKeyDown(Matrix::KeyCode::Right)) ? 1.0f : 0.0f;
            ctrl.steer = left + right;
            ctrl.handbrake = input.isKeyDown(Matrix::KeyCode::Space);
            ctrl.nitro = input.isKeyDown(Matrix::KeyCode::LeftShift) || input.isKeyDown(Matrix::KeyCode::RightShift);
            ctrl.shiftUpPressed = input.isKeyPressed(Matrix::KeyCode::E);
            ctrl.shiftDownPressed = input.isKeyPressed(Matrix::KeyCode::Q);
            ctrl.toggleManualPressed = input.isKeyPressed(Matrix::KeyCode::G);
            ctrl.hornDown = input.isKeyDown(Matrix::KeyCode::H);

            crashes_.clear();
            vehicle_.step(
                fdt,
                ctrl,
                [this](float x, float z, float refY) { return world_.sampleGround(x, z, refY); },
                [this](float cx, float cz, float r, std::vector<const PolygonDrive::SolidObstacle*>& out) {
                    world_.queryObstacles(cx, cz, r, out);
                },
                &world_.dynamicProps(),
                &crashes_);

            for (const auto& ev : crashes_) {
                world_.emitCrashSparks(ev);
            }
            settings_.manualTransmission = vehicle_.telemetry().manualTransmission;
        } else {
            // Keep manual transmission sync when toggled from Options UI
            if (vehicle_.telemetry().manualTransmission != settings_.manualTransmission) {
                PolygonDrive::VehicleControls sync{};
                sync.toggleManualPressed = true;
                vehicle_.step(
                    0.001f,
                    sync,
                    [this](float x, float z, float refY) { return world_.sampleGround(x, z, refY); },
                    nullptr,
                    nullptr,
                    nullptr);
            }
        }

        world_.updateDynamicWorld(fdt, vehicle_.telemetry());

        // Update 48 kHz Audio DSP telemetry
        const auto& tel = vehicle_.telemetry();
        const auto& spec = vehicle_.spec();
        audioDsp_.telemetry.rpm.store(tel.rpm, std::memory_order_relaxed);
        audioDsp_.telemetry.idleRpm.store(spec.idleRpm, std::memory_order_relaxed);
        audioDsp_.telemetry.redlineRpm.store(spec.redlineRpm, std::memory_order_relaxed);
        audioDsp_.telemetry.throttle.store(tel.throttle, std::memory_order_relaxed);
        audioDsp_.telemetry.load.store(tel.engineLoad, std::memory_order_relaxed);
        audioDsp_.telemetry.speedMps.store(tel.speedMps, std::memory_order_relaxed);
        audioDsp_.telemetry.turboBoost.store(tel.turboBoost, std::memory_order_relaxed);
        audioDsp_.telemetry.tireSlip.store(tel.maxTireSlip, std::memory_order_relaxed);
        audioDsp_.telemetry.gravelMix.store(tel.gravelMix, std::memory_order_relaxed);
        audioDsp_.telemetry.suspImpact.store(tel.suspensionImpact, std::memory_order_relaxed);
        audioDsp_.telemetry.lastCrashIntensity.store(tel.lastCrashIntensity, std::memory_order_relaxed);
        audioDsp_.telemetry.masterGain.store(settings_.masterVolume, std::memory_order_relaxed);
        audioDsp_.telemetry.gear.store(tel.gear, std::memory_order_relaxed);
        audioDsp_.telemetry.cylinders.store(spec.cylinders, std::memory_order_relaxed);
        audioDsp_.telemetry.shiftCounter.store(tel.shiftCounter, std::memory_order_relaxed);
        audioDsp_.telemetry.bovCounter.store(tel.bovCounter, std::memory_order_relaxed);
        audioDsp_.telemetry.popCounter.store(tel.popCounter, std::memory_order_relaxed);
        audioDsp_.telemetry.crashCounter.store(tel.crashCounter, std::memory_order_relaxed);
        audioDsp_.telemetry.limiterActive.store(tel.limiterActive, std::memory_order_relaxed);
        audioDsp_.telemetry.hornActive.store(tel.hornActive, std::memory_order_relaxed);
        audioDsp_.telemetry.muted.store(screen_ != PolygonDrive::GameScreen::Playing, std::memory_order_relaxed);

        // Update Camera3D
        const std::uint32_t winW = curW;
        const std::uint32_t winH = curH;
        camera_.setViewport(winW, winH);
        camera_.nearPlane = 0.25f;
        camera_.farPlane = 1400.0f;

        if (screen_ == PolygonDrive::GameScreen::TitleMenu ||
            screen_ == PolygonDrive::GameScreen::Garage ||
            screen_ == PolygonDrive::GameScreen::Options) {
            // Sweeping live canyon & bridge vista camera matching POLYGON DRIVE 3D.svg background!
            const float ang = worldTime_ * 0.14f;
            const Matrix::Vec3 anchor = vehicle_.telemetry().position;
            const Matrix::Vec3 desiredPos = anchor + Matrix::Vec3{std::sin(ang) * 14.0f, 5.5f, -15.0f + std::cos(ang) * 4.0f};
            const Matrix::Vec3 desiredTarget = anchor + Matrix::Vec3{0.0f, 1.8f, 38.0f};
            camPos_ = camPos_ + (desiredPos - camPos_) * clampf(fdt * 3.0f, 0.0f, 1.0f);
            camTarget_ = camTarget_ + (desiredTarget - camTarget_) * clampf(fdt * 3.0f, 0.0f, 1.0f);
            camera_.fovDegrees = 62.0f;
        } else {
            const Matrix::Vec3 carPos = tel.position;
            const Matrix::Vec3 carFwd = rotateByQuat(tel.rotation, Matrix::Vec3{0.0f, 0.0f, 1.0f});
            const Matrix::Vec3 flatFwd = Matrix::Vec3{carFwd.x, 0.0f, carFwd.z}.normalized();
            if (settings_.cameraMode == 2) {
                // Hood camera
                camPos_ = carPos + rotateByQuat(tel.rotation, Matrix::Vec3{0.0f, 1.25f, 0.95f});
                camTarget_ = camPos_ + carFwd * 25.0f;
                camera_.fovDegrees = settings_.cameraFovDeg + clampf(tel.speedKmh * 0.04f, 0.0f, 12.0f);
            } else {
                const float dist = (settings_.cameraMode == 1) ? 5.6f : (settings_.cameraMode == 3 ? 9.5f : 7.2f);
                const float height = (settings_.cameraMode == 1) ? 2.1f : (settings_.cameraMode == 3 ? 3.8f : 2.65f);
                const float orbitYaw = (settings_.cameraMode == 3) ? (worldTime_ * 0.45f) : 0.0f;
                const Matrix::Vec3 dir{
                    flatFwd.x * std::cos(orbitYaw) - flatFwd.z * std::sin(orbitYaw),
                    0.0f,
                    flatFwd.x * std::sin(orbitYaw) + flatFwd.z * std::cos(orbitYaw)
                };
                const Matrix::Vec3 desiredPos = carPos - dir * dist + Matrix::Vec3{0.0f, height, 0.0f};
                const Matrix::Vec3 desiredTarget = carPos + dir * 8.0f + Matrix::Vec3{0.0f, 1.15f, 0.0f};
                camPos_ = camPos_ + (desiredPos - camPos_) * clampf(fdt * 9.5f, 0.0f, 1.0f);
                camTarget_ = camTarget_ + (desiredTarget - camTarget_) * clampf(fdt * 12.0f, 0.0f, 1.0f);
                camera_.fovDegrees = settings_.cameraFovDeg + clampf(tel.speedKmh * 0.05f, 0.0f, 14.0f);
            }
        }
        camera_.position = camPos_;
        const Matrix::Vec3 look = (camTarget_ - camPos_).normalized({0.0f, 0.0f, 1.0f});
        camera_.yawRadians = std::atan2(look.x, look.z);
        camera_.pitchRadians = -std::atan2(look.y, std::sqrt(look.x * look.x + look.z * look.z));
    }

    void onRender(Matrix::Engine& engine, double alpha) override {
        if (!device_ || !renderer2d_ || !renderer3d_) return;
        auto* win = engine.window();
        const std::uint32_t winW = (win && win->width() > 0) ? win->width() : 1u;
        const std::uint32_t winH = (win && win->height() > 0) ? win->height() : 1u;
        const float w = static_cast<float>(winW);
        const float h = static_cast<float>(winH);

        if (!device_->beginFrame().isOk()) return;

        Matrix::Camera2D cam2d{};
        cam2d.setViewport(winW, winH);
        cam2d.position = {w * 0.5f, h * 0.5f};

        if (screen_ == PolygonDrive::GameScreen::SplashLoading) {
            std::string statusCopy;
            while (statusLock_.exchange(true, std::memory_order_acquire)) {}
            statusCopy = loadStatus_;
            statusLock_.store(false, std::memory_order_release);

            renderer2d_->beginPass(cam2d);
            yellowUi_.renderSplash(*renderer2d_, w, h, loadProgress_.load(std::memory_order_relaxed), statusCopy);
            (void)renderer2d_->endPass();
            (void)device_->endFrame();
            if (!captureDir_.empty() && !captureSplashDone_) {
                saveScreenshot("splash.png");
                captureSplashDone_ = true;
            }
            mouseJustPressed_ = false;
            return;
        }

        // 3D Open World Pass
        const bool hoodCam = (screen_ == PolygonDrive::GameScreen::Playing && settings_.cameraMode == 2);
        world_.renderWorld(*renderer3d_, camera_, vehicle_, settings_.selectedCarIdx, hoodCam, worldTime_, static_cast<float>(alpha));

        // 2D Yellow-Only Gamey UI Pass
        Matrix::RHI::RenderPassDesc uiPass{};
        uiPass.clear = false;
        uiPass.clearDepth = false;
        renderer2d_->beginPass(cam2d, Matrix::SortMode::LayerAndTexture, uiPass);
        pendingAction_ = yellowUi_.updateAndRender(
            *renderer2d_,
            screen_,
            settings_,
            catalog_,
            vehicle_.telemetry(),
            world_,
            w,
            h,
            mouseX_,
            mouseY_,
            mouseDown_,
            mouseJustPressed_,
            fpsSmoothed_);
        (void)renderer2d_->endPass();
        (void)device_->endFrame();
        if (!captureDir_.empty()) {
            if (screen_ == PolygonDrive::GameScreen::TitleMenu && !captureTitleDone_) {
                saveScreenshot("title.png");
                captureTitleDone_ = true;
            } else if (screen_ == PolygonDrive::GameScreen::Playing) {
                ++captureDriveFrames_;
                if (captureDriveFrames_ == 70) {
                    saveScreenshot("driving.png");
                    engine.requestShutdown();
                }
            }
        }
        mouseJustPressed_ = false;
    }

    void onShutdown(Matrix::Engine& /*engine*/) noexcept override {
        if (loadThread_.joinable()) {
            loadThread_.join();
        }
        if (audioReady_) {
            audioDsp_.detach(audio_);
            audio_.shutdown();
        }
        if (renderer2d_) {
            yellowUi_.shutdown(*renderer2d_);
            renderer2d_->shutdown();
        }
        if (renderer3d_) {
            renderer3d_->shutdown();
        }
        device_.reset();
    }

private:
    void saveScreenshot(const char* name) {
        if (!device_ || captureDir_.empty()) return;
        std::vector<std::uint8_t> rgba;
        std::uint32_t w = 0, h = 0;
        if (!device_->readbackBackbuffer(rgba, w, h).isOk() || rgba.empty()) return;
        Matrix::ImageData img{w, h, std::move(rgba)};
        auto png = Matrix::ImageLoader::encodePng(img);
        if (!png.isOk()) return;
        std::error_code ec;
        std::filesystem::create_directories(captureDir_, ec);
        const std::filesystem::path outPath = std::filesystem::path(captureDir_) / name;
        std::ofstream ofs(outPath, std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(png.value().data()), static_cast<std::streamsize>(png.value().size()));
    }

    std::string captureDir_;
    bool captureSplashDone_ = false;
    bool captureTitleDone_ = false;
    int captureDriveFrames_ = 0;

    std::unique_ptr<Matrix::RHI::IRHIDevice> device_;
    std::unique_ptr<Matrix::Renderer3D> renderer3d_;
    std::unique_ptr<Matrix::Renderer2D> renderer2d_;
    Matrix::Audio::AudioEngine audio_;
    bool audioReady_ = false;

    PolygonDrive::OpenWorld world_;
    PolygonDrive::BeamVehicleSim vehicle_;
    PolygonDrive::DriveAudioDSP audioDsp_;
    PolygonDrive::YellowUI yellowUi_;
    std::vector<PolygonDrive::BeamVehicleSpec> catalog_;
    std::vector<PolygonDrive::CrashImpulseEvent> crashes_;

    PolygonDrive::GameScreen screen_ = PolygonDrive::GameScreen::SplashLoading;
    PolygonDrive::UiSettings settings_{};
    PolygonDrive::UiAction pendingAction_{};

    std::thread loadThread_;
    std::atomic<float> loadProgress_{0.0f};
    std::atomic<bool> cpuLoadDone_{false};
    std::atomic<bool> statusLock_{false};
    std::string loadStatus_ = "INITIALIZING CREST...";
    std::chrono::steady_clock::time_point splashStart_{};

    Matrix::Camera3D camera_{};
    Matrix::Vec3 camPos_{0.0f, 5.0f, -370.0f};
    Matrix::Vec3 camTarget_{0.0f, 1.5f, -310.0f};
    float worldTime_ = 0.0f;
    float fpsSmoothed_ = 60.0f;

    float mouseX_ = 0.0f;
    float mouseY_ = 0.0f;
    bool mouseDown_ = false;
    bool mouseJustPressed_ = false;
};

} // namespace

int main(int argc, char** argv) {
    std::string captureDir;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--smoke") {
            return runHeadlessSmoke() ? 0 : 1;
        } else if (arg == "--capture" && i + 1 < argc) {
            captureDir = argv[++i];
        }
    }

    Matrix::EngineConfig cfg{};
    cfg.appName = "Polygon Drive 3D";
    cfg.window.title = "POLYGON DRIVE 3D";
    cfg.window.width = 1440;
    cfg.window.height = 810;
    cfg.window.resizable = true;

    PolygonDriveApp app(std::move(captureDir));
    Matrix::Engine engine;
    if (auto init = engine.initialize(cfg, &app); !init) {
        std::fprintf(stderr, "Polygon Drive 3D init failed: %s\n", init.error().message.c_str());
        return 1;
    }
    if (auto run = engine.run(); !run) {
        std::fprintf(stderr, "Polygon Drive 3D run failed: %s\n", run.error().message.c_str());
        return 1;
    }
    engine.shutdown();
    return 0;
}
