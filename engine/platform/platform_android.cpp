#include "matrix/platform/platform.hpp"
#include "matrix/platform/android_bridge.hpp"
#include "matrix/core/logger.hpp"

#if defined(__ANDROID__)

#include <android/configuration.h>
#include <android/input.h>
#include <android/keycodes.h>
#include <android/looper.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace Matrix {

namespace {

std::uint64_t nowNanoseconds() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(now).count());
}

KeyCode translateAndroidKeyCode(int32_t keyCode) noexcept {
    if (keyCode >= AKEYCODE_A && keyCode <= AKEYCODE_Z) {
        return static_cast<KeyCode>(static_cast<std::uint16_t>(KeyCode::A) +
                                    static_cast<std::uint16_t>(keyCode - AKEYCODE_A));
    }
    if (keyCode >= AKEYCODE_0 && keyCode <= AKEYCODE_9) {
        return static_cast<KeyCode>(static_cast<std::uint16_t>(KeyCode::Num0) +
                                    static_cast<std::uint16_t>(keyCode - AKEYCODE_0));
    }
    if (keyCode >= AKEYCODE_F1 && keyCode <= AKEYCODE_F12) {
        return static_cast<KeyCode>(static_cast<std::uint16_t>(KeyCode::F1) +
                                    static_cast<std::uint16_t>(keyCode - AKEYCODE_F1));
    }
    switch (keyCode) {
    case AKEYCODE_BACK:
    case AKEYCODE_ESCAPE:
        return KeyCode::Escape;
    case AKEYCODE_ENTER:
    case AKEYCODE_NUMPAD_ENTER:
        return KeyCode::Enter;
    case AKEYCODE_TAB:
        return KeyCode::Tab;
    case AKEYCODE_DEL:
        return KeyCode::Backspace;
    case AKEYCODE_SPACE:
        return KeyCode::Space;
    case AKEYCODE_DPAD_LEFT:
        return KeyCode::Left;
    case AKEYCODE_DPAD_RIGHT:
        return KeyCode::Right;
    case AKEYCODE_DPAD_UP:
        return KeyCode::Up;
    case AKEYCODE_DPAD_DOWN:
        return KeyCode::Down;
    case AKEYCODE_SHIFT_LEFT:
        return KeyCode::LeftShift;
    case AKEYCODE_SHIFT_RIGHT:
        return KeyCode::RightShift;
    case AKEYCODE_CTRL_LEFT:
        return KeyCode::LeftControl;
    case AKEYCODE_CTRL_RIGHT:
        return KeyCode::RightControl;
    case AKEYCODE_ALT_LEFT:
        return KeyCode::LeftAlt;
    case AKEYCODE_ALT_RIGHT:
        return KeyCode::RightAlt;
    default:
        return KeyCode::Unknown;
    }
}

GamepadButton translateAndroidGamepadButton(int32_t keyCode) noexcept {
    switch (keyCode) {
    case AKEYCODE_BUTTON_A:
        return GamepadButton::A;
    case AKEYCODE_BUTTON_B:
        return GamepadButton::B;
    case AKEYCODE_BUTTON_X:
        return GamepadButton::X;
    case AKEYCODE_BUTTON_Y:
        return GamepadButton::Y;
    case AKEYCODE_BUTTON_L1:
        return GamepadButton::LeftBumper;
    case AKEYCODE_BUTTON_R1:
        return GamepadButton::RightBumper;
    case AKEYCODE_BUTTON_SELECT:
        return GamepadButton::Back;
    case AKEYCODE_BUTTON_START:
        return GamepadButton::Start;
    case AKEYCODE_BUTTON_MODE:
        return GamepadButton::Guide;
    case AKEYCODE_BUTTON_THUMBL:
        return GamepadButton::LeftThumb;
    case AKEYCODE_BUTTON_THUMBR:
        return GamepadButton::RightThumb;
    case AKEYCODE_DPAD_UP:
        return GamepadButton::DPadUp;
    case AKEYCODE_DPAD_RIGHT:
        return GamepadButton::DPadRight;
    case AKEYCODE_DPAD_DOWN:
        return GamepadButton::DPadDown;
    case AKEYCODE_DPAD_LEFT:
        return GamepadButton::DPadLeft;
    default:
        return GamepadButton::Count;
    }
}

