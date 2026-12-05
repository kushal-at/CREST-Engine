#pragma once

#include "matrix/core/result.hpp"
#include "matrix/renderer2d/math2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Matrix::UI {

enum class FontHAlign : std::uint8_t {
    Left = 0,
    Center = 1,
    Right = 2
};

enum class FontVAlign : std::uint8_t {
    Top = 0,
    Center = 1,
    Bottom = 2
};

struct UIFontDesc {
    std::string familyName = "Segoe UI";
    std::string ttfPath;
    float pixelSize = 18.0f;
    int weight = 500; // 400=Regular, 600=Semibold, 700=Bold
    bool italic = false;
    bool tabularNumbers = false;
    // Atlas resolution multiplier; logical font metrics remain in pixelSize units.
    std::uint32_t rasterScale = 1;
    bool forceBuiltinFallback = false;
};

struct UIGlyph {
    RectF uv{};
    float width = 0.0f;
    float height = 0.0f;
    float bearingX = 0.0f;
    float bearingY = 0.0f;
    float advanceX = 0.0f;
    bool valid = false;
};

/// Antialiased TrueType-backed GPU font atlas with kerning, tabular numerals, and ellipsis truncation.
class UIFont {
public:
    UIFont() = default;
    ~UIFont();

    UIFont(const UIFont&) = delete;
    UIFont& operator=(const UIFont&) = delete;
    UIFont(UIFont&&) noexcept = default;
    UIFont& operator=(UIFont&&) noexcept = default;

    Result<void> initialize(Renderer2D& renderer, const UIFontDesc& desc);
    void shutdown(Renderer2D* renderer = nullptr) noexcept;

    [[nodiscard]] bool isValid() const noexcept { return atlas_.isValid(); }
    [[nodiscard]] float pixelSize() const noexcept { return desc_.pixelSize; }
    [[nodiscard]] float ascent() const noexcept { return ascent_; }
    [[nodiscard]] float descent() const noexcept { return descent_; }
    [[nodiscard]] float lineHeight() const noexcept { return lineHeight_; }
    [[nodiscard]] const Texture2D& atlasTexture() const noexcept { return atlas_; }

    [[nodiscard]] Vec2 measure(std::string_view text,
                               float scale = 1.0f,
                               float letterSpacing = 0.0f) const noexcept;
    [[nodiscard]] const UIGlyph* findGlyph(std::uint32_t codepoint) const noexcept;

    [[nodiscard]] std::string fitWithEllipsis(std::string_view text,
                                              float maxWidth,
                                              float scale = 1.0f,
                                              float letterSpacing = 0.0f) const;

    void draw(Renderer2D& renderer,
              std::string_view text,
              Vec2 topLeft,
              Color color,
              std::int16_t layer = 22,
              float scale = 1.0f,
              float letterSpacing = 0.0f,
              bool dropShadow = false) const;

    void drawAligned(Renderer2D& renderer,
                     std::string_view text,
                     RectF bounds,
                     FontHAlign hAlign,
                     FontVAlign vAlign,
                     Color color,
                     std::int16_t layer = 22,
                     float scale = 1.0f,
                     float letterSpacing = 0.0f,
                     bool dropShadow = false,
                     bool truncateEllipsis = true) const;

private:
    float kerningOffset(std::uint32_t prevCp, std::uint32_t currCp) const noexcept;

    UIFontDesc desc_{};
    Texture2D atlas_{};
    std::shared_ptr<const bool> rendererAlive_;
    float ascent_ = 14.0f;
    float descent_ = 4.0f;
    float lineHeight_ = 20.0f;
    std::vector<UIGlyph> asciiGlyphs_; // codepoints 32..126
    UIGlyph ellipsisGlyph_{};
    std::unordered_map<std::uint64_t, float> kerning_;
};

/// Cohesive multi-role font family matching real AAA game typography hierarchy.
struct UIFontSet {
    UIFont display;  // Large titles / hero numerals (e.g. 34px Bold)
    UIFont heading;  // Card titles / section headers (e.g. 21px Semibold)
    UIFont body;     // Standard UI controls / paragraphs (e.g. 16px Semibold)
    UIFont caption;  // Helper labels / micro metadata (e.g. 13px Regular)
    UIFont mono;     // Tabular telemetry / FPS / keycaps / timers (e.g. 15px Mono)

    Result<void> initializeDefaults(Renderer2D& renderer);
    void shutdown(Renderer2D* renderer = nullptr) noexcept;
    [[nodiscard]] bool isValid() const noexcept {
        return display.isValid() && heading.isValid() && body.isValid() && caption.isValid() && mono.isValid();
    }
    [[nodiscard]] bool isBoundTo(const Renderer2D& renderer) const noexcept;

private:
    std::shared_ptr<const bool> boundAliveToken_;
    const Renderer2D* boundRendererPtr_ = nullptr;
};

} // namespace Matrix::UI
