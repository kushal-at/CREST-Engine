#pragma once

#include "matrix/math/math3d.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Matrix {

class Camera3D {
public:
    Vec3 position{0.0f, 3.0f, -8.0f};
    float yawRadians = 0.0f;
    float pitchRadians = 0.25f;
    float fovDegrees = 60.0f;
    float nearPlane = 0.1f;
    float farPlane = 400.0f;

    void setViewport(std::uint32_t width, std::uint32_t height) noexcept {
        viewportWidth_ = std::max(1u, width);
        viewportHeight_ = std::max(1u, height);
    }

    [[nodiscard]] std::uint32_t viewportWidth() const noexcept { return viewportWidth_; }
    [[nodiscard]] std::uint32_t viewportHeight() const noexcept { return viewportHeight_; }
    [[nodiscard]] float aspectRatio() const noexcept {
        return static_cast<float>(viewportWidth_) / static_cast<float>(std::max(1u, viewportHeight_));
    }

    [[nodiscard]] Vec3 forward() const noexcept {
        const float cp = std::cos(pitchRadians);
        return Vec3{
            std::sin(yawRadians) * cp,
            -std::sin(pitchRadians),
            std::cos(yawRadians) * cp,
        }.normalized({0.0f, 0.0f, 1.0f});
    }

    [[nodiscard]] Vec3 right() const noexcept {
        return Vec3::cross({0.0f, 1.0f, 0.0f}, forward()).normalized({1.0f, 0.0f, 0.0f});
    }

    [[nodiscard]] Vec3 up() const noexcept {
        return Vec3::cross(forward(), right()).normalized({0.0f, 1.0f, 0.0f});
    }

    [[nodiscard]] Mat4 viewMatrix() const noexcept {
        return Math3D::lookAtLH(position, position + forward(), {0.0f, 1.0f, 0.0f});
    }

    [[nodiscard]] Mat4 projectionMatrix() const noexcept {
        constexpr float kDegToRad = 3.14159265359f / 180.0f;
        return Math3D::perspectiveFovLH(fovDegrees * kDegToRad, aspectRatio(), nearPlane, farPlane);
    }

    [[nodiscard]] Mat4 viewProjectionMatrix() const noexcept {
        return projectionMatrix() * viewMatrix();
    }

    [[nodiscard]] Frustum3D frustum() const noexcept {
        return Frustum3D::fromViewProj(viewProjectionMatrix());
    }

private:
    std::uint32_t viewportWidth_ = 1280;
    std::uint32_t viewportHeight_ = 720;
};

} // namespace Matrix
