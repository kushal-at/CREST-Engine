#include "test_harness.hpp"

#include "matrix/input/input_system.hpp"

MATRIX_TEST(keyboard_pressed_down_released_transitions) {
    Matrix::InputSystem input;
    input.beginFrame();

    Matrix::PlatformEvent down{};
    down.type = Matrix::PlatformEventType::KeyDown;
    down.data.key.key = Matrix::KeyCode::Space;
    input.processEvent(down);

    MATRIX_EXPECT_TRUE(input.isKeyPressed(Matrix::KeyCode::Space));
    MATRIX_EXPECT_TRUE(input.isKeyDown(Matrix::KeyCode::Space));
    MATRIX_EXPECT_TRUE(!input.isKeyReleased(Matrix::KeyCode::Space));

    input.beginFrame();
    MATRIX_EXPECT_TRUE(!input.isKeyPressed(Matrix::KeyCode::Space));
    MATRIX_EXPECT_TRUE(input.isKeyDown(Matrix::KeyCode::Space));

    Matrix::PlatformEvent up{};
    up.type = Matrix::PlatformEventType::KeyUp;
    up.data.key.key = Matrix::KeyCode::Space;
    input.processEvent(up);

    MATRIX_EXPECT_TRUE(!input.isKeyDown(Matrix::KeyCode::Space));
    MATRIX_EXPECT_TRUE(input.isKeyReleased(Matrix::KeyCode::Space));
}

MATRIX_TEST(mouse_delta_and_scroll_reset_per_frame) {
    Matrix::InputSystem input;
    input.beginFrame();

    Matrix::PlatformEvent move1{};
    move1.type = Matrix::PlatformEventType::MouseMoved;
    move1.data.mouseMove.x = 100.0f;
    move1.data.mouseMove.y = 200.0f;
    input.processEvent(move1);

    Matrix::PlatformEvent move2{};
    move2.type = Matrix::PlatformEventType::MouseMoved;
    move2.data.mouseMove.x = 125.0f;
    move2.data.mouseMove.y = 210.0f;
    input.processEvent(move2);

    MATRIX_EXPECT_EQ(input.mouseDeltaX(), 25.0f);
    MATRIX_EXPECT_EQ(input.mouseDeltaY(), 10.0f);

    input.beginFrame();
    MATRIX_EXPECT_EQ(input.mouseDeltaX(), 0.0f);
    MATRIX_EXPECT_EQ(input.mouseDeltaY(), 0.0f);
}

MATRIX_TEST(action_mapping_and_rebinding) {
    Matrix::InputSystem input;
    input.bindAction("Jump", Matrix::InputBinding::fromKey(Matrix::KeyCode::Space));
    input.beginFrame();

    Matrix::PlatformEvent down{};
    down.type = Matrix::PlatformEventType::KeyDown;
    down.data.key.key = Matrix::KeyCode::Space;
    input.processEvent(down);
    MATRIX_EXPECT_TRUE(input.isActionPressed("Jump"));

    input.rebindAction("Jump", Matrix::InputBinding::fromKey(Matrix::KeyCode::W));
    input.beginFrame();
    MATRIX_EXPECT_TRUE(!input.isActionDown("Jump"));

    down.data.key.key = Matrix::KeyCode::W;
    input.processEvent(down);
    MATRIX_EXPECT_TRUE(input.isActionPressed("Jump"));
}

MATRIX_TEST(multitouch_tracking_and_lifecycle_reset) {
    Matrix::InputSystem input;
    input.beginFrame();

    Matrix::PlatformEvent t1Down{};
    t1Down.type = Matrix::PlatformEventType::TouchDown;
    t1Down.data.touch = {0, 120.0f, 540.0f, 0.9f};
    input.processEvent(t1Down);

    Matrix::PlatformEvent t2Down{};
    t2Down.type = Matrix::PlatformEventType::TouchDown;
    t2Down.data.touch = {4, 1100.0f, 600.0f, 1.0f};
    input.processEvent(t2Down);

    MATRIX_EXPECT_TRUE(input.hasAnyTouchInput());
    MATRIX_EXPECT_EQ(input.activeTouchCount(), static_cast<std::size_t>(2));

    const auto* p1 = input.findTouch(0);
    const auto* p2 = input.findTouch(4);
    MATRIX_EXPECT_TRUE(p1 != nullptr && p1->pressedThisFrame && p1->active);
    MATRIX_EXPECT_TRUE(p2 != nullptr && p2->pressedThisFrame && p2->active);

    input.beginFrame();
    Matrix::PlatformEvent t1Move{};
    t1Move.type = Matrix::PlatformEventType::TouchMoved;
    t1Move.data.touch = {0, 145.0f, 535.0f, 0.95f};
    input.processEvent(t1Move);

    p1 = input.findTouch(0);
    MATRIX_EXPECT_TRUE(p1 != nullptr && !p1->pressedThisFrame && p1->active);
    MATRIX_EXPECT_EQ(p1->deltaX, 25.0f);
    MATRIX_EXPECT_EQ(p1->deltaY, -5.0f);

    Matrix::PlatformEvent t2Up{};
    t2Up.type = Matrix::PlatformEventType::TouchUp;
    t2Up.data.touch = {4, 1100.0f, 600.0f, 0.0f};
    input.processEvent(t2Up);
    MATRIX_EXPECT_EQ(input.activeTouchCount(), static_cast<std::size_t>(1));

    p2 = input.findTouch(4);
    MATRIX_EXPECT_TRUE(p2 != nullptr && !p2->active && p2->releasedThisFrame);

    input.beginFrame();
    MATRIX_EXPECT_TRUE(input.findTouch(4) == nullptr);

    Matrix::PlatformEvent pauseEv{};
    pauseEv.type = Matrix::PlatformEventType::AppSuspended;
    input.processEvent(pauseEv);
    MATRIX_EXPECT_EQ(input.activeTouchCount(), static_cast<std::size_t>(0));
}

MATRIX_TEST(gamepad_buttons_axes_and_action_binding) {
    Matrix::InputSystem input;
    input.bindAction("Throttle", Matrix::InputBinding::fromGamepad(Matrix::GamepadButton::A));
    input.beginFrame();

    Matrix::PlatformEvent btnDown{};
    btnDown.type = Matrix::PlatformEventType::GamepadButtonDown;
    btnDown.data.gamepad.button = Matrix::GamepadButton::A;
    input.processEvent(btnDown);

    Matrix::PlatformEvent axisEv{};
    axisEv.type = Matrix::PlatformEventType::GamepadAxisMoved;
    axisEv.data.gamepad.axis = Matrix::GamepadAxis::LeftX;
    axisEv.data.gamepad.value = -0.65f;
    input.processEvent(axisEv);

    MATRIX_EXPECT_TRUE(input.hasGamepadInput());
    MATRIX_EXPECT_TRUE(input.isGamepadButtonPressed(Matrix::GamepadButton::A));
    MATRIX_EXPECT_TRUE(input.isActionPressed("Throttle"));
    MATRIX_EXPECT_TRUE(input.gamepadAxis(Matrix::GamepadAxis::LeftX) < -0.6f);

    input.beginFrame();
    MATRIX_EXPECT_TRUE(!input.isGamepadButtonPressed(Matrix::GamepadButton::A));
    MATRIX_EXPECT_TRUE(input.isActionDown("Throttle"));
}

int main() {
    return MatrixTest::runAll("matrix_unit_input");
}