class AndroidWindow final : public IWindow {
public:
    AndroidWindow(android_app* app, const WindowDesc& desc)
        : app_(app), title_(desc.title) {
        if (app_ != nullptr && app_->window != nullptr) {
            nativeWindow_ = app_->window;
            width_ = static_cast<std::uint32_t>(std::max(1, ANativeWindow_getWidth(app_->window)));
            height_ = static_cast<std::uint32_t>(std::max(1, ANativeWindow_getHeight(app_->window)));
        } else {
            width_ = std::max(1u, desc.width);
            height_ = std::max(1u, desc.height);
        }
        updateDpiFromApp();
    }

    std::uint32_t width() const noexcept override { return width_; }
    std::uint32_t height() const noexcept override { return height_; }
    float dpiScale() const noexcept override { return dpiScale_; }
    bool shouldClose() const noexcept override { return shouldClose_; }
    bool isFocused() const noexcept override { return focused_; }
    bool isMinimized() const noexcept override { return minimized_; }
    WindowMode mode() const noexcept override { return WindowMode::Fullscreen; }

    void setTitle(std::string_view title) override { title_.assign(title); }
    void requestClose() noexcept override { shouldClose_ = true; }
    void* nativeHandle() const noexcept override { return nativeWindow_; }

    void setNativeWindow(ANativeWindow* win) noexcept {
        nativeWindow_ = win;
        if (win != nullptr) {
            width_ = static_cast<std::uint32_t>(std::max(1, ANativeWindow_getWidth(win)));
            height_ = static_cast<std::uint32_t>(std::max(1, ANativeWindow_getHeight(win)));
            minimized_ = false;
        } else {
            minimized_ = true;
        }
    }

    void updateDimensions(std::uint32_t w, std::uint32_t h) noexcept {
        if (w > 0u && h > 0u) {
            width_ = w;
            height_ = h;
        }
    }

    void updateDpiFromApp() noexcept {
        if (app_ != nullptr && app_->config != nullptr) {
            const int32_t density = AConfiguration_getDensity(app_->config);
            if (density > 0 && density != ACONFIGURATION_DENSITY_NONE &&
                density != ACONFIGURATION_DENSITY_ANY) {
                dpiScale_ = std::clamp(static_cast<float>(density) / 160.0f, 1.0f, 4.0f);
            }
        }
    }

    void setFocused(bool focused) noexcept { focused_ = focused; }
    void setMinimized(bool minimized) noexcept { minimized_ = minimized; }

private:
    android_app* app_ = nullptr;
    ANativeWindow* nativeWindow_ = nullptr;
    std::string title_;
    std::uint32_t width_ = 1280;
    std::uint32_t height_ = 720;
    float dpiScale_ = 1.0f;
    bool shouldClose_ = false;
    bool focused_ = true;
    bool minimized_ = false;
};

class AndroidPlatform final : public IPlatform {
public:
    explicit AndroidPlatform(android_app* app) : app_(app) {
        if (app_ != nullptr) {
            prevUserData_ = app_->userData;
            prevOnAppCmd_ = app_->onAppCmd;
            prevOnInputEvent_ = app_->onInputEvent;
            app_->userData = this;
            app_->onAppCmd = &AndroidPlatform::handleAppCmd;
            app_->onInputEvent = &AndroidPlatform::handleInputEvent;
        }
    }

    ~AndroidPlatform() override {
        if (app_ != nullptr && app_->userData == this) {
            app_->userData = prevUserData_;
            app_->onAppCmd = prevOnAppCmd_;
            app_->onInputEvent = prevOnInputEvent_;
        }
    }

    std::string_view backendName() const noexcept override { return "Android"; }

    Result<std::unique_ptr<IWindow>> createWindow(const WindowDesc& desc) override {
        if (app_ == nullptr) {
            return Result<std::unique_ptr<IWindow>>::err(
                ErrorCode::InvalidState,
                "Matrix::Android::setAndroidApp was not called before creating window");
        }

        // Wait until Android initializes the ANativeWindow surface or requests teardown.
        while (app_->window == nullptr && app_->destroyRequested == 0) {
            int events = 0;
            android_poll_source* source = nullptr;
            const int pollRes = ALooper_pollOnce(16, nullptr, &events,
                                                 reinterpret_cast<void**>(&source));
            if (pollRes >= 0 && source != nullptr) {
                source->process(app_, source);
            }
        }

        if (app_->destroyRequested != 0) {
            return Result<std::unique_ptr<IWindow>>::err(
                ErrorCode::InvalidState, "Android activity destroyed before window creation");
        }

        auto win = std::make_unique<AndroidWindow>(app_, desc);
        window_ = win.get();
        return Result<std::unique_ptr<IWindow>>::ok(std::move(win));
    }

