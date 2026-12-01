#pragma once

#include "matrix/renderer2d/math2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"

#include <vector>

namespace Matrix {

struct PointLight2D {
    Vec2 position{0.0f, 0.0f};
    float radius = 180.0f;
    Color color = Color::amber();
    float intensity = 0.7f;
};

struct ScreenEffects2D {
    float shakeTimer = 0.0f;
    float shakeIntensity = 0.0f;
    float fadeAlpha = 0.0f; // 0 = transparent, 1 = opaque fadeColor
    Color fadeColor = Color::black();

    void triggerShake(float duration, float intensity) noexcept {
        shakeTimer = duration;
        shakeIntensity = intensity;
    }

    [[nodiscard]] Vec2 updateShakeOffset(float dt, std::uint64_t frameIndex) noexcept;
};

class Lighting2D {
public:
    Color ambientColor{0.1f, 0.12f, 0.18f, 0.45f};
    std::vector<PointLight2D> lights;

    void renderLightsOverlay(Renderer2D& renderer, const Camera2D& cam, std::int16_t layer = 15) const;
};

} // namespace Matrix
