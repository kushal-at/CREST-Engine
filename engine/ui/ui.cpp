#include "matrix/ui/ui.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace Matrix::UI {

namespace {

RectF resolveAnchoredInBounds(Anchor anchor, RectF local, RectF bounds) noexcept {
    const float left = bounds.x;
    const float top = bounds.y;
    const float right = bounds.x + bounds.width;
    const float bottom = bounds.y + bounds.height;
    const float cx = bounds.x + bounds.width * 0.5f;
    const float cy = bounds.y + bounds.height * 0.5f;

    switch (anchor) {
    case Anchor::TopLeft:
        return {left + local.x, top + local.y, local.width, local.height};
    case Anchor::TopCenter:
        return {cx + local.x - local.width * 0.5f, top + local.y, local.width, local.height};
    case Anchor::TopRight:
        return {right - local.x - local.width, top + local.y, local.width, local.height};
    case Anchor::MiddleLeft:
        return {left + local.x, cy + local.y - local.height * 0.5f, local.width, local.height};
    case Anchor::Center:
        return {cx + local.x - local.width * 0.5f, cy + local.y - local.height * 0.5f, local.width, local.height};
    case Anchor::MiddleRight:
        return {right - local.x - local.width, cy + local.y - local.height * 0.5f, local.width, local.height};
    case Anchor::BottomLeft:
        return {left + local.x, bottom - local.y - local.height, local.width, local.height};
    case Anchor::BottomCenter:
        return {cx + local.x - local.width * 0.5f, bottom - local.y - local.height, local.width, local.height};
    case Anchor::BottomRight:
        return {right - local.x - local.width, bottom - local.y - local.height, local.width, local.height};
    case Anchor::Stretch:
        return {left + local.x,
                top + local.y,
                std::max(0.0f, bounds.width - local.x * 2.0f),
                std::max(0.0f, bounds.height - local.y * 2.0f)};
    }
    return local;
}

RectF viewportBounds(float vpW, float vpH, CoordinateSpace space) noexcept {
    if (space == CoordinateSpace::ScreenTopLeft) {
        return {0.0f, 0.0f, vpW, vpH};
    }
    return {-vpW * 0.5f, -vpH * 0.5f, vpW, vpH};
}

RectF insetRect(RectF r, UIEdgeInsets pad) noexcept {
    return {
        r.x + pad.left,
        r.y + pad.top,
        std::max(0.0f, r.width - pad.left - pad.right),
        std::max(0.0f, r.height - pad.top - pad.bottom)};
}

FontHAlign toFontH(HAlign h) noexcept {
    switch (h) {
    case HAlign::Left: return FontHAlign::Left;
    case HAlign::Center: return FontHAlign::Center;
    case HAlign::Right: return FontHAlign::Right;
    }
    return FontHAlign::Left;
}

FontVAlign toFontV(VAlign v) noexcept {
    switch (v) {
    case VAlign::Top: return FontVAlign::Top;
    case VAlign::Center: return FontVAlign::Center;
    case VAlign::Bottom: return FontVAlign::Bottom;
    }
    return FontVAlign::Center;
}

CornerRadii makeThemeRadii(const UITheme& th, float radius, bool isCard) noexcept {
    if (th.chamferedStyle) {
        const float cut = isCard ? th.chamferSize : std::min(th.chamferSize * 0.7f, radius + 2.0f);
        return {0.0f, 0.0f, cut, 0.0f};
    }
    return CornerRadii::all(radius);
}

void drawTopHighlight(Renderer2D& renderer, RectF r, Color tint, std::int16_t layer) {
    if (r.width < 12.0f || tint.a <= 0.005f) return;
    renderer.drawQuad({r.x + r.width * 0.5f, r.y + 1.0f}, {r.width - 8.0f, 1.0f}, tint, 0.0f, layer);
}

bool mapAssetIcon(UIIcon icon, UIAssetIcon& out) noexcept {
    switch (icon) {
    case UIIcon::Crosshair: out = UIAssetIcon::Crosshair; return true;
    case UIIcon::Settings:  out = UIAssetIcon::Gear; return true;
    case UIIcon::Shield:    out = UIAssetIcon::Shield; return true;
    case UIIcon::Play:      out = UIAssetIcon::Play; return true;
    case UIIcon::Volume:    out = UIAssetIcon::Speaker; return true;
    case UIIcon::Mute:      out = UIAssetIcon::Mute; return true;
    case UIIcon::Lock:      out = UIAssetIcon::Lock; return true;
    case UIIcon::Trophy:    out = UIAssetIcon::Trophy; return true;
    case UIIcon::Star:      out = UIAssetIcon::Star; return true;
    case UIIcon::Check:     out = UIAssetIcon::Check; return true;
    case UIIcon::Warning:   out = UIAssetIcon::Warning; return true;
    case UIIcon::Search:    out = UIAssetIcon::Search; return true;
    case UIIcon::User:      out = UIAssetIcon::User; return true;
    case UIIcon::Sword:     out = UIAssetIcon::Sword; return true;
    case UIIcon::Rifle:     out = UIAssetIcon::Rifle; return true;
    case UIIcon::Heart:     out = UIAssetIcon::Heart; return true;
    case UIIcon::Bolt:      out = UIAssetIcon::Bolt; return true;
    case UIIcon::Compass:   out = UIAssetIcon::Compass; return true;
    case UIIcon::Layers:    out = UIAssetIcon::Layers; return true;
    case UIIcon::Close:     out = UIAssetIcon::Close; return true;
    default: return false;
    }
}

} // namespace

// ============================================================================
// UITheme Presets
// ============================================================================

UITheme UITheme::obsidianTactical() noexcept {
    UITheme t;
    t.windowBg = Color::fromRgba8(10, 14, 20, 246);
    t.panelBg = Color::fromRgba8(24, 37, 46, 250);
    t.panelBgBottom = Color::fromRgba8(17, 26, 33, 250);
    t.panelHeaderBg = Color::fromRgba8(24, 32, 44, 246);
    t.surfaceElevated = Color::fromRgba8(28, 36, 49, 246);
    t.surfaceWell = Color::fromRgba8(9, 12, 18, 240);

    t.buttonBg = Color::fromRgba8(32, 40, 54, 244);
    t.buttonHover = Color::fromRgba8(45, 56, 74, 252);
    t.buttonPressed = Color::fromRgba8(23, 29, 40, 255);

    t.accent = Color::fromRgba8(255, 196, 107, 255);
    t.accentSecondary = Color::fromRgba8(112, 198, 255, 255);
    t.accentText = Color::fromRgba8(17, 26, 33, 255);

    t.textColor = Color::fromRgba8(237, 243, 243, 255);
    t.mutedTextColor = Color::fromRgba8(161, 178, 186, 255);
    t.borderColor = Color::fromRgba8(236, 232, 225, 28);
    t.borderSubtle = Color::fromRgba8(236, 232, 225, 16);
    t.focusBorder = Color::fromRgba8(255, 70, 85, 225);
    t.shadowColor = Color::fromRgba8(0, 0, 0, 145);

    t.successColor = Color::fromRgba8(154, 218, 191, 255);
    t.warningColor = Color::fromRgba8(245, 180, 65, 255);
    t.dangerColor = Color::fromRgba8(255, 133, 139, 255);

    t.cornerRadius = 4.0f;
    t.cardRadius = 6.0f;
    t.borderThickness = 1.0f;
    t.shadowBlur = 16.0f;
    t.chamferedStyle = true;
    t.chamferSize = 11.0f;
    return t;
}

UITheme UITheme::modernSlate() noexcept {
    UITheme t = obsidianTactical();
    t.windowBg = Color::fromRgba8(13, 17, 24, 248);
    t.panelBg = Color::fromRgba8(22, 28, 39, 240);
    t.panelBgBottom = Color::fromRgba8(17, 22, 31, 245);
    t.panelHeaderBg = Color::fromRgba8(28, 36, 50, 248);
    t.surfaceElevated = Color::fromRgba8(33, 42, 58, 248);
    t.surfaceWell = Color::fromRgba8(11, 14, 20, 242);

    t.buttonBg = Color::fromRgba8(36, 45, 62, 248);
    t.buttonHover = Color::fromRgba8(48, 60, 82, 255);
    t.buttonPressed = Color::fromRgba8(26, 33, 46, 255);

    t.accent = Color::fromRgba8(59, 130, 246, 255);
    t.accentSecondary = Color::fromRgba8(56, 189, 248, 255);
    t.focusBorder = Color::fromRgba8(96, 165, 250, 230);
    t.textColor = Color::fromRgba8(241, 245, 249, 255);
    t.mutedTextColor = Color::fromRgba8(148, 163, 184, 255);
    t.borderColor = Color::fromRgba8(255, 255, 255, 24);
    t.borderSubtle = Color::fromRgba8(255, 255, 255, 14);
    t.shadowColor = Color::fromRgba8(0, 0, 0, 140);

    t.cornerRadius = 7.0f;
    t.cardRadius = 10.0f;
    t.shadowBlur = 20.0f;
    t.chamferedStyle = false;
    t.chamferSize = 0.0f;
    return t;
}

UITheme UITheme::editorialBrass() noexcept {
    UITheme t = obsidianTactical();
    t.windowBg = Color::fromRgba8(14, 12, 11, 248);
    t.panelBg = Color::fromRgba8(24, 20, 18, 242);
    t.panelBgBottom = Color::fromRgba8(17, 14, 12, 246);
    t.panelHeaderBg = Color::fromRgba8(32, 27, 23, 248);
    t.surfaceElevated = Color::fromRgba8(38, 32, 27, 248);
    t.surfaceWell = Color::fromRgba8(12, 10, 9, 242);

    t.buttonBg = Color::fromRgba8(41, 35, 29, 248);
    t.buttonHover = Color::fromRgba8(56, 47, 38, 255);
    t.buttonPressed = Color::fromRgba8(29, 24, 20, 255);

    t.accent = Color::fromRgba8(204, 161, 88, 255);
    t.accentSecondary = Color::fromRgba8(168, 196, 160, 255);
    t.accentText = Color::fromRgba8(20, 16, 12, 255);
    t.textColor = Color::fromRgba8(237, 228, 212, 255);
    t.mutedTextColor = Color::fromRgba8(165, 152, 134, 255);
    t.borderColor = Color::fromRgba8(204, 161, 88, 72);
    t.borderSubtle = Color::fromRgba8(204, 161, 88, 32);
    t.focusBorder = Color::fromRgba8(224, 182, 108, 235);

    t.cornerRadius = 3.0f;
    t.cardRadius = 4.0f;
    t.shadowBlur = 18.0f;
    t.chamferedStyle = false;
    t.chamferSize = 0.0f;
    return t;
}

UITheme UITheme::cleanLight() noexcept {
    UITheme t = modernSlate();
    t.windowBg = Color::fromRgba8(241, 244, 249, 255);
    t.panelBg = Color::fromRgba8(255, 255, 255, 250);
    t.panelBgBottom = Color::fromRgba8(248, 250, 252, 252);
    t.panelHeaderBg = Color::fromRgba8(244, 247, 251, 255);
    t.surfaceElevated = Color::fromRgba8(255, 255, 255, 255);
    t.surfaceWell = Color::fromRgba8(229, 234, 242, 255);

    t.buttonBg = Color::fromRgba8(234, 239, 247, 255);
    t.buttonHover = Color::fromRgba8(221, 229, 241, 255);
    t.buttonPressed = Color::fromRgba8(206, 216, 232, 255);

    t.accent = Color::fromRgba8(37, 99, 235, 255);
    t.accentSecondary = Color::fromRgba8(14, 165, 233, 255);
    t.accentText = Color::fromRgba8(255, 255, 255, 255);
    t.textColor = Color::fromRgba8(15, 23, 42, 255);
    t.mutedTextColor = Color::fromRgba8(100, 116, 139, 255);
    t.borderColor = Color::fromRgba8(15, 23, 42, 32);
    t.borderSubtle = Color::fromRgba8(15, 23, 42, 18);
    t.focusBorder = Color::fromRgba8(37, 99, 235, 220);
    t.shadowColor = Color::fromRgba8(15, 23, 42, 34);

    t.cornerRadius = 7.0f;
    t.cardRadius = 10.0f;
    t.shadowBlur = 16.0f;
    t.chamferedStyle = false;
    return t;
}

UITheme UITheme::fromPreset(UIStylePreset preset) noexcept {
    switch (preset) {
    case UIStylePreset::ObsidianTactical: return obsidianTactical();
    case UIStylePreset::ModernSlate: return modernSlate();
    case UIStylePreset::EditorialBrass: return editorialBrass();
    case UIStylePreset::CleanLight: return cleanLight();
    }
    return obsidianTactical();
}

// ============================================================================
// Vector Icons
// ============================================================================

