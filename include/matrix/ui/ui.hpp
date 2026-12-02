#pragma once

#include "matrix/input/input_system.hpp"
#include "matrix/renderer2d/math2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"
#include "matrix/ui/ui_assets.hpp"
#include "matrix/ui/ui_font.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Matrix::UI {

enum class WidgetKind : std::uint8_t {
    Panel = 0,
    Label,
    Button,
    Checkbox,
    Slider,
    ProgressBar,
    VStack,
    HStack,
    Divider,
    Badge
};

enum class Anchor : std::uint8_t {
    TopLeft = 0,
    TopCenter = 1,
    Center = 2,
    BottomCenter = 3,
    TopRight = 4,
    MiddleLeft = 5,
    MiddleRight = 6,
    BottomLeft = 7,
    BottomRight = 8,
    Stretch = 9
};

enum class CoordinateSpace : std::uint8_t {
    Centered = 0,      // Renderer2D default camera: top-left = (-vpW/2, -vpH/2)
    ScreenTopLeft = 1  // Screen space camera: top-left = (0, 0)
};

enum class HAlign : std::uint8_t {
    Left = 0,
    Center,
    Right
};

enum class VAlign : std::uint8_t {
    Top = 0,
    Center,
    Bottom
};

enum class UIStylePreset : std::uint8_t {
    ObsidianTactical = 0, // Crisp matte charcoal, subtle hairlines, chamfered corners, crimson/gold CTA
    ModernSlate = 1,      // Smooth rounded slate surfaces, soft elevation shadows, cobalt CTA
    EditorialBrass = 2,   // Deep warm espresso, parchment typography, antique brass hairlines
    CleanLight = 3        // High-contrast light mode cards, ink typography, subtle shadows
};

enum class ButtonVariant : std::uint8_t {
    Primary = 0,
    Secondary = 1,
    Ghost = 2,
    Danger = 3,
    TacticalSkew = 4
};

enum class UIIcon : std::uint8_t {
    None = 0,
    Check,
    ChevronDown,
    ChevronUp,
    ChevronRight,
    ChevronLeft,
    Close,
    Settings,
    Play,
    Crosshair,
    Shield,
    Volume,
    Mute,
    Lock,
    Star,
    Warning,
    Search,
    Refresh,
    User,
    Trophy,
    Sword,
    Rifle,
    Heart,
    Bolt,
    Compass,
    Layers
};

struct RadialWheelItem {
    std::string_view label;
    std::string_view subLabel;
    UIIcon icon = UIIcon::Crosshair;
    Color accent = Color::white();
};

enum class ToastKind : std::uint8_t {
    Info = 0,
    Success = 1,
    Warning = 2,
    Danger = 3
};

enum class FontRole : std::uint8_t {
    Display = 0,
    Heading = 1,
    Body = 2,
    Caption = 3,
    Mono = 4
};

struct UIEdgeInsets {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    [[nodiscard]] static constexpr UIEdgeInsets all(float v) noexcept {
        return {v, v, v, v};
    }

    [[nodiscard]] static constexpr UIEdgeInsets symmetric(float horizontal, float vertical) noexcept {
        return {horizontal, vertical, horizontal, vertical};
    }
};

struct UITheme {
    Color windowBg = Color::fromRgba8(10, 14, 20, 245);
    Color panelBg = Color::fromRgba8(17, 23, 32, 236);
    Color panelBgBottom = Color::fromRgba8(12, 17, 24, 242);
    Color panelHeaderBg = Color::fromRgba8(24, 31, 43, 245);
    Color surfaceElevated = Color::fromRgba8(26, 33, 45, 244);
    Color surfaceWell = Color::fromRgba8(9, 12, 18, 235);

    Color buttonBg = Color::fromRgba8(30, 38, 51, 245);
    Color buttonHover = Color::fromRgba8(42, 52, 69, 250);
    Color buttonPressed = Color::fromRgba8(22, 28, 38, 255);

