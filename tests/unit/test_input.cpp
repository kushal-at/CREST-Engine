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

int main() {
    return MatrixTest::runAll("matrix_unit_input");
}
