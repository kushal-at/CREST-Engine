#pragma once

#include "matrix/input/input_system.hpp"
#include "matrix/renderer2d/math2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Matrix::UI {

enum class WidgetKind : std::uint8_t {
    Panel = 0,
    Label,
    Button,
    Checkbox,
    Slider,
    ProgressBar
};

enum class Anchor : std::uint8_t {
    TopLeft = 0,
    TopCenter,
    Center,
    BottomCenter
};

struct UITheme {
    Color panelBg = Color::fromRgba8(24, 30, 42, 230);
    Color buttonBg = Color::fromRgba8(44, 62, 92, 255);
    Color buttonHover = Color::fromRgba8(62, 92, 138, 255);
    Color accent = Color::cyan();
    Color textColor = Color::white();
    Color borderColor = Color::fromRgba8(90, 120, 165, 255);
};

struct UIWidget {
    std::uint32_t id = 0;
    WidgetKind kind = WidgetKind::Panel;
    Anchor anchor = Anchor::TopLeft;
    RectF localRect{0.0f, 0.0f, 160.0f, 36.0f};
    RectF resolvedRect{};
    std::string text;
    bool visible = true;
    bool focusable = false;
    bool hovered = false;
    bool checked = false;
    float value = 0.0f; // [0..1] for Slider / ProgressBar
    std::function<void()> onClick;
    std::function<void(float)> onValueChanged;
    std::function<void(bool)> onCheckedChanged;
};

/// Runtime in-game UI canvas independent of the editor UI.
class UICanvas {
public:
    UITheme theme{};
    bool debugBounds = false;

    std::uint32_t addPanel(RectF rect, Anchor anchor = Anchor::TopLeft);
    std::uint32_t addLabel(std::string text, Vec2 pos, float scale = 2.0f, Anchor anchor = Anchor::TopLeft);
    std::uint32_t addButton(std::string text, RectF rect, std::function<void()> onClick,
                            Anchor anchor = Anchor::TopLeft);
    std::uint32_t addCheckbox(std::string text, Vec2 pos, bool initial,
                              std::function<void(bool)> onChanged, Anchor anchor = Anchor::TopLeft);
    std::uint32_t addSlider(RectF rect, float initialValue, std::function<void(float)> onChanged,
                            Anchor anchor = Anchor::TopLeft);
    std::uint32_t addProgressBar(RectF rect, float initialValue, Anchor anchor = Anchor::TopLeft);

    UIWidget* findWidget(std::uint32_t id) noexcept;
    [[nodiscard]] std::uint32_t focusedId() const noexcept { return focusedId_; }

    void layout(std::uint32_t viewportWidth, std::uint32_t viewportHeight);
    void processInput(const InputSystem& input, std::uint32_t viewportWidth, std::uint32_t viewportHeight);
    void render(Renderer2D& renderer, std::uint32_t viewportWidth, std::uint32_t viewportHeight);

private:
    std::vector<UIWidget> widgets_;
    std::uint32_t nextId_ = 1;
    std::uint32_t focusedId_ = 0;
};

} // namespace Matrix::UI
