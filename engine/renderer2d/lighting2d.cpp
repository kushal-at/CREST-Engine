#include "matrix/renderer2d/lighting2d.hpp"

#include <algorithm>
#include <cmath>

namespace Matrix {

Vec2 ScreenEffects2D::updateShakeOffset(float dt, std::uint64_t frameIndex) noexcept {
    if (shakeTimer <= 0.0f) {
        return {0.0f, 0.0f};
    }
    shakeTimer = std::max(0.0f, shakeTimer - dt);
    const float phase = static_cast<float>(frameIndex) * 1.73205f;
    return {std::sin(phase * 3.1f) * shakeIntensity,
            std::cos(phase * 4.7f) * shakeIntensity};
}

void Lighting2D::renderLightsOverlay(Renderer2D& renderer, const Camera2D& cam, std::int16_t layer) const {
    const float w = static_cast<float>(cam.viewportWidth) / std::max(0.1f, cam.zoom);
    const float h = static_cast<float>(cam.viewportHeight) / std::max(0.1f, cam.zoom);
    if (ambientColor.a > 0.01f) {
        renderer.drawQuad(cam.position, {w, h}, ambientColor, 0.0f, layer);
    }
    const Texture2D lightTex =
        renderer.radialLightTexture().isValid() ? renderer.radialLightTexture() : renderer.whiteTexture();
    for (const auto& light : lights) {
        Color glow = light.color;
        glow.a = std::clamp(light.intensity * 0.65f, 0.0f, 1.0f);
        SpriteDesc s;
        s.texture = lightTex;
        s.position = light.position;
        s.size = {light.radius * 2.0f, light.radius * 2.0f};
        s.color = glow;
        s.layer = static_cast<std::int16_t>(layer + 1);
        renderer.drawSprite(s);
    }
}

} // namespace Matrix
