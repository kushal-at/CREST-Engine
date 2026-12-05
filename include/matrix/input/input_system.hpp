#pragma once

#include "matrix/input/input_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Matrix {

enum class BindingKind : std::uint8_t {
    Key = 0,
    MouseButton = 1,
    GamepadButton = 2
};

struct InputBinding {
    BindingKind kind = BindingKind::Key;
    std::uint16_t code = 0;

    static InputBinding fromKey(KeyCode key) noexcept {
        return InputBinding{BindingKind::Key, static_cast<std::uint16_t>(key)};
    }
    static InputBinding fromMouse(MouseButton button) noexcept {
        return InputBinding{BindingKind::MouseButton, static_cast<std::uint16_t>(button)};
    }
    static InputBinding fromGamepad(GamepadButton button) noexcept {
        return InputBinding{BindingKind::GamepadButton, static_cast<std::uint16_t>(button)};
    }
};

/// Tracks per-frame keyboard/mouse/touch/gamepad state and supports rebindable named actions.
class InputSystem {
public:
    static constexpr std::size_t kKeyCount = static_cast<std::size_t>(KeyCode::Count);
    static constexpr std::size_t kMouseButtonCount = static_cast<std::size_t>(MouseButton::Count);
    static constexpr std::size_t kGamepadButtonCount = static_cast<std::size_t>(GamepadButton::Count);
    static constexpr std::size_t kGamepadAxisCount = static_cast<std::size_t>(GamepadAxis::Count);
    static constexpr std::size_t kMaxTouchPoints = 10;

    InputSystem() noexcept;

    void reset() noexcept;

    /// Transitions current frame states into previous frame states and clears per-frame deltas.
    void beginFrame() noexcept;

    /// Applies an incoming platform input event to current frame state.
    void processEvent(const PlatformEvent& event) noexcept;

    [[nodiscard]] bool isKeyDown(KeyCode key) const noexcept;
    [[nodiscard]] bool isKeyPressed(KeyCode key) const noexcept;
    [[nodiscard]] bool isKeyReleased(KeyCode key) const noexcept;

    [[nodiscard]] bool isMouseButtonDown(MouseButton button) const noexcept;
    [[nodiscard]] bool isMouseButtonPressed(MouseButton button) const noexcept;
    [[nodiscard]] bool isMouseButtonReleased(MouseButton button) const noexcept;

    [[nodiscard]] float mouseX() const noexcept { return mouseX_; }
    [[nodiscard]] float mouseY() const noexcept { return mouseY_; }
    [[nodiscard]] float mouseDeltaX() const noexcept { return mouseDeltaX_; }
    [[nodiscard]] float mouseDeltaY() const noexcept { return mouseDeltaY_; }
    [[nodiscard]] float scrollDeltaX() const noexcept { return scrollDeltaX_; }
    [[nodiscard]] float scrollDeltaY() const noexcept { return scrollDeltaY_; }

    [[nodiscard]] const std::array<TouchPoint, kMaxTouchPoints>& touches() const noexcept {
        return touches_;
    }
    [[nodiscard]] std::size_t activeTouchCount() const noexcept;
    [[nodiscard]] const TouchPoint* findTouch(std::int32_t pointerId) const noexcept;
    [[nodiscard]] bool hasAnyTouchInput() const noexcept { return seenTouchInput_; }

    [[nodiscard]] bool isGamepadButtonDown(GamepadButton button) const noexcept;
    [[nodiscard]] bool isGamepadButtonPressed(GamepadButton button) const noexcept;
    [[nodiscard]] bool isGamepadButtonReleased(GamepadButton button) const noexcept;
    [[nodiscard]] float gamepadAxis(GamepadAxis axis) const noexcept;
    [[nodiscard]] bool hasGamepadInput() const noexcept { return seenGamepadInput_; }

    [[nodiscard]] const std::vector<std::uint32_t>& textInputCodepoints() const noexcept {
        return textCodepoints_;
    }
    [[nodiscard]] std::uint64_t totalEventsProcessed() const noexcept {
        return totalEventsProcessed_;
    }

    // Named action mapping & runtime rebinding
    void bindAction(std::string actionName, InputBinding binding);
    void rebindAction(std::string_view actionName, InputBinding newBinding);
    void clearAction(std::string_view actionName);

    [[nodiscard]] bool isActionDown(std::string_view actionName) const noexcept;
    [[nodiscard]] bool isActionPressed(std::string_view actionName) const noexcept;
    [[nodiscard]] bool isActionReleased(std::string_view actionName) const noexcept;

private:
    std::array<bool, kKeyCount> keysCurrent_{};
    std::array<bool, kKeyCount> keysPrevious_{};
    std::array<bool, kMouseButtonCount> mouseCurrent_{};
    std::array<bool, kMouseButtonCount> mousePrevious_{};
    std::array<bool, kGamepadButtonCount> gamepadCurrent_{};
    std::array<bool, kGamepadButtonCount> gamepadPrevious_{};
    std::array<float, kGamepadAxisCount> gamepadAxes_{};
    std::array<TouchPoint, kMaxTouchPoints> touches_{};

    float mouseX_ = 0.0f;
    float mouseY_ = 0.0f;
    float mouseDeltaX_ = 0.0f;
    float mouseDeltaY_ = 0.0f;
    float scrollDeltaX_ = 0.0f;
    float scrollDeltaY_ = 0.0f;
    bool hasMousePosition_ = false;
    bool seenTouchInput_ = false;
    bool seenGamepadInput_ = false;
    std::uint64_t totalEventsProcessed_ = 0;

    std::unordered_map<std::string, std::vector<InputBinding>> actionBindings_;
    std::vector<std::uint32_t> textCodepoints_;
};

} // namespace Matrix
