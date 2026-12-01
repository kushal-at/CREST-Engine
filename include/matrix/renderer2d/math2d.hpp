#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace Matrix {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Vec2() noexcept = default;
    constexpr Vec2(float px, float py) noexcept : x(px), y(py) {}

    constexpr Vec2 operator+(Vec2 rhs) const noexcept { return {x + rhs.x, y + rhs.y}; }
    constexpr Vec2 operator-(Vec2 rhs) const noexcept { return {x - rhs.x, y - rhs.y}; }
    constexpr Vec2 operator*(float s) const noexcept { return {x * s, y * s}; }
    constexpr Vec2 operator/(float s) const noexcept { return {x / s, y / s}; }
};

struct RectF {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

struct Color {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;

    static constexpr Color white() noexcept { return {1.0f, 1.0f, 1.0f, 1.0f}; }
    static constexpr Color black() noexcept { return {0.0f, 0.0f, 0.0f, 1.0f}; }
    static constexpr Color red() noexcept { return {1.0f, 0.25f, 0.25f, 1.0f}; }
    static constexpr Color green() noexcept { return {0.25f, 0.9f, 0.45f, 1.0f}; }
    static constexpr Color blue() noexcept { return {0.25f, 0.55f, 1.0f, 1.0f}; }
    static constexpr Color cyan() noexcept { return {0.2f, 0.85f, 0.95f, 1.0f}; }
    static constexpr Color amber() noexcept { return {1.0f, 0.75f, 0.2f, 1.0f}; }

    static constexpr Color fromRgba8(std::uint8_t pr,
                                     std::uint8_t pg,
                                     std::uint8_t pb,
                                     std::uint8_t pa = 255) noexcept {
        return {static_cast<float>(pr) / 255.0f,
                static_cast<float>(pg) / 255.0f,
                static_cast<float>(pb) / 255.0f,
                static_cast<float>(pa) / 255.0f};
    }

    [[nodiscard]] std::uint32_t toPackedRgba8() const noexcept {
        auto toByte = [](float v) -> std::uint32_t {
            const float clamped = std::clamp(v, 0.0f, 1.0f);
            return static_cast<std::uint32_t>(clamped * 255.0f + 0.5f);
        };
        const std::uint32_t rb = toByte(r);
        const std::uint32_t gb = toByte(g);
        const std::uint32_t bb = toByte(b);
        const std::uint32_t ab = toByte(a);
        return rb | (gb << 8u) | (bb << 16u) | (ab << 24u);
    }
};

/// Column-major 4x4 matrix compatible with HLSL `float4x4` and `mul(float4, mat)`.
struct Mat4 {
    std::array<float, 16> m{};

    static constexpr Mat4 identity() noexcept {
        Mat4 out{};
        out.m = {
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f,
        };
        return out;
    }

    static constexpr Mat4 ortho(float left,
                                float right,
                                float bottom,
                                float top,
                                float nearZ = -1.0f,
                                float farZ = 1.0f) noexcept {
        Mat4 out{};
        const float rl = right - left;
        const float tb = top - bottom;
        const float fn = farZ - nearZ;
        out.m[0] = 2.0f / rl;
        out.m[5] = 2.0f / tb;
        out.m[10] = 1.0f / fn;
        out.m[12] = -(right + left) / rl;
        out.m[13] = -(top + bottom) / tb;
        out.m[14] = -nearZ / fn;
        out.m[15] = 1.0f;
        return out;
    }

    [[nodiscard]] Mat4 operator*(const Mat4& rhs) const noexcept {
        Mat4 out{};
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                float sum = 0.0f;
                for (int k = 0; k < 4; ++k) {
                    sum += m[static_cast<std::size_t>(k * 4 + row)] *
                           rhs.m[static_cast<std::size_t>(col * 4 + k)];
                }
                out.m[static_cast<std::size_t>(col * 4 + row)] = sum;
            }
        }
        return out;
    }
};

} // namespace Matrix