    Color accent = Color::fromRgba8(255, 70, 85, 255);
    Color accentSecondary = Color::fromRgba8(230, 184, 76, 255);
    Color accentText = Color::fromRgba8(255, 255, 255, 255);

    Color textColor = Color::fromRgba8(236, 232, 225, 255);
    Color mutedTextColor = Color::fromRgba8(136, 149, 166, 255);
    Color borderColor = Color::fromRgba8(255, 255, 255, 28);
    Color borderSubtle = Color::fromRgba8(255, 255, 255, 16);
    Color focusBorder = Color::fromRgba8(255, 70, 85, 220);
    Color shadowColor = Color::fromRgba8(0, 0, 0, 125);

    Color successColor = Color::fromRgba8(52, 211, 153, 255);
    Color warningColor = Color::fromRgba8(245, 180, 65, 255);
    Color dangerColor = Color::fromRgba8(239, 68, 68, 255);

    float cornerRadius = 6.0f;
    float cardRadius = 8.0f;
    float borderThickness = 1.0f;
    float shadowBlur = 16.0f;
    bool chamferedStyle = true;
    float chamferSize = 10.0f;

    [[nodiscard]] static UITheme obsidianTactical() noexcept;
    [[nodiscard]] static UITheme modernSlate() noexcept;
    [[nodiscard]] static UITheme editorialBrass() noexcept;
    [[nodiscard]] static UITheme cleanLight() noexcept;
    [[nodiscard]] static UITheme fromPreset(UIStylePreset preset) noexcept;
};

struct UIWidget {
    std::uint32_t id = 0;
    std::uint32_t parentId = 0;
    WidgetKind kind = WidgetKind::Panel;
    Anchor anchor = Anchor::TopLeft;
    RectF localRect{0.0f, 0.0f, 160.0f, 36.0f};
    RectF resolvedRect{};
    UIEdgeInsets padding{};
    float spacing = 8.0f;
    float fontScale = 1.0f;
    HAlign hAlign = HAlign::Center;
    VAlign vAlign = VAlign::Center;
    std::string text;
    bool visible = true;
    bool focusable = false;
    bool hovered = false;
    bool checked = false;
    float value = 0.0f; // [0..1] for Slider / ProgressBar
    Color customBg{};
    Color customAccent{};
    bool useCustomBg = false;
    bool useCustomAccent = false;
    std::int16_t layerOffset = 0;
    std::function<void()> onClick;
    std::function<void(float)> onValueChanged;
    std::function<void(bool)> onCheckedChanged;
};

/// Draws clean anti-aliased geometric vector UI icons without bitmap/ASCII artifacts.
void drawVectorIcon(Renderer2D& renderer,
                    UIIcon icon,
                    Vec2 center,
                    float size,
                    Color color,
                    std::int16_t layer = 24);

/// Runtime retained-mode UI canvas supporting anchored widgets, VStack/HStack, SDF surfaces, and TrueType fonts.
class UICanvas {
public:
    UITheme theme = UITheme::obsidianTactical();
    bool debugBounds = false;

    void setStylePreset(UIStylePreset preset) noexcept { theme = UITheme::fromPreset(preset); }
    void setCoordinateSpace(CoordinateSpace space) noexcept { space_ = space; }
    [[nodiscard]] CoordinateSpace coordinateSpace() const noexcept { return space_; }

    void clear() noexcept;