void drawVectorIcon(Renderer2D& renderer,
                    UIIcon icon,
                    Vec2 c,
                    float size,
                    Color color,
                    std::int16_t layer) {
    if (icon == UIIcon::None || size <= 1.0f || color.a <= 0.005f) return;
    const float r = size * 0.38f;
    const float stroke = std::max(1.4f, size * 0.11f);

    switch (icon) {
    case UIIcon::Check: {
        renderer.drawLine({c.x - r * 0.85f, c.y + r * 0.05f}, {c.x - r * 0.2f, c.y + r * 0.72f}, stroke, color, layer);
        renderer.drawLine({c.x - r * 0.2f, c.y + r * 0.72f}, {c.x + r * 0.9f, c.y - r * 0.65f}, stroke, color, layer);
        break;
    }
    case UIIcon::ChevronDown: {
        renderer.drawLine({c.x - r * 0.85f, c.y - r * 0.3f}, {c.x, c.y + r * 0.55f}, stroke, color, layer);
        renderer.drawLine({c.x, c.y + r * 0.55f}, {c.x + r * 0.85f, c.y - r * 0.3f}, stroke, color, layer);
        break;
    }
    case UIIcon::ChevronUp: {
        renderer.drawLine({c.x - r * 0.85f, c.y + r * 0.3f}, {c.x, c.y - r * 0.55f}, stroke, color, layer);
        renderer.drawLine({c.x, c.y - r * 0.55f}, {c.x + r * 0.85f, c.y + r * 0.3f}, stroke, color, layer);
        break;
    }
    case UIIcon::ChevronRight: {
        renderer.drawLine({c.x - r * 0.35f, c.y - r * 0.8f}, {c.x + r * 0.5f, c.y}, stroke, color, layer);
        renderer.drawLine({c.x + r * 0.5f, c.y}, {c.x - r * 0.35f, c.y + r * 0.8f}, stroke, color, layer);
        break;
    }
    case UIIcon::ChevronLeft: {
        renderer.drawLine({c.x + r * 0.35f, c.y - r * 0.8f}, {c.x - r * 0.5f, c.y}, stroke, color, layer);
        renderer.drawLine({c.x - r * 0.5f, c.y}, {c.x + r * 0.35f, c.y + r * 0.8f}, stroke, color, layer);
        break;
    }
    case UIIcon::Close: {
        renderer.drawLine({c.x - r * 0.75f, c.y - r * 0.75f}, {c.x + r * 0.75f, c.y + r * 0.75f}, stroke, color, layer);
        renderer.drawLine({c.x + r * 0.75f, c.y - r * 0.75f}, {c.x - r * 0.75f, c.y + r * 0.75f}, stroke, color, layer);
        break;
    }
    case UIIcon::Play: {
        const Vec2 tri[4] = {
            {c.x - r * 0.55f, c.y - r * 0.82f},
            {c.x + r * 0.88f, c.y},
            {c.x + r * 0.88f, c.y},
            {c.x - r * 0.55f, c.y + r * 0.82f},
        };
        const Color cols[4] = {color, color, color, color};
        renderer.drawPolygonQuad(tri, cols, layer);
        break;
    }
    case UIIcon::Crosshair: {
        SdfRingDesc rd;
        rd.center = c;
        rd.radius = r * 0.85f;
        rd.thickness = stroke * 0.85f;
        rd.fillColor = color;
        rd.trackColor = Color::transparent();
        rd.layer = layer;
        renderer.drawSdfRing(rd);
        renderer.drawLine({c.x - r * 1.15f, c.y}, {c.x - r * 0.45f, c.y}, stroke * 0.85f, color, layer);
        renderer.drawLine({c.x + r * 0.45f, c.y}, {c.x + r * 1.15f, c.y}, stroke * 0.85f, color, layer);
        renderer.drawLine({c.x, c.y - r * 1.15f}, {c.x, c.y - r * 0.45f}, stroke * 0.85f, color, layer);
        renderer.drawLine({c.x, c.y + r * 0.45f}, {c.x, c.y + r * 1.15f}, stroke * 0.85f, color, layer);
        break;
    }
    case UIIcon::Settings: {
        SdfRingDesc rd;
        rd.center = c;
        rd.radius = r * 0.82f;
        rd.thickness = stroke * 1.15f;
        rd.fillColor = color;
        rd.trackColor = Color::transparent();
        rd.layer = layer;
        renderer.drawSdfRing(rd);
        for (int i = 0; i < 4; ++i) {
            const float a = static_cast<float>(i) * 0.78539816f;
            const Vec2 dir{std::cos(a), std::sin(a)};
            renderer.drawLine(c - dir * (r * 1.08f), c + dir * (r * 1.08f), stroke * 0.9f, color, layer);
        }
        break;
    }
    case UIIcon::Shield: {
        const Vec2 top[4] = {
            {c.x - r * 0.78f, c.y - r * 0.78f},
            {c.x + r * 0.78f, c.y - r * 0.78f},
            {c.x + r * 0.65f, c.y + r * 0.25f},
            {c.x - r * 0.65f, c.y + r * 0.25f},
        };
        const Vec2 tip[4] = {
            {c.x - r * 0.65f, c.y + r * 0.24f},
            {c.x + r * 0.65f, c.y + r * 0.24f},
            {c.x, c.y + r * 0.98f},
            {c.x, c.y + r * 0.98f},
        };
        const Color cols[4] = {color, color, color, color};
        renderer.drawPolygonQuad(top, cols, layer);
        renderer.drawPolygonQuad(tip, cols, layer);
        break;
    }
    case UIIcon::Volume:
    case UIIcon::Mute: {
        const Vec2 cone[4] = {
            {c.x - r * 0.75f, c.y - r * 0.32f},
            {c.x - r * 0.1f,  c.y - r * 0.78f},
            {c.x - r * 0.1f,  c.y + r * 0.78f},
            {c.x - r * 0.75f, c.y + r * 0.32f},
        };
        const Color cols[4] = {color, color, color, color};
        renderer.drawPolygonQuad(cone, cols, layer);
        if (icon == UIIcon::Volume) {
            SdfRingDesc arc;
            arc.center = {c.x - r * 0.1f, c.y};
            arc.radius = r * 0.85f;
            arc.thickness = stroke * 0.85f;
            arc.startAngleRad = -0.78f;
            arc.endAngleRad = 0.78f;
            arc.fillColor = color;
            arc.trackColor = Color::transparent();
            arc.layer = layer;
            renderer.drawSdfRing(arc);
        } else {
            renderer.drawLine({c.x + r * 0.15f, c.y - r * 0.45f}, {c.x + r * 0.9f, c.y + r * 0.45f}, stroke, color, layer);
            renderer.drawLine({c.x + r * 0.9f, c.y - r * 0.45f}, {c.x + r * 0.15f, c.y + r * 0.45f}, stroke, color, layer);
        }
        break;
    }
    case UIIcon::Lock: {
        SdfRingDesc shackle;
        shackle.center = {c.x, c.y - r * 0.25f};
        shackle.radius = r * 0.55f;
        shackle.thickness = stroke * 0.85f;
        shackle.startAngleRad = -3.14159f;
        shackle.endAngleRad = 0.0f;
        shackle.fillColor = color;
        shackle.trackColor = Color::transparent();
        shackle.layer = layer;
        renderer.drawSdfRing(shackle);
        SdfBoxDesc body;
        body.rect = {c.x - r * 0.65f, c.y - r * 0.18f, r * 1.3f, r * 1.05f};
        body.radii = CornerRadii::all(2.0f);
        body.fillTop = color;
        body.fillBottom = color;
        body.layer = layer;
        renderer.drawSdfBox(body);
        break;
    }
    case UIIcon::Search: {
        SdfRingDesc lens;
        lens.center = {c.x - r * 0.18f, c.y - r * 0.18f};
        lens.radius = r * 0.62f;
        lens.thickness = stroke * 0.9f;
        lens.fillColor = color;
        lens.trackColor = Color::transparent();
        lens.layer = layer;
        renderer.drawSdfRing(lens);
        renderer.drawLine({c.x + r * 0.26f, c.y + r * 0.26f}, {c.x + r * 0.9f, c.y + r * 0.9f}, stroke, color, layer);
        break;
    }
    case UIIcon::Refresh: {
        SdfRingDesc arc;
        arc.center = c;
        arc.radius = r * 0.78f;
        arc.thickness = stroke * 0.9f;
        arc.startAngleRad = -2.2f;
        arc.endAngleRad = 2.6f;
        arc.fillColor = color;
        arc.trackColor = Color::transparent();
        arc.layer = layer;
        renderer.drawSdfRing(arc);
        renderer.drawLine({c.x + r * 0.35f, c.y - r * 0.92f}, {c.x + r * 0.82f, c.y - r * 0.45f}, stroke, color, layer);
        break;
    }
    case UIIcon::Star: {
        const Vec2 dia[4] = {
            {c.x, c.y - r * 0.95f},
            {c.x + r * 0.95f, c.y},
            {c.x, c.y + r * 0.95f},
            {c.x - r * 0.95f, c.y},
        };
        const Color cols[4] = {color, color, color, color};
        renderer.drawPolygonQuad(dia, cols, layer);
        break;
    }
    case UIIcon::Warning: {
        const Vec2 tri[4] = {
            {c.x, c.y - r * 0.88f},
            {c.x, c.y - r * 0.88f},
            {c.x + r * 0.9f, c.y + r * 0.78f},
            {c.x - r * 0.9f, c.y + r * 0.78f},
        };
        const Color cols[4] = {color, color, color, color};
        renderer.drawPolygonQuad(tri, cols, layer);
        break;
    }
    case UIIcon::User: {
        SdfBoxDesc head;
        head.rect = {c.x - r * 0.38f, c.y - r * 0.85f, r * 0.76f, r * 0.76f};
        head.radii = CornerRadii::all(r * 0.38f);
        head.fillTop = color;
        head.fillBottom = color;
        head.layer = layer;
        renderer.drawSdfBox(head);
        SdfBoxDesc shoulders;
        shoulders.rect = {c.x - r * 0.78f, c.y + r * 0.05f, r * 1.56f, r * 0.78f};
        shoulders.radii = CornerRadii::top(r * 0.55f);
        shoulders.fillTop = color;
        shoulders.fillBottom = color;
        shoulders.layer = layer;
        renderer.drawSdfBox(shoulders);
        break;
    }
    case UIIcon::Trophy: {
        SdfBoxDesc cup;
        cup.rect = {c.x - r * 0.65f, c.y - r * 0.8f, r * 1.3f, r * 0.92f};
        cup.radii = CornerRadii::bottom(r * 0.5f);
        cup.fillTop = color;
        cup.fillBottom = color;
        cup.layer = layer;
        renderer.drawSdfBox(cup);
        renderer.drawLine({c.x, c.y + r * 0.1f}, {c.x, c.y + r * 0.75f}, stroke, color, layer);
        renderer.drawLine({c.x - r * 0.55f, c.y + r * 0.78f}, {c.x + r * 0.55f, c.y + r * 0.78f}, stroke, color, layer);
        break;
    }
    default:
        break;
    }
}

// ============================================================================
// UICanvas (Retained Mode upgraded to SDF + TrueType Fonts)
// ============================================================================

void UICanvas::clear() noexcept {
    widgets_.clear();
    nextId_ = 1;
    focusedId_ = 0;
    activeSliderId_ = 0;
}

void UICanvas::ensureFonts(Renderer2D& renderer) {
    if (!fonts_.isBoundTo(renderer)) {
        (void)fonts_.initializeDefaults(renderer);
    }
}

