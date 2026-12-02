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

    /// Projects a 3D world point to 2D top-left screen pixels. Returns false if behind near plane.
    [[nodiscard]] bool worldToScreen(Vec3 worldPos,
                                     Vec2& outScreenPx,
                                     float* outNdcZ = nullptr) const noexcept {
        const Mat4 vp = viewProjectionMatrix();
        const float cx = vp.m[0] * worldPos.x + vp.m[4] * worldPos.y + vp.m[8] * worldPos.z + vp.m[12];
        const float cy = vp.m[1] * worldPos.x + vp.m[5] * worldPos.y + vp.m[9] * worldPos.z + vp.m[13];
        const float cz = vp.m[2] * worldPos.x + vp.m[6] * worldPos.y + vp.m[10] * worldPos.z + vp.m[14];
        const float cw = vp.m[3] * worldPos.x + vp.m[7] * worldPos.y + vp.m[11] * worldPos.z + vp.m[15];
        if (cw <= 1e-4f) {
            return false;
        }
        const float invW = 1.0f / cw;
        const float ndcX = cx * invW;
        const float ndcY = cy * invW;
        const float ndcZ = cz * invW;
        if (ndcZ < 0.0f || ndcZ > 1.0f) {
            return false;
        }
        outScreenPx.x = (ndcX * 0.5f + 0.5f) * static_cast<float>(viewportWidth_);
        outScreenPx.y = (0.5f - ndcY * 0.5f) * static_cast<float>(viewportHeight_);
        if (outNdcZ != nullptr) {
            *outNdcZ = ndcZ;
        }
        return true;
    }

    /// Generates a normalized 3D world ray from 2D top-left screen pixels.
    void screenToWorldRay(Vec2 screenPx, Vec3& outOrigin, Vec3& outDir) const noexcept {
        const float w = static_cast<float>(std::max(1u, viewportWidth_));
        const float h = static_cast<float>(std::max(1u, viewportHeight_));
        const float ndcX = (screenPx.x / w) * 2.0f - 1.0f;
        const float ndcY = 1.0f - (screenPx.y / h) * 2.0f;
        const float halfFovRad = fovDegrees * (3.14159265359f / 360.0f);
        const float tanHalf = std::tan(std::clamp(halfFovRad, 0.02f, 1.5f));
        outOrigin = position;
        outDir = (forward() + right() * (ndcX * aspectRatio() * tanHalf) + up() * (ndcY * tanHalf)).normalized();
    }

private:
    std::uint32_t viewportWidth_ = 1280;
    std::uint32_t viewportHeight_ = 720;
};

} // namespace Matrix