    std::uint32_t addPanel(RectF rect, Anchor anchor = Anchor::TopLeft, std::uint32_t parentId = 0);
    std::uint32_t addVStack(RectF rect,
                            float spacing = 8.0f,
                            UIEdgeInsets padding = {},
                            Anchor anchor = Anchor::TopLeft,
                            std::uint32_t parentId = 0);
    std::uint32_t addHStack(RectF rect,
                            float spacing = 8.0f,
                            UIEdgeInsets padding = {},
                            Anchor anchor = Anchor::TopLeft,
                            std::uint32_t parentId = 0);
    std::uint32_t addLabel(std::string text,
                           Vec2 pos,
                           float scale = 1.0f,
                           Anchor anchor = Anchor::TopLeft,
                           std::uint32_t parentId = 0);
    std::uint32_t addButton(std::string text,
                            RectF rect,
                            std::function<void()> onClick,
                            Anchor anchor = Anchor::TopLeft,
                            std::uint32_t parentId = 0);
    std::uint32_t addCheckbox(std::string text,
                              Vec2 pos,
                              bool initial,
                              std::function<void(bool)> onChanged,
                              Anchor anchor = Anchor::TopLeft,
                              std::uint32_t parentId = 0);
    std::uint32_t addSlider(RectF rect,
                            float initialValue,
                            std::function<void(float)> onChanged,
                            Anchor anchor = Anchor::TopLeft,
                            std::uint32_t parentId = 0);
    std::uint32_t addProgressBar(RectF rect,
                                 float initialValue,
                                 Anchor anchor = Anchor::TopLeft,
                                 std::uint32_t parentId = 0);
    std::uint32_t addDivider(float thickness = 1.0f,
                             Anchor anchor = Anchor::TopLeft,
                             std::uint32_t parentId = 0);
    std::uint32_t addBadge(std::string text,
                           Vec2 pos,
                           float scale = 1.0f,
                           Anchor anchor = Anchor::TopLeft,
                           std::uint32_t parentId = 0);

    UIWidget* findWidget(std::uint32_t id) noexcept;
    [[nodiscard]] const UIWidget* findWidget(std::uint32_t id) const noexcept;
    [[nodiscard]] std::uint32_t focusedId() const noexcept { return focusedId_; }
    void setFocusedId(std::uint32_t id) noexcept { focusedId_ = id; }

    void layout(std::uint32_t viewportWidth, std::uint32_t viewportHeight);
    void processInput(const InputSystem& input, std::uint32_t viewportWidth, std::uint32_t viewportHeight);
    void render(Renderer2D& renderer, std::uint32_t viewportWidth, std::uint32_t viewportHeight);

    [[nodiscard]] UIFontSet& fonts() noexcept { return fonts_; }

private:
    void ensureFonts(Renderer2D& renderer);

    std::vector<UIWidget> widgets_;
    std::uint32_t nextId_ = 1;
    std::uint32_t focusedId_ = 0;
    std::uint32_t activeSliderId_ = 0;
    CoordinateSpace space_ = CoordinateSpace::Centered;
    UIFontSet fonts_{};
};

/// Immediate-mode AAA game UI framework with animated transitions, TrueType typography, SDF cards,
/// scroll views, dropdowns, tabs, radial gauges, text inputs, modals, tooltips, and toast notifications.
class ImmediateUI {
public:
    UITheme theme = UITheme::obsidianTactical();

    struct LayoutGroup {
        bool vertical = true;
        RectF bounds{};
        UIEdgeInsets padding{};
        float spacing = 8.0f;
        float cursor = 0.0f;
    };

    [[nodiscard]] static constexpr std::uint64_t hashId(std::string_view key, std::uint64_t salt = 0) noexcept {
        std::uint64_t h = 14695981039346656037ULL ^ (salt * 1099511628211ULL);
        for (const char c : key) {
            h ^= static_cast<std::uint8_t>(c);
            h *= 1099511628211ULL;
        }
        return h == 0 ? 1ULL : h;
    }

    [[nodiscard]] static Vec2 measureText(std::string_view str, float scale = 1.0f) noexcept;

    [[nodiscard]] static RectF anchorRect(Anchor anchor,
                                          RectF local,
                                          float viewportWidth,
                                          float viewportHeight,
                                          CoordinateSpace space = CoordinateSpace::ScreenTopLeft) noexcept;