std::uint32_t UICanvas::addPanel(RectF rect, Anchor anchor, std::uint32_t parentId) {
    UIWidget w;
    w.id = nextId_++;
    w.parentId = parentId;
    w.kind = WidgetKind::Panel;
    w.anchor = anchor;
    w.localRect = rect;
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

std::uint32_t UICanvas::addVStack(RectF rect,
                                  float spacing,
                                  UIEdgeInsets padding,
                                  Anchor anchor,
                                  std::uint32_t parentId) {
    UIWidget w;
    w.id = nextId_++;
    w.parentId = parentId;
    w.kind = WidgetKind::VStack;
    w.anchor = anchor;
    w.localRect = rect;
    w.spacing = spacing;
    w.padding = padding;
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

std::uint32_t UICanvas::addHStack(RectF rect,
                                  float spacing,
                                  UIEdgeInsets padding,
                                  Anchor anchor,
                                  std::uint32_t parentId) {
    UIWidget w;
    w.id = nextId_++;
    w.parentId = parentId;
    w.kind = WidgetKind::HStack;
    w.anchor = anchor;
    w.localRect = rect;
    w.spacing = spacing;
    w.padding = padding;
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

std::uint32_t UICanvas::addLabel(std::string text, Vec2 pos, float scale, Anchor anchor, std::uint32_t parentId) {
    UIWidget w;
    w.id = nextId_++;
    w.parentId = parentId;
    w.kind = WidgetKind::Label;
    w.anchor = anchor;
    w.fontScale = std::max(0.6f, scale);
    const float approxW = static_cast<float>(text.size()) * 9.5f * w.fontScale;
    w.localRect = {pos.x, pos.y, std::max(40.0f, approxW), std::max(20.0f, 18.0f * w.fontScale)};
    w.text = std::move(text);
    w.hAlign = HAlign::Left;
    w.vAlign = VAlign::Center;
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

std::uint32_t UICanvas::addButton(std::string text,
                                  RectF rect,
                                  std::function<void()> onClick,
                                  Anchor anchor,
                                  std::uint32_t parentId) {
    UIWidget w;
    w.id = nextId_++;
    w.parentId = parentId;
    w.kind = WidgetKind::Button;
    w.anchor = anchor;
    w.localRect = rect;
    w.text = std::move(text);
    w.focusable = true;
    w.onClick = std::move(onClick);
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

std::uint32_t UICanvas::addCheckbox(std::string text,
                                    Vec2 pos,
                                    bool initial,
                                    std::function<void(bool)> onChanged,
                                    Anchor anchor,
                                    std::uint32_t parentId) {
    UIWidget w;
    w.id = nextId_++;
    w.parentId = parentId;
    w.kind = WidgetKind::Checkbox;
    w.anchor = anchor;
    w.localRect = {pos.x, pos.y, 22.0f, 22.0f};
    w.text = std::move(text);
    w.checked = initial;
    w.focusable = true;
    w.onCheckedChanged = std::move(onChanged);
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

std::uint32_t UICanvas::addSlider(RectF rect,
                                  float initialValue,
                                  std::function<void(float)> onChanged,
                                  Anchor anchor,
                                  std::uint32_t parentId) {
    UIWidget w;
    w.id = nextId_++;
    w.parentId = parentId;
    w.kind = WidgetKind::Slider;
    w.anchor = anchor;
    w.localRect = rect;
    w.value = std::clamp(initialValue, 0.0f, 1.0f);
    w.focusable = true;
    w.onValueChanged = std::move(onChanged);
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

std::uint32_t UICanvas::addProgressBar(RectF rect,
                                       float initialValue,
                                       Anchor anchor,
                                       std::uint32_t parentId) {
    UIWidget w;
    w.id = nextId_++;
    w.parentId = parentId;
    w.kind = WidgetKind::ProgressBar;
    w.anchor = anchor;
    w.localRect = rect;
    w.value = std::clamp(initialValue, 0.0f, 1.0f);
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

std::uint32_t UICanvas::addDivider(float thickness, Anchor anchor, std::uint32_t parentId) {
    UIWidget w;
    w.id = nextId_++;
    w.parentId = parentId;
    w.kind = WidgetKind::Divider;
    w.anchor = anchor;
    w.localRect = {0.0f, 0.0f, 0.0f, std::max(1.0f, thickness)};
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

std::uint32_t UICanvas::addBadge(std::string text,
                                 Vec2 pos,
                                 float scale,
                                 Anchor anchor,
                                 std::uint32_t parentId) {
    UIWidget w;
    w.id = nextId_++;
    w.parentId = parentId;
    w.kind = WidgetKind::Badge;
    w.anchor = anchor;
    w.fontScale = std::max(0.6f, scale);
    w.padding = UIEdgeInsets::symmetric(12.0f, 5.0f);
    const float approxW = static_cast<float>(text.size()) * 7.8f * w.fontScale;
    w.localRect = {pos.x, pos.y, approxW + w.padding.left + w.padding.right, 16.0f * w.fontScale + w.padding.top + w.padding.bottom};
    w.text = std::move(text);
    widgets_.push_back(std::move(w));
    return widgets_.back().id;
}

UIWidget* UICanvas::findWidget(std::uint32_t id) noexcept {
    for (auto& w : widgets_) {
        if (w.id == id) return &w;
    }
    return nullptr;
}

const UIWidget* UICanvas::findWidget(std::uint32_t id) const noexcept {
    for (const auto& w : widgets_) {
        if (w.id == id) return &w;
    }
    return nullptr;
}

void UICanvas::layout(std::uint32_t viewportWidth, std::uint32_t viewportHeight) {
    const float vpW = static_cast<float>(std::max(1u, viewportWidth));
    const float vpH = static_cast<float>(std::max(1u, viewportHeight));
    const RectF rootBounds = viewportBounds(vpW, vpH, space_);
    std::vector<float> stackCursor(widgets_.size(), 0.0f);

    for (std::size_t i = 0; i < widgets_.size(); ++i) {
        auto& w = widgets_[i];
        if (w.parentId == 0) {
            w.resolvedRect = resolveAnchoredInBounds(w.anchor, w.localRect, rootBounds);
            continue;
        }

        std::size_t parentIdx = std::numeric_limits<std::size_t>::max();
        for (std::size_t j = 0; j < i; ++j) {
            if (widgets_[j].id == w.parentId) {
                parentIdx = j;
                break;
            }
        }
        if (parentIdx == std::numeric_limits<std::size_t>::max()) {
            if (const UIWidget* parent = findWidget(w.parentId)) {
                w.resolvedRect = resolveAnchoredInBounds(w.anchor, w.localRect, insetRect(parent->resolvedRect, parent->padding));
            } else {
                w.resolvedRect = resolveAnchoredInBounds(w.anchor, w.localRect, rootBounds);
            }
            continue;
        }

        const UIWidget& parent = widgets_[parentIdx];
        const RectF inner = insetRect(parent.resolvedRect, parent.padding);

        if (parent.kind == WidgetKind::VStack) {
            const float curY = inner.y + stackCursor[parentIdx];
            const float width = (w.localRect.width > 0.0f) ? w.localRect.width : inner.width;
            const float height = std::max(1.0f, w.localRect.height);
            w.resolvedRect = {inner.x + w.localRect.x, curY + w.localRect.y, width, height};
            if (w.visible) stackCursor[parentIdx] += height + parent.spacing;
        } else if (parent.kind == WidgetKind::HStack) {
            const float curX = inner.x + stackCursor[parentIdx];
            const float width = std::max(1.0f, w.localRect.width);
            const float height = (w.localRect.height > 0.0f) ? w.localRect.height : inner.height;
            w.resolvedRect = {curX + w.localRect.x, inner.y + w.localRect.y, width, height};
            if (w.visible) stackCursor[parentIdx] += width + parent.spacing;
        } else {
            w.resolvedRect = resolveAnchoredInBounds(w.anchor, w.localRect, inner);
        }
    }
}

void UICanvas::processInput(const InputSystem& input,
                            std::uint32_t viewportWidth,
                            std::uint32_t viewportHeight) {
    layout(viewportWidth, viewportHeight);
    const float vpW = static_cast<float>(std::max(1u, viewportWidth));
    const float vpH = static_cast<float>(std::max(1u, viewportHeight));
    const float mx = (space_ == CoordinateSpace::ScreenTopLeft)
                         ? input.mouseX()
                         : (input.mouseX() - vpW * 0.5f);
    const float my = (space_ == CoordinateSpace::ScreenTopLeft)
                         ? input.mouseY()
                         : (input.mouseY() - vpH * 0.5f);

    if (!input.isMouseButtonDown(MouseButton::Left)) {
        activeSliderId_ = 0;
    }

    if (input.isKeyPressed(KeyCode::Tab)) {
        std::vector<std::uint32_t> focusIds;
        for (const auto& w : widgets_) {
            if (w.visible && w.focusable) focusIds.push_back(w.id);
        }
        if (!focusIds.empty()) {
            auto it = std::find(focusIds.begin(), focusIds.end(), focusedId_);
            focusedId_ = (it == focusIds.end() || std::next(it) == focusIds.end())
                             ? focusIds.front()
                             : *std::next(it);
        }
    }

    for (auto& w : widgets_) {
        if (!w.visible) {
            w.hovered = false;
            continue;
        }
        w.hovered = w.resolvedRect.contains(mx, my);
        const bool activateByMouse = w.hovered && input.isMouseButtonPressed(MouseButton::Left);
        const bool activateByKey = (focusedId_ == w.id) && input.isKeyPressed(KeyCode::Enter);

        if (w.kind == WidgetKind::Button && (activateByMouse || activateByKey)) {
            focusedId_ = w.id;
            if (w.onClick) w.onClick();
        } else if (w.kind == WidgetKind::Checkbox && (activateByMouse || activateByKey)) {
            focusedId_ = w.id;
            w.checked = !w.checked;
            if (w.onCheckedChanged) w.onCheckedChanged(w.checked);
        } else if (w.kind == WidgetKind::Slider) {
            if (activateByMouse) {
                activeSliderId_ = w.id;
                focusedId_ = w.id;
            }
            const bool dragging = (activeSliderId_ == w.id) && input.isMouseButtonDown(MouseButton::Left);
            if (dragging || (w.hovered && input.isMouseButtonDown(MouseButton::Left) && activeSliderId_ == 0)) {
                activeSliderId_ = w.id;
                focusedId_ = w.id;
                const float next = std::clamp((mx - w.resolvedRect.x) / std::max(1.0f, w.resolvedRect.width),
                                              0.0f, 1.0f);
                if (std::abs(next - w.value) > 1e-4f) {
                    w.value = next;
                    if (w.onValueChanged) w.onValueChanged(w.value);
                }
            }
        }
    }
}

void UICanvas::render(Renderer2D& renderer,
                      std::uint32_t viewportWidth,
                      std::uint32_t viewportHeight) {
    ensureFonts(renderer);
    layout(viewportWidth, viewportHeight);

    for (const auto& w : widgets_) {
        if (!w.visible) continue;
        const RectF r = w.resolvedRect;
        const Color bgTop = w.useCustomBg ? w.customBg : theme.panelBg;
        const Color bgBot = w.useCustomBg ? Color::lerp(w.customBg, Color::black(), 0.2f) : theme.panelBgBottom;
        const Color accentColor = w.useCustomAccent ? w.customAccent : theme.accent;
        const std::int16_t baseLayer = static_cast<std::int16_t>(20 + w.layerOffset);

        switch (w.kind) {
        case WidgetKind::VStack:
        case WidgetKind::HStack:
            break;

        case WidgetKind::Panel: {
            SdfBoxDesc box;
            box.rect = r;
            box.radii = makeThemeRadii(theme, theme.cardRadius, true);
            box.chamferCorners = theme.chamferedStyle;
            box.fillTop = bgTop;
            box.fillBottom = bgBot;
            box.borderColor = theme.borderColor;
            box.borderThickness = theme.borderThickness;
            box.shadowBlur = theme.shadowBlur;
            box.shadowColor = theme.shadowColor;
            box.layer = baseLayer;
            renderer.drawSdfBox(box);
            drawTopHighlight(renderer, r, Color::fromRgba8(255, 255, 255, 18), static_cast<std::int16_t>(baseLayer + 1));
            break;
        }

        case WidgetKind::Divider:
            renderer.drawQuad(r.center(), {r.width, std::max(1.0f, r.height)}, theme.borderSubtle, 0.0f, baseLayer);
            break;

        case WidgetKind::Label: {
            const float fScale = std::clamp(w.fontScale * 0.55f, 0.7f, 2.2f);
            const UIFont& fnt = (w.fontScale >= 1.8f) ? fonts_.heading : fonts_.body;
            fnt.drawAligned(renderer, w.text, r, toFontH(w.hAlign), toFontV(w.vAlign),
                            w.useCustomAccent ? accentColor : theme.textColor,
                            static_cast<std::int16_t>(baseLayer + 2), fScale, 0.0f, false, false);
            break;
        }

        case WidgetKind::Badge: {
            SdfBoxDesc bd;
            bd.rect = r;
            bd.radii = CornerRadii::all(r.height * 0.5f);
            bd.fillTop = accentColor.withAlpha(0.16f);
            bd.fillBottom = accentColor.withAlpha(0.10f);
            bd.borderColor = accentColor.withAlpha(0.42f);
            bd.borderThickness = 1.0f;
            bd.layer = baseLayer;
            renderer.drawSdfBox(bd);
            fonts_.caption.drawAligned(renderer, w.text, r, FontHAlign::Center, FontVAlign::Center,
                                       theme.textColor, static_cast<std::int16_t>(baseLayer + 2));
            break;
        }

        case WidgetKind::Button: {
            const bool isFocus = (focusedId_ == w.id);
            const Color fillTop = w.hovered
                                      ? Color::lerp(theme.buttonHover, accentColor, 0.14f)
                                      : (w.useCustomBg ? w.customBg : theme.buttonBg);
            const Color fillBot = Color::lerp(fillTop, Color::black(), 0.14f);
            SdfBoxDesc btn;
            btn.rect = r;
            btn.radii = makeThemeRadii(theme, theme.cornerRadius, false);
            btn.chamferCorners = theme.chamferedStyle;
            btn.fillTop = fillTop;
            btn.fillBottom = fillBot;
            btn.borderColor = (w.hovered || isFocus) ? accentColor : theme.borderColor;
            btn.borderThickness = (w.hovered || isFocus) ? 1.5f : theme.borderThickness;
            btn.shadowBlur = w.hovered ? 12.0f : 6.0f;
            btn.shadowColor = theme.shadowColor.withAlpha(w.hovered ? 0.55f : 0.35f);
            btn.layer = baseLayer;
            renderer.drawSdfBox(btn);

            if (w.hovered || isFocus) {
                renderer.drawQuad({r.x + 2.5f, r.y + r.height * 0.5f},
                                  {3.0f, std::max(8.0f, r.height - 12.0f)},
                                  accentColor, 0.0f, static_cast<std::int16_t>(baseLayer + 1));
            }
            const RectF textBox = insetRect(r, {14.0f, 2.0f, 14.0f, 2.0f});
            fonts_.body.drawAligned(renderer, w.text, textBox, toFontH(w.hAlign), FontVAlign::Center,
                                    theme.textColor, static_cast<std::int16_t>(baseLayer + 2), 1.0f, 0.0f, false, true);
            break;
        }

        case WidgetKind::Checkbox: {
            const bool isFocus = (focusedId_ == w.id);
            SdfBoxDesc cb;
            cb.rect = r;
            cb.radii = CornerRadii::all(4.0f);
            cb.fillTop = w.checked ? accentColor : theme.surfaceWell;
            cb.fillBottom = w.checked ? Color::lerp(accentColor, Color::black(), 0.15f) : theme.surfaceWell;
            cb.borderColor = (w.checked || w.hovered || isFocus) ? accentColor : theme.borderColor;
            cb.borderThickness = 1.25f;
            cb.layer = baseLayer;
            renderer.drawSdfBox(cb);

            if (w.checked) {
                drawVectorIcon(renderer, UIIcon::Check, r.center(), r.height * 0.72f,
                               theme.accentText, static_cast<std::int16_t>(baseLayer + 2));
            }
            const RectF lblRect{r.x + r.width + 10.0f, r.y - 2.0f, 360.0f, r.height + 4.0f};
            fonts_.body.drawAligned(renderer, w.text, lblRect, FontHAlign::Left, FontVAlign::Center,
                                    theme.textColor, static_cast<std::int16_t>(baseLayer + 2), 1.0f, 0.0f, false, false);
            break;
        }

        case WidgetKind::Slider:
        case WidgetKind::ProgressBar: {
            const float trackH = (w.kind == WidgetKind::Slider) ? std::min(8.0f, r.height) : r.height;
            const RectF tr{r.x, r.y + (r.height - trackH) * 0.5f, r.width, trackH};
            const float clamped = std::clamp(w.value, 0.0f, 1.0f);
            const float rad = std::min(trackH * 0.5f, 6.0f);

            SdfBoxDesc trackBox;
            trackBox.rect = tr;
            trackBox.radii = CornerRadii::all(rad);
            trackBox.fillTop = theme.surfaceWell;
            trackBox.fillBottom = theme.surfaceWell;
            trackBox.borderColor = theme.borderSubtle;
            trackBox.borderThickness = 1.0f;
            trackBox.layer = baseLayer;
            renderer.drawSdfBox(trackBox);

            const float fillW = tr.width * clamped;
            if (fillW > 2.0f) {
                SdfBoxDesc fillBox;
                fillBox.rect = {tr.x, tr.y, fillW, tr.height};
                fillBox.radii = CornerRadii::all(rad);
                fillBox.fillTop = Color::lerp(accentColor, Color::white(), 0.14f);
                fillBox.fillBottom = accentColor;
                fillBox.layer = static_cast<std::int16_t>(baseLayer + 1);
                renderer.drawSdfBox(fillBox);
            }

            if (w.kind == WidgetKind::Slider) {
                const float knobD = std::max(14.0f, trackH + 8.0f);
                const float kx = tr.x + fillW;
                SdfBoxDesc knob;
                knob.rect = {kx - knobD * 0.5f, r.center().y - knobD * 0.5f, knobD, knobD};
                knob.radii = CornerRadii::all(knobD * 0.5f);
                knob.fillTop = theme.textColor;
                knob.fillBottom = Color::lerp(theme.textColor, Color::black(), 0.1f);
                knob.borderColor = (w.hovered || activeSliderId_ == w.id) ? accentColor : theme.borderColor;
                knob.borderThickness = 2.0f;
                knob.shadowBlur = 6.0f;
                knob.shadowColor = Color::fromRgba8(0, 0, 0, 140);
                knob.layer = static_cast<std::int16_t>(baseLayer + 2);
                renderer.drawSdfBox(knob);
            }
            break;
        }
        }

        if (debugBounds) {
            renderer.drawRectOutline(r, 1.0f, Color::amber(), static_cast<std::int16_t>(baseLayer + 5));
        }
    }
}

// ============================================================================
// ImmediateUI
// ============================================================================

Vec2 ImmediateUI::measureText(std::string_view str, float scale) noexcept {
    return Renderer2D::measureText(str, scale);
}

RectF ImmediateUI::anchorRect(Anchor anchor,
                              RectF local,
                              float viewportWidth,
                              float viewportHeight,
                              CoordinateSpace space) noexcept {
    return resolveAnchoredInBounds(
        anchor, local, viewportBounds(std::max(1.0f, viewportWidth), std::max(1.0f, viewportHeight), space));
}

ImmediateUI::WidgetAnim& ImmediateUI::animFor(std::uint64_t id, float initialValueT) {
    auto [it, inserted] = anims_.try_emplace(id);
    if (inserted) {
        it->second.valueT = initialValueT;
    }
    return it->second;
}

void ImmediateUI::ensureFonts(Renderer2D& renderer) {
    if (!fonts_.isBoundTo(renderer)) {
        fontsReady_ = fonts_.initializeDefaults(renderer).isOk();
    }
}

void ImmediateUI::ensureAssets(Renderer2D& renderer) {
    if (!assets_.isBoundTo(renderer)) {
        (void)assets_.initialize(renderer);
    }
}

void ImmediateUI::drawIcon(Renderer2D& renderer,
                           UIIcon icon,
                           Vec2 center,
                           float size,
                           Color color,
                           std::int16_t layer,
                           bool dropShadow) {
    if (icon == UIIcon::None || size <= 1.0f) return;
    ensureAssets(renderer);
    UIAssetIcon aIcon{};
    if (assets_.isValid() && mapAssetIcon(icon, aIcon)) {
        assets_.drawIcon(renderer, aIcon, center, size, color, layer, dropShadow);
    } else {
        drawVectorIcon(renderer, icon, center, size, color, layer);
    }
}

void ImmediateUI::fadeScrim(Renderer2D& renderer,
                            RectF rect,
                            Color startColor,
                            Color endColor,
                            bool horizontal,
                            std::int16_t layer) const {
    if (horizontal) {
        renderer.drawQuadGradient(rect, startColor, endColor, endColor, startColor, layer);
    } else {
        renderer.drawQuadGradient(rect, startColor, startColor, endColor, endColor, layer);
    }
}

void ImmediateUI::skinnedPanel(Renderer2D& renderer,
                               RectF rect,
                               bool sculpted,
                               std::optional<Color> tint,
                               bool withPattern,
                               std::int16_t layer) {
    ensureAssets(renderer);
    const Color c = tint.has_value() ? *tint : theme.panelBg.withAlpha(0.92f);
    if (assets_.isValid()) {
        if (sculpted) {
            assets_.drawSculptedFrame(renderer, rect, c, layer);
        } else {
            assets_.drawTacticalFrame(renderer, rect, c, layer);
        }
        if (withPattern && assets_.techPattern().isValid()) {
            SpriteDesc pat;
            pat.texture = assets_.techPattern();
            pat.position = rect.center();
            pat.size = {std::max(4.0f, rect.width - 8.0f), std::max(4.0f, rect.height - 8.0f)};
            pat.origin = {0.5f, 0.5f};
            pat.uv = {0.0f, 0.0f, rect.width / 64.0f, rect.height / 64.0f};
            pat.color = Color::fromRgba8(255, 255, 255, 90);
            pat.layer = static_cast<std::int16_t>(layer + 1);
            renderer.drawSprite(pat);
        }
    } else {
        panel(renderer, rect, c, theme.borderColor, theme.borderThickness, layer);
    }
}

const UIFont& ImmediateUI::fontForRole(FontRole role) const noexcept {
    switch (role) {
    case FontRole::Display: return fonts_.display;
    case FontRole::Heading: return fonts_.heading;
    case FontRole::Body:    return fonts_.body;
    case FontRole::Caption: return fonts_.caption;
    case FontRole::Mono:    return fonts_.mono;
    }
    return fonts_.body;
}

Vec2 ImmediateUI::measureFontText(FontRole role, std::string_view str, float scale) const noexcept {
    return fontForRole(role).measure(str, scale);
}

void ImmediateUI::drawFontText(Renderer2D& renderer,
                               FontRole role,
                               std::string_view str,
                               RectF rect,
                               Color color,
                               HAlign hAlign,
                               VAlign vAlign,
                               float scale,
                               std::int16_t layer,
                               bool dropShadow) const {
    const_cast<ImmediateUI*>(this)->ensureFonts(renderer);
    fontForRole(role).drawAligned(renderer, str, rect, toFontH(hAlign), toFontV(vAlign),
                                  color, layer, scale, 0.0f, dropShadow, false);
}

void ImmediateUI::beginFrame(const InputSystem& input,
                             std::uint32_t viewportWidth,
                             std::uint32_t viewportHeight,
                             CoordinateSpace space,
                             float dtSeconds) {
    vpW_ = static_cast<float>(std::max(1u, viewportWidth));
    vpH_ = static_cast<float>(std::max(1u, viewportHeight));
    dt_ = std::clamp(dtSeconds, 0.0005f, 0.1f);
    elapsed_ += dt_;
    space_ = space;
    mouseX_ = (space_ == CoordinateSpace::ScreenTopLeft)
                  ? input.mouseX()
                  : (input.mouseX() - vpW_ * 0.5f);
    mouseY_ = (space_ == CoordinateSpace::ScreenTopLeft)
                  ? input.mouseY()
                  : (input.mouseY() - vpH_ * 0.5f);

    scrollYDelta_ = input.scrollDeltaY();
    mouseDown_ = input.isMouseButtonDown(MouseButton::Left);
    mousePressed_ = input.isMouseButtonPressed(MouseButton::Left);
    mouseReleased_ = !mouseDown_;
    backspacePressed_ = input.isKeyPressed(KeyCode::Backspace);
    enterPressed_ = input.isKeyPressed(KeyCode::Enter);
    escapePressed_ = input.isKeyPressed(KeyCode::Escape);
    typedCodepoints_ = input.textInputCodepoints();

    hotId_ = 0;
    blockBaseInput_ = false;
    activePopupRect_ = {};
    pendingTooltip_.clear();
    modalActive_ = false;
    layoutStack_.clear();
    scrollStack_.clear();

    for (auto it = toasts_.begin(); it != toasts_.end();) {
        it->age += dt_;
        if (it->age >= it->duration) {
            it = toasts_.erase(it);
        } else {
            ++it;
        }
    }
}

void ImmediateUI::renderTooltip(Renderer2D& renderer) {
    if (pendingTooltip_.empty()) return;
    ensureFonts(renderer);
    const Vec2 sz = fonts_.caption.measure(pendingTooltip_);
    const float padX = 12.0f;
    const float padY = 7.0f;
    const float w = sz.x + padX * 2.0f;
    const float h = sz.y + padY * 2.0f;

    float tx = mouseX_ + 14.0f;
    float ty = mouseY_ + 18.0f;
    const RectF vb = viewportBounds(vpW_, vpH_, space_);
    if (tx + w > vb.right() - 8.0f) tx = vb.right() - w - 8.0f;
    if (ty + h > vb.bottom() - 8.0f) ty = mouseY_ - h - 10.0f;

    SdfBoxDesc box;
    box.rect = {tx, ty, w, h};
    box.radii = CornerRadii::all(5.0f);
    box.fillTop = theme.surfaceElevated;
    box.fillBottom = theme.panelBgBottom;
    box.borderColor = theme.borderColor;
    box.borderThickness = 1.0f;
    box.shadowBlur = 14.0f;
    box.shadowColor = theme.shadowColor;
    box.layer = 120;
    renderer.drawSdfBox(box);
    fonts_.caption.drawAligned(renderer, pendingTooltip_, box.rect, FontHAlign::Center, FontVAlign::Center,
                               theme.textColor, 121, 1.0f, 0.0f, false, false);
}

void ImmediateUI::endFrame() noexcept {
    if (!mouseDown_) {
        activeId_ = 0;
    }
    layoutStack_.clear();
    scrollStack_.clear();
}

void ImmediateUI::endFrame(Renderer2D& renderer) {
    renderTooltip(renderer);
    renderToasts(renderer, 115);
    endFrame();
}

bool ImmediateUI::isHovered(RectF rect) const noexcept {
    if (blockBaseInput_) return false;
    return rect.contains(mouseX_, mouseY_);
}

void ImmediateUI::pushVStack(RectF bounds, float spacing, UIEdgeInsets padding) {
    layoutStack_.push_back(LayoutGroup{true, insetRect(bounds, padding), padding, spacing, 0.0f});
}

void ImmediateUI::pushHStack(RectF bounds, float spacing, UIEdgeInsets padding) {
    layoutStack_.push_back(LayoutGroup{false, insetRect(bounds, padding), padding, spacing, 0.0f});
}

RectF ImmediateUI::nextSlot(float extentPrimary) {
    if (layoutStack_.empty()) {
        return {0.0f, 0.0f, std::max(0.0f, extentPrimary), std::max(0.0f, extentPrimary)};
    }
    LayoutGroup& g = layoutStack_.back();
    const float ext = std::max(1.0f, extentPrimary);
    RectF slot{};
    if (g.vertical) {
        slot = {g.bounds.x, g.bounds.y + g.cursor, g.bounds.width, ext};
    } else {
        slot = {g.bounds.x + g.cursor, g.bounds.y, ext, g.bounds.height};
    }
    g.cursor += ext + g.spacing;
    return slot;
}

RectF ImmediateUI::remainingBounds() const noexcept {
    if (layoutStack_.empty()) {
        return viewportBounds(vpW_, vpH_, space_);
    }
    const LayoutGroup& g = layoutStack_.back();
    if (g.vertical) {
        return {g.bounds.x, g.bounds.y + g.cursor, g.bounds.width, std::max(0.0f, g.bounds.height - g.cursor)};
    }
    return {g.bounds.x + g.cursor, g.bounds.y, std::max(0.0f, g.bounds.width - g.cursor), g.bounds.height};
}

void ImmediateUI::popLayout() {
    if (!layoutStack_.empty()) {
        layoutStack_.pop_back();
    }
}

void ImmediateUI::panel(Renderer2D& renderer,
                        RectF rect,
                        Color bg,
                        Color border,
                        float borderThickness,
                        std::int16_t layer) const {
    SdfBoxDesc box;
    box.rect = rect;
    box.radii = makeThemeRadii(theme, theme.cardRadius, true);
    box.chamferCorners = theme.chamferedStyle;
    box.fillTop = bg;
    box.fillBottom = Color::lerp(bg, Color::black(), 0.14f);
    box.borderColor = border;
    box.borderThickness = borderThickness;
    box.layer = layer;
    renderer.drawSdfBox(box);
}

void ImmediateUI::card(Renderer2D& renderer,
                       RectF rect,
                       std::string_view title,
                       std::string_view subtitle,
                       std::int16_t layer,
                       bool chamfered,
                       bool withShadow) {
    ensureFonts(renderer);
    const bool useChamfer = chamfered || theme.chamferedStyle;

    SdfBoxDesc box;
    box.rect = rect;
    box.radii = useChamfer ? CornerRadii{0.0f, 0.0f, theme.chamferSize > 0.0f ? theme.chamferSize : 12.0f, 0.0f}
                           : CornerRadii::all(theme.cardRadius);
    box.chamferCorners = useChamfer;
    box.fillTop = theme.panelBg;
    box.fillBottom = theme.panelBgBottom;
    box.borderColor = theme.borderColor;
    box.borderThickness = theme.borderThickness;
    box.shadowBlur = withShadow ? theme.shadowBlur : 0.0f;
    box.shadowOffset = {0.0f, 6.0f};
    box.shadowColor = theme.shadowColor;
    box.layer = layer;
    renderer.drawSdfBox(box);

    drawTopHighlight(renderer, rect, Color::fromRgba8(255, 255, 255, 16), static_cast<std::int16_t>(layer + 1));

    if (!title.empty()) {
        const float hdrH = subtitle.empty() ? 42.0f : 56.0f;
        // Subtle header tint band + accent keyline
        renderer.drawQuadGradient({rect.x + 1.0f, rect.y + 1.0f, std::max(2.0f, rect.width - 2.0f), hdrH},
                                  theme.panelHeaderBg.withAlpha(0.65f),
                                  theme.panelHeaderBg.withAlpha(0.65f),
                                  theme.panelBg.withAlpha(0.0f),
                                  theme.panelBg.withAlpha(0.0f),
                                  static_cast<std::int16_t>(layer + 1));
        renderer.drawQuad({rect.x + 3.0f, rect.y + 18.0f}, {3.0f, 16.0f}, theme.accent, 0.0f,
                          static_cast<std::int16_t>(layer + 2));

        fonts_.heading.drawAligned(renderer, title,
                                   {rect.x + 16.0f, rect.y + 8.0f, std::max(20.0f, rect.width - 32.0f), 24.0f},
                                   FontHAlign::Left, FontVAlign::Center,
                                   theme.textColor, static_cast<std::int16_t>(layer + 2), 1.0f, 0.4f, false, true);

        if (!subtitle.empty()) {
            fonts_.caption.drawAligned(renderer, subtitle,
                                       {rect.x + 16.0f, rect.y + 30.0f, std::max(20.0f, rect.width - 32.0f), 18.0f},
                                       FontHAlign::Left, FontVAlign::Center,
                                       theme.mutedTextColor, static_cast<std::int16_t>(layer + 2), 1.0f, 0.0f, false, true);
        }

        renderer.drawQuad({rect.x + rect.width * 0.5f, rect.y + hdrH},
                          {std::max(4.0f, rect.width - 2.0f), 1.0f},
                          theme.borderSubtle, 0.0f, static_cast<std::int16_t>(layer + 1));
    }
}

void ImmediateUI::sectionHeader(Renderer2D& renderer,
                                RectF rect,
                                std::string_view title,
                                std::string_view rightMeta,
                                std::int16_t layer) {
    ensureFonts(renderer);
    fonts_.caption.drawAligned(renderer, title, rect, FontHAlign::Left, FontVAlign::Center,
                               theme.mutedTextColor, layer, 1.0f, 1.2f, false, true);
    if (!rightMeta.empty()) {
        fonts_.mono.drawAligned(renderer, rightMeta, rect, FontHAlign::Right, FontVAlign::Center,
                                theme.accentSecondary, layer, 0.92f, 0.0f, false, true);
    }
    renderer.drawQuad({rect.x + rect.width * 0.5f, rect.bottom() - 1.0f},
                      {rect.width, 1.0f}, theme.borderSubtle, 0.0f, layer);
}

void ImmediateUI::divider(Renderer2D& renderer, RectF rect, Color color, std::int16_t layer) const {
    renderer.drawQuad(rect.center(), {std::max(1.0f, rect.width), std::max(1.0f, rect.height)},
                      color, 0.0f, layer);
}

void ImmediateUI::text(Renderer2D& renderer,
                       std::string_view str,
                       RectF rect,
                       float scale,
                       Color color,
                       HAlign hAlign,
                       VAlign vAlign,
                       std::int16_t layer) const {
    if (str.empty()) return;
    const_cast<ImmediateUI*>(this)->ensureFonts(renderer);
    const FontRole role = (scale >= 1.55f) ? FontRole::Display
                        : (scale >= 1.2f)  ? FontRole::Heading
                        : (scale <= 0.85f) ? FontRole::Caption
                                           : FontRole::Body;
    const float adjScale = (role == FontRole::Body) ? std::clamp(scale, 0.7f, 1.5f) : 1.0f;
    fontForRole(role).drawAligned(renderer, str, rect, toFontH(hAlign), toFontV(vAlign),
                                  color, layer, adjScale, 0.0f, false, false);
}

void ImmediateUI::badge(Renderer2D& renderer,
                        std::string_view str,
                        Vec2 topLeft,
                        float scale,
                        Color bg,
                        Color border,
                        Color textColor,
                        UIEdgeInsets pad,
                        std::int16_t layer) const {
    const_cast<ImmediateUI*>(this)->ensureFonts(renderer);
    const float sc = std::clamp(scale, 0.7f, 1.4f);
    const Vec2 sz = fonts_.caption.measure(str, sc);
    const RectF rect{topLeft.x, topLeft.y, sz.x + pad.left + pad.right, sz.y + pad.top + pad.bottom};
    SdfBoxDesc b;
    b.rect = rect;
    b.radii = CornerRadii::all(rect.height * 0.5f);
    b.fillTop = bg;
    b.fillBottom = bg;
    b.borderColor = border;
    b.borderThickness = (border.a > 0.01f) ? 1.0f : 0.0f;
    b.layer = layer;
    renderer.drawSdfBox(b);
    fonts_.caption.drawAligned(renderer, str, rect, FontHAlign::Center, FontVAlign::Center,
                               textColor, static_cast<std::int16_t>(layer + 1), sc, 0.3f, false, false);
}

void ImmediateUI::keycap(Renderer2D& renderer,
                         Vec2 topLeft,
                         std::string_view keyLabel,
                         std::string_view actionLabel,
                         std::int16_t layer) {
    ensureFonts(renderer);
    ensureAssets(renderer);
    const Vec2 kSz = fonts_.mono.measure(keyLabel, 0.90f);
    const float capW = std::max(26.0f, kSz.x + 16.0f);
    const float capH = 24.0f;
    const RectF capRect{topLeft.x, topLeft.y, capW, capH};

    SdfBoxDesc cap;
    cap.rect = capRect;
    cap.radii = CornerRadii::all(2.0f);
    cap.fillTop = theme.surfaceWell;
    cap.fillBottom = theme.surfaceWell;
    cap.borderColor = theme.mutedTextColor.withAlpha(0.5f);
    cap.borderThickness = 1.0f;
    cap.layer = layer;
    renderer.drawSdfBox(cap);

    fonts_.mono.drawAligned(renderer, keyLabel, {capRect.x, capRect.y - 1.0f, capRect.width, capRect.height},
                            FontHAlign::Center, FontVAlign::Center,
                            theme.textColor, static_cast<std::int16_t>(layer + 2), 0.90f, 0.0f, false, false);

    if (!actionLabel.empty()) {
        fonts_.caption.drawAligned(renderer, actionLabel,
                                   {topLeft.x + capW + 9.0f, topLeft.y, 200.0f, capH},
                                   FontHAlign::Left, FontVAlign::Center,
                                   theme.textColor.withAlpha(0.82f), static_cast<std::int16_t>(layer + 2), 1.0f, 0.0f, true, false);
    }
}

bool ImmediateUI::button(Renderer2D& renderer,
                         std::uint64_t id,
                         RectF rect,
                         std::string_view label,
                         float,
                         bool selected,
                         std::optional<Color> accent,
                         std::int16_t layer) {
    return buttonEx(renderer, id, rect, label,
                    selected ? ButtonVariant::Primary : ButtonVariant::Secondary,
                    UIIcon::None, selected, accent, layer);
}

bool ImmediateUI::buttonEx(Renderer2D& renderer,
                           std::uint64_t id,
                           RectF rect,
                           std::string_view label,
                           ButtonVariant variant,
                           UIIcon icon,
                           bool selected,
                           std::optional<Color> accentOverride,
                           std::int16_t layer) {
    ensureFonts(renderer);
    const Color acc = (accentOverride.has_value() && accentOverride->a > 0.01f) ? *accentOverride : theme.accent;
    const bool hover = isHovered(rect);
    if (hover) hotId_ = id;
    if (hover && mousePressed_) activeId_ = id;

    const bool pressedHere = (activeId_ == id && hover && mouseDown_);
    const bool clicked = hover && mousePressed_;

    WidgetAnim& st = animFor(id);
    st.hoverT = Math::damp(st.hoverT, hover ? 1.0f : 0.0f, 18.0f, dt_);
    st.pressT = Math::damp(st.pressT, pressedHere ? 1.0f : 0.0f, 26.0f, dt_);

    const RectF drawRect{
        rect.x,
        rect.y + st.pressT * 1.2f,
        rect.width,
        rect.height
    };

    Color fillTop = theme.buttonBg;
    Color fillBot = Color::lerp(theme.buttonBg, Color::black(), 0.16f);
    Color borderCol = theme.borderColor;
    Color textCol = theme.textColor;
    float shadow = 0.0f;

    if (variant == ButtonVariant::Primary) {
        const Color base = Color::lerp(acc, Color::white(), st.hoverT * 0.12f);
        const Color fin = Color::lerp(base, Color::black(), st.pressT * 0.16f);
        fillTop = Color::lerp(fin, Color::white(), 0.06f);
        fillBot = Color::lerp(fin, Color::black(), 0.14f);
        borderCol = Color::lerp(acc, Color::white(), 0.25f).withAlpha(0.55f);
        textCol = theme.accentText;
        shadow = 10.0f + st.hoverT * 6.0f;
    } else if (variant == ButtonVariant::Danger) {
        const Color base = Color::lerp(theme.dangerColor, Color::white(), st.hoverT * 0.1f);
        fillTop = base;
        fillBot = Color::lerp(base, Color::black(), 0.18f);
        borderCol = Color::fromRgba8(255, 255, 255, 45);
        textCol = Color::white();
        shadow = 8.0f;
    } else if (variant == ButtonVariant::Ghost) {
        fillTop = theme.buttonHover.withAlpha(st.hoverT * 0.65f + (selected ? 0.45f : 0.0f));
        fillBot = fillTop;
        borderCol = selected ? acc.withAlpha(0.5f) : Color::transparent();
        textCol = (hover || selected) ? theme.textColor : theme.mutedTextColor;
    } else {
        // Secondary / TacticalSkew
        fillTop = Color::lerp(theme.buttonBg, theme.buttonHover, st.hoverT);
        if (selected) fillTop = Color::lerp(fillTop, acc, 0.16f);
        fillTop = Color::lerp(fillTop, theme.buttonPressed, st.pressT);
        fillBot = Color::lerp(fillTop, Color::black(), 0.14f);
        borderCol = Color::lerp(theme.borderColor, acc, selected ? 0.7f : st.hoverT * 0.45f);
        shadow = st.hoverT * 8.0f;
    }

    SdfBoxDesc box;
    box.rect = drawRect;
    box.chamferCorners = (variant == ButtonVariant::TacticalSkew) ? true : theme.chamferedStyle;
    box.radii = (variant == ButtonVariant::TacticalSkew)
                    ? CornerRadii{0.0f, 0.0f, 10.0f, 0.0f}
                    : makeThemeRadii(theme, theme.cornerRadius, false);
    box.skewX = (variant == ButtonVariant::TacticalSkew) ? -0.14f : 0.0f;
    box.fillTop = fillTop;
    box.fillBottom = fillBot;
    box.borderColor = borderCol;
    box.borderThickness = (variant == ButtonVariant::Ghost && !selected) ? 0.0f : theme.borderThickness;
    box.shadowBlur = shadow;
    box.shadowOffset = {0.0f, 4.0f};
    box.shadowColor = (variant == ButtonVariant::Primary) ? acc.withAlpha(0.28f) : theme.shadowColor;
    box.layer = layer;
    const char* skin = variant == ButtonVariant::Primary ? "button_primary-skin" : "button_secondary-skin";
    if (mouseDown_ && hover) skin = variant == ButtonVariant::Primary ? "button_primary-pressed-skin" : "button_secondary-pressed-skin";
    else if (hover) skin = variant == ButtonVariant::Primary ? "button_primary-hover-skin" : "button_secondary-hover-skin";
    if (variant == ButtonVariant::Ghost || !assets_.drawRelay(renderer, skin, drawRect, Color::white(), layer)) renderer.drawSdfBox(box);

    if (variant != ButtonVariant::Ghost) {
        drawTopHighlight(renderer, drawRect, Color::fromRgba8(255, 255, 255, 24), static_cast<std::int16_t>(layer + 1));
    }

    if ((variant == ButtonVariant::Secondary || variant == ButtonVariant::Ghost) && (selected || st.hoverT > 0.05f)) {
        const float barA = selected ? 1.0f : st.hoverT;
        renderer.drawQuad({drawRect.x + 2.5f, drawRect.y + drawRect.height * 0.5f},
                          {3.0f, std::max(8.0f, drawRect.height * (0.42f + 0.18f * barA))},
                          acc.withAlpha(barA), 0.0f, static_cast<std::int16_t>(layer + 2));
    }

    const RectF inner = insetRect(drawRect, {14.0f, 2.0f, 14.0f, 2.0f});
    if (icon != UIIcon::None && !label.empty()) {
        const float iconSz = std::min(18.0f, drawRect.height * 0.48f);
        const Vec2 txtSz = fonts_.body.measure(label);
        const float totalW = iconSz + 8.0f + txtSz.x;
        const float startX = inner.x + std::max(0.0f, (inner.width - totalW) * 0.5f);
        drawIcon(renderer, icon, {startX + iconSz * 0.5f, drawRect.center().y}, iconSz,
                 textCol, static_cast<std::int16_t>(layer + 2));
        fonts_.body.drawAligned(renderer, label,
                                {startX + iconSz + 8.0f, inner.y, std::max(10.0f, inner.right() - (startX + iconSz + 8.0f)), inner.height},
                                FontHAlign::Left, FontVAlign::Center,
                                textCol, static_cast<std::int16_t>(layer + 2), 1.0f, 0.2f, false, true);
    } else if (icon != UIIcon::None) {
        drawIcon(renderer, icon, drawRect.center(), std::min(20.0f, drawRect.height * 0.55f),
                 textCol, static_cast<std::int16_t>(layer + 2));
    } else {
        fonts_.body.drawAligned(renderer, label, inner, FontHAlign::Center, FontVAlign::Center,
                                textCol, static_cast<std::int16_t>(layer + 2), 1.0f, 0.3f, false, true);
    }

    return clicked;
}

bool ImmediateUI::toggle(Renderer2D& renderer,
                         std::uint64_t id,
                         RectF rect,
                         std::string_view label,
                         bool& value,
                         float,
                         std::optional<Color> accentOverride,
                         std::int16_t layer) {
    ensureFonts(renderer);
    const Color acc = (accentOverride.has_value() && accentOverride->a > 0.01f) ? *accentOverride : theme.accent;
    const bool hover = isHovered(rect);
    if (hover) hotId_ = id;
    bool changed = false;
    if (hover && mousePressed_) {
        activeId_ = id;
        value = !value;
        changed = true;
    }

    WidgetAnim& st = animFor(id, value ? 1.0f : 0.0f);
    st.hoverT = Math::damp(st.hoverT, hover ? 1.0f : 0.0f, 18.0f, dt_);
    st.valueT = Math::damp(st.valueT, value ? 1.0f : 0.0f, 18.0f, dt_);

    // Clean open row (zero outer box borders; subtle hover highlight only)
    if (st.hoverT > 0.01f) {
        renderer.drawQuadGradient(rect,
                                  theme.buttonHover.withAlpha(0.28f * st.hoverT),
                                  theme.buttonHover.withAlpha(0.05f * st.hoverT),
                                  theme.buttonHover.withAlpha(0.05f * st.hoverT),
                                  theme.buttonHover.withAlpha(0.28f * st.hoverT), layer);
    }

    const RectF textBox{rect.x + 6.0f, rect.y, std::max(20.0f, rect.width - 68.0f), rect.height};
    fonts_.body.drawAligned(renderer, label, textBox, FontHAlign::Left, FontVAlign::Center,
                            theme.textColor, static_cast<std::int16_t>(layer + 2), 1.0f, 0.0f, false, true);

    const float pillW = 42.0f;
    const float pillH = 22.0f;
    const RectF pill{rect.x + rect.width - pillW - 14.0f, rect.y + (rect.height - pillH) * 0.5f, pillW, pillH};
    const Color trackFill = Color::lerp(theme.surfaceWell, acc, st.valueT);

    SdfBoxDesc track;
    track.rect = pill;
    track.radii = CornerRadii::all(pillH * 0.5f);
    track.fillTop = trackFill;
    track.fillBottom = Color::lerp(trackFill, Color::black(), 0.12f);
    track.borderColor = Color::lerp(theme.borderColor, acc, st.valueT * 0.6f);
    track.borderThickness = 1.0f;
    track.layer = static_cast<std::int16_t>(layer + 1);
    renderer.drawSdfBox(track);

    const float knobD = pillH - 6.0f;
    const float kx = Math::lerp(pill.x + 3.0f, pill.x + pill.width - knobD - 3.0f, st.valueT);
    SdfBoxDesc knob;
    knob.rect = {kx, pill.y + 3.0f, knobD, knobD};
    knob.radii = CornerRadii::all(knobD * 0.5f);
    knob.fillTop = Color::lerp(theme.mutedTextColor, Color::white(), st.valueT);
    knob.fillBottom = knob.fillTop;
    knob.shadowBlur = 4.0f;
    knob.shadowOffset = {0.0f, 1.5f};
    knob.shadowColor = Color::fromRgba8(0, 0, 0, 120);
    knob.layer = static_cast<std::int16_t>(layer + 2);
    renderer.drawSdfBox(knob);
    return changed;
}

bool ImmediateUI::slider(Renderer2D& renderer,
                         std::uint64_t id,
                         RectF rect,
                         std::string_view label,
                         float& value,
                         float minVal,
                         float maxVal,
                         std::string_view valueText,
                         float,
                         std::optional<Color> accentOverride,
                         std::int16_t layer) {
    ensureFonts(renderer);
    const Color acc = (accentOverride.has_value() && accentOverride->a > 0.01f) ? *accentOverride : theme.accent;
    const float span = std::max(1e-5f, maxVal - minVal);
    float norm = std::clamp((value - minVal) / span, 0.0f, 1.0f);

    const float labelH = std::min(rect.height * 0.48f, 20.0f);
    const RectF trackRect{rect.x, rect.y + labelH + 6.0f, rect.width, 6.0f};
    const RectF hitRect{rect.x, rect.y, rect.width, std::max(rect.height, labelH + 18.0f)};

    const bool hover = isHovered(hitRect);
    if (hover) hotId_ = id;
    if (hover && mousePressed_) activeId_ = id;

    bool changed = false;
    if (activeId_ == id && mouseDown_) {
        const float nextNorm = std::clamp((mouseX_ - trackRect.x) / std::max(1.0f, trackRect.width), 0.0f, 1.0f);
        if (std::abs(nextNorm - norm) > 1e-4f) {
            norm = nextNorm;
            value = minVal + norm * span;
            changed = true;
        }
    }

    WidgetAnim& st = animFor(id, norm);
    st.hoverT = Math::damp(st.hoverT, (hover || activeId_ == id) ? 1.0f : 0.0f, 18.0f, dt_);

    fonts_.body.drawAligned(renderer, label, {rect.x, rect.y, rect.width * 0.72f, labelH},
                            FontHAlign::Left, FontVAlign::Center,
                            theme.textColor, static_cast<std::int16_t>(layer + 2), 0.95f, 0.0f, false, true);
    if (!valueText.empty()) {
        fonts_.mono.drawAligned(renderer, valueText, {rect.x + rect.width * 0.5f, rect.y, rect.width * 0.5f, labelH},
                                FontHAlign::Right, FontVAlign::Center,
                                (activeId_ == id || hover) ? acc : theme.mutedTextColor,
                                static_cast<std::int16_t>(layer + 2), 0.95f, 0.0f, false, false);
    }

    SdfBoxDesc track;
    track.rect = trackRect;
    track.radii = CornerRadii::all(3.0f);
    track.fillTop = theme.surfaceWell;
    track.fillBottom = theme.surfaceWell;
    track.borderColor = theme.borderSubtle;
    track.borderThickness = 1.0f;
    track.layer = layer;
    renderer.drawSdfBox(track);

    const float fillW = trackRect.width * norm;
    if (fillW > 1.5f) {
        SdfBoxDesc fill;
        fill.rect = {trackRect.x, trackRect.y, fillW, trackRect.height};
        fill.radii = CornerRadii::all(3.0f);
        fill.fillTop = Color::lerp(acc, Color::white(), 0.16f);
        fill.fillBottom = acc;
        fill.layer = static_cast<std::int16_t>(layer + 1);
        renderer.drawSdfBox(fill);
    }

    const float knobD = 14.0f + st.hoverT * 3.0f;
    const float kx = trackRect.x + fillW;
    SdfBoxDesc knob;
    knob.rect = {kx - knobD * 0.5f, trackRect.center().y - knobD * 0.5f, knobD, knobD};
    knob.radii = CornerRadii::all(knobD * 0.5f);
    knob.fillTop = theme.textColor;
    knob.fillBottom = Color::lerp(theme.textColor, Color::black(), 0.08f);
    knob.borderColor = Color::lerp(theme.borderColor, acc, 0.4f + st.hoverT * 0.6f);
    knob.borderThickness = 2.0f;
    knob.shadowBlur = 5.0f;
    knob.shadowColor = Color::fromRgba8(0, 0, 0, 140);
    knob.layer = static_cast<std::int16_t>(layer + 2);
    renderer.drawSdfBox(knob);
    return changed;
}

void ImmediateUI::progressBar(Renderer2D& renderer,
                              RectF rect,
                              float ratio,
                              Color fill,
                              Color bg,
                              Color border,
                              std::int16_t layer) const {
    const float rad = std::min(rect.height * 0.5f, 6.0f);
    SdfBoxDesc track;
    track.rect = rect;
    track.radii = CornerRadii::all(rad);
    track.fillTop = bg;
    track.fillBottom = bg;
    track.borderColor = border;
    track.borderThickness = (border.a > 0.01f) ? 1.0f : 0.0f;
    track.layer = layer;
    renderer.drawSdfBox(track);

    const float clamped = std::clamp(ratio, 0.0f, 1.0f);
    const float fillW = rect.width * clamped;
    if (fillW > 1.5f) {
        SdfBoxDesc bar;
        bar.rect = {rect.x, rect.y, fillW, rect.height};
        bar.radii = CornerRadii::all(rad);
        bar.fillTop = Color::lerp(fill, Color::white(), 0.14f);
        bar.fillBottom = fill;
        bar.layer = static_cast<std::int16_t>(layer + 1);
        renderer.drawSdfBox(bar);
    }
}

void ImmediateUI::statBar(Renderer2D& renderer,
                          RectF rect,
                          float ratio,
                          float ghostRatio,
                          Color fillColor,
                          std::uint32_t segments,
                          float skewX,
                          std::int16_t layer) {
    const float r = std::clamp(ratio, 0.0f, 1.0f);
    const float g = std::clamp(std::max(ghostRatio, r), 0.0f, 1.0f);
    const CornerRadii rad = (std::abs(skewX) > 0.01f) ? CornerRadii::all(1.5f) : CornerRadii::all(rect.height * 0.35f);

    SdfBoxDesc bg;
    bg.rect = rect;
    bg.radii = rad;
    bg.skewX = skewX;
    bg.fillTop = theme.surfaceWell;
    bg.fillBottom = theme.surfaceWell;
    bg.borderColor = theme.borderColor;
    bg.borderThickness = 1.0f;
    bg.layer = layer;
    renderer.drawSdfBox(bg);

    if (g > r + 0.005f) {
        SdfBoxDesc ghost;
        ghost.rect = {rect.x, rect.y, rect.width * g, rect.height};
        ghost.radii = rad;
        ghost.skewX = skewX;
        ghost.fillTop = Color::fromRgba8(255, 255, 255, 130);
        ghost.fillBottom = Color::fromRgba8(255, 255, 255, 95);
        ghost.layer = static_cast<std::int16_t>(layer + 1);
        renderer.drawSdfBox(ghost);
    }

    if (r > 0.005f) {
        SdfBoxDesc fg;
        fg.rect = {rect.x, rect.y, std::max(2.0f, rect.width * r), rect.height};
        fg.radii = rad;
        fg.skewX = skewX;
        fg.fillTop = Color::lerp(fillColor, Color::white(), 0.16f);
        fg.fillBottom = fillColor;
        fg.layer = static_cast<std::int16_t>(layer + 2);
        renderer.drawSdfBox(fg);
    }

    if (segments > 1u && rect.width > 12.0f) {
        const float halfH = std::max(1.0f, rect.height * 0.5f - 1.5f);
        for (std::uint32_t i = 1u; i < segments; ++i) {
            const float x = rect.x + rect.width * (static_cast<float>(i) / static_cast<float>(segments));
            renderer.drawLine({x + skewX * halfH, rect.y + 1.5f},
                              {x - skewX * halfH, rect.bottom() - 1.5f},
                              1.5f, theme.windowBg, static_cast<std::int16_t>(layer + 3));
        }
    }
}

void ImmediateUI::radialGauge(Renderer2D& renderer,
                              Vec2 center,
                              float radius,
                              float thickness,
                              float ratio,
                              std::string_view centerText,
                              std::string_view subLabel,
                              std::optional<Color> accentOverride,
                              std::int16_t layer) {
    ensureFonts(renderer);
    const Color acc = (accentOverride.has_value() && accentOverride->a > 0.01f) ? *accentOverride : theme.accent;
    const float r = std::clamp(ratio, 0.0f, 1.0f);
    constexpr float kStart = -1.5707963f;
    constexpr float kTwoPi = 6.2831853f;

    SdfRingDesc ring;
    ring.center = center;
    ring.radius = radius;
    ring.thickness = thickness;
    ring.startAngleRad = kStart;
    ring.endAngleRad = kStart + kTwoPi * r;
    ring.fillColor = acc;
    ring.trackColor = theme.borderColor.withAlpha(0.28f);
    ring.roundedCaps = true;
    ring.layer = layer;
    renderer.drawSdfRing(ring);

    if (!centerText.empty()) {
        const float yOff = subLabel.empty() ? 0.0f : -6.0f;
        const RectF cBox{center.x - radius, center.y - 16.0f + yOff, radius * 2.0f, 28.0f};
        fonts_.mono.drawAligned(renderer, centerText, cBox, FontHAlign::Center, FontVAlign::Center,
                                theme.textColor, static_cast<std::int16_t>(layer + 1), 1.15f, 0.0f, false, false);
    }
    if (!subLabel.empty()) {
        const RectF sBox{center.x - radius, center.y + 8.0f, radius * 2.0f, 18.0f};
        fonts_.caption.drawAligned(renderer, subLabel, sBox, FontHAlign::Center, FontVAlign::Center,
                                   theme.mutedTextColor, static_cast<std::int16_t>(layer + 1), 0.9f, 0.4f, false, false);
    }
}

bool ImmediateUI::tabBar(Renderer2D& renderer,
                         std::uint64_t id,
                         RectF rect,
                         const std::vector<std::string_view>& labels,
                         int& activeIndex,
                         std::int16_t layer) {
    if (labels.empty()) return false;
    ensureFonts(renderer);
    activeIndex = std::clamp(activeIndex, 0, static_cast<int>(labels.size()) - 1);
    bool changed = false;

    renderer.drawQuad({rect.x + rect.width * 0.5f, rect.bottom() - 1.0f},
                      {rect.width, 1.0f}, theme.borderSubtle, 0.0f, layer);

    const float tabW = rect.width / static_cast<float>(labels.size());
    float targetX = rect.x + static_cast<float>(activeIndex) * tabW;
    float targetW = tabW;

    for (std::size_t i = 0; i < labels.size(); ++i) {
        const RectF tabR{rect.x + static_cast<float>(i) * tabW, rect.y, tabW, rect.height - 2.0f};
        const bool isActive = (static_cast<int>(i) == activeIndex);
        const bool hover = isHovered(tabR);
        if (hover && mousePressed_) {
            activeIndex = static_cast<int>(i);
            changed = true;
            targetX = tabR.x;
        }
        const Color txtCol = isActive ? theme.textColor : (hover ? theme.textColor.withAlpha(0.88f) : theme.mutedTextColor);
        if (hover && !isActive) {
            renderer.drawQuad(tabR.center(), {tabR.width - 6.0f, tabR.height - 6.0f},
                              theme.buttonHover.withAlpha(0.32f), 0.0f, layer);
        }
        fonts_.body.drawAligned(renderer, labels[i], tabR, FontHAlign::Center, FontVAlign::Center,
                                txtCol, static_cast<std::int16_t>(layer + 2), 1.0f, 0.4f, false, true);
    }

    WidgetAnim& st = animFor(id);
    if (st.sliderW <= 1.0f) {
        st.sliderX = targetX;
        st.sliderW = targetW;
    } else {
        st.sliderX = Math::damp(st.sliderX, targetX, 20.0f, dt_);
        st.sliderW = Math::damp(st.sliderW, targetW, 20.0f, dt_);
    }

    SdfBoxDesc indicator;
    indicator.rect = {st.sliderX + 10.0f, rect.bottom() - 3.0f, std::max(8.0f, st.sliderW - 20.0f), 2.5f};
    indicator.radii = CornerRadii::all(1.25f);
    indicator.fillTop = theme.accent;
    indicator.fillBottom = theme.accent;
    indicator.layer = static_cast<std::int16_t>(layer + 3);
    renderer.drawSdfBox(indicator);
    return changed;
}

bool ImmediateUI::segmentedControl(Renderer2D& renderer,
                                   std::uint64_t id,
                                   RectF rect,
                                   const std::vector<std::string_view>& options,
                                   int& selectedIndex,
                                   std::int16_t layer) {
    if (options.empty()) return false;
    ensureFonts(renderer);
    selectedIndex = std::clamp(selectedIndex, 0, static_cast<int>(options.size()) - 1);
    bool changed = false;

    SdfBoxDesc track;
    track.rect = rect;
    track.radii = makeThemeRadii(theme, theme.cornerRadius, false);
    track.chamferCorners = theme.chamferedStyle;
    track.fillTop = theme.surfaceWell;
    track.fillBottom = theme.surfaceWell;
    track.borderColor = theme.borderSubtle;
    track.borderThickness = 1.0f;
    track.layer = layer;
    renderer.drawSdfBox(track);

    const float pad = 3.0f;
    const float segW = std::max(8.0f, (rect.width - pad * 2.0f) / static_cast<float>(options.size()));
    const float targetX = rect.x + pad + static_cast<float>(selectedIndex) * segW;

    WidgetAnim& st = animFor(id);
    if (st.sliderW <= 1.0f) {
        st.sliderX = targetX;
        st.sliderW = segW;
    } else {
        st.sliderX = Math::damp(st.sliderX, targetX, 22.0f, dt_);
        st.sliderW = Math::damp(st.sliderW, segW, 22.0f, dt_);
    }

    SdfBoxDesc pill;
    pill.rect = {st.sliderX, rect.y + pad, st.sliderW, std::max(4.0f, rect.height - pad * 2.0f)};
    pill.radii = makeThemeRadii(theme, std::max(2.0f, theme.cornerRadius - 2.0f), false);
    pill.chamferCorners = theme.chamferedStyle;
    pill.fillTop = theme.surfaceElevated;
    pill.fillBottom = theme.buttonBg;
    pill.borderColor = theme.accent.withAlpha(0.55f);
    pill.borderThickness = 1.0f;
    pill.layer = static_cast<std::int16_t>(layer + 1);
    renderer.drawSdfBox(pill);

    for (std::size_t i = 0; i < options.size(); ++i) {
        const RectF segR{rect.x + pad + static_cast<float>(i) * segW, rect.y, segW, rect.height};
        const bool hover = isHovered(segR);
        if (hover && mousePressed_) {
            if (selectedIndex != static_cast<int>(i)) {
                selectedIndex = static_cast<int>(i);
                changed = true;
            }
        }
        const bool isSel = (static_cast<int>(i) == selectedIndex);
        fonts_.body.drawAligned(renderer, options[i], segR, FontHAlign::Center, FontVAlign::Center,
                                isSel ? theme.textColor : theme.mutedTextColor,
                                static_cast<std::int16_t>(layer + 2), 0.92f, 0.0f, false, true);
    }
    return changed;
}

bool ImmediateUI::dropdown(Renderer2D& renderer,
                           std::uint64_t id,
                           RectF rect,
                           const std::vector<std::string_view>& options,
                           int& selectedIndex,
                           std::string_view label,
                           std::int16_t layer) {
    ensureFonts(renderer);
    if (options.empty()) return false;
    selectedIndex = std::clamp(selectedIndex, 0, static_cast<int>(options.size()) - 1);

    RectF boxRect = rect;
    if (!label.empty()) {
        const float lblW = rect.width * 0.42f;
        fonts_.body.drawAligned(renderer, label, {rect.x, rect.y, lblW, rect.height},
                                FontHAlign::Left, FontVAlign::Center,
                                theme.textColor, static_cast<std::int16_t>(layer + 1), 0.95f, 0.0f, false, true);
        boxRect = {rect.x + lblW + 8.0f, rect.y, std::max(60.0f, rect.width - lblW - 8.0f), rect.height};
    }

    WidgetAnim& st = animFor(id);
    const bool isOpen = (openDropdownId_ == id);
    const bool hoverBox = (!blockBaseInput_ || isOpen) && boxRect.contains(mouseX_, mouseY_);

    SdfBoxDesc head;
    head.rect = boxRect;
    head.radii = makeThemeRadii(theme, theme.cornerRadius, false);
    head.chamferCorners = theme.chamferedStyle;
    head.fillTop = hoverBox ? theme.buttonHover : theme.buttonBg;
    head.fillBottom = Color::lerp(head.fillTop, Color::black(), 0.12f);
    head.borderColor = (isOpen || hoverBox) ? theme.accent.withAlpha(0.75f) : theme.borderColor;
    head.borderThickness = theme.borderThickness;
    head.layer = layer;
    renderer.drawSdfBox(head);

    fonts_.body.drawAligned(renderer, options[static_cast<std::size_t>(selectedIndex)],
                            {boxRect.x + 12.0f, boxRect.y, std::max(10.0f, boxRect.width - 36.0f), boxRect.height},
                            FontHAlign::Left, FontVAlign::Center,
                            theme.textColor, static_cast<std::int16_t>(layer + 1), 0.95f, 0.0f, false, true);
    drawVectorIcon(renderer, isOpen ? UIIcon::ChevronUp : UIIcon::ChevronDown,
                   {boxRect.right() - 16.0f, boxRect.center().y}, 13.0f,
                   theme.mutedTextColor, static_cast<std::int16_t>(layer + 1));

    bool changed = false;
    if (hoverBox && mousePressed_) {
        openDropdownId_ = isOpen ? 0u : id;
        return false;
    }

    if (isOpen) {
        const float itemH = 30.0f;
        const float popH = static_cast<float>(options.size()) * itemH + 8.0f;
        const RectF popRect{boxRect.x, boxRect.bottom() + 4.0f, boxRect.width, popH};
        const std::int16_t popLayer = static_cast<std::int16_t>(layer + 55);

        SdfBoxDesc pop;
        pop.rect = popRect;
        pop.radii = makeThemeRadii(theme, theme.cornerRadius, false);
        pop.chamferCorners = theme.chamferedStyle;
        pop.fillTop = theme.surfaceElevated;
        pop.fillBottom = theme.panelBgBottom;
        pop.borderColor = theme.borderColor;
        pop.borderThickness = 1.0f;
        pop.shadowBlur = 20.0f;
        pop.shadowOffset = {0.0f, 8.0f};
        pop.shadowColor = theme.shadowColor;
        pop.layer = popLayer;
        renderer.drawSdfBox(pop);

        for (std::size_t i = 0; i < options.size(); ++i) {
            const RectF ir{popRect.x + 4.0f, popRect.y + 4.0f + static_cast<float>(i) * itemH,
                           popRect.width - 8.0f, itemH};
            const bool itemHover = ir.contains(mouseX_, mouseY_);
            const bool isSel = (static_cast<int>(i) == selectedIndex);
            if (itemHover || isSel) {
                SdfBoxDesc hi;
                hi.rect = ir;
                hi.radii = CornerRadii::all(4.0f);
                hi.fillTop = isSel ? theme.accent.withAlpha(0.22f) : theme.buttonHover;
                hi.fillBottom = hi.fillTop;
                hi.layer = static_cast<std::int16_t>(popLayer + 1);
                renderer.drawSdfBox(hi);
            }
            fonts_.body.drawAligned(renderer, options[i],
                                    {ir.x + 10.0f, ir.y, std::max(10.0f, ir.width - 20.0f), ir.height},
                                    FontHAlign::Left, FontVAlign::Center,
                                    isSel ? theme.accent : theme.textColor,
                                    static_cast<std::int16_t>(popLayer + 2), 0.92f, 0.0f, false, true);

            if (itemHover && mousePressed_) {
                if (selectedIndex != static_cast<int>(i)) {
                    selectedIndex = static_cast<int>(i);
                    changed = true;
                }
                openDropdownId_ = 0;
            }
        }

        if (mousePressed_ && !popRect.contains(mouseX_, mouseY_) && !boxRect.contains(mouseX_, mouseY_)) {
            openDropdownId_ = 0;
        }
        if (escapePressed_) {
            openDropdownId_ = 0;
        }
        activePopupRect_ = popRect;
        blockBaseInput_ = true;
        st.open = true;
    } else {
        st.open = false;
    }

    return changed;
}

bool ImmediateUI::textInput(Renderer2D& renderer,
                            std::uint64_t id,
                            RectF rect,
                            std::string& value,
                            std::string_view placeholder,
                            std::size_t maxLen,
                            std::int16_t layer) {
    ensureFonts(renderer);
    const bool hover = isHovered(rect);
    if (mousePressed_) {
        if (hover) {
            focusedTextId_ = id;
        } else if (focusedTextId_ == id) {
            focusedTextId_ = 0;
        }
    }

    const bool focused = (focusedTextId_ == id);
    bool changed = false;
    if (focused) {
        if (escapePressed_ || enterPressed_) {
            focusedTextId_ = 0;
        } else {
            if (backspacePressed_ && !value.empty()) {
                value.pop_back();
                changed = true;
            }
            for (const std::uint32_t cp : typedCodepoints_) {
                if (cp >= 32u && cp <= 126u && value.size() < maxLen) {
                    value.push_back(static_cast<char>(cp));
                    changed = true;
                }
            }
        }
    }

    SdfBoxDesc box;
    box.rect = rect;
    box.radii = makeThemeRadii(theme, theme.cornerRadius, false);
    box.chamferCorners = theme.chamferedStyle;
    box.fillTop = theme.surfaceWell;
    box.fillBottom = theme.surfaceWell;
    box.borderColor = focused ? theme.focusBorder : (hover ? theme.borderColor : theme.borderSubtle);
    box.borderThickness = focused ? 1.5f : 1.0f;
    box.layer = layer;
    renderer.drawSdfBox(box);

    const RectF inner = insetRect(rect, {12.0f, 2.0f, 12.0f, 2.0f});
    if (value.empty() && !focused && !placeholder.empty()) {
        fonts_.body.drawAligned(renderer, placeholder, inner, FontHAlign::Left, FontVAlign::Center,
                                theme.mutedTextColor, static_cast<std::int16_t>(layer + 1), 0.95f, 0.0f, false, true);
    } else {
        const std::string visibleText = fonts_.body.fitWithEllipsis(value, inner.width - 6.0f, 0.95f);
        fonts_.body.drawAligned(renderer, visibleText, inner, FontHAlign::Left, FontVAlign::Center,
                                theme.textColor, static_cast<std::int16_t>(layer + 1), 0.95f, 0.0f, false, false);
        if (focused && (static_cast<int>(elapsed_ * 2.0f) % 2 == 0)) {
            const Vec2 sz = fonts_.body.measure(visibleText, 0.95f);
            const float cx = std::min(inner.right() - 2.0f, inner.x + sz.x + 2.0f);
            renderer.drawQuad({cx, inner.center().y}, {1.5f, std::min(18.0f, inner.height - 8.0f)},
                              theme.accent, 0.0f, static_cast<std::int16_t>(layer + 2));
        }
    }

    return changed;
}

RectF ImmediateUI::beginScrollView(Renderer2D& renderer,
                                   std::uint64_t id,
                                   RectF viewportRect,
                                   float contentHeight,
                                   std::int16_t layer) {
    WidgetAnim& st = animFor(id);
    const float maxScroll = std::max(0.0f, contentHeight - viewportRect.height);
    if (isHovered(viewportRect) && std::abs(scrollYDelta_) > 1e-4f) {
        st.scrollY -= scrollYDelta_ * 34.0f;
    }
    st.scrollY = std::clamp(st.scrollY, 0.0f, maxScroll);

    ScrollState s;
    s.id = id;
    s.viewport = viewportRect;
    s.contentHeight = contentHeight;
    s.scrollY = st.scrollY;
    s.layer = layer;
    scrollStack_.push_back(s);

    renderer.pushClipRect(viewportRect);
    return {viewportRect.x, viewportRect.y - st.scrollY, viewportRect.width - 10.0f, contentHeight};
}

void ImmediateUI::endScrollView(Renderer2D& renderer) {
    renderer.popClipRect();
    if (scrollStack_.empty()) return;
    const ScrollState s = scrollStack_.back();
    scrollStack_.pop_back();

    if (s.contentHeight > s.viewport.height + 1.0f) {
        const float trackX = s.viewport.right() - 5.0f;
        const float trackH = std::max(8.0f, s.viewport.height - 8.0f);
        const float ratioVis = std::clamp(s.viewport.height / s.contentHeight, 0.1f, 1.0f);
        const float thumbH = std::max(24.0f, trackH * ratioVis);
        const float scrollNorm = s.scrollY / std::max(1.0f, s.contentHeight - s.viewport.height);
        const float thumbY = s.viewport.y + 4.0f + (trackH - thumbH) * scrollNorm;

        SdfBoxDesc bar;
        bar.rect = {trackX - 2.0f, thumbY, 4.0f, thumbH};
        bar.radii = CornerRadii::all(2.0f);
        bar.fillTop = theme.mutedTextColor.withAlpha(0.55f);
        bar.fillBottom = bar.fillTop;
        bar.layer = static_cast<std::int16_t>(s.layer + 10);
        renderer.drawSdfBox(bar);
    }
}

bool ImmediateUI::beginModal(Renderer2D& renderer,
                             std::uint64_t,
                             std::string_view title,
                             float width,
                             float height,
                             bool& isOpen,
                             std::int16_t layer) {
    if (!isOpen) return false;
    ensureFonts(renderer);

    const RectF vb = viewportBounds(vpW_, vpH_, space_);
    renderer.drawQuad(vb.center(), {vb.width, vb.height},
                      Color::fromRgba8(4, 7, 12, 185), 0.0f, layer);

    const RectF modalRect{
        vb.x + (vb.width - width) * 0.5f,
        vb.y + (vb.height - height) * 0.5f,
        width,
        height
    };
    card(renderer, modalRect, title, {}, static_cast<std::int16_t>(layer + 1), false, true);

    const RectF closeRect{modalRect.right() - 36.0f, modalRect.y + 8.0f, 26.0f, 26.0f};
    const bool closeHover = closeRect.contains(mouseX_, mouseY_);
    if (closeHover) {
        SdfBoxDesc ch;
        ch.rect = closeRect;
        ch.radii = CornerRadii::all(4.0f);
        ch.fillTop = theme.buttonHover;
        ch.fillBottom = ch.fillTop;
        ch.layer = static_cast<std::int16_t>(layer + 2);
        renderer.drawSdfBox(ch);
    }
    drawVectorIcon(renderer, UIIcon::Close, closeRect.center(), 14.0f,
                   closeHover ? theme.textColor : theme.mutedTextColor,
                   static_cast<std::int16_t>(layer + 3));

    if ((closeHover && mousePressed_) || escapePressed_) {
        isOpen = false;
        return false;
    }

    modalActive_ = true;
    modalContentBounds_ = insetRect(modalRect, {18.0f, 54.0f, 18.0f, 18.0f});
    pushVStack(modalContentBounds_, 10.0f);
    return true;
}

void ImmediateUI::endModal(Renderer2D&) {
    if (modalActive_) {
        popLayout();
        modalActive_ = false;
    }
}

void ImmediateUI::tooltip(std::string text) {
    pendingTooltip_ = std::move(text);
}

void ImmediateUI::pushToast(std::string message, ToastKind kind, float durationSeconds) {
    if (toasts_.size() >= 4u) {
        toasts_.erase(toasts_.begin());
    }
    toasts_.push_back(ToastItem{std::move(message), kind, 0.0f, std::max(0.5f, durationSeconds)});
}

void ImmediateUI::renderToasts(Renderer2D& renderer, std::int16_t layer) {
    if (toasts_.empty()) return;
    ensureFonts(renderer);
    const RectF vb = viewportBounds(vpW_, vpH_, space_);
    float y = vb.y + 84.0f;

    for (auto it = toasts_.rbegin(); it != toasts_.rend(); ++it) {
        const float fadeIn = std::clamp(it->age / 0.16f, 0.0f, 1.0f);
        const float fadeOut = std::clamp((it->duration - it->age) / 0.25f, 0.0f, 1.0f);
        const float alpha = std::min(fadeIn, fadeOut);
        if (alpha <= 0.01f) continue;

        Color kCol = theme.accent;
        UIIcon icon = UIIcon::Star;
        if (it->kind == ToastKind::Success) { kCol = theme.successColor; icon = UIIcon::Check; }
        else if (it->kind == ToastKind::Warning) { kCol = theme.warningColor; icon = UIIcon::Warning; }
        else if (it->kind == ToastKind::Danger) { kCol = theme.dangerColor; icon = UIIcon::Close; }

        const float w = std::clamp(fonts_.body.measure(it->message).x + 62.0f, 220.0f, 410.0f);
        const float h = 40.0f;
        const float slideX = (1.0f - fadeIn) * 28.0f;
        const RectF tr{vb.right() - w - 24.0f + slideX, y, w, h};

        fadeScrim(renderer, tr,
                  theme.surfaceElevated.withAlpha(0.90f * alpha),
                  theme.panelBgBottom.withAlpha(0.75f * alpha), true, layer);

        renderer.drawQuad({tr.x + 2.0f, tr.center().y}, {3.0f, tr.height - 8.0f},
                          kCol.withAlpha(alpha), 0.0f, static_cast<std::int16_t>(layer + 1));
        drawIcon(renderer, icon, {tr.x + 22.0f, tr.center().y}, 17.0f,
                 kCol.withAlpha(alpha), static_cast<std::int16_t>(layer + 1));
        fonts_.body.drawAligned(renderer, it->message,
                                {tr.x + 38.0f, tr.y, std::max(20.0f, tr.width - 50.0f), tr.height},
                                FontHAlign::Left, FontVAlign::Center,
                                theme.textColor.withAlpha(alpha), static_cast<std::int16_t>(layer + 2), 0.95f, 0.0f, true, true);

        y += (h + 10.0f);
    }
}

// ============================================================================
// Authentic Game UI Widgets (GTA / Palworld: Borderless Lists, Radial Wheel, Ability Slots)
// ============================================================================

bool ImmediateUI::menuItem(Renderer2D& renderer,
                           std::uint64_t id,
                           RectF rect,
                           std::string_view label,
                           std::string_view rightValue,
                           UIIcon icon,
                           bool active,
                           std::int16_t layer) {
    ensureFonts(renderer);
    ensureAssets(renderer);

    const bool hover = isHovered(rect);
    if (hover) hotId_ = id;
    const bool clicked = hover && mousePressed_;
    const bool lit = hover || active;

    WidgetAnim& st = animFor(id, active ? 1.0f : 0.0f);
    if (active && st.hoverT < 0.01f && elapsed_ < 0.35f) {
        st.hoverT = 1.0f;
    }
    st.hoverT = Math::damp(st.hoverT, lit ? 1.0f : 0.0f, 22.0f, dt_);

    // GTA V / AAA borderless menu highlight bar: subtle translucent base strip, bold high-contrast bar on active/hover
    if (st.hoverT > 0.01f) {
        const Color barTop = theme.textColor.withAlpha(0.96f * st.hoverT);
        const Color barBot = Color::lerp(theme.textColor, Color::black(), 0.06f).withAlpha(0.94f * st.hoverT);
        renderer.drawQuadGradient(rect, barTop, barTop.withAlpha(0.88f * st.hoverT),
                                  barBot.withAlpha(0.88f * st.hoverT), barBot, layer);
        renderer.drawQuad({rect.x + 2.5f, rect.center().y}, {5.0f, rect.height},
                          theme.accent.withAlpha(st.hoverT), 0.0f, static_cast<std::int16_t>(layer + 1));
    } else {
        renderer.drawQuadGradient(rect,
                                  theme.windowBg.withAlpha(0.45f),
                                  theme.windowBg.withAlpha(0.08f),
                                  theme.windowBg.withAlpha(0.08f),
                                  theme.windowBg.withAlpha(0.45f), layer);
    }

    const Color inkDark = Color::fromRgba8(12, 16, 22, 255);
    const Color fg = Color::lerp(theme.textColor, inkDark, st.hoverT);
    const Color valFg = Color::lerp(theme.mutedTextColor, inkDark.withAlpha(0.85f), st.hoverT);

    float textLeft = rect.x + 18.0f;
    if (icon != UIIcon::None) {
        const float icSz = std::min(19.0f, rect.height * 0.50f);
        drawIcon(renderer, icon, {rect.x + 24.0f, rect.center().y}, icSz,
                 lit ? inkDark : theme.accent, static_cast<std::int16_t>(layer + 2));
        textLeft = rect.x + 44.0f;
    }

    const float rightReserve = rightValue.empty() ? 16.0f : 140.0f;
    fonts_.body.drawAligned(renderer, label,
                            {textLeft, rect.y, std::max(20.0f, rect.right() - textLeft - rightReserve), rect.height},
                            FontHAlign::Left, FontVAlign::Center,
                            fg, static_cast<std::int16_t>(layer + 2), 1.0f, 0.35f, !lit, true);

    if (!rightValue.empty()) {
        fonts_.mono.drawAligned(renderer, rightValue,
                                {rect.right() - 150.0f, rect.y, 134.0f, rect.height},
                                FontHAlign::Right, FontVAlign::Center,
                                valFg, static_cast<std::int16_t>(layer + 2), 0.94f, 0.0f, !lit, true);
    }

    return clicked;
}

bool ImmediateUI::menuCycle(Renderer2D& renderer,
                            std::uint64_t id,
                            RectF rect,
                            std::string_view label,
                            const std::vector<std::string_view>& options,
                            int& selectedIndex,
                            UIIcon icon,
                            std::int16_t layer) {
    if (options.empty()) return false;
    selectedIndex = std::clamp(selectedIndex, 0, static_cast<int>(options.size()) - 1);
    const std::string_view curText = options[static_cast<std::size_t>(selectedIndex)];

    ensureFonts(renderer);
    const bool hover = isHovered(rect);
    const RectF leftArr{rect.right() - 165.0f, rect.y, 26.0f, rect.height};
    const RectF rightArr{rect.right() - 34.0f, rect.y, 26.0f, rect.height};

    std::string displayVal = "<  ";
    displayVal += curText;
    displayVal += "  >";

    const bool rowClicked = menuItem(renderer, id, rect, label, displayVal, icon, hover, layer);
    bool changed = false;
    if (hover && mousePressed_) {
        if (leftArr.contains(mouseX_, mouseY_)) {
            selectedIndex = (selectedIndex + static_cast<int>(options.size()) - 1) % static_cast<int>(options.size());
            changed = true;
        } else if (rightArr.contains(mouseX_, mouseY_) || rowClicked) {
            selectedIndex = (selectedIndex + 1) % static_cast<int>(options.size());
            changed = true;
        }
    }
    return changed;
}

bool ImmediateUI::radialWheel(Renderer2D& renderer,
                              std::uint64_t,
                              Vec2 center,
                              float innerRadius,
                              float outerRadius,
                              const std::vector<RadialWheelItem>& items,
                              int& selectedIndex,
                              std::int16_t layer) {
    if (items.empty()) return false;
    ensureFonts(renderer);
    ensureAssets(renderer);

    const int count = static_cast<int>(items.size());
    selectedIndex = std::clamp(selectedIndex, 0, count - 1);

    constexpr float kTwoPi = 6.2831853f;
    constexpr float kBaseStart = -1.5707963f; // 12 o'clock top
    const float sectorSpan = kTwoPi / static_cast<float>(count);
    const float ringThick = std::max(14.0f, outerRadius - innerRadius);

    // Hit-test cursor in annulus
    const Vec2 delta = Vec2{mouseX_, mouseY_} - center;
    const float dist = delta.length();
    bool clicked = false;
    if (!blockBaseInput_ && dist >= innerRadius * 0.72f && dist <= outerRadius * 1.15f) {
        float ang = std::atan2(delta.y, delta.x) - (kBaseStart - sectorSpan * 0.5f);
        ang = std::fmod(ang + kTwoPi * 2.0f, kTwoPi);
        const int hov = std::clamp(static_cast<int>(ang / sectorSpan), 0, count - 1);
        if (hov != selectedIndex) {
            selectedIndex = hov;
        }
        if (mousePressed_) {
            clicked = true;
        }
    }

    // Soft atmospheric radial glow behind hub
    if (assets_.isValid() && assets_.radialGlow().isValid()) {
        const auto& selItem = items[static_cast<std::size_t>(selectedIndex)];
        SpriteDesc gl;
        gl.texture = assets_.radialGlow();
        gl.position = center;
        gl.size = {outerRadius * 2.5f, outerRadius * 2.5f};
        gl.color = selItem.accent.withAlpha(0.24f);
        gl.layer = static_cast<std::int16_t>(layer - 1);
        renderer.drawSprite(gl);
    }

    // Outer dark ring body
    SdfRingDesc baseRing;
    baseRing.center = center;
    baseRing.radius = outerRadius;
    baseRing.thickness = ringThick;
    baseRing.startAngleRad = 0.0f;
    baseRing.endAngleRad = kTwoPi;
    baseRing.fillColor = theme.panelBg.withAlpha(0.92f);
    baseRing.trackColor = Color::transparent();
    baseRing.roundedCaps = false;
    baseRing.layer = layer;
    renderer.drawSdfRing(baseRing);

    // Subtle inner bevel ring
    SdfRingDesc innerRim;
    innerRim.center = center;
    innerRim.radius = innerRadius + 2.0f;
    innerRim.thickness = 2.0f;
    innerRim.fillColor = theme.borderColor;
    innerRim.trackColor = Color::transparent();
    innerRim.layer = static_cast<std::int16_t>(layer + 1);
    renderer.drawSdfRing(innerRim);

    const float midRadius = (innerRadius + outerRadius) * 0.5f;
    for (int i = 0; i < count; ++i) {
        const float centerAng = kBaseStart + static_cast<float>(i) * sectorSpan;
        const float startAng = centerAng - sectorSpan * 0.5f;
        const float endAng = centerAng + sectorSpan * 0.5f;
        const bool isSel = (i == selectedIndex);
        const auto& item = items[static_cast<std::size_t>(i)];

        if (isSel) {
            SdfRingDesc wedge;
            wedge.center = center;
            wedge.radius = outerRadius + 5.0f;
            wedge.thickness = ringThick + 7.0f;
            wedge.startAngleRad = startAng + 0.03f;
            wedge.endAngleRad = endAng - 0.03f;
            wedge.fillColor = Color::fromRgba8(210, 199, 173, 235);
            wedge.trackColor = Color::transparent();
            wedge.roundedCaps = false;
            wedge.layer = static_cast<std::int16_t>(layer + 1);
            renderer.drawSdfRing(wedge);

            SdfRingDesc arcRim;
            arcRim.center = center;
            arcRim.radius = outerRadius + 6.0f;
            arcRim.thickness = 3.5f;
            arcRim.startAngleRad = startAng + 0.03f;
            arcRim.endAngleRad = endAng - 0.03f;
            arcRim.fillColor = item.accent;
            arcRim.trackColor = Color::transparent();
            arcRim.roundedCaps = true;
            arcRim.layer = static_cast<std::int16_t>(layer + 2);
            renderer.drawSdfRing(arcRim);
        }

        // Crisp sector spoke divider
        const Vec2 dir{std::cos(startAng), std::sin(startAng)};
        renderer.drawLine(center + dir * (innerRadius + 3.0f),
                          center + dir * (outerRadius - 2.0f),
                          1.5f, theme.windowBg.withAlpha(0.85f), static_cast<std::int16_t>(layer + 2));

        // Sector icon
        const Vec2 iconPos = center + Vec2{std::cos(centerAng), std::sin(centerAng)} * midRadius;
        const float iconSize = std::clamp(ringThick * 0.44f, 18.0f, 38.0f);
        drawIcon(renderer, item.icon, iconPos, isSel ? iconSize * 1.15f : iconSize,
                 isSel ? theme.windowBg : theme.textColor.withAlpha(0.76f),
                 static_cast<std::int16_t>(layer + 3), true);
    }

    // Center hub circle + active item readout
    const auto& activeItem = items[static_cast<std::size_t>(selectedIndex)];
    const float hubR = std::max(18.0f, innerRadius - 4.0f);
    SdfBoxDesc hub;
    hub.rect = {center.x - hubR, center.y - hubR, hubR * 2.0f, hubR * 2.0f};
    hub.radii = CornerRadii::all(hubR);
    hub.fillTop = theme.surfaceWell.withAlpha(0.92f);
    hub.fillBottom = theme.windowBg.withAlpha(0.95f);
    hub.borderColor = theme.borderSubtle;
    hub.borderThickness = 1.5f;
    hub.shadowBlur = 14.0f;
    hub.shadowColor = theme.shadowColor;
    hub.layer = static_cast<std::int16_t>(layer + 2);
    renderer.drawSdfBox(hub);

    fonts_.heading.drawAligned(renderer, activeItem.label,
                               {center.x - hubR + 8.0f, center.y - 20.0f, hubR * 2.0f - 16.0f, 24.0f},
                               FontHAlign::Center, FontVAlign::Center,
                               theme.textColor, static_cast<std::int16_t>(layer + 4), 0.78f, 0.25f, true, true);
    if (!activeItem.subLabel.empty()) {
        fonts_.caption.drawAligned(renderer, activeItem.subLabel,
                                   {center.x - hubR + 8.0f, center.y + 4.0f, hubR * 2.0f - 16.0f, 18.0f},
                                   FontHAlign::Center, FontVAlign::Center,
                                   activeItem.accent, static_cast<std::int16_t>(layer + 4), 0.92f, 0.2f, true, true);
    }

    return clicked;
}

bool ImmediateUI::abilitySlot(Renderer2D& renderer,
                              std::uint64_t id,
                              RectF rect,
                              std::string_view keyLabel,
                              UIIcon icon,
                              float cooldownRatio,
                              int charges,
                              bool active,
                              bool sculpted,
                              std::optional<Color> accentOverride,
                              std::int16_t layer) {
    ensureFonts(renderer);
    ensureAssets(renderer);

    const Color acc = (accentOverride.has_value() && accentOverride->a > 0.01f) ? *accentOverride : theme.accent;
    const bool hover = isHovered(rect);
    if (hover) hotId_ = id;
    const bool clicked = hover && mousePressed_;

    WidgetAnim& st = animFor(id);
    st.hoverT = Math::damp(st.hoverT, (hover || active) ? 1.0f : 0.0f, 18.0f, dt_);

    const float cd = std::clamp(cooldownRatio, 0.0f, 1.0f);
    const bool ready = (cd <= 0.01f);

    if (active && assets_.isValid() && assets_.radialGlow().isValid()) {
        SpriteDesc gl;
        gl.texture = assets_.radialGlow();
        gl.position = rect.center();
        gl.size = {rect.width * 1.45f, rect.height * 1.45f};
        gl.color = acc.withAlpha(0.35f);
        gl.layer = static_cast<std::int16_t>(layer - 1);
        renderer.drawSprite(gl);
    }

    const Color frameTint = active
        ? Color::lerp(theme.surfaceElevated, acc, 0.45f)
        : (ready ? Color::lerp(theme.panelBg, theme.surfaceElevated, 0.35f + st.hoverT * 0.4f)
                 : theme.surfaceWell.withAlpha(0.92f));
    SdfBoxDesc plate;
    plate.rect = rect;
    plate.radii = CornerRadii::all(sculpted ? 9.0f : 3.0f);
    plate.fillTop = frameTint;
    plate.fillBottom = theme.surfaceWell.withAlpha(0.88f);
    plate.borderColor = theme.borderColor;
    plate.borderThickness = 1.0f;
    plate.layer = layer;
    renderer.drawSdfBox(plate);
    renderer.drawLine({rect.x + 10, rect.y + 1}, {rect.right() - 10, rect.y + 1},
                      2.0f, ready ? acc : theme.mutedTextColor.withAlpha(0.3f), static_cast<std::int16_t>(layer + 1));

    const float iconSize = std::min(rect.width, rect.height) * 0.50f;
    const Color iconCol = ready ? (active ? Color::white() : theme.textColor)
                                : theme.mutedTextColor.withAlpha(0.45f);
    drawIcon(renderer, icon, {rect.center().x, rect.center().y - 3.0f}, iconSize, iconCol,
             static_cast<std::int16_t>(layer + 2), true);

    if (cd > 0.01f) {
        const float maskH = (rect.height - 6.0f) * cd;
        renderer.drawQuad({rect.center().x, rect.bottom() - 3.0f - maskH * 0.5f},
                          {rect.width - 6.0f, maskH},
                          Color::fromRgba8(6, 9, 14, 155), 0.0f, static_cast<std::int16_t>(layer + 3));
    }

    if (charges > 0) {
        const float dotW = 7.0f;
        const float gap = 4.0f;
        const float tot = static_cast<float>(charges) * dotW + static_cast<float>(charges - 1) * gap;
        float dx = rect.center().x - tot * 0.5f;
        for (int c = 0; c < charges; ++c) {
            renderer.drawQuad({dx + dotW * 0.5f, rect.y + 8.0f}, {dotW, 3.0f},
                              acc, 0.0f, static_cast<std::int16_t>(layer + 4));
            dx += dotW + gap;
        }
    }

    if (!keyLabel.empty()) {
        const float kw = std::max(24.0f, fonts_.mono.measure(keyLabel, 0.84f).x + 12.0f);
        keycap(renderer, {rect.center().x - kw * 0.5f, rect.bottom() - 10.0f}, keyLabel, {},
               static_cast<std::int16_t>(layer + 5));
    }

    return clicked;
}

} // namespace Matrix::UI
