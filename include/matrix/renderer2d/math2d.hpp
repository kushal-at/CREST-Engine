#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace Matrix {

namespace Math {

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kTwoPi = 6.28318530717958647692f;
inline constexpr float kDegToRad = kPi / 180.0f;
inline constexpr float kRadToDeg = 180.0f / kPi;

[[nodiscard]] constexpr float degToRad(float deg) noexcept { return deg * kDegToRad; }
[[nodiscard]] constexpr float radToDeg(float rad) noexcept { return rad * kRadToDeg; }
[[nodiscard]] constexpr float clamp01(float v) noexcept { return (v < 0.0f) ? 0.0f : ((v > 1.0f) ? 1.0f : v); }
[[nodiscard]] constexpr float lerp(float a, float b, float t) noexcept { return a + (b - a) * t; }

[[nodiscard]] constexpr float inverseLerp(float a, float b, float val) noexcept {
    const float span = b - a;
    return (span > 1e-6f || span < -1e-6f) ? clamp01((val - a) / span) : 0.0f;
}

[[nodiscard]] constexpr float smoothstep(float edge0, float edge1, float x) noexcept {
    const float t = inverseLerp(edge0, edge1, x);
    return t * t * (3.0f - 2.0f * t);
}

[[nodiscard]] inline float damp(float current, float target, float lambda, float dt) noexcept {
    return lerp(current, target, 1.0f - std::exp(-std::max(0.0f, lambda) * std::max(0.0f, dt)));
}

[[nodiscard]] inline float moveTowards(float current, float target, float maxDelta) noexcept {
    const float diff = target - current;
    if (std::abs(diff) <= maxDelta) return target;
    return current + ((diff > 0.0f) ? maxDelta : -maxDelta);
}

[[nodiscard]] inline float wrapAngle(float radians) noexcept {
    float r = std::fmod(radians + kPi, kTwoPi);
    if (r < 0.0f) r += kTwoPi;
    return r - kPi;
}

[[nodiscard]] inline float angleDiff(float fromRad, float toRad) noexcept {
    return wrapAngle(toRad - fromRad);
}

} // namespace Math

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Vec2() noexcept = default;
    constexpr Vec2(float px, float py) noexcept : x(px), y(py) {}

    constexpr Vec2 operator+(Vec2 rhs) const noexcept { return {x + rhs.x, y + rhs.y}; }
    constexpr Vec2 operator-(Vec2 rhs) const noexcept { return {x - rhs.x, y - rhs.y}; }
    constexpr Vec2 operator-() const noexcept { return {-x, -y}; }
    constexpr Vec2 operator*(float s) const noexcept { return {x * s, y * s}; }
    constexpr Vec2 operator/(float s) const noexcept { return {x / s, y / s}; }

    constexpr Vec2& operator+=(Vec2 rhs) noexcept { x += rhs.x; y += rhs.y; return *this; }
    constexpr Vec2& operator-=(Vec2 rhs) noexcept { x -= rhs.x; y -= rhs.y; return *this; }
    constexpr Vec2& operator*=(float s) noexcept { x *= s; y *= s; return *this; }
    constexpr Vec2& operator/=(float s) noexcept { x /= s; y /= s; return *this; }

    [[nodiscard]] static constexpr float dot(Vec2 a, Vec2 b) noexcept { return a.x * b.x + a.y * b.y; }
    [[nodiscard]] constexpr float lengthSq() const noexcept { return x * x + y * y; }
    [[nodiscard]] float length() const noexcept { return std::sqrt(lengthSq()); }
    [[nodiscard]] static float distance(Vec2 a, Vec2 b) noexcept { return (b - a).length(); }
    [[nodiscard]] static constexpr float distanceSq(Vec2 a, Vec2 b) noexcept { return (b - a).lengthSq(); }
    [[nodiscard]] static constexpr Vec2 lerp(Vec2 a, Vec2 b, float t) noexcept {
        return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
    }

    [[nodiscard]] Vec2 normalized(Vec2 fallback = {1.0f, 0.0f}) const noexcept {
        const float len = length();
        return (len > 1e-6f) ? (*this / len) : fallback;
    }

    [[nodiscard]] Vec2 clampLength(float maxLen) const noexcept {
        const float sq = lengthSq();
        if (sq > maxLen * maxLen && sq > 1e-12f) {
            return *this * (maxLen / std::sqrt(sq));
        }
        return *this;
    }
};

struct RectF {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;

    [[nodiscard]] constexpr float right() const noexcept { return x + width; }
    [[nodiscard]] constexpr float bottom() const noexcept { return y + height; }
    [[nodiscard]] constexpr Vec2 center() const noexcept { return {x + width * 0.5f, y + height * 0.5f}; }
    [[nodiscard]] constexpr Vec2 size() const noexcept { return {width, height}; }

    [[nodiscard]] constexpr bool contains(float px, float py) const noexcept {
        return px >= x && px <= (x + width) && py >= y && py <= (y + height);
    }
    [[nodiscard]] constexpr bool contains(Vec2 p) const noexcept { return contains(p.x, p.y); }
    [[nodiscard]] constexpr bool intersects(const RectF& o) const noexcept {
        return x < o.right() && right() > o.x && y < o.bottom() && bottom() > o.y;
    }
    [[nodiscard]] constexpr RectF expanded(float pad) const noexcept {
        return {x - pad, y - pad, width + pad * 2.0f, height + pad * 2.0f};
    }
};

struct Color {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;

    [[nodiscard]] constexpr Color withAlpha(float newAlpha) const noexcept { return {r, g, b, newAlpha}; }
    [[nodiscard]] static constexpr Color lerp(Color c0, Color c1, float t) noexcept {
        return {
            c0.r + (c1.r - c0.r) * t,
            c0.g + (c1.g - c0.g) * t,
            c0.b + (c1.b - c0.b) * t,
            c0.a + (c1.a - c0.a) * t,
        };
    }

    static constexpr Color white() noexcept { return {1.0f, 1.0f, 1.0f, 1.0f}; }
    static constexpr Color black() noexcept { return {0.0f, 0.0f, 0.0f, 1.0f}; }
    static constexpr Color transparent() noexcept { return {0.0f, 0.0f, 0.0f, 0.0f}; }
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
