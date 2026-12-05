#include "matrix/capi/matrix_capi.h"

#include "matrix/core/asset_pack.hpp"
#include "matrix/core/clock.hpp"
#include "matrix/core/engine.hpp"
#include "matrix/core/logger.hpp"
#include "matrix/memory/memory.hpp"
#include "matrix/physics2d/physics2d.hpp"
#include "matrix/physics3d/physics3d.hpp"
#include "matrix/renderer/rhi_device.hpp"
#include "matrix/renderer2d/camera2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"
#include "matrix/renderer3d/camera3d.hpp"
#include "matrix/renderer3d/renderer3d.hpp"
#include "matrix/scene/scene.hpp"
#include "matrix/sound/sound_engine.hpp"
#include "matrix/tilemap/tilemap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

struct MatrixEngineOpaque {
    Matrix::Engine engine;
    Matrix::Scene scene{"MainScene"};
    std::unique_ptr<Matrix::Physics2D::IPhysicsWorld2D> physics;
    std::unique_ptr<Matrix::Physics3D::IPhysicsWorld3D> physics3d;
    Matrix::Sound::SoundEngine soundEngine;
    Matrix::Tilemap::TileMap tilemap{32.0f, 32.0f, Matrix::Tilemap::MapProjection::Orthogonal};
    std::unique_ptr<Matrix::RHI::IRHIDevice> rhiDevice;
    std::unique_ptr<Matrix::Renderer2D> renderer2d;
    std::unique_ptr<Matrix::Renderer3D> renderer3d;
    Matrix::Texture2D tilemapTilesetTex{};
    std::string cachedTilemapTexPath;
    bool cachedTilemapTexFailed = false;
    std::vector<std::uint8_t> readbackRgba;
    MatrixPlayModeC playMode = MATRIX_PLAY_EDIT;
    std::vector<std::uint8_t> savedEditSceneBinary;
    double playTime = 0.0;

    MatrixEngineOpaque() {
        registerDefaultTiles();
        physics = Matrix::Physics2D::createPhysicsWorld2D();
        physics3d = Matrix::Physics3D::createPhysicsWorld3D();
    }

    ~MatrixEngineOpaque() {
        soundEngine.shutdown();
        scene.clearTextureCache();
        scene.clearCache3D();
        if (renderer2d) {
            renderer2d->destroyTexture(tilemapTilesetTex);
        }
        tilemapTilesetTex = {};
        if (renderer3d) {
            renderer3d->shutdown();
            renderer3d.reset();
        }
        if (renderer2d) {
            renderer2d->shutdown();
            renderer2d.reset();
        }
        rhiDevice.reset();
    }

    void registerDefaultTiles() {
        tilemap.registerTile({1, true, false, 1, 1.0f, Matrix::Color::fromRgba8(110, 115, 130)});
        tilemap.registerTile({2, true, false, 1, 1.0f, Matrix::Color::fromRgba8(65, 175, 95)});
        tilemap.registerTile({3, false, false, 1, 1.0f, Matrix::Color::fromRgba8(55, 145, 225)});
    }

    Matrix::ECS::EntityId findEntity(uint32_t index, uint32_t generation) const {
        const Matrix::ECS::EntityId candidate{index, generation};
        return scene.world().isAlive(candidate) ? candidate : Matrix::ECS::EntityId::null();
    }

    void rebuildPhysicsFromScene() {
        physics = Matrix::Physics2D::createPhysicsWorld2D();
        scene.updateTransforms();
        for (const auto e : scene.world().allAliveEntities()) {
            const auto* tr = scene.world().tryGet<Matrix::ECS::Transform2D>(e);
            auto* rb = scene.world().tryGet<Matrix::Physics2D::RigidBody2DComponent>(e);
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
            rb->runtimeHandle = physics->createBody(desc);
        }

        physics3d = Matrix::Physics3D::createPhysicsWorld3D();
        for (const auto e : scene.world().allAliveEntities()) {
            const auto* tr3 = scene.world().tryGet<Matrix::ECS::Transform3D>(e);
            auto* rb3 = scene.world().tryGet<Matrix::Physics3D::RigidBody3DComponent>(e);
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
            const float maxScale = std::max({std::abs(tr3->worldScale.x), std::abs(tr3->worldScale.y), std::abs(tr3->worldScale.z)});
            shape.radius = std::max(0.05f, rb3->radius * maxScale);
            shape.halfHeight = std::max(0.05f, rb3->halfHeight * std::abs(tr3->worldScale.y));
            shape.material.friction = rb3->friction;
            shape.material.restitution = rb3->restitution;
            shape.isTrigger = rb3->isTrigger;
            desc.shapes.push_back(shape);
            rb3->runtimeHandle = physics3d->createBody(desc);
        }
    }

    bool ensureDevice(std::uint32_t width, std::uint32_t height) {
        if (!rhiDevice) {
            Matrix::RHI::DeviceDesc desc;
#if defined(_WIN32)
            desc.backend = Matrix::RHI::BackendKind::Direct3D12;
#else
            desc.backend = Matrix::RHI::BackendKind::Null;
#endif
            desc.nativeWindowHandle = nullptr;
            desc.width = width;
            desc.height = height;
            desc.vsync = false;
            auto devRes = Matrix::RHI::createRHIDevice(desc);
            if (!devRes) {
                desc.backend = Matrix::RHI::BackendKind::Null;
                devRes = Matrix::RHI::createRHIDevice(desc);
            }
            if (!devRes) {
                return false;
            }
            rhiDevice = std::move(devRes).value();
        } else if (rhiDevice->swapchainWidth() != width || rhiDevice->swapchainHeight() != height) {
            (void)rhiDevice->resizeSwapchain(width, height);
        }
        return rhiDevice != nullptr;
    }

    void resetTilemapTextureCache() {
        if (renderer2d && tilemapTilesetTex.isValid()) {
            renderer2d->destroyTexture(tilemapTilesetTex);
        }
        tilemapTilesetTex = {};
        cachedTilemapTexPath.clear();
        cachedTilemapTexFailed = false;
    }

    Matrix::Texture2D resolveTilemapTexture() {
        const std::string& path = tilemap.tilesetPath();
        if (!renderer2d || path.empty()) {
            return {};
        }
        if (path != cachedTilemapTexPath) {
            resetTilemapTextureCache();
            cachedTilemapTexPath = path;
        }
        if (!tilemapTilesetTex.isValid() && !cachedTilemapTexFailed) {
            auto loadRes = renderer2d->loadTextureFromFile(cachedTilemapTexPath);
            if (loadRes && loadRes.value().isValid()) {
                tilemapTilesetTex = loadRes.value();
            } else {
                cachedTilemapTexFailed = true;
            }
        }
        return tilemapTilesetTex;
    }

    bool ensureRenderer(std::uint32_t width, std::uint32_t height) {
        if (!ensureDevice(width, height)) {
            return false;
        }
        if (!renderer2d) {
            renderer2d = std::make_unique<Matrix::Renderer2D>(*rhiDevice);
            if (!renderer2d->initialize()) {
                renderer2d.reset();
                return false;
            }
        }
        return renderer2d != nullptr;
    }

    bool ensureRenderer3D(std::uint32_t width, std::uint32_t height) {
        if (!ensureDevice(width, height)) {
            return false;
        }
        if (!renderer3d) {
            renderer3d = std::make_unique<Matrix::Renderer3D>(*rhiDevice);
            if (!renderer3d->initialize()) {
                renderer3d.reset();
                return false;
            }
        }
        return renderer3d != nullptr;
    }

    void stepSimulation(double dt) {
        playTime += dt;
        if (physics) {
            physics->step(static_cast<float>(dt));
            for (const auto e : scene.world().allAliveEntities()) {
                auto* tr = scene.world().tryGet<Matrix::ECS::Transform2D>(e);
                const auto* rb = scene.world().tryGet<Matrix::Physics2D::RigidBody2DComponent>(e);
                if (tr == nullptr || rb == nullptr || rb->type == Matrix::Physics2D::BodyType::Static) {
                    continue;
                }
                if (physics->isBodyValid(rb->runtimeHandle)) {
                    tr->position = physics->position(rb->runtimeHandle);
                    tr->rotationRadians = physics->rotation(rb->runtimeHandle);
                }
            }
        }
        if (physics3d) {
            physics3d->step(static_cast<float>(dt));
            for (const auto e : scene.world().allAliveEntities()) {
                auto* tr3 = scene.world().tryGet<Matrix::ECS::Transform3D>(e);
                const auto* rb3 = scene.world().tryGet<Matrix::Physics3D::RigidBody3DComponent>(e);
                if (tr3 == nullptr || rb3 == nullptr || rb3->type == Matrix::Physics3D::BodyType3D::Static) {
                    continue;
                }
                if (physics3d->isBodyValid(rb3->runtimeHandle)) {
                    tr3->position = physics3d->position(rb3->runtimeHandle);
                    tr3->rotation = physics3d->rotation(rb3->runtimeHandle);
                }
            }
        }
        scene.updateTransforms();
        scene.updateAnimations(static_cast<float>(dt));
        scene.updateAudio(soundEngine, static_cast<float>(dt));
    }
};

