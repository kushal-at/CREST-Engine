#pragma once

#include <cstdint>
#include <string>

namespace Matrix {

enum class KeyCode : std::uint16_t {
    Unknown = 0,

    // Letters
    A, B, C, D, E, F, G, H, I, J, K, L, M,
    N, O, P, Q, R, S, T, U, V, W, X, Y, Z,

    // Digits
    Num0, Num1, Num2, Num3, Num4, Num5, Num6, Num7, Num8, Num9,

    // Function keys
    F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,

    // Navigation & editing
    Escape,
    Enter,
    Tab,
    Backspace,
    Space,
    Insert,
    Delete,
    Home,
    End,
    PageUp,
    PageDown,
    Left,
    Right,
    Up,
    Down,

    // Modifiers
    LeftShift,
    RightShift,
    LeftControl,
    RightControl,
    LeftAlt,
    RightAlt,
    LeftSuper,
    RightSuper,

    Count
};

enum class MouseButton : std::uint8_t {
    Left = 0,
    Right = 1,
    Middle = 2,
    Button4 = 3,
    Button5 = 4,
    Count
};

enum class KeyModifiers : std::uint8_t {
    None = 0,
    Shift = 1 << 0,
    Control = 1 << 1,
    Alt = 1 << 2,
    Super = 1 << 3
};

[[nodiscard]] constexpr KeyModifiers operator|(KeyModifiers a, KeyModifiers b) noexcept {
    return static_cast<KeyModifiers>(static_cast<std::uint8_t>(a) |
                                     static_cast<std::uint8_t>(b));
}

[[nodiscard]] constexpr bool hasModifier(KeyModifiers flags, KeyModifiers test) noexcept {
    return (static_cast<std::uint8_t>(flags) & static_cast<std::uint8_t>(test)) != 0;
}

enum class GamepadButton : std::uint8_t {
    A = 0,
    B,
    X,
    Y,
    LeftBumper,
    RightBumper,
    Back,
    Start,
    Guide,
    LeftThumb,
    RightThumb,
    DPadUp,
    DPadRight,
    DPadDown,
    DPadLeft,
    Count
};

enum class GamepadAxis : std::uint8_t {
    LeftX = 0,
    LeftY,
    RightX,
    RightY,
    LeftTrigger,
    RightTrigger,
    Count
};

struct TouchPoint {
    std::int32_t id = -1;
    float x = 0.0f;
    float y = 0.0f;
    float deltaX = 0.0f;
    float deltaY = 0.0f;
    float pressure = 0.0f;
    bool active = false;
    bool pressedThisFrame = false;
    bool releasedThisFrame = false;
};

enum class PlatformEventType : std::uint8_t {
    None = 0,
    WindowCloseRequested,
    WindowResized,
    WindowFocusChanged,
    WindowDpiChanged,
    KeyDown,
    KeyUp,
    TextInput,
    MouseMoved,
    MouseButtonDown,
    MouseButtonUp,
    MouseScrolled,
    TouchDown,
    TouchMoved,
    TouchUp,
    TouchCancelled,
    GamepadButtonDown,
    GamepadButtonUp,
    GamepadAxisMoved,
    AppSuspended,
    AppResumed,
    SurfaceCreated,
    SurfaceDestroyed,
    LowMemory
};

struct PlatformEvent {
    PlatformEventType type = PlatformEventType::None;
    std::uint64_t timestampNs = 0;

    union {
        struct {
            std::uint32_t width;
            std::uint32_t height;
        } resize;

        struct {
            bool focused;
        } focus;

        struct {
            float scale;
        } dpi;

        struct {
            KeyCode key;
            std::uint32_t nativeScancode;
            KeyModifiers modifiers;
            bool repeat;
        } key;

        struct {
            std::uint32_t codepoint;
        } text;

        struct {
            float x;
            float y;
        } mouseMove;

        struct {
            MouseButton button;
            float x;
            float y;
        } mouseButton;

        struct {
            float deltaX;
            float deltaY;
        } mouseScroll;

        struct {
            std::int32_t pointerId;
            float x;
            float y;
            float pressure;
        } touch;

        struct {
            std::uint8_t gamepadIndex;
            GamepadButton button;
            GamepadAxis axis;
            float value;
        } gamepad;

        struct {
            void* nativeWindow;
            std::uint32_t width;
            std::uint32_t height;
        } surface;
    } data{};
};

[[nodiscard]] const char* keyCodeName(KeyCode key) noexcept;
[[nodiscard]] const char* mouseButtonName(MouseButton button) noexcept;
[[nodiscard]] const char* gamepadButtonName(GamepadButton button) noexcept;
[[nodiscard]] const char* gamepadAxisName(GamepadAxis axis) noexcept;

} // namespace Matrix
