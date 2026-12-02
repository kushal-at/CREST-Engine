#pragma once

#include "matrix/math/math3d.hpp"
#include "matrix/renderer2d/math2d.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace Matrix::FrostCrest {

enum class EasingKind : std::uint8_t {
    Linear = 0,
    EaseInQuad = 1,
    EaseOutQuad = 2,
    EaseInOutCubic = 3,
    EaseOutBack = 4,
    Bounce = 5
};

[[nodiscard]] inline float evaluateEasing(EasingKind kind, float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    switch (kind) {
    case EasingKind::Linear:
        return u;
    case EasingKind::EaseInQuad:
        return u * u;
    case EasingKind::EaseOutQuad: {
        const float inv = 1.0f - u;
        return 1.0f - inv * inv;
    }
    case EasingKind::EaseInOutCubic:
        return (u < 0.5f) ? (4.0f * u * u * u) : (1.0f - std::pow(-2.0f * u + 2.0f, 3.0f) * 0.5f);
    case EasingKind::EaseOutBack: {
        constexpr float c1 = 1.70158f;
        constexpr float c3 = c1 + 1.0f;
        const float d = u - 1.0f;
        return 1.0f + c3 * d * d * d + c1 * d * d;
    }
    case EasingKind::Bounce: {
        const float inv = 1.0f - u;
        float b = 0.0f;
        if (inv < 1.0f / 2.75f) {
            b = 7.5625f * inv * inv;
        } else if (inv < 2.0f / 2.75f) {
            const float x = inv - 1.5f / 2.75f;
            b = 7.5625f * x * x + 0.75f;
        } else if (inv < 2.5f / 2.75f) {
            const float x = inv - 2.25f / 2.75f;
            b = 7.5625f * x * x + 0.9375f;
        } else {
            const float x = inv - 2.625f / 2.75f;
            b = 7.5625f * x * x + 0.984375f;
        }
        return 1.0f - b;
    }
    }
    return u;
}

/// Fast deterministic Xorshift32 PRNG for lock-free per-particle randomness.
struct FastRng {
    std::uint32_t state = 0x9E3779B9u;

    constexpr void seed(std::uint32_t s) noexcept {
        state = (s == 0u) ? 0x6D2B79F5u : s;
    }

    constexpr std::uint32_t nextU32() noexcept {
        std::uint32_t x = state;
        x ^= x << 13u;
        x ^= x >> 17u;
        x ^= x << 5u;
        state = x;
        return x;
    }

    [[nodiscard]] constexpr float next01() noexcept {
        return static_cast<float>(nextU32() >> 8u) * (1.0f / 16777216.0f);
    }

    [[nodiscard]] constexpr float range(float minV, float maxV) noexcept {
        return minV + (maxV - minV) * next01();
    }

    [[nodiscard]] constexpr Vec3 rangeVec3(Vec3 minV, Vec3 maxV) noexcept {
        return {range(minV.x, maxV.x), range(minV.y, maxV.y), range(minV.z, maxV.z)};
    }
};

struct RandomRangeFloat {
    float min = 0.0f;
    float max = 0.0f;

    [[nodiscard]] constexpr float sample(FastRng& rng) const noexcept {
        return (min == max) ? min : rng.range(min, max);
    }
};

struct RandomRangeVec3 {
    Vec3 min{0.0f, 0.0f, 0.0f};
    Vec3 max{0.0f, 0.0f, 0.0f};

    [[nodiscard]] constexpr Vec3 sample(FastRng& rng) const noexcept {
        return rng.rangeVec3(min, max);
    }
};

/// 4-stop normalized lifetime color gradient evaluated branchlessly.
struct ColorGradient4 {
    std::array<Color, 4> colors{
        Color::white(), Color::white(), Color::white(), Color{1.0f, 1.0f, 1.0f, 0.0f}
    };
    std::array<float, 4> stops{0.0f, 0.25f, 0.70f, 1.0f};

    [[nodiscard]] Color evaluate(float normLife) const noexcept {
        const float t = std::clamp(normLife, 0.0f, 1.0f);
        if (t <= stops[0]) return colors[0];
        for (std::size_t i = 0; i < 3u; ++i) {
            if (t <= stops[i + 1u]) {
                const float span = std::max(1e-5f, stops[i + 1u] - stops[i]);
                return Color::lerp(colors[i], colors[i + 1u], (t - stops[i]) / span);
            }
        }
        return colors[3];
    }
};

/// 4-keyframe 1D F-Curve evaluator (e.g., scale/alpha/width over normalized particle lifetime).
struct FCurve4 {
    std::array<float, 4> values{1.0f, 1.0f, 1.0f, 0.0f};
    std::array<float, 4> times{0.0f, 0.25f, 0.75f, 1.0f};

    [[nodiscard]] float evaluate(float normLife) const noexcept {
        const float t = std::clamp(normLife, 0.0f, 1.0f);
        if (t <= times[0]) return values[0];
        for (std::size_t i = 0; i < 3u; ++i) {
            if (t <= times[i + 1u]) {
                const float span = std::max(1e-5f, times[i + 1u] - times[i]);
                const float alpha = (t - times[i]) / span;
                return values[i] + (values[i + 1u] - values[i]) * alpha;
            }
        }
        return values[3];
    }
};

/// Pre-baked 8x8x8 3D Curl Noise lookup table inspired by Effekseer::LightCurlNoise.
/// Evaluates divergence-free turbulence in ~15 instructions via bitmasked indexing.
class LightCurlNoise3D {
public:
    static constexpr std::uint32_t kGridSize = 8u;
    static constexpr std::uint32_t kMask = kGridSize - 1u;

    explicit LightCurlNoise3D(std::uint32_t seed = 1337u, float scale = 0.35f) noexcept;

    [[nodiscard]] Vec3 sample(Vec3 worldPos) const noexcept;
    [[nodiscard]] float scale() const noexcept { return scale_; }

private:
    float scale_ = 0.35f;
    // Packed quantized XYZ int8 vectors (stride 3 floats pre-unpacked for L1 speed: 512 * 12B = 6KB!)
    std::array<Vec3, kGridSize * kGridSize * kGridSize> table_{};
};

} // namespace Matrix::FrostCrest