namespace {

thread_local std::string g_lastErrorMessage;

void setLastError(std::string msg) noexcept {
    try {
        g_lastErrorMessage = std::move(msg);
    } catch (...) {
    }
}

void clearLastError() noexcept {
    g_lastErrorMessage.clear();
}

MatrixStatus mapErrorCode(Matrix::ErrorCode code) noexcept {
    switch (code) {
    case Matrix::ErrorCode::Ok: return MATRIX_STATUS_OK;
    case Matrix::ErrorCode::InvalidArgument: return MATRIX_STATUS_INVALID_ARGUMENT;
    case Matrix::ErrorCode::InvalidState: return MATRIX_STATUS_INVALID_STATE;
    case Matrix::ErrorCode::PlatformFailure: return MATRIX_STATUS_PLATFORM_FAILURE;
    case Matrix::ErrorCode::WindowCreationFailed: return MATRIX_STATUS_WINDOW_CREATION_FAILED;
    case Matrix::ErrorCode::IoFailure: return MATRIX_STATUS_IO_FAILURE;
    case Matrix::ErrorCode::NotSupported: return MATRIX_STATUS_NOT_SUPPORTED;
    case Matrix::ErrorCode::InternalError: return MATRIX_STATUS_INTERNAL_ERROR;
    }
    return MATRIX_STATUS_INTERNAL_ERROR;
}

Matrix::LogLevel mapLogLevel(MatrixLogLevelC lvl) noexcept {
    switch (lvl) {
    case MATRIX_LOG_TRACE: return Matrix::LogLevel::Trace;
    case MATRIX_LOG_DEBUG: return Matrix::LogLevel::Debug;
    case MATRIX_LOG_INFO: return Matrix::LogLevel::Info;
    case MATRIX_LOG_WARN: return Matrix::LogLevel::Warn;
    case MATRIX_LOG_ERROR: return Matrix::LogLevel::Error;
    case MATRIX_LOG_FATAL: return Matrix::LogLevel::Fatal;
    }
    return Matrix::LogLevel::Info;
}

MatrixLogLevelC mapLogLevelToC(Matrix::LogLevel lvl) noexcept {
    switch (lvl) {
    case Matrix::LogLevel::Trace: return MATRIX_LOG_TRACE;
    case Matrix::LogLevel::Debug: return MATRIX_LOG_DEBUG;
    case Matrix::LogLevel::Info: return MATRIX_LOG_INFO;
    case Matrix::LogLevel::Warn: return MATRIX_LOG_WARN;
    case Matrix::LogLevel::Error: return MATRIX_LOG_ERROR;
    case Matrix::LogLevel::Fatal: return MATRIX_LOG_FATAL;
    }
    return MATRIX_LOG_INFO;
}

std::string toStdString(MatrixStringView view, const char* fallback) {
    if (view.ptr == nullptr || view.len == 0) {
        return std::string(fallback);
    }
    return std::string(view.ptr, view.len);
}

template <typename Fn>
MatrixStatus guardedCall(Fn&& fn) noexcept {
    try {
        clearLastError();
        return fn();
    } catch (const std::exception& ex) {
        setLastError(ex.what());
        return MATRIX_STATUS_INTERNAL_ERROR;
    } catch (...) {
        setLastError("Unhandled non-standard C++ exception across C ABI boundary");
        return MATRIX_STATUS_INTERNAL_ERROR;
    }
}

Matrix::Sound::SfxRecipe buildPresetRecipeWithFx(uint32_t preset_index,
                                                 uint32_t seed,
                                                 float variation,
                                                 float pitch_scale,
                                                 float reverb_mix,
                                                 float delay_mix) {
    const auto clampedPreset = static_cast<Matrix::Sound::SfxPreset>(
        std::min<uint32_t>(preset_index, static_cast<uint32_t>(Matrix::Sound::SfxPreset::Count) - 1u));
    auto rec = Matrix::Sound::SoundSynth::makePresetRecipe(clampedPreset, seed);
    if (variation > 1e-4f) {
        rec = Matrix::Sound::SoundSynth::mutateRecipe(rec, seed, variation);
    }
    rec.master.pitchMultiplier = std::clamp(pitch_scale, 0.25f, 4.0f);
    if (reverb_mix >= 0.0f) {
        rec.master.reverbMix = std::clamp(reverb_mix, 0.0f, 1.0f);
    }
    if (delay_mix >= 0.0f) {
        rec.master.delayMix = std::clamp(delay_mix, 0.0f, 1.0f);
        if (rec.master.delaySeconds <= 0.005f && rec.master.delayMix > 0.005f) {
            rec.master.delaySeconds = 0.14f;
        }
    }
    return rec;
}

} // namespace