    void pollEvents(std::vector<PlatformEvent>& outEvents) override {
        if (app_ != nullptr) {
            int events = 0;
            android_poll_source* source = nullptr;
            while (ALooper_pollOnce(0, nullptr, &events,
                                    reinterpret_cast<void**>(&source)) >= 0) {
                if (source != nullptr) {
                    source->process(app_, source);
                }
                if (app_->destroyRequested != 0) {
                    if (window_ != nullptr) {
                        window_->requestClose();
                    }
                    PlatformEvent closeEv{};
                    closeEv.type = PlatformEventType::WindowCloseRequested;
                    closeEv.timestampNs = nowNanoseconds();
                    queuedEvents_.push_back(closeEv);
                    break;
                }
            }
        }

        outEvents.insert(outEvents.end(), queuedEvents_.begin(), queuedEvents_.end());
        queuedEvents_.clear();
    }

    std::vector<MonitorInfo> enumerateMonitors() const override {
        MonitorInfo info{};
        info.name = "Android Display";
        info.width = window_ != nullptr ? window_->width() : 1280u;
        info.height = window_ != nullptr ? window_->height() : 720u;
        info.dpiScale = window_ != nullptr ? window_->dpiScale() : 1.0f;
        info.primary = true;
        return {info};
    }

private:
    static void handleAppCmd(android_app* app, int32_t cmd) {
        auto* self = static_cast<AndroidPlatform*>(app->userData);
        if (self != nullptr) {
            self->onAppCmd(app, cmd);
        }
    }

    static int32_t handleInputEvent(android_app* app, AInputEvent* event) {
        auto* self = static_cast<AndroidPlatform*>(app->userData);
        if (self != nullptr) {
            return self->onInputEvent(event);
        }
        return 0;
    }

    void onAppCmd(android_app* app, int32_t cmd) {
        const std::uint64_t ts = nowNanoseconds();
        switch (cmd) {
        case APP_CMD_INIT_WINDOW: {
            if (app->window != nullptr) {
                const std::uint32_t w = static_cast<std::uint32_t>(
                    std::max(1, ANativeWindow_getWidth(app->window)));
                const std::uint32_t h = static_cast<std::uint32_t>(
                    std::max(1, ANativeWindow_getHeight(app->window)));
                if (window_ != nullptr) {
                    window_->setNativeWindow(app->window);
                }
                PlatformEvent surf{};
                surf.type = PlatformEventType::SurfaceCreated;
                surf.timestampNs = ts;
                surf.data.surface = {app->window, w, h};
                queuedEvents_.push_back(surf);

                PlatformEvent res{};
                res.type = PlatformEventType::WindowResized;
                res.timestampNs = ts;
                res.data.resize = {w, h};
                queuedEvents_.push_back(res);
            }
            break;
        }
        case APP_CMD_TERM_WINDOW: {
            if (window_ != nullptr) {
                window_->setNativeWindow(nullptr);
            }
            PlatformEvent surf{};
            surf.type = PlatformEventType::SurfaceDestroyed;
            surf.timestampNs = ts;
            surf.data.surface = {nullptr, 0u, 0u};
            queuedEvents_.push_back(surf);
            break;
        }
        case APP_CMD_WINDOW_RESIZED:
        case APP_CMD_CONFIG_CHANGED: {
            if (window_ != nullptr) {
                if (app->window != nullptr) {
                    const std::uint32_t w = static_cast<std::uint32_t>(
                        std::max(1, ANativeWindow_getWidth(app->window)));
                    const std::uint32_t h = static_cast<std::uint32_t>(
                        std::max(1, ANativeWindow_getHeight(app->window)));
                    window_->updateDimensions(w, h);
                    PlatformEvent res{};
                    res.type = PlatformEventType::WindowResized;
                    res.timestampNs = ts;
                    res.data.resize = {w, h};
                    queuedEvents_.push_back(res);
                }
                window_->updateDpiFromApp();
                PlatformEvent dpiEv{};
                dpiEv.type = PlatformEventType::WindowDpiChanged;
                dpiEv.timestampNs = ts;
                dpiEv.data.dpi = {window_->dpiScale()};
                queuedEvents_.push_back(dpiEv);
            }
            break;
        }
        case APP_CMD_GAINED_FOCUS: {
            if (window_ != nullptr) {
                window_->setFocused(true);
            }
            PlatformEvent ev{};
            ev.type = PlatformEventType::WindowFocusChanged;
            ev.timestampNs = ts;
            ev.data.focus = {true};
            queuedEvents_.push_back(ev);
            break;
        }
        case APP_CMD_LOST_FOCUS: {
            if (window_ != nullptr) {
                window_->setFocused(false);
            }
            PlatformEvent ev{};
            ev.type = PlatformEventType::WindowFocusChanged;
            ev.timestampNs = ts;
            ev.data.focus = {false};
            queuedEvents_.push_back(ev);
            break;
        }
        case APP_CMD_PAUSE: {
            if (window_ != nullptr) {
                window_->setMinimized(true);
            }
            PlatformEvent ev{};
            ev.type = PlatformEventType::AppSuspended;
            ev.timestampNs = ts;
            queuedEvents_.push_back(ev);
            break;
        }
        case APP_CMD_RESUME: {
            if (window_ != nullptr) {
                window_->setMinimized(false);
            }
            PlatformEvent ev{};
            ev.type = PlatformEventType::AppResumed;
            ev.timestampNs = ts;
            queuedEvents_.push_back(ev);
            break;
        }
        case APP_CMD_LOW_MEMORY: {
            PlatformEvent ev{};
            ev.type = PlatformEventType::LowMemory;
            ev.timestampNs = ts;
            queuedEvents_.push_back(ev);
            break;
        }
        case APP_CMD_DESTROY: {
            if (window_ != nullptr) {
                window_->requestClose();
            }
            PlatformEvent ev{};
            ev.type = PlatformEventType::WindowCloseRequested;
            ev.timestampNs = ts;
            queuedEvents_.push_back(ev);
            break;
        }
        default:
            break;
        }
    }