    void setStylePreset(UIStylePreset preset) noexcept { theme = UITheme::fromPreset(preset); }

    void beginFrame(const InputSystem& input,
                    std::uint32_t viewportWidth,
                    std::uint32_t viewportHeight,
                    CoordinateSpace space = CoordinateSpace::ScreenTopLeft,
                    float dtSeconds = 1.0f / 60.0f);
    void endFrame() noexcept;
    void endFrame(Renderer2D& renderer);

    [[nodiscard]] Vec2 viewportSize() const noexcept { return {vpW_, vpH_}; }
    [[nodiscard]] Vec2 mousePos() const noexcept { return {mouseX_, mouseY_}; }
    [[nodiscard]] bool isMouseDown() const noexcept { return mouseDown_; }
    [[nodiscard]] bool isMousePressed() const noexcept { return mousePressed_; }
    [[nodiscard]] bool isHovered(RectF rect) const noexcept;
    [[nodiscard]] std::uint64_t activeWidgetId() const noexcept { return activeId_; }
    [[nodiscard]] std::uint64_t focusedTextId() const noexcept { return focusedTextId_; }

    // Typography & UI Assets access
    void ensureFonts(Renderer2D& renderer);
    void ensureAssets(Renderer2D& renderer);
    [[nodiscard]] const UIAssetPack& assets() const noexcept { return assets_; }
    [[nodiscard]] const UIFont& fontForRole(FontRole role) const noexcept;
    [[nodiscard]] Vec2 measureFontText(FontRole role, std::string_view str, float scale = 1.0f) const noexcept;
    void drawFontText(Renderer2D& renderer,
                      FontRole role,
                      std::string_view str,
                      RectF rect,
                      Color color,
                      HAlign hAlign = HAlign::Left,
                      VAlign vAlign = VAlign::Center,
                      float scale = 1.0f,
                      std::int16_t layer = 22,
                      bool dropShadow = false) const;
    void drawIcon(Renderer2D& renderer,
                  UIIcon icon,
                  Vec2 center,
                  float size,
                  Color color,
                  std::int16_t layer = 24,
                  bool dropShadow = false);

    // Layout stack helpers
    void pushVStack(RectF bounds, float spacing = 8.0f, UIEdgeInsets padding = {});
    void pushHStack(RectF bounds, float spacing = 8.0f, UIEdgeInsets padding = {});
    [[nodiscard]] RectF nextSlot(float extentPrimary);
    [[nodiscard]] RectF remainingBounds() const noexcept;
    void popLayout();

    // Surfaces & Real-Game Skins
    void fadeScrim(Renderer2D& renderer,
                   RectF rect,
                   Color startColor,
                   Color endColor,
                   bool horizontal = true,
                   std::int16_t layer = 10) const;

    void skinnedPanel(Renderer2D& renderer,
                      RectF rect,
                      bool sculpted = false,
                      std::optional<Color> tint = std::nullopt,
                      bool withPattern = false,
                      std::int16_t layer = 20);

    void panel(Renderer2D& renderer,
               RectF rect,
               Color bg,
               Color border,
               float borderThickness = 1.0f,
               std::int16_t layer = 20) const;

    void card(Renderer2D& renderer,
              RectF rect,
              std::string_view title = {},
              std::string_view subtitle = {},
              std::int16_t layer = 20,
              bool chamfered = false,
              bool withShadow = true);

    void sectionHeader(Renderer2D& renderer,
                       RectF rect,
                       std::string_view title,
                       std::string_view rightMeta = {},
                       std::int16_t layer = 21);

    void divider(Renderer2D& renderer,
                 RectF rect,
                 Color color,
                 std::int16_t layer = 21) const;

    void text(Renderer2D& renderer,
              std::string_view str,
              RectF rect,
              float scale,
              Color color,
              HAlign hAlign = HAlign::Left,
              VAlign vAlign = VAlign::Center,
              std::int16_t layer = 22) const;

