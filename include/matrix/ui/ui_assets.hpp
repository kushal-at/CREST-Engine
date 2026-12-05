#pragma once

#include "matrix/core/result.hpp"
#include "matrix/renderer2d/math2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"
#include "matrix/renderer2d/texture.hpp"

#include <array>
#include <cstdint>
#include <memory>

namespace Matrix::UI {

enum class UIAssetIcon : std::uint8_t {
    Crosshair = 0,
    Gear,
    Shield,
    Play,
    Speaker,
    Mute,
    Lock,
    Trophy,
    Star,
    Check,
    Warning,
    Search,
    User,
    Sword,
    Rifle,
    Heart,
    Bolt,
    Compass,
    Layers,
    Close,
    Count
};

/// Crisp 4x-supersampled procedural GPU UI textures: sculpted 9-slice game frames,
/// 128px multi-layered icon atlas, beveled keycaps, atmospheric backdrop art, and micro-patterns.
class UIAssetPack {
public:
    UIAssetPack() = default;
    ~UIAssetPack();

    UIAssetPack(const UIAssetPack&) = delete;
    UIAssetPack& operator=(const UIAssetPack&) = delete;
    UIAssetPack(UIAssetPack&&) noexcept = default;
    UIAssetPack& operator=(UIAssetPack&&) noexcept = default;

    Result<void> initialize(Renderer2D& renderer);
    void shutdown(Renderer2D* renderer = nullptr) noexcept;

    [[nodiscard]] bool isValid() const noexcept {
        return iconAtlas_.isValid() && frameTactical_.isValid() && frameSculpted_.isValid();
    }
    [[nodiscard]] bool isBoundTo(const Renderer2D& renderer) const noexcept;

    [[nodiscard]] const Texture2D& iconAtlas() const noexcept { return iconAtlas_; }
    [[nodiscard]] const Texture2D& frameTactical() const noexcept { return frameTactical_; }
    [[nodiscard]] const Texture2D& frameSculpted() const noexcept { return frameSculpted_; }
    [[nodiscard]] const Texture2D& keycapSkin() const noexcept { return keycapSkin_; }
    [[nodiscard]] const Texture2D& techPattern() const noexcept { return techPattern_; }
    [[nodiscard]] const Texture2D& radialGlow() const noexcept { return radialGlow_; }
    [[nodiscard]] const Texture2D& backdropArt() const noexcept { return backdropArt_; }

    [[nodiscard]] RectF iconUv(UIAssetIcon icon) const noexcept;

    /// Authored isometric mission illustration; no allocations or GPU uploads during drawing.
    void drawCitadel(Renderer2D& renderer, RectF bounds, float timeSeconds = 0.0f,
                     std::int16_t layer = 0) const;

    bool drawRelay(Renderer2D& renderer, std::string_view name, RectF rect,
                   Color tint = Color::white(), std::int16_t layer = 24) const;

    void drawIcon(Renderer2D& renderer,
                  UIAssetIcon icon,
                  Vec2 center,
                  float size,
                  Color tint = Color::white(),
                  std::int16_t layer = 24,
                  bool dropShadow = false) const;

    void drawTacticalFrame(Renderer2D& renderer,
                           RectF rect,
                           Color tint = Color::white(),
                           std::int16_t layer = 20) const;

    void drawSculptedFrame(Renderer2D& renderer,
                           RectF rect,
                           Color tint = Color::white(),
                           std::int16_t layer = 20) const;

    void drawKeycapSkin(Renderer2D& renderer,
                        RectF rect,
                        Color tint = Color::white(),
                        std::int16_t layer = 22) const;

private:
    Texture2D relayAtlas_{};
    Texture2D iconAtlas_{};
    Texture2D frameTactical_{};
    Texture2D frameSculpted_{};
    Texture2D keycapSkin_{};
    Texture2D techPattern_{};
    Texture2D radialGlow_{};
    Texture2D backdropArt_{};

    std::shared_ptr<const bool> rendererAlive_;
    const Renderer2D* boundRendererPtr_ = nullptr;
};

} // namespace Matrix::UI
