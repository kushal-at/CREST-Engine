#include "matrix/input/input_system.hpp"

#include <algorithm>

namespace Matrix {

InputSystem::InputSystem() noexcept {
    reset();
}

void InputSystem::reset() noexcept {
    keysCurrent_.fill(false);
    keysPrevious_.fill(false);
    mouseCurrent_.fill(false);
    mousePrevious_.fill(false);
    mouseX_ = 0.0f;
    mouseY_ = 0.0f;
    mouseDeltaX_ = 0.0f;
    mouseDeltaY_ = 0.0f;
    scrollDeltaX_ = 0.0f;
    scrollDeltaY_ = 0.0f;
    hasMousePosition_ = false;
    totalEventsProcessed_ = 0;
    textCodepoints_.clear();
}

void InputSystem::beginFrame() noexcept {
    keysPrevious_ = keysCurrent_;
    mousePrevious_ = mouseCurrent_;
    mouseDeltaX_ = 0.0f;
    mouseDeltaY_ = 0.0f;
    scrollDeltaX_ = 0.0f;
    scrollDeltaY_ = 0.0f;
    textCodepoints_.clear();
}

void InputSystem::processEvent(const PlatformEvent& event) noexcept {
    ++totalEventsProcessed_;

    switch (event.type) {
    case PlatformEventType::KeyDown: {
        const auto idx = static_cast<std::size_t>(event.data.key.key);
        if (idx < kKeyCount) {
            keysCurrent_[idx] = true;
        }
        break;
    }
    case PlatformEventType::KeyUp: {
        const auto idx = static_cast<std::size_t>(event.data.key.key);
        if (idx < kKeyCount) {
            keysCurrent_[idx] = false;
        }
        break;
    }
    case PlatformEventType::MouseMoved: {
        const float x = event.data.mouseMove.x;
        const float y = event.data.mouseMove.y;
        if (hasMousePosition_) {
            mouseDeltaX_ += (x - mouseX_);
            mouseDeltaY_ += (y - mouseY_);
        }
        mouseX_ = x;
        mouseY_ = y;
        hasMousePosition_ = true;
        break;
    }
    case PlatformEventType::MouseButtonDown: {
        const auto idx = static_cast<std::size_t>(event.data.mouseButton.button);
        if (idx < kMouseButtonCount) {
            mouseCurrent_[idx] = true;
        }
        mouseX_ = event.data.mouseButton.x;
        mouseY_ = event.data.mouseButton.y;
        hasMousePosition_ = true;
        break;
    }
    case PlatformEventType::MouseButtonUp: {
        const auto idx = static_cast<std::size_t>(event.data.mouseButton.button);
        if (idx < kMouseButtonCount) {
            mouseCurrent_[idx] = false;
        }
        mouseX_ = event.data.mouseButton.x;
        mouseY_ = event.data.mouseButton.y;
        hasMousePosition_ = true;
        break;
    }
    case PlatformEventType::MouseScrolled: {
        scrollDeltaX_ += event.data.mouseScroll.deltaX;
        scrollDeltaY_ += event.data.mouseScroll.deltaY;
        break;
    }
    case PlatformEventType::TextInput: {
        if (event.data.text.codepoint >= 32u) {
            textCodepoints_.push_back(event.data.text.codepoint);
        }
        break;
    }
    case PlatformEventType::WindowFocusChanged: {
        if (!event.data.focus.focused) {
            keysCurrent_.fill(false);
            mouseCurrent_.fill(false);
        }
        break;
    }
    default:
        break;
    }
}

bool InputSystem::isKeyDown(KeyCode key) const noexcept {
    const auto idx = static_cast<std::size_t>(key);
    return idx < kKeyCount ? keysCurrent_[idx] : false;
}

bool InputSystem::isKeyPressed(KeyCode key) const noexcept {
    const auto idx = static_cast<std::size_t>(key);
    return idx < kKeyCount ? (keysCurrent_[idx] && !keysPrevious_[idx]) : false;
}

bool InputSystem::isKeyReleased(KeyCode key) const noexcept {
    const auto idx = static_cast<std::size_t>(key);
    return idx < kKeyCount ? (!keysCurrent_[idx] && keysPrevious_[idx]) : false;
}

bool InputSystem::isMouseButtonDown(MouseButton button) const noexcept {
    const auto idx = static_cast<std::size_t>(button);
    return idx < kMouseButtonCount ? mouseCurrent_[idx] : false;
}

bool InputSystem::isMouseButtonPressed(MouseButton button) const noexcept {
    const auto idx = static_cast<std::size_t>(button);
    return idx < kMouseButtonCount ? (mouseCurrent_[idx] && !mousePrevious_[idx]) : false;
}

bool InputSystem::isMouseButtonReleased(MouseButton button) const noexcept {
    const auto idx = static_cast<std::size_t>(button);
    return idx < kMouseButtonCount ? (!mouseCurrent_[idx] && mousePrevious_[idx]) : false;
}

void InputSystem::bindAction(std::string actionName, InputBinding binding) {
    actionBindings_[std::move(actionName)].push_back(binding);
}

void InputSystem::rebindAction(std::string_view actionName, InputBinding newBinding) {
    auto& list = actionBindings_[std::string(actionName)];
    list.clear();
    list.push_back(newBinding);
}

void InputSystem::clearAction(std::string_view actionName) {
    actionBindings_.erase(std::string(actionName));
}

bool InputSystem::isActionDown(std::string_view actionName) const noexcept {
    const auto it = actionBindings_.find(std::string(actionName));
    if (it == actionBindings_.end()) {
        return false;
    }
    for (const auto& b : it->second) {
        if (b.kind == BindingKind::Key && isKeyDown(static_cast<KeyCode>(b.code))) {
            return true;
        }
        if (b.kind == BindingKind::MouseButton &&
            isMouseButtonDown(static_cast<MouseButton>(b.code))) {
            return true;
        }
    }
    return false;
}

bool InputSystem::isActionPressed(std::string_view actionName) const noexcept {
    const auto it = actionBindings_.find(std::string(actionName));
    if (it == actionBindings_.end()) {
        return false;
    }
    for (const auto& b : it->second) {
        if (b.kind == BindingKind::Key && isKeyPressed(static_cast<KeyCode>(b.code))) {
            return true;
        }
        if (b.kind == BindingKind::MouseButton &&
            isMouseButtonPressed(static_cast<MouseButton>(b.code))) {
            return true;
        }
    }
    return false;
}

bool InputSystem::isActionReleased(std::string_view actionName) const noexcept {
    const auto it = actionBindings_.find(std::string(actionName));
    if (it == actionBindings_.end()) {
        return false;
    }
    for (const auto& b : it->second) {
        if (b.kind == BindingKind::Key && isKeyReleased(static_cast<KeyCode>(b.code))) {
            return true;
        }
        if (b.kind == BindingKind::MouseButton &&
            isMouseButtonReleased(static_cast<MouseButton>(b.code))) {
            return true;
        }
    }
    return false;
}

} // namespace Matrix