    void badge(Renderer2D& renderer,
               std::string_view str,
               Vec2 topLeft,
               float scale,
               Color bg,
               Color border,
               Color textColor,
               UIEdgeInsets pad = UIEdgeInsets::symmetric(10.0f, 4.0f),
               std::int16_t layer = 21) const;

    void keycap(Renderer2D& renderer,
                Vec2 topLeft,
                std::string_view keyLabel,
                std::string_view actionLabel = {},
                std::int16_t layer = 22);

    // Interactive Controls
    bool button(Renderer2D& renderer,
                std::uint64_t id,
                RectF rect,
                std::string_view label,
                float textScale = 1.0f,
                bool selected = false,
                std::optional<Color> accent = std::nullopt,
                std::int16_t layer = 20);

    bool buttonEx(Renderer2D& renderer,
                  std::uint64_t id,
                  RectF rect,
                  std::string_view label,
                  ButtonVariant variant,
                  UIIcon icon = UIIcon::None,
                  bool selected = false,
                  std::optional<Color> accent = std::nullopt,
                  std::int16_t layer = 20);

    bool toggle(Renderer2D& renderer,
                std::uint64_t id,
                RectF rect,
                std::string_view label,
                bool& value,
                float textScale = 1.0f,
                std::optional<Color> accent = std::nullopt,
                std::int16_t layer = 20);

    bool slider(Renderer2D& renderer,
                std::uint64_t id,
                RectF rect,
                std::string_view label,
                float& value,
                float minVal,
                float maxVal,
                std::string_view valueText = {},
                float textScale = 1.0f,
                std::optional<Color> accent = std::nullopt,
                std::int16_t layer = 20);

    void progressBar(Renderer2D& renderer,
                     RectF rect,
                     float ratio,
                     Color fill,
                     Color bg,
                     Color border,
                     std::int16_t layer = 20) const;

    void statBar(Renderer2D& renderer,
                 RectF rect,
                 float ratio,
                 float ghostRatio,
                 Color fillColor,
                 std::uint32_t segments = 0u,
                 float skewX = -0.14f,
                 std::int16_t layer = 20);

    void radialGauge(Renderer2D& renderer,
                     Vec2 center,
                     float radius,
                     float thickness,
                     float ratio,
                     std::string_view centerText,
                     std::string_view subLabel = {},
                     std::optional<Color> accent = std::nullopt,
                     std::int16_t layer = 21);

    bool tabBar(Renderer2D& renderer,
                std::uint64_t id,
                RectF rect,
                const std::vector<std::string_view>& labels,
                int& activeIndex,
                std::int16_t layer = 21);

    bool segmentedControl(Renderer2D& renderer,
                          std::uint64_t id,
                          RectF rect,
                          const std::vector<std::string_view>& options,
                          int& selectedIndex,
                          std::int16_t layer = 21);

    bool dropdown(Renderer2D& renderer,
                  std::uint64_t id,
                  RectF rect,
                  const std::vector<std::string_view>& options,
                  int& selectedIndex,
                  std::string_view label = {},
                  std::int16_t layer = 21);

    bool textInput(Renderer2D& renderer,
                   std::uint64_t id,
                   RectF rect,
                   std::string& value,
                   std::string_view placeholder = {},
                   std::size_t maxLen = 64u,
                   std::int16_t layer = 21);

    // Authentic Game UI (GTA / Palworld style: borderless active rows, radial wheel, sculpted ability slots)
    bool menuItem(Renderer2D& renderer,
                  std::uint64_t id,
                  RectF rect,
                  std::string_view label,
                  std::string_view rightValue = {},
                  UIIcon icon = UIIcon::None,
                  bool active = false,
                  std::int16_t layer = 22);

