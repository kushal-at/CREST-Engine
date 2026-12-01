#pragma once

#include "matrix/renderer2d/math2d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Matrix {

/// 2D orthographic camera supporting pan, zoom, rotation, pixel-perfect snapping, and bounds.
class Camera2D {
public:
    Vec2 position{0.0f, 0.0f};
    float zoom = 1.0f;
    float rotationRadians = 0.0f;
    std::uint32_t viewportWidth = 1280;
    std::uint32_t viewportHeight = 720;
    bool pixelPerfect = false;

    bool hasBounds = false;
    Vec2 minBounds{-10000.0f, -10000.0f};
    Vec2 maxBounds{10000.0f, 10000.0f};

    void setViewport(std::uint32_t width, std::uint32_t height) noexcept {
        viewportWidth = std::max(1u, width);
        viewportHeight = std::max(1u, height);
    }

    void clampToBounds() noexcept {
        if (!hasBounds) {
            return;
        }
        const float safeZoom = std::max(0.01f, zoom);
        const float halfW = (static_cast<float>(viewportWidth) * 0.5f) / safeZoom;
        const float halfH = (static_cast<float>(viewportHeight) * 0.5f) / safeZoom;
        if (maxBounds.x - minBounds.x >= 2.0f * halfW) {
            position.x = std::clamp(position.x, minBounds.x + halfW, maxBounds.x - halfW);
        } else {
            position.x = (minBounds.x + maxBounds.x) * 0.5f;
        }
        if (maxBounds.y - minBounds.y >= 2.0f * halfH) {
            position.y = std::clamp(position.y, minBounds.y + halfH, maxBounds.y - halfH);
        } else {
            position.y = (minBounds.y + maxBounds.y) * 0.5f;
        }
    }

    [[nodiscard]] Mat4 viewProjectionMatrix() const noexcept {
        const float safeZoom = std::max(0.01f, zoom);
        const float halfW = static_cast<float>(viewportWidth) * 0.5f;
        const float halfH = static_cast<float>(viewportHeight) * 0.5f;

        Vec2 camPos = position;
        if (pixelPerfect) {
            camPos.x = std::round(camPos.x * safeZoom) / safeZoom;
            camPos.y = std::round(camPos.y * safeZoom) / safeZoom;
        }

        // Y-down 2D world coordinates centered around `position`
        const Mat4 proj = Mat4::ortho(-halfW, halfW, halfH, -halfH, -1.0f, 1.0f);

        const float c = std::cos(-rotationRadians);
        const float s = std::sin(-rotationRadians);

        Mat4 view = Mat4::identity();
        view.m[0] = c * safeZoom;
        view.m[1] = s * safeZoom;
        view.m[4] = -s * safeZoom;
        view.m[5] = c * safeZoom;
        view.m[12] = -(camPos.x * c - camPos.y * s) * safeZoom;
        view.m[13] = -(camPos.x * s + camPos.y * c) * safeZoom;

        return proj * view;
    }

    [[nodiscard]] Vec2 screenToWorld(Vec2 screenPos) const noexcept {
        const float safeZoom = std::max(0.01f, zoom);
        const float halfW = static_cast<float>(viewportWidth) * 0.5f;
        const float halfH = static_cast<float>(viewportHeight) * 0.5f;
        const float dx = (screenPos.x - halfW) / safeZoom;
        const float dy = (screenPos.y - halfH) / safeZoom;
        const float c = std::cos(rotationRadians);
        const float s = std::sin(rotationRadians);
        return {position.x + (dx * c - dy * s), position.y + (dx * s + dy * c)};
    }

    [[nodiscard]] Vec2 worldToScreen(Vec2 worldPos) const noexcept {
        const float safeZoom = std::max(0.01f, zoom);
        const float halfW = static_cast<float>(viewportWidth) * 0.5f;
        const float halfH = static_cast<float>(viewportHeight) * 0.5f;
        const float dx = worldPos.x - position.x;
        const float dy = worldPos.y - position.y;
        const float c = std::cos(-rotationRadians);
        const float s = std::sin(-rotationRadians);
        return {halfW + (dx * c - dy * s) * safeZoom, halfH + (dx * s + dy * c) * safeZoom};
    }
};

} // namespace Matrix