    void emitGamepadAxis(std::uint64_t ts, GamepadAxis axis, float value) {
        PlatformEvent ev{};
        ev.type = PlatformEventType::GamepadAxisMoved;
        ev.timestampNs = ts;
        ev.data.gamepad.gamepadIndex = 0u;
        ev.data.gamepad.button = GamepadButton::A;
        ev.data.gamepad.axis = axis;
        ev.data.gamepad.value = value;
        queuedEvents_.push_back(ev);
    }

    int32_t onInputEvent(AInputEvent* event) {
        if (event == nullptr) {
            return 0;
        }
        const std::uint64_t ts = nowNanoseconds();
        const int32_t eventType = AInputEvent_getType(event);
        const int32_t source = AInputEvent_getSource(event);

        if (eventType == AINPUT_EVENT_TYPE_MOTION) {
            if ((source & AINPUT_SOURCE_JOYSTICK) == AINPUT_SOURCE_JOYSTICK ||
                (source & AINPUT_SOURCE_GAMEPAD) == AINPUT_SOURCE_GAMEPAD) {
                const float lx = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_X, 0);
                const float ly = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_Y, 0);
                const float rx = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_Z, 0);
                const float ry = AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_RZ, 0);
                const float lt = std::max(
                    AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_LTRIGGER, 0),
                    AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_BRAKE, 0));
                const float rt = std::max(
                    AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_RTRIGGER, 0),
                    AMotionEvent_getAxisValue(event, AMOTION_EVENT_AXIS_GAS, 0));
                emitGamepadAxis(ts, GamepadAxis::LeftX, std::fabs(lx) < 0.08f ? 0.0f : lx);
                emitGamepadAxis(ts, GamepadAxis::LeftY, std::fabs(ly) < 0.08f ? 0.0f : ly);
                emitGamepadAxis(ts, GamepadAxis::RightX, std::fabs(rx) < 0.08f ? 0.0f : rx);
                emitGamepadAxis(ts, GamepadAxis::RightY, std::fabs(ry) < 0.08f ? 0.0f : ry);
                emitGamepadAxis(ts, GamepadAxis::LeftTrigger, lt);
                emitGamepadAxis(ts, GamepadAxis::RightTrigger, rt);
                return 1;
            }

            const int32_t action = AMotionEvent_getAction(event);
            const int32_t actionMasked = action & AMOTION_EVENT_ACTION_MASK;
            const std::size_t pointerIndex = static_cast<std::size_t>(
                (action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >>
                AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
            const std::size_t pointerCount = AMotionEvent_getPointerCount(event);

            auto pushTouch = [&](PlatformEventType type, std::size_t idx) {
                if (idx >= pointerCount) {
                    return;
                }
                PlatformEvent ev{};
                ev.type = type;
                ev.timestampNs = ts;
                ev.data.touch.pointerId = AMotionEvent_getPointerId(event, idx);
                ev.data.touch.x = AMotionEvent_getX(event, idx);
                ev.data.touch.y = AMotionEvent_getY(event, idx);
                ev.data.touch.pressure = AMotionEvent_getPressure(event, idx);
                queuedEvents_.push_back(ev);
            };

            switch (actionMasked) {
            case AMOTION_EVENT_ACTION_DOWN:
                pushTouch(PlatformEventType::TouchDown, 0);
                return 1;
            case AMOTION_EVENT_ACTION_POINTER_DOWN:
                pushTouch(PlatformEventType::TouchDown, pointerIndex);
                return 1;
            case AMOTION_EVENT_ACTION_MOVE:
                for (std::size_t i = 0; i < pointerCount; ++i) {
                    pushTouch(PlatformEventType::TouchMoved, i);
                }
                return 1;
            case AMOTION_EVENT_ACTION_UP:
                pushTouch(PlatformEventType::TouchUp, 0);
                return 1;
            case AMOTION_EVENT_ACTION_POINTER_UP:
                pushTouch(PlatformEventType::TouchUp, pointerIndex);
                return 1;
            case AMOTION_EVENT_ACTION_CANCEL:
                for (std::size_t i = 0; i < pointerCount; ++i) {
                    pushTouch(PlatformEventType::TouchCancelled, i);
                }
                return 1;
            default:
                break;
            }
            return 0;
        }

        if (eventType == AINPUT_EVENT_TYPE_KEY) {
            const int32_t action = AKeyEvent_getAction(event);
            const int32_t keyCode = AKeyEvent_getKeyCode(event);
            if (keyCode == AKEYCODE_VOLUME_UP || keyCode == AKEYCODE_VOLUME_DOWN ||
                keyCode == AKEYCODE_VOLUME_MUTE) {
                return 0;
            }
            const bool isDown = (action == AKEY_EVENT_ACTION_DOWN);
            const bool isUp = (action == AKEY_EVENT_ACTION_UP);
            if (!isDown && !isUp) {
                return 0;
            }

            const GamepadButton gpBtn = translateAndroidGamepadButton(keyCode);
            if (gpBtn != GamepadButton::Count &&
                ((source & AINPUT_SOURCE_GAMEPAD) == AINPUT_SOURCE_GAMEPAD ||
                 keyCode >= AKEYCODE_BUTTON_A)) {
                PlatformEvent gev{};
                gev.type = isDown ? PlatformEventType::GamepadButtonDown
                                  : PlatformEventType::GamepadButtonUp;
                gev.timestampNs = ts;
                gev.data.gamepad.gamepadIndex = 0u;
                gev.data.gamepad.button = gpBtn;
                gev.data.gamepad.axis = GamepadAxis::LeftX;
                gev.data.gamepad.value = isDown ? 1.0f : 0.0f;
                queuedEvents_.push_back(gev);
                return 1;
            }

            const KeyCode mapped = translateAndroidKeyCode(keyCode);
            if (mapped != KeyCode::Unknown) {
                PlatformEvent kev{};
                kev.type = isDown ? PlatformEventType::KeyDown : PlatformEventType::KeyUp;
                kev.timestampNs = ts;
                kev.data.key.key = mapped;
                kev.data.key.nativeScancode = static_cast<std::uint32_t>(
                    std::max(0, AKeyEvent_getScanCode(event)));
                kev.data.key.modifiers = KeyModifiers::None;
                kev.data.key.repeat = (AKeyEvent_getRepeatCount(event) > 0);
                queuedEvents_.push_back(kev);
                return 1;
            }
        }
        return 0;
    }

    android_app* app_ = nullptr;
    AndroidWindow* window_ = nullptr;
    std::vector<PlatformEvent> queuedEvents_;
    void* prevUserData_ = nullptr;
    void (*prevOnAppCmd_)(android_app*, int32_t) = nullptr;
    int32_t (*prevOnInputEvent_)(android_app*, AInputEvent*) = nullptr;
};

} // namespace

Result<std::unique_ptr<IPlatform>> createNativePlatform() {
    android_app* app = Matrix::Android::getAndroidApp();
    if (app == nullptr) {
        return Result<std::unique_ptr<IPlatform>>::err(
            ErrorCode::InvalidState,
            "Android native platform requires Matrix::Android::setAndroidApp(app) / MATRIX_DEFINE_ANDROID_MAIN");
    }
    return Result<std::unique_ptr<IPlatform>>::ok(std::make_unique<AndroidPlatform>(app));
}

} // namespace Matrix

#endif // defined(__ANDROID__)