    bool menuCycle(Renderer2D& renderer,
                   std::uint64_t id,
                   RectF rect,
                   std::string_view label,
                   const std::vector<std::string_view>& options,
                   int& selectedIndex,
                   UIIcon icon = UIIcon::None,
                   std::int16_t layer = 22);

    bool radialWheel(Renderer2D& renderer,
                     std::uint64_t id,
                     Vec2 center,
                     float innerRadius,
                     float outerRadius,
                     const std::vector<RadialWheelItem>& items,
                     int& selectedIndex,
                     std::int16_t layer = 40);

    bool abilitySlot(Renderer2D& renderer,
                     std::uint64_t id,
                     RectF rect,
                     std::string_view keyLabel,
                     UIIcon icon,
                     float cooldownRatio = 0.0f,
                     int charges = -1,
                     bool active = false,
                     bool sculpted = false,
                     std::optional<Color> accent = std::nullopt,
                     std::int16_t layer = 22);

    // Scrollable Viewport
    RectF beginScrollView(Renderer2D& renderer,
                          std::uint64_t id,
                          RectF viewportRect,
                          float contentHeight,
                          std::int16_t layer = 20);
    void endScrollView(Renderer2D& renderer);

    // Overlays: Modals, Tooltips & Toast Notifications
    bool beginModal(Renderer2D& renderer,
                    std::uint64_t id,
                    std::string_view title,
                    float width,
                    float height,
                    bool& isOpen,
                    std::int16_t layer = 80);
    void endModal(Renderer2D& renderer);

    void tooltip(std::string text);
    void pushToast(std::string message, ToastKind kind = ToastKind::Info, float durationSeconds = 3.2f);
    void renderToasts(Renderer2D& renderer, std::int16_t layer = 110);

private:
    struct WidgetAnim {
        float hoverT = 0.0f;
        float pressT = 0.0f;
        float valueT = 0.0f;
        float sliderX = 0.0f;
        float sliderW = 0.0f;
        float scrollY = 0.0f;
        bool open = false;
    };

    struct ScrollState {
        std::uint64_t id = 0;
        RectF viewport{};
        float contentHeight = 0.0f;
        float scrollY = 0.0f;
        std::int16_t layer = 20;
    };

    struct ToastItem {
        std::string message;
        ToastKind kind = ToastKind::Info;
        float age = 0.0f;
        float duration = 3.0f;
    };

    WidgetAnim& animFor(std::uint64_t id, float initialValueT = 0.0f);
    void renderTooltip(Renderer2D& renderer);

    float vpW_ = 1280.0f;
    float vpH_ = 720.0f;
    float dt_ = 1.0f / 60.0f;
    float elapsed_ = 0.0f;
    float mouseX_ = 0.0f;
    float mouseY_ = 0.0f;
    float scrollYDelta_ = 0.0f;
    bool mouseDown_ = false;
    bool mousePressed_ = false;
    bool mouseReleased_ = false;
    bool backspacePressed_ = false;
    bool enterPressed_ = false;
    bool escapePressed_ = false;
    bool blockBaseInput_ = false;
    CoordinateSpace space_ = CoordinateSpace::ScreenTopLeft;
    std::uint64_t hotId_ = 0;
    std::uint64_t activeId_ = 0;
    std::uint64_t focusedTextId_ = 0;
    std::uint64_t openDropdownId_ = 0;

    std::vector<std::uint32_t> typedCodepoints_;
    std::vector<LayoutGroup> layoutStack_;
    std::vector<ScrollState> scrollStack_;
    std::unordered_map<std::uint64_t, WidgetAnim> anims_;
    std::vector<ToastItem> toasts_;
    std::string pendingTooltip_;
    RectF activePopupRect_{};
    bool modalActive_ = false;
    RectF modalContentBounds_{};

    UIFontSet fonts_{};
    UIAssetPack assets_{};
    mutable bool fontsReady_ = false;
};

} // namespace Matrix::UI