extern "C" {

MatrixAbiVersion matrix_abi_version(void) {
    return MatrixAbiVersion{
        MATRIX_ABI_VERSION_MAJOR,
        MATRIX_ABI_VERSION_MINOR,
        MATRIX_ABI_VERSION_PATCH,
    };
}

bool matrix_abi_is_compatible(uint32_t expected_major, uint32_t expected_minor) {
    return expected_major == MATRIX_ABI_VERSION_MAJOR &&
           expected_minor <= MATRIX_ABI_VERSION_MINOR;
}

const char* matrix_last_error_message(void) {
    return g_lastErrorMessage.c_str();
}

MatrixStatus matrix_set_log_callback(MatrixLogCallback callback, void* user_data) {
    return guardedCall([&]() -> MatrixStatus {
        if (callback == nullptr) {
            Matrix::Logger::clearSink();
            return MATRIX_STATUS_OK;
        }
        Matrix::Logger::setSink([callback, user_data](const Matrix::LogRecord& rec) {
            const MatrixStringView cat{rec.category.data(), rec.category.size()};
            const MatrixStringView msg{rec.message.data(), rec.message.size()};
            callback(mapLogLevelToC(rec.level), cat, msg, user_data);
        });
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_abi_ping(uint64_t value, uint64_t* out_result) {
    return guardedCall([&]() -> MatrixStatus {
        if (out_result == nullptr) {
            setLastError("out_result must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        *out_result = value * 2u + 1u;
        return MATRIX_STATUS_OK;
    });
}

uint64_t matrix_memory_live_bytes(void) {
    return Matrix::Memory::Tracker::totalLiveBytes();
}

MatrixEngineConfigC matrix_engine_config_default(void) {
    MatrixEngineConfigC cfg{};
    cfg.struct_size = static_cast<uint32_t>(sizeof(MatrixEngineConfigC));
    cfg.app_name = MatrixStringView{"Matrix Application", 18};
    cfg.window_title = MatrixStringView{"Matrix Engine", 13};
    cfg.window_width = 1280;
    cfg.window_height = 720;
    cfg.headless = false;
    cfg.resizable = true;
    cfg.high_dpi = true;
    cfg.log_to_console = true;
    cfg.log_level = MATRIX_LOG_INFO;
    cfg.fixed_delta_seconds = 1.0 / 60.0;
    cfg.target_fps = 60;
    cfg.max_frames = 0;
    return cfg;
}

MatrixStatus matrix_engine_create(const MatrixEngineConfigC* config,
                                  MatrixEngineHandle* out_engine) {
    return guardedCall([&]() -> MatrixStatus {
        if (out_engine == nullptr) {
            setLastError("out_engine must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        *out_engine = nullptr;

        const MatrixEngineConfigC cfgC =
            (config != nullptr) ? *config : matrix_engine_config_default();

        if (cfgC.struct_size != sizeof(MatrixEngineConfigC)) {
            setLastError("MatrixEngineConfigC.struct_size mismatch (ABI mismatch)");
            return MATRIX_STATUS_ABI_MISMATCH;
        }

        Matrix::EngineConfig cfg;
        cfg.appName = toStdString(cfgC.app_name, "Matrix Application");
        cfg.headless = cfgC.headless;
        cfg.logToConsole = cfgC.log_to_console;
        cfg.logLevel = mapLogLevel(cfgC.log_level);
        cfg.window.title = toStdString(cfgC.window_title, cfg.appName.c_str());
        cfg.window.width = cfgC.window_width == 0 ? 1280u : cfgC.window_width;
        cfg.window.height = cfgC.window_height == 0 ? 720u : cfgC.window_height;
        cfg.window.resizable = cfgC.resizable;
        cfg.window.highDpi = cfgC.high_dpi;
        cfg.pacing.fixedDeltaSeconds =
            cfgC.fixed_delta_seconds > 0.0 ? cfgC.fixed_delta_seconds : (1.0 / 60.0);
        cfg.pacing.targetFps = cfgC.target_fps;
        cfg.maxFrames = cfgC.max_frames;

        auto instance = std::make_unique<MatrixEngineOpaque>();
        auto initRes = instance->engine.initialize(cfg);
        if (!initRes) {
            setLastError(initRes.error().message);
            return mapErrorCode(initRes.error().code);
        }
        (void)instance->soundEngine.initialize(cfg.headless);

        *out_engine = instance.release();
        return MATRIX_STATUS_OK;
    });
}

void matrix_engine_destroy(MatrixEngineHandle engine) {
    if (engine == nullptr) {
        return;
    }
    try {
        engine->engine.shutdown();
        delete engine;
    } catch (...) {
    }
}

MatrixStatus matrix_engine_step(MatrixEngineHandle engine, bool* out_should_continue) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            setLastError("engine handle must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto res = engine->engine.step();
        if (!res) {
            setLastError(res.error().message);
            return mapErrorCode(res.error().code);
        }
        if (engine->playMode == MATRIX_PLAY_PLAYING) {
            engine->stepSimulation(engine->engine.config().pacing.fixedDeltaSeconds);
        } else {
            engine->scene.updateTransforms();
        }
        if (out_should_continue != nullptr) {
            *out_should_continue = res.value();
        }
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_engine_run(MatrixEngineHandle engine) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            setLastError("engine handle must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto res = engine->engine.run();
        if (!res) {
            setLastError(res.error().message);
            return mapErrorCode(res.error().code);
        }
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_engine_request_shutdown(MatrixEngineHandle engine) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            setLastError("engine handle must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        engine->engine.requestShutdown();
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_engine_get_stats(MatrixEngineHandle engine,
                                     MatrixEngineStatsC* out_stats) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr || out_stats == nullptr) {
            setLastError("engine and out_stats must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        if (out_stats->struct_size != 0 &&
            out_stats->struct_size != sizeof(MatrixEngineStatsC)) {
            setLastError("MatrixEngineStatsC.struct_size mismatch");
            return MATRIX_STATUS_ABI_MISMATCH;
        }
        const Matrix::EngineStats s = engine->engine.stats();
        out_stats->struct_size = static_cast<uint32_t>(sizeof(MatrixEngineStatsC));
        out_stats->total_frames = s.totalFrames;
        out_stats->total_fixed_steps = s.totalFixedSteps;
        out_stats->elapsed_seconds = s.elapsedSeconds;
        out_stats->last_raw_delta_seconds = s.lastRawDeltaSeconds;
        out_stats->last_fixed_alpha = s.lastFixedAlpha;
        out_stats->average_frame_ms = s.averageFrameMs;
        out_stats->window_width = s.windowWidth;
        out_stats->window_height = s.windowHeight;
        out_stats->initialized = s.initialized;
        out_stats->headless = s.headless;
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_engine_get_input_snapshot(MatrixEngineHandle engine,
                                              MatrixInputSnapshotC* out_snapshot) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr || out_snapshot == nullptr) {
            setLastError("engine and out_snapshot must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        if (out_snapshot->struct_size != 0 &&
            out_snapshot->struct_size != sizeof(MatrixInputSnapshotC)) {
            setLastError("MatrixInputSnapshotC.struct_size mismatch");
            return MATRIX_STATUS_ABI_MISMATCH;
        }
        const auto& input = engine->engine.input();
        out_snapshot->struct_size = static_cast<uint32_t>(sizeof(MatrixInputSnapshotC));
        out_snapshot->mouse_x = input.mouseX();
        out_snapshot->mouse_y = input.mouseY();
        out_snapshot->mouse_delta_x = input.mouseDeltaX();
        out_snapshot->mouse_delta_y = input.mouseDeltaY();
        out_snapshot->scroll_delta_x = input.scrollDeltaX();
        out_snapshot->scroll_delta_y = input.scrollDeltaY();
        out_snapshot->total_events_processed = input.totalEventsProcessed();
        out_snapshot->escape_down = input.isKeyDown(Matrix::KeyCode::Escape);
        out_snapshot->space_down = input.isKeyDown(Matrix::KeyCode::Space);
        out_snapshot->left_mouse_down = input.isMouseButtonDown(Matrix::MouseButton::Left);
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_engine_push_synthetic_key(MatrixEngineHandle engine,
                                              uint16_t key_code,
                                              bool is_down) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            setLastError("engine handle must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto* plat = engine->engine.platform();
        if (plat == nullptr) {
            setLastError("engine platform is not initialized");
            return MATRIX_STATUS_INVALID_STATE;
        }
        if (key_code >= static_cast<uint16_t>(Matrix::KeyCode::Count)) {
            setLastError("key_code out of range");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        Matrix::PlatformEvent ev{};
        ev.type = is_down ? Matrix::PlatformEventType::KeyDown : Matrix::PlatformEventType::KeyUp;
        ev.timestampNs = Matrix::Clock::nowNanoseconds();
        ev.data.key.key = static_cast<Matrix::KeyCode>(key_code);
        plat->pushSyntheticEvent(ev);
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_entity_count(MatrixEngineHandle engine, uint32_t* out_count) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr || out_count == nullptr) {
            setLastError("engine and out_count must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        *out_count = static_cast<uint32_t>(engine->scene.world().aliveCount());
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_get_entities(MatrixEngineHandle engine,
                                       MatrixEntityInfoC* out_entities,
                                       uint32_t capacity,
                                       uint32_t* out_written) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr || out_written == nullptr) {
            setLastError("engine and out_written must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        engine->scene.updateTransforms();
        const auto all = engine->scene.world().allAliveEntities();
        const uint32_t count =
            (out_entities != nullptr) ? std::min<uint32_t>(capacity, static_cast<uint32_t>(all.size())) : 0u;
        for (uint32_t i = 0; i < count; ++i) {
            const auto e = all[i];
            auto& dst = out_entities[i];
            std::memset(&dst, 0, sizeof(dst));
            dst.index = e.index;
            dst.generation = e.generation;
            dst.parent_index = -1;
            if (const auto* h = engine->scene.world().tryGet<Matrix::ECS::Hierarchy>(e)) {
                if (!h->parent.isNull()) {
                    dst.parent_index = static_cast<int32_t>(h->parent.index);
                }
            }
            if (const auto* nc = engine->scene.world().tryGet<Matrix::ECS::NameComponent>(e)) {
                std::snprintf(dst.name, sizeof(dst.name), "%s", nc->name.c_str());
            }
            if (const auto* tr = engine->scene.world().tryGet<Matrix::ECS::Transform2D>(e)) {
                dst.pos_x = tr->position.x;
                dst.pos_y = tr->position.y;
                dst.rotation_radians = tr->rotationRadians;
                dst.scale_x = tr->scale.x;
                dst.scale_y = tr->scale.y;
                dst.world_pos_x = tr->worldPosition.x;
                dst.world_pos_y = tr->worldPosition.y;
            }
            if (const auto* sp = engine->scene.world().tryGet<Matrix::ECS::SpriteComponent>(e)) {
                dst.has_sprite = true;
                dst.size_x = sp->size.x;
                dst.size_y = sp->size.y;
                dst.color[0] = sp->color.r;
                dst.color[1] = sp->color.g;
                dst.color[2] = sp->color.b;
                dst.color[3] = sp->color.a;
                dst.layer = sp->layer;
                dst.visible = sp->visible;
                dst.sprite_uv[0] = sp->uv.x;
                dst.sprite_uv[1] = sp->uv.y;
                dst.sprite_uv[2] = sp->uv.width;
                dst.sprite_uv[3] = sp->uv.height;
                std::snprintf(dst.texture_path, sizeof(dst.texture_path), "%s", sp->texturePath.c_str());
            } else {
                dst.sprite_uv[0] = 0.0f;
                dst.sprite_uv[1] = 0.0f;
                dst.sprite_uv[2] = 1.0f;
                dst.sprite_uv[3] = 1.0f;
            }
            if (const auto* rb = engine->scene.world().tryGet<Matrix::Physics2D::RigidBody2DComponent>(e)) {
                dst.has_rigidbody = true;
                dst.rb_body_type = static_cast<uint8_t>(rb->type);
                dst.rb_shape_type = static_cast<uint8_t>(rb->shape);
                dst.rb_mass = rb->mass;
                dst.rb_friction = rb->friction;
                dst.rb_restitution = rb->restitution;
                dst.rb_gravity_scale = rb->gravityScale;
                dst.rb_half_x = rb->halfExtents.x;
                dst.rb_half_y = rb->halfExtents.y;
                dst.rb_radius = rb->circleRadius;
                dst.rb_fixed_rotation = rb->fixedRotation;
                dst.rb_is_trigger = rb->isTrigger;
            }
            if (const auto* cam = engine->scene.world().tryGet<Matrix::ECS::CameraComponent>(e)) {
                dst.has_camera = true;
                dst.cam_zoom = cam->zoom;
                dst.cam_primary = cam->primary;
                dst.cam_pixel_perfect = cam->pixelPerfect;
            }
            if (const auto* tag = engine->scene.world().tryGet<Matrix::ECS::TagComponent>(e)) {
                dst.has_tags = true;
                dst.tags = tag->tags;
            }
            if (const auto* tr3 = engine->scene.world().tryGet<Matrix::ECS::Transform3D>(e)) {
                dst.has_transform3d = true;
                dst.pos3d[0] = tr3->position.x; dst.pos3d[1] = tr3->position.y; dst.pos3d[2] = tr3->position.z;
                dst.rot3d[0] = tr3->rotation.x; dst.rot3d[1] = tr3->rotation.y; dst.rot3d[2] = tr3->rotation.z; dst.rot3d[3] = tr3->rotation.w;
                dst.scale3d[0] = tr3->scale.x; dst.scale3d[1] = tr3->scale.y; dst.scale3d[2] = tr3->scale.z;
            }
            if (const auto* mr3 = engine->scene.world().tryGet<Matrix::ECS::MeshRenderer3DComponent>(e)) {
                dst.has_mesh3d = true;
                dst.mesh3d_primitive = static_cast<uint8_t>(mr3->primitive);
                dst.mesh3d_albedo[0] = mr3->albedoColor.r; dst.mesh3d_albedo[1] = mr3->albedoColor.g;
                dst.mesh3d_albedo[2] = mr3->albedoColor.b; dst.mesh3d_albedo[3] = mr3->albedoColor.a;
                dst.mesh3d_metallic = mr3->metallic;
                dst.mesh3d_roughness = mr3->roughness;
                dst.mesh3d_cast_shadows = mr3->castShadows;
                dst.mesh3d_visible = mr3->visible;
            }
            if (const auto* l3 = engine->scene.world().tryGet<Matrix::ECS::Light3DComponent>(e)) {
                dst.has_light3d = true;
                dst.light3d_type = static_cast<uint8_t>(l3->type);
                dst.light3d_color[0] = l3->color.r; dst.light3d_color[1] = l3->color.g;
                dst.light3d_color[2] = l3->color.b; dst.light3d_color[3] = l3->color.a;
                dst.light3d_intensity = l3->intensity;
                dst.light3d_range = l3->range;
                dst.light3d_cast_shadows = l3->castShadows;
            }
            if (const auto* cam3 = engine->scene.world().tryGet<Matrix::ECS::Camera3DComponent>(e)) {
                dst.has_camera3d = true;
                dst.cam3d_fov = cam3->fovDegrees;
                dst.cam3d_near = cam3->nearPlane;
                dst.cam3d_far = cam3->farPlane;
                dst.cam3d_primary = cam3->primary;
            }
            if (const auto* rb3 = engine->scene.world().tryGet<Matrix::Physics3D::RigidBody3DComponent>(e)) {
                dst.has_rigidbody3d = true;
                dst.rb3d_body_type = static_cast<uint8_t>(rb3->type);
                dst.rb3d_shape_type = static_cast<uint8_t>(rb3->shape);
                dst.rb3d_half_x = rb3->halfExtents.x;
                dst.rb3d_half_y = rb3->halfExtents.y;
                dst.rb3d_half_z = rb3->halfExtents.z;
                dst.rb3d_radius = rb3->radius;
                dst.rb3d_is_trigger = rb3->isTrigger;
            }
        }
        *out_written = count;
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_create_entity(MatrixEngineHandle engine,
                                        MatrixStringView name,
                                        int32_t parent_index,
                                        uint32_t parent_generation,
                                        uint32_t* out_index,
                                        uint32_t* out_generation) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            setLastError("engine must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        Matrix::ECS::EntityId parent = Matrix::ECS::EntityId::null();
        if (parent_index >= 0) {
            parent = engine->findEntity(static_cast<uint32_t>(parent_index), parent_generation);
            if (parent.isNull()) {
                setLastError("Parent entity handle is stale or invalid");
                return MATRIX_STATUS_INVALID_ARGUMENT;
            }
        }
        auto e = engine->scene.createEntity(toStdString(name, "Entity"), parent);
        if (out_index != nullptr) {
            *out_index = e.index;
        }
        if (out_generation != nullptr) {
            *out_generation = e.generation;
        }
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_destroy_entity(MatrixEngineHandle engine,
                                         uint32_t entity_index,
                                         uint32_t entity_generation) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            setLastError("engine must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) {
            setLastError("Entity handle is stale or not found");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        engine->scene.destroyEntityRecursive(e);
        if (engine->playMode == MATRIX_PLAY_EDIT) {
            engine->rebuildPhysicsFromScene();
        }
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_set_transform(MatrixEngineHandle engine,
                                        uint32_t entity_index,
                                        uint32_t entity_generation,
                                        float pos_x,
                                        float pos_y,
                                        float rotation_radians,
                                        float scale_x,
                                        float scale_y) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            setLastError("engine must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) {
            setLastError("Entity handle is stale or not found");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto* tr = engine->scene.world().tryGet<Matrix::ECS::Transform2D>(e);
        if (tr == nullptr) {
            setLastError("Entity has no Transform2D");
            return MATRIX_STATUS_INVALID_STATE;
        }
        Matrix::ECS::Transform2D next = *tr;
        next.position = {pos_x, pos_y};
        next.rotationRadians = rotation_radians;
        next.scale = {scale_x, scale_y};
        engine->scene.applyTransformEdit(e, next);
        engine->scene.updateTransforms();
        if (engine->playMode == MATRIX_PLAY_EDIT) {
            engine->rebuildPhysicsFromScene();
        }
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_set_sprite(MatrixEngineHandle engine,
                                     uint32_t entity_index,
                                     uint32_t entity_generation,
                                     float size_x,
                                     float size_y,
                                     float r,
                                     float g,
                                     float b,
                                     float a,
                                     int16_t layer,
                                     bool visible) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            setLastError("engine must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) {
            setLastError("Entity handle is stale or not found");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        Matrix::ECS::SpriteComponent sp;
        if (const auto* existing = engine->scene.world().tryGet<Matrix::ECS::SpriteComponent>(e)) {
            sp = *existing;
        }
        sp.size = {size_x, size_y};
        sp.color = {r, g, b, a};
        sp.layer = layer;
        sp.visible = visible;
        engine->scene.world().add<Matrix::ECS::SpriteComponent>(e, std::move(sp));
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_set_sprite_texture(MatrixEngineHandle engine,
                                             uint32_t entity_index,
                                             uint32_t entity_generation,
                                             MatrixStringView texture_path) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            setLastError("engine must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) {
            setLastError("Entity handle is stale or not found");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        Matrix::ECS::SpriteComponent sp;
        if (const auto* existing = engine->scene.world().tryGet<Matrix::ECS::SpriteComponent>(e)) {
            sp = *existing;
        }
        sp.texturePath = (texture_path.ptr && texture_path.len > 0)
                             ? std::string(texture_path.ptr, texture_path.len)
                             : std::string{};
        engine->scene.world().add<Matrix::ECS::SpriteComponent>(e, std::move(sp));
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_set_sprite_uv(MatrixEngineHandle engine,
                                        uint32_t entity_index,
                                        uint32_t entity_generation,
                                        float u,
                                        float v,
                                        float w,
                                        float h) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            setLastError("engine must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) {
            setLastError("Entity handle is stale or not found");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        Matrix::ECS::SpriteComponent sp;
        if (const auto* existing = engine->scene.world().tryGet<Matrix::ECS::SpriteComponent>(e)) {
            sp = *existing;
        }
        sp.uv = {u, v, std::max(1e-4f, w), std::max(1e-4f, h)};
        engine->scene.world().add<Matrix::ECS::SpriteComponent>(e, std::move(sp));
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_set_rigidbody(MatrixEngineHandle engine,
                                        uint32_t entity_index,
                                        uint32_t entity_generation,
                                        uint8_t body_type,
                                        uint8_t shape_type,
                                        float mass,
                                        float friction,
                                        float restitution,
                                        float gravity_scale,
                                        float half_x,
                                        float half_y,
                                        float radius,
                                        bool fixed_rotation,
                                        bool is_trigger) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            setLastError("engine must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) {
            setLastError("Entity handle is stale or not found");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        Matrix::Physics2D::RigidBody2DComponent rb;
        rb.type = static_cast<Matrix::Physics2D::BodyType>(std::min<uint8_t>(body_type, 2u));
        rb.shape = static_cast<Matrix::Physics2D::ShapeType>(std::min<uint8_t>(shape_type, 3u));
        rb.mass = std::max(0.01f, mass);
        rb.friction = std::max(0.0f, friction);
        rb.restitution = std::clamp(restitution, 0.0f, 1.0f);
        rb.gravityScale = gravity_scale;
        rb.halfExtents = {std::max(1.0f, half_x), std::max(1.0f, half_y)};
        rb.circleRadius = std::max(1.0f, radius);
        rb.fixedRotation = fixed_rotation;
        rb.isTrigger = is_trigger;
        engine->scene.world().add<Matrix::Physics2D::RigidBody2DComponent>(e, rb);
        engine->rebuildPhysicsFromScene();
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_remove_rigidbody(MatrixEngineHandle engine,
                                           uint32_t entity_index,
                                           uint32_t entity_generation) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            setLastError("engine must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) {
            setLastError("Entity handle is stale or not found");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        (void)engine->scene.world().remove<Matrix::Physics2D::RigidBody2DComponent>(e);
        engine->rebuildPhysicsFromScene();
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_set_camera(MatrixEngineHandle engine,
                                     uint32_t entity_index,
                                     uint32_t entity_generation,
                                     float zoom,
                                     bool primary,
                                     bool pixel_perfect) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            setLastError("engine must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) {
            setLastError("Entity handle is stale or not found");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        Matrix::ECS::CameraComponent cam;
        cam.zoom = std::clamp(zoom, 0.05f, 16.0f);
        cam.primary = primary;
        cam.pixelPerfect = pixel_perfect;
        engine->scene.world().add<Matrix::ECS::CameraComponent>(e, cam);
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_set_tags(MatrixEngineHandle engine,
                                   uint32_t entity_index,
                                   uint32_t entity_generation,
                                   uint64_t tags) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            setLastError("engine must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) {
            setLastError("Entity handle is stale or not found");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        engine->scene.world().add<Matrix::ECS::TagComponent>(e, Matrix::ECS::TagComponent{tags});
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_vfs_mount_pack(MatrixStringView pack_path) {
    return guardedCall([&]() -> MatrixStatus {
        const std::string path = toStdString(pack_path, "");
        if (path.empty()) {
            setLastError("pack_path must not be empty");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto res = Matrix::AssetVFS::mountPackFile(path);
        if (!res) {
            setLastError(res.error().message);
            return mapErrorCode(res.error().code);
        }
        return MATRIX_STATUS_OK;
    });
}

void matrix_vfs_clear_mounts(void) {
    Matrix::AssetVFS::clearMounts();
}

MatrixStatus matrix_scene_load_sample(MatrixEngineHandle engine) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        const auto existing = engine->scene.world().allAliveEntities();
        for (const auto e : existing) {
            if (engine->scene.world().isAlive(e)) {
                engine->scene.destroyEntityRecursive(e);
            }
        }
        auto cam = engine->scene.createEntity("MainCamera");
        engine->scene.world().add<Matrix::ECS::CameraComponent>(cam, Matrix::ECS::CameraComponent{});

        auto player = engine->scene.createEntity("Player");
        engine->scene.world().get<Matrix::ECS::Transform2D>(player).position = {0.0f, -80.0f};
        engine->scene.world().add<Matrix::ECS::SpriteComponent>(
            player, Matrix::ECS::SpriteComponent{{48.0f, 48.0f}, {0.5f, 0.5f}, Matrix::Color::cyan(), 1, 0.0f, "", true});
        Matrix::Physics2D::RigidBody2DComponent playerRb;
        playerRb.type = Matrix::Physics2D::BodyType::Dynamic;
        playerRb.halfExtents = {24.0f, 24.0f};
        playerRb.restitution = 0.45f;
        engine->scene.world().add<Matrix::Physics2D::RigidBody2DComponent>(player, playerRb);

        auto ground = engine->scene.createEntity("Ground");
        engine->scene.world().get<Matrix::ECS::Transform2D>(ground).position = {0.0f, 160.0f};
        engine->scene.world().add<Matrix::ECS::SpriteComponent>(
            ground, Matrix::ECS::SpriteComponent{{420.0f, 36.0f}, {0.5f, 0.5f}, Matrix::Color::fromRgba8(75, 95, 130), 0, 0.0f, "", true});
        Matrix::Physics2D::RigidBody2DComponent groundRb;
        groundRb.type = Matrix::Physics2D::BodyType::Static;
        groundRb.halfExtents = {210.0f, 18.0f};
        groundRb.gravityScale = 0.0f;
        engine->scene.world().add<Matrix::Physics2D::RigidBody2DComponent>(ground, groundRb);

        engine->rebuildPhysicsFromScene();
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_undo(MatrixEngineHandle engine, bool* out_applied) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr || out_applied == nullptr) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        *out_applied = engine->scene.undo();
        engine->scene.updateTransforms();
        if (engine->playMode == MATRIX_PLAY_EDIT) {
            engine->rebuildPhysicsFromScene();
        }
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_redo(MatrixEngineHandle engine, bool* out_applied) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr || out_applied == nullptr) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        *out_applied = engine->scene.redo();
        engine->scene.updateTransforms();
        if (engine->playMode == MATRIX_PLAY_EDIT) {
            engine->rebuildPhysicsFromScene();
        }
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_save_file(MatrixEngineHandle engine, MatrixStringView path) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto res = engine->scene.saveTextFile(toStdString(path, "scene.matrixscene"));
        if (!res) {
            setLastError(res.error().message);
            return mapErrorCode(res.error().code);
        }
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_load_file(MatrixEngineHandle engine, MatrixStringView path) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto res = engine->scene.loadTextFile(toStdString(path, "scene.matrixscene"));
        if (!res) {
            setLastError(res.error().message);
            return mapErrorCode(res.error().code);
        }
        engine->rebuildPhysicsFromScene();
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_editor_set_play_mode(MatrixEngineHandle engine, MatrixPlayModeC mode) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        if (engine->playMode == MATRIX_PLAY_EDIT && mode == MATRIX_PLAY_PLAYING) {
            engine->savedEditSceneBinary = engine->scene.serializeToBinary();
            engine->playTime = 0.0;
            engine->rebuildPhysicsFromScene();
        } else if (mode == MATRIX_PLAY_EDIT && !engine->savedEditSceneBinary.empty()) {
            (void)engine->scene.deserializeFromBinary(
                engine->savedEditSceneBinary.data(), engine->savedEditSceneBinary.size());
            engine->savedEditSceneBinary.clear();
            engine->playTime = 0.0;
            engine->rebuildPhysicsFromScene();
        }
        engine->playMode = mode;
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_editor_step_simulation(MatrixEngineHandle engine) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        engine->stepSimulation(engine->engine.config().pacing.fixedDeltaSeconds);
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_editor_set_tile(MatrixEngineHandle engine,
                                    int32_t tx,
                                    int32_t ty,
                                    uint16_t tile_id) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        engine->tilemap.setTile(tx, ty, tile_id);
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_editor_clear_tilemap(MatrixEngineHandle engine) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        engine->resetTilemapTextureCache();
        engine->tilemap = Matrix::Tilemap::TileMap{32.0f, 32.0f, Matrix::Tilemap::MapProjection::Orthogonal};
        engine->registerDefaultTiles();
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_editor_set_tilemap_tileset(MatrixEngineHandle engine,
                                               MatrixStringView texture_path,
                                               uint32_t cols,
                                               uint32_t rows) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        engine->resetTilemapTextureCache();
        engine->tilemap.setTileset(toStdString(texture_path, ""), std::max(1u, cols), std::max(1u, rows));
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_editor_load_tilemap_file(MatrixEngineHandle engine, MatrixStringView path) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        const std::string tilePath = toStdString(path, "scene.matrixtiles");
        auto fileRes = Matrix::AssetVFS::readFile(tilePath, 16u * 1024u * 1024u);
        if (!fileRes) {
            setLastError(fileRes.error().message);
            return mapErrorCode(fileRes.error().code);
        }
        std::string text(reinterpret_cast<const char*>(fileRes.value().data()), fileRes.value().size());
        auto parseRes = engine->tilemap.deserializeFromText(text);
        if (!parseRes) {
            setLastError(parseRes.error().message);
            return mapErrorCode(parseRes.error().code);
        }
        engine->resetTilemapTextureCache();
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_editor_save_tilemap_file(MatrixEngineHandle engine, MatrixStringView path) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        const std::string outPath = toStdString(path, "scene.matrixtiles");
        const std::filesystem::path target(outPath);
        if (target.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(target.parent_path(), ec);
        }
        std::ofstream os(target, std::ios::binary | std::ios::trunc);
        if (!os) {
            setLastError("Failed to open tilemap file for writing: " + outPath);
            return MATRIX_STATUS_IO_FAILURE;
        }
        const std::string data = engine->tilemap.serializeToText();
        os.write(data.data(), static_cast<std::streamsize>(data.size()));
        if (!os.good()) {
            setLastError("Failed writing tilemap file: " + outPath);
            return MATRIX_STATUS_IO_FAILURE;
        }
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_editor_render_viewport(MatrixEngineHandle engine,
                                           uint32_t width,
                                           uint32_t height,
                                           float cam_x,
                                           float cam_y,
                                           float cam_zoom,
                                           bool show_physics_debug,
                                           uint8_t* out_rgba,
                                           size_t capacity_bytes,
                                           uint32_t* out_width,
                                           uint32_t* out_height) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr || out_rgba == nullptr || out_width == nullptr || out_height == nullptr) {
            setLastError("engine, out_rgba, out_width, and out_height must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        const uint32_t clampedW = std::clamp(width, 16u, 4096u);
        const uint32_t clampedH = std::clamp(height, 16u, 4096u);
        const size_t requiredBytes = static_cast<size_t>(clampedW) * static_cast<size_t>(clampedH) * 4u;
        if (capacity_bytes < requiredBytes) {
            setLastError("Viewport RGBA output buffer capacity is too small");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        if (!engine->ensureRenderer(clampedW, clampedH)) {
            setLastError("Failed to initialize offscreen Renderer2D");
            return MATRIX_STATUS_NOT_SUPPORTED;
        }

        Matrix::Camera2D cam;
        cam.setViewport(clampedW, clampedH);
        cam.position = {cam_x, cam_y};
        cam.zoom = std::clamp(cam_zoom, 0.1f, 8.0f);

        engine->renderer2d->beginScene(cam, Matrix::SortMode::LayerAndTexture);

        // Background world grid and origin axes
        const float halfW = (static_cast<float>(clampedW) * 0.5f) / cam.zoom;
        const float halfH = (static_cast<float>(clampedH) * 0.5f) / cam.zoom;
        const float minX = cam.position.x - halfW;
        const float maxX = cam.position.x + halfW;
        const float minY = cam.position.y - halfH;
        const float maxY = cam.position.y + halfH;
        const float gridStep = 32.0f;
        const float startX = std::floor(minX / gridStep) * gridStep;
        const float startY = std::floor(minY / gridStep) * gridStep;
        const Matrix::Color gridCol = Matrix::Color::fromRgba8(48, 58, 76, 110);
        for (float gx = startX; gx <= maxX; gx += gridStep) {
            engine->renderer2d->drawLine({gx, minY}, {gx, maxY}, 1.0f / cam.zoom, gridCol, -20);
        }
        for (float gy = startY; gy <= maxY; gy += gridStep) {
            engine->renderer2d->drawLine({minX, gy}, {maxX, gy}, 1.0f / cam.zoom, gridCol, -20);
        }
        engine->renderer2d->drawLine({minX, 0.0f}, {maxX, 0.0f}, 1.5f / cam.zoom,
                                     Matrix::Color::fromRgba8(180, 70, 70, 200), -19);
        engine->renderer2d->drawLine({0.0f, minY}, {0.0f, maxY}, 1.5f / cam.zoom,
                                     Matrix::Color::fromRgba8(70, 180, 90, 200), -19);

        const Matrix::Texture2D tilesetTex = engine->resolveTilemapTexture();
        engine->tilemap.render(*engine->renderer2d, cam, tilesetTex,
                               engine->tilemap.tilesetCols(), engine->playTime, -10,
                               engine->tilemap.tilesetRows());
        engine->scene.render(*engine->renderer2d);
        if (show_physics_debug && engine->physics) {
            engine->physics->debugDraw(*engine->renderer2d);
        }

        auto endRes = engine->renderer2d->endScene();
        if (!endRes) {
            setLastError(endRes.error().message);
            return mapErrorCode(endRes.error().code);
        }

        uint32_t rw = 0;
        uint32_t rh = 0;
        auto rbRes = engine->rhiDevice->readbackBackbuffer(engine->readbackRgba, rw, rh);
        if (!rbRes) {
            setLastError(rbRes.error().message);
            return mapErrorCode(rbRes.error().code);
        }
        const size_t copyBytes = std::min(requiredBytes, engine->readbackRgba.size());
        std::memcpy(out_rgba, engine->readbackRgba.data(), copyBytes);
        *out_width = rw;
        *out_height = rh;
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_load_sample_3d(MatrixEngineHandle engine) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) return MATRIX_STATUS_INVALID_ARGUMENT;
        const auto existing = engine->scene.world().allAliveEntities();
        for (const auto e : existing) {
            if (engine->scene.world().isAlive(e)) {
                engine->scene.destroyEntityRecursive(e);
            }
        }

        auto cam = engine->scene.createEntity("MainCamera3D");
        Matrix::ECS::Transform3D camTr;
        camTr.position = {0.0f, 4.0f, -10.0f};
        engine->scene.world().add<Matrix::ECS::Transform3D>(cam, camTr);
        engine->scene.world().add<Matrix::ECS::Camera3DComponent>(cam, Matrix::ECS::Camera3DComponent{});

        auto sun = engine->scene.createEntity("DirectionalSun");
        Matrix::ECS::Transform3D sunTr;
        sunTr.rotation = Matrix::Quat::fromEulerRadians({0.85f, -0.6f, 0.0f});
        engine->scene.world().add<Matrix::ECS::Transform3D>(sun, sunTr);
        Matrix::ECS::Light3DComponent sunLight;
        sunLight.type = Matrix::ECS::LightType3D::Directional;
        sunLight.intensity = 2.8f;
        sunLight.castShadows = true;
        engine->scene.world().add<Matrix::ECS::Light3DComponent>(sun, sunLight);

        auto ground = engine->scene.createEntity("Ground3D");
        Matrix::ECS::Transform3D gTr;
        gTr.position = {0.0f, -1.0f, 0.0f};
        gTr.scale = {2.0f, 1.0f, 2.0f};
        engine->scene.world().add<Matrix::ECS::Transform3D>(ground, gTr);
        Matrix::ECS::MeshRenderer3DComponent gMesh;
        gMesh.primitive = Matrix::ECS::MeshPrimitive3D::Plane;
        gMesh.albedoColor = Matrix::Color::fromRgba8(90, 108, 130);
        gMesh.roughness = 0.7f;
        gMesh.metallic = 0.05f;
        engine->scene.world().add<Matrix::ECS::MeshRenderer3DComponent>(ground, gMesh);
        Matrix::Physics3D::RigidBody3DComponent gRb;
        gRb.type = Matrix::Physics3D::BodyType3D::Static;
        gRb.halfExtents = {10.0f, 0.5f, 10.0f};
        gRb.gravityScale = 0.0f;
        engine->scene.world().add<Matrix::Physics3D::RigidBody3DComponent>(ground, gRb);

        auto box = engine->scene.createEntity("PbrCrate");
        Matrix::ECS::Transform3D bTr;
        bTr.position = {-1.2f, 3.5f, 0.0f};
        bTr.rotation = Matrix::Quat::fromEulerRadians({0.25f, 0.4f, 0.15f});
        engine->scene.world().add<Matrix::ECS::Transform3D>(box, bTr);
        Matrix::ECS::MeshRenderer3DComponent bMesh;
        bMesh.primitive = Matrix::ECS::MeshPrimitive3D::Cube;
        bMesh.albedoColor = Matrix::Color::cyan();
        bMesh.metallic = 0.2f;
        bMesh.roughness = 0.35f;
        engine->scene.world().add<Matrix::ECS::MeshRenderer3DComponent>(box, bMesh);
        Matrix::Physics3D::RigidBody3DComponent bRb;
        bRb.type = Matrix::Physics3D::BodyType3D::Dynamic;
        bRb.halfExtents = {0.5f, 0.5f, 0.5f};
        bRb.restitution = 0.4f;
        engine->scene.world().add<Matrix::Physics3D::RigidBody3DComponent>(box, bRb);

        auto sphere = engine->scene.createEntity("ChromeSphere");
        Matrix::ECS::Transform3D sTr;
        sTr.position = {1.5f, 0.5f, 0.5f};
        sTr.scale = {1.3f, 1.3f, 1.3f};
        engine->scene.world().add<Matrix::ECS::Transform3D>(sphere, sTr);
        Matrix::ECS::MeshRenderer3DComponent sMesh;
        sMesh.primitive = Matrix::ECS::MeshPrimitive3D::Sphere;
        sMesh.albedoColor = Matrix::Color::amber();
        sMesh.metallic = 0.9f;
        sMesh.roughness = 0.2f;
        engine->scene.world().add<Matrix::ECS::MeshRenderer3DComponent>(sphere, sMesh);
        Matrix::Physics3D::RigidBody3DComponent sRb;
        sRb.type = Matrix::Physics3D::BodyType3D::Dynamic;
        sRb.shape = Matrix::Physics3D::ShapeType3D::Sphere;
        sRb.radius = 0.5f;
        sRb.restitution = 0.6f;
        engine->scene.world().add<Matrix::Physics3D::RigidBody3DComponent>(sphere, sRb);

        engine->rebuildPhysicsFromScene();
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_set_transform3d(MatrixEngineHandle engine,
                                          uint32_t entity_index,
                                          uint32_t entity_generation,
                                          float pos_x, float pos_y, float pos_z,
                                          float rx, float ry, float rz, float rw,
                                          float sx, float sy, float sz) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) return MATRIX_STATUS_INVALID_ARGUMENT;
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) return MATRIX_STATUS_INVALID_ARGUMENT;
        Matrix::ECS::Transform3D tr;
        tr.position = {pos_x, pos_y, pos_z};
        tr.rotation = Matrix::Quat{rx, ry, rz, rw}.normalized();
        tr.scale = {sx, sy, sz};
        engine->scene.world().add<Matrix::ECS::Transform3D>(e, tr);
        engine->scene.updateTransforms();
        if (engine->playMode == MATRIX_PLAY_EDIT) {
            engine->rebuildPhysicsFromScene();
        }
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_set_mesh3d(MatrixEngineHandle engine,
                                     uint32_t entity_index,
                                     uint32_t entity_generation,
                                     uint8_t primitive,
                                     float r, float g, float b, float a,
                                     float metallic,
                                     float roughness,
                                     bool cast_shadows,
                                     bool visible) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) return MATRIX_STATUS_INVALID_ARGUMENT;
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) return MATRIX_STATUS_INVALID_ARGUMENT;
        if (!engine->scene.world().has<Matrix::ECS::Transform3D>(e)) {
            engine->scene.world().add<Matrix::ECS::Transform3D>(e, Matrix::ECS::Transform3D{});
        }
        Matrix::ECS::MeshRenderer3DComponent mr;
        if (const auto* ex = engine->scene.world().tryGet<Matrix::ECS::MeshRenderer3DComponent>(e)) {
            mr = *ex;
        }
        mr.primitive = static_cast<Matrix::ECS::MeshPrimitive3D>(std::min<uint8_t>(primitive, 6u));
        mr.albedoColor = {r, g, b, a};
        mr.metallic = std::clamp(metallic, 0.0f, 1.0f);
        mr.roughness = std::clamp(roughness, 0.045f, 1.0f);
        mr.castShadows = cast_shadows;
        mr.visible = visible;
        engine->scene.world().add<Matrix::ECS::MeshRenderer3DComponent>(e, std::move(mr));
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_set_light3d(MatrixEngineHandle engine,
                                      uint32_t entity_index,
                                      uint32_t entity_generation,
                                      uint8_t type,
                                      float r, float g, float b, float a,
                                      float intensity,
                                      float range,
                                      bool cast_shadows) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) return MATRIX_STATUS_INVALID_ARGUMENT;
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) return MATRIX_STATUS_INVALID_ARGUMENT;
        if (!engine->scene.world().has<Matrix::ECS::Transform3D>(e)) {
            engine->scene.world().add<Matrix::ECS::Transform3D>(e, Matrix::ECS::Transform3D{});
        }
        Matrix::ECS::Light3DComponent l;
        l.type = static_cast<Matrix::ECS::LightType3D>(std::min<uint8_t>(type, 1u));
        l.color = {r, g, b, a};
        l.intensity = std::max(0.0f, intensity);
        l.range = std::max(0.1f, range);
        l.castShadows = cast_shadows;
        engine->scene.world().add<Matrix::ECS::Light3DComponent>(e, l);
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_set_camera3d(MatrixEngineHandle engine,
                                       uint32_t entity_index,
                                       uint32_t entity_generation,
                                       float fov_deg,
                                       float near_plane,
                                       float far_plane,
                                       bool primary) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) return MATRIX_STATUS_INVALID_ARGUMENT;
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) return MATRIX_STATUS_INVALID_ARGUMENT;
        if (!engine->scene.world().has<Matrix::ECS::Transform3D>(e)) {
            engine->scene.world().add<Matrix::ECS::Transform3D>(e, Matrix::ECS::Transform3D{});
        }
        Matrix::ECS::Camera3DComponent cam;
        cam.fovDegrees = std::clamp(fov_deg, 15.0f, 120.0f);
        cam.nearPlane = std::max(0.01f, near_plane);
        cam.farPlane = std::max(cam.nearPlane + 1.0f, far_plane);
        cam.primary = primary;
        engine->scene.world().add<Matrix::ECS::Camera3DComponent>(e, cam);
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_set_rigidbody3d(MatrixEngineHandle engine,
                                          uint32_t entity_index,
                                          uint32_t entity_generation,
                                          uint8_t body_type,
                                          uint8_t shape_type,
                                          float mass,
                                          float friction,
                                          float restitution,
                                          float gravity_scale,
                                          float half_x, float half_y, float half_z,
                                          float radius,
                                          bool fixed_rotation,
                                          bool is_trigger) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) return MATRIX_STATUS_INVALID_ARGUMENT;
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) return MATRIX_STATUS_INVALID_ARGUMENT;
        if (!engine->scene.world().has<Matrix::ECS::Transform3D>(e)) {
            engine->scene.world().add<Matrix::ECS::Transform3D>(e, Matrix::ECS::Transform3D{});
        }
        Matrix::Physics3D::RigidBody3DComponent rb;
        rb.type = static_cast<Matrix::Physics3D::BodyType3D>(std::min<uint8_t>(body_type, 2u));
        rb.shape = static_cast<Matrix::Physics3D::ShapeType3D>(std::min<uint8_t>(shape_type, 2u));
        rb.mass = std::max(0.05f, mass);
        rb.friction = std::max(0.0f, friction);
        rb.restitution = std::clamp(restitution, 0.0f, 1.0f);
        rb.gravityScale = gravity_scale;
        rb.halfExtents = {std::max(0.05f, half_x), std::max(0.05f, half_y), std::max(0.05f, half_z)};
        rb.radius = std::max(0.05f, radius);
        rb.halfHeight = rb.halfExtents.y;
        rb.fixedRotation = fixed_rotation;
        rb.isTrigger = is_trigger;
        engine->scene.world().add<Matrix::Physics3D::RigidBody3DComponent>(e, rb);
        engine->rebuildPhysicsFromScene();
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_remove_rigidbody3d(MatrixEngineHandle engine,
                                             uint32_t entity_index,
                                             uint32_t entity_generation) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) return MATRIX_STATUS_INVALID_ARGUMENT;
        auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) return MATRIX_STATUS_INVALID_ARGUMENT;
        (void)engine->scene.world().remove<Matrix::Physics3D::RigidBody3DComponent>(e);
        engine->rebuildPhysicsFromScene();
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_editor_render_viewport_3d(MatrixEngineHandle engine,
                                               uint32_t width,
                                               uint32_t height,
                                               float cam_x, float cam_y, float cam_z,
                                               float yaw_radians,
                                               float pitch_radians,
                                               float fov_deg,
                                               bool show_physics_debug,
                                               uint8_t* out_rgba,
                                               size_t capacity_bytes,
                                               uint32_t* out_width,
                                               uint32_t* out_height) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr || out_rgba == nullptr || out_width == nullptr || out_height == nullptr) {
            setLastError("engine, out_rgba, out_width, and out_height must not be null");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        const uint32_t clampedW = std::clamp(width, 16u, 4096u);
        const uint32_t clampedH = std::clamp(height, 16u, 4096u);
        const size_t requiredBytes = static_cast<size_t>(clampedW) * static_cast<size_t>(clampedH) * 4u;
        if (capacity_bytes < requiredBytes) {
            setLastError("Viewport 3D RGBA buffer too small");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        if (!engine->ensureRenderer3D(clampedW, clampedH)) {
            setLastError("Failed to initialize offscreen Renderer3D");
            return MATRIX_STATUS_NOT_SUPPORTED;
        }

        Matrix::Camera3D cam;
        cam.setViewport(clampedW, clampedH);
        cam.position = {cam_x, cam_y, cam_z};
        cam.yawRadians = yaw_radians;
        cam.pitchRadians = pitch_radians;
        cam.fovDegrees = std::clamp(fov_deg, 15.0f, 120.0f);

        engine->renderer3d->beginScene(cam);

        // Editor 3D reference ground grid + XYZ axes
        const Matrix::Color gridCol = Matrix::Color::fromRgba8(70, 82, 102, 160);
        for (int g = -10; g <= 10; ++g) {
            const float f = static_cast<float>(g);
            engine->renderer3d->drawLine3D({f, 0.002f, -10.0f}, {f, 0.002f, 10.0f}, gridCol);
            engine->renderer3d->drawLine3D({-10.0f, 0.002f, f}, {10.0f, 0.002f, f}, gridCol);
        }
        engine->renderer3d->drawLine3D({0.0f, 0.01f, 0.0f}, {2.0f, 0.01f, 0.0f}, Matrix::Color::red());
        engine->renderer3d->drawLine3D({0.0f, 0.01f, 0.0f}, {0.0f, 2.0f, 0.0f}, Matrix::Color::green());
        engine->renderer3d->drawLine3D({0.0f, 0.01f, 0.0f}, {0.0f, 0.01f, 2.0f}, Matrix::Color::blue());

        engine->scene.render3D(*engine->renderer3d);
        if (show_physics_debug && engine->physics3d) {
            engine->physics3d->debugDraw(*engine->renderer3d);
        }

        auto endRes = engine->renderer3d->endScene();
        if (!endRes) {
            setLastError(endRes.error().message);
            return mapErrorCode(endRes.error().code);
        }

        uint32_t rw = 0, rh = 0;
        auto rbRes = engine->rhiDevice->readbackBackbuffer(engine->readbackRgba, rw, rh);
        if (!rbRes) {
            setLastError(rbRes.error().message);
            return mapErrorCode(rbRes.error().code);
        }
        const size_t copyBytes = std::min(requiredBytes, engine->readbackRgba.size());
        std::memcpy(out_rgba, engine->readbackRgba.data(), copyBytes);
        *out_width = rw;
        *out_height = rh;
        return MATRIX_STATUS_OK;
    });
}

/* --- CREST Sound Engine Procedural SFX & Studio API --- */

uint32_t matrix_sound_preset_count(void) {
    return static_cast<uint32_t>(Matrix::Sound::SfxPreset::Count);
}

const char* matrix_sound_preset_name(uint32_t preset_index) {
    if (preset_index >= static_cast<uint32_t>(Matrix::Sound::SfxPreset::Count)) {
        return "Unknown";
    }
    return Matrix::Sound::SoundSynth::presetName(
        static_cast<Matrix::Sound::SfxPreset>(preset_index));
}

MatrixStatus matrix_sound_synthesize_preset_preview(uint32_t preset_index,
                                                    uint32_t seed,
                                                    float variation,
                                                    float pitch_scale,
                                                    float reverb_mix,
                                                    float delay_mix,
                                                    float* out_peaks,
                                                    uint32_t peak_bucket_count,
                                                    float* out_duration_sec,
                                                    float* out_rms) {
    return guardedCall([&]() -> MatrixStatus {
        if (preset_index >= static_cast<uint32_t>(Matrix::Sound::SfxPreset::Count)) {
            setLastError("Invalid sound preset index");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        const auto rec = buildPresetRecipeWithFx(preset_index, seed, variation, pitch_scale, reverb_mix, delay_mix);
        const auto clip = Matrix::Sound::SoundSynth::synthesize(rec);
        const std::size_t frames = clip.channels > 0u ? (clip.samples.size() / clip.channels) : 0u;
        const float durationSec = (clip.sampleRate > 0u)
            ? static_cast<float>(frames) / static_cast<float>(clip.sampleRate)
            : 0.0f;

        double sumSq = 0.0;
        for (float s : clip.samples) {
            sumSq += static_cast<double>(s) * static_cast<double>(s);
        }
        const float rms = clip.samples.empty()
            ? 0.0f
            : static_cast<float>(std::sqrt(sumSq / static_cast<double>(clip.samples.size())));

        if (out_duration_sec != nullptr) *out_duration_sec = durationSec;
        if (out_rms != nullptr) *out_rms = rms;
        if (out_peaks != nullptr && peak_bucket_count > 0u) {
            const auto peaks = Matrix::Sound::SoundSynth::computeWaveformPeaks(clip, peak_bucket_count);
            const uint32_t copyN = std::min<uint32_t>(peak_bucket_count, static_cast<uint32_t>(peaks.size()));
            std::memcpy(out_peaks, peaks.data(), static_cast<size_t>(copyN) * sizeof(float));
        }
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_sound_export_preset_wav(uint32_t preset_index,
                                            uint32_t seed,
                                            float variation,
                                            float pitch_scale,
                                            float reverb_mix,
                                            float delay_mix,
                                            MatrixStringView out_wav_path) {
    return guardedCall([&]() -> MatrixStatus {
        if (preset_index >= static_cast<uint32_t>(Matrix::Sound::SfxPreset::Count)) {
            setLastError("Invalid sound preset index");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        const std::string outPath = toStdString(out_wav_path, "");
        if (outPath.empty()) {
            setLastError("out_wav_path must not be empty");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        const auto rec = buildPresetRecipeWithFx(preset_index, seed, variation, pitch_scale, reverb_mix, delay_mix);
        const auto clip = Matrix::Sound::SoundSynth::synthesize(rec);
        const auto res = Matrix::Sound::SoundSynth::exportWavFile(outPath, clip, false);
        if (!res) {
            setLastError(res.error().message);
            return mapErrorCode(res.error().code);
        }
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_sound_export_recipe_wav(MatrixStringView recipe_path,
                                            uint32_t seed,
                                            float variation,
                                            float pitch_scale,
                                            MatrixStringView out_wav_path) {
    return guardedCall([&]() -> MatrixStatus {
        const std::string rPath = toStdString(recipe_path, "");
        const std::string outPath = toStdString(out_wav_path, "");
        if (rPath.empty() || outPath.empty()) {
            setLastError("recipe_path and out_wav_path must not be empty");
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        auto recRes = Matrix::Sound::SoundSynth::loadRecipeFile(rPath);
        if (!recRes) {
            setLastError(recRes.error().message);
            return mapErrorCode(recRes.error().code);
        }
        auto rec = std::move(recRes.value());
        if (variation > 1e-4f) {
            rec = Matrix::Sound::SoundSynth::mutateRecipe(rec, seed, variation);
        } else {
            rec.seed = seed;
        }
        rec.master.pitchMultiplier = std::clamp(pitch_scale, 0.25f, 4.0f);
        const auto clip = Matrix::Sound::SoundSynth::synthesize(rec);
        const auto res = Matrix::Sound::SoundSynth::exportWavFile(outPath, clip, false);
        if (!res) {
            setLastError(res.error().message);
            return mapErrorCode(res.error().code);
        }
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_sound_play_preset(MatrixEngineHandle engine,
                                      uint32_t preset_index,
                                      uint32_t seed,
                                      float variation,
                                      float pitch_scale,
                                      float volume,
                                      float reverb_mix) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr || preset_index >= static_cast<uint32_t>(Matrix::Sound::SfxPreset::Count)) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        const auto rec = buildPresetRecipeWithFx(preset_index, seed, variation, pitch_scale, reverb_mix, -1.0f);
        const auto handle = engine->soundEngine.createFromRecipe(rec);
        if (!handle.isValid()) {
            setLastError("Sound clip bank capacity reached");
            return MATRIX_STATUS_INTERNAL_ERROR;
        }
        Matrix::Audio::PlayParams p;
        p.volume = std::clamp(volume, 0.0f, 4.0f);
        (void)engine->soundEngine.mixer().play(handle, p);
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_sound_set_master_volume(MatrixEngineHandle engine, float volume) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        engine->soundEngine.setBusVolume(Matrix::Audio::AudioBus::Master, std::clamp(volume, 0.0f, 4.0f));
        return MATRIX_STATUS_OK;
    });
}

MatrixStatus matrix_scene_set_audio_source3d(MatrixEngineHandle engine,
                                             uint32_t entity_index,
                                             uint32_t entity_generation,
                                             MatrixStringView clip_uri,
                                             float volume,
                                             float pitch,
                                             float max_distance,
                                             uint32_t seed,
                                             float variation,
                                             bool loop,
                                             bool spatial,
                                             bool play_on_start) {
    return guardedCall([&]() -> MatrixStatus {
        if (engine == nullptr) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        const auto e = engine->findEntity(entity_index, entity_generation);
        if (e.isNull()) {
            return MATRIX_STATUS_INVALID_ARGUMENT;
        }
        Matrix::ECS::AudioSource3DComponent src;
        src.clipUri = toStdString(clip_uri, "sfx:UiClick");
        src.volume = std::max(0.0f, volume);
        src.pitch = std::clamp(pitch, 0.25f, 4.0f);
        src.maxDistance = std::max(0.5f, max_distance);
        src.seed = seed;
        src.variation = std::clamp(variation, 0.0f, 1.0f);
        src.loop = loop;
        src.spatial = spatial;
        src.playOnStart = play_on_start;
        engine->scene.world().add<Matrix::ECS::AudioSource3DComponent>(e, std::move(src));
        return MATRIX_STATUS_OK;
    });
}

} // extern "C"
