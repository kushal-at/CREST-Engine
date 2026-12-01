#include "matrix/ui/ui.hpp"

#include <algorithm>

namespace Matrix::UI {

namespace {

RectF resolveAnchoredRect(Anchor anchor, RectF local, float vpW, float vpH) noexcept {
    const float halfW = vpW * 0.5f;
    const float halfH = vpH * 0.5f;
    // Renderer2D default centered camera has top-left at (-halfW, -halfH)
    switch (anchor) {
    case Anchor::TopLeft:
        return {-halfW + local.x, -halfH + local.y, local.width, local.height};
    case Anchor::TopCenter:
        return {local.x - local.width * 0.5f, -halfH + local.y, local.width, local.height};
    case Anchor::Center:
        return {local.x - local.width * 0.5f, local.y - local.height * 0.5f, local.width, local.height};
    case Anchor::BottomCenter:
        return {local.x - local.width * 0.5f, halfH - local.y - local.height, local.width, local.height};
    }
    return local;
}

bool containsPoint(const RectF& r, float px, float py) noexcept {
    return px >= r.x && px <= (r.x + r.width) && py >= r.y && py <= (r.y + r.height);
}

} // namespace

std::uint32_t UICanvas::addPanel(RectF rect, Anchor anchor) {
    UIWidget w;
    w.id = nextId_++;
    w.kind = WidgetKind::Panel;
    w.anchor = anchor;
    w.localRect = rect;
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

std::uint32_t UICanvas::addLabel(std::string text, Vec2 pos, float scale, Anchor anchor) {
    UIWidget w;
    w.id = nextId_++;
    w.kind = WidgetKind::Label;
    w.anchor = anchor;
    w.localRect = {pos.x, pos.y, scale, 16.0f};
    w.text = std::move(text);
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

std::uint32_t UICanvas::addButton(std::string text, RectF rect, std::function<void()> onClick, Anchor anchor) {
    UIWidget w;
    w.id = nextId_++;
    w.kind = WidgetKind::Button;
    w.anchor = anchor;
    w.localRect = rect;
    w.text = std::move(text);
    w.focusable = true;
    w.onClick = std::move(onClick);
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

std::uint32_t UICanvas::addCheckbox(std::string text, Vec2 pos, bool initial,
                                    std::function<void(bool)> onChanged, Anchor anchor) {
    UIWidget w;
    w.id = nextId_++;
    w.kind = WidgetKind::Checkbox;
    w.anchor = anchor;
    w.localRect = {pos.x, pos.y, 24.0f, 24.0f};
    w.text = std::move(text);
    w.checked = initial;
    w.focusable = true;
    w.onCheckedChanged = std::move(onChanged);
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

std::uint32_t UICanvas::addSlider(RectF rect, float initialValue,
                                  std::function<void(float)> onChanged, Anchor anchor) {
    UIWidget w;
    w.id = nextId_++;
    w.kind = WidgetKind::Slider;
    w.anchor = anchor;
    w.localRect = rect;
    w.value = std::clamp(initialValue, 0.0f, 1.0f);
    w.focusable = true;
    w.onValueChanged = std::move(onChanged);
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

std::uint32_t UICanvas::addProgressBar(RectF rect, float initialValue, Anchor anchor) {
    UIWidget w;
    w.id = nextId_++;
    w.kind = WidgetKind::ProgressBar;
    w.anchor = anchor;
    w.localRect = rect;
    w.value = std::clamp(initialValue, 0.0f, 1.0f);
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

UIWidget* UICanvas::findWidget(std::uint32_t id) noexcept {
    for (auto& w : widgets_) {
        if (w.id == id) {
            return &w;
        }
    }
    return nullptr;
}

void UICanvas::layout(std::uint32_t viewportWidth, std::uint32_t viewportHeight) {
    const float vpW = static_cast<float>(std::max(1u, viewportWidth));
    const float vpH = static_cast<float>(std::max(1u, viewportHeight));
    for (auto& w : widgets_) {
        w.resolvedRect = resolveAnchoredRect(w.anchor, w.localRect, vpW, vpH);
    }
}

void UICanvas::processInput(const InputSystem& input,
                            std::uint32_t viewportWidth,
                            std::uint32_t viewportHeight) {
    layout(viewportWidth, viewportHeight);
    const float mx = input.mouseX() - static_cast<float>(viewportWidth) * 0.5f;
    const float my = input.mouseY() - static_cast<float>(viewportHeight) * 0.5f;

    // Tab focus cycling
    if (input.isKeyPressed(KeyCode::Tab)) {
        std::vector<std::uint32_t> focusIds;
        for (const auto& w : widgets_) {
            if (w.visible && w.focusable) {
                focusIds.push_back(w.id);
            }
        }
        if (!focusIds.empty()) {
            auto it = std::find(focusIds.begin(), focusIds.end(), focusedId_);
            if (it == focusIds.end() || std::next(it) == focusIds.end()) {
                focusedId_ = focusIds.front();
            } else {
                focusedId_ = *std::next(it);
            }
        }
    }

    for (auto& w : widgets_) {
        if (!w.visible) {
            continue;
        }
        w.hovered = containsPoint(w.resolvedRect, mx, my);
        const bool activateByMouse = w.hovered && input.isMouseButtonPressed(MouseButton::Left);
        const bool activateByKey = (focusedId_ == w.id) && input.isKeyPressed(KeyCode::Enter);

        if (w.kind == WidgetKind::Button && (activateByMouse || activateByKey)) {
            focusedId_ = w.id;
            if (w.onClick) {
                w.onClick();
            }
        } else if (w.kind == WidgetKind::Checkbox && (activateByMouse || activateByKey)) {
            focusedId_ = w.id;
            w.checked = !w.checked;
            if (w.onCheckedChanged) {
                w.onCheckedChanged(w.checked);
            }
        } else if (w.kind == WidgetKind::Slider && w.hovered &&
                   input.isMouseButtonDown(MouseButton::Left)) {
            focusedId_ = w.id;
            const float next = std::clamp((mx - w.resolvedRect.x) / std::max(1.0f, w.resolvedRect.width),
                                          0.0f, 1.0f);
            if (std::abs(next - w.value) > 1e-4f) {
                w.value = next;
                if (w.onValueChanged) {
                    w.onValueChanged(w.value);
                }
            }
        }
    }
}

void UICanvas::render(Renderer2D& renderer,
                      std::uint32_t viewportWidth,
                      std::uint32_t viewportHeight) {
    layout(viewportWidth, viewportHeight);
    for (const auto& w : widgets_) {
        if (!w.visible) {
            continue;
        }
        const RectF r = w.resolvedRect;
        const Vec2 center{r.x + r.width * 0.5f, r.y + r.height * 0.5f};

        switch (w.kind) {
        case WidgetKind::Panel:
            renderer.drawQuad(center, {r.width, r.height}, theme.panelBg, 0.0f, 20);
            renderer.drawRectOutline(r, 1.5f, theme.borderColor, 21);
            break;
        case WidgetKind::Label:
            renderer.drawText(w.text, {r.x, r.y}, std::max(1.0f, w.localRect.width), theme.textColor, 22);
            break;
        case WidgetKind::Button: {
            const Color bg = w.hovered ? theme.buttonHover : theme.buttonBg;
            renderer.drawQuad(center, {r.width, r.height}, bg, 0.0f, 20);
            const Color border = (focusedId_ == w.id) ? theme.accent : theme.borderColor;
            renderer.drawRectOutline(r, 2.0f, border, 21);
            renderer.drawText(w.text, {r.x + 10.0f, r.y + r.height * 0.3f}, 2.0f, theme.textColor, 22);
            break;
        }
        case WidgetKind::Checkbox: {
            renderer.drawQuad(center, {r.width, r.height}, theme.buttonBg, 0.0f, 20);
            renderer.drawRectOutline(r, 1.5f, theme.borderColor, 21);
            if (w.checked) {
                renderer.drawQuad(center, {r.width * 0.55f, r.height * 0.55f}, theme.accent, 0.0f, 22);
            }
            renderer.drawText(w.text, {r.x + r.width + 8.0f, r.y + 4.0f}, 2.0f, theme.textColor, 22);
            break;
        }
        case WidgetKind::Slider:
        case WidgetKind::ProgressBar: {
            renderer.drawQuad(center, {r.width, r.height}, theme.panelBg, 0.0f, 20);
            const float fillW = r.width * std::clamp(w.value, 0.0f, 1.0f);
            if (fillW > 1.0f) {
                renderer.drawQuad({r.x + fillW * 0.5f, center.y}, {fillW, r.height},
                                  theme.accent, 0.0f, 21);
            }
            renderer.drawRectOutline(r, 1.5f, theme.borderColor, 22);
            break;
        }
        }
        if (debugBounds) {
            renderer.drawRectOutline(r, 1.0f, Color::amber(), 25);
        }
    }
}

} // namespace Matrix::UI
