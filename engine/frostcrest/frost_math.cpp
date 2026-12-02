#include "matrix/frostcrest/frost_math.hpp"

#include <cmath>

namespace Matrix::FrostCrest {

namespace {

float hash3(std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint32_t seed) noexcept {
    std::uint32_t h = x * 374761393u + y * 668265263u + z * 2147483647u + seed * 1597334677u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h ^= (h >> 16u);
    return (static_cast<float>(h & 0xFFFFu) / 32767.5f) - 1.0f;
}

float valueNoisePeriodic(int ix, int iy, int iz, float fx, float fy, float fz,
                         std::uint32_t seed, int period) noexcept {
    const auto wrap = [period](int v) -> std::uint32_t {
        int m = v % period;
        if (m < 0) m += period;
        return static_cast<std::uint32_t>(m);
    };
    const std::uint32_t x0 = wrap(ix);
    const std::uint32_t y0 = wrap(iy);
    const std::uint32_t z0 = wrap(iz);
    const std::uint32_t x1 = wrap(ix + 1);
    const std::uint32_t y1 = wrap(iy + 1);
    const std::uint32_t z1 = wrap(iz + 1);

    const float u = fx * fx * (3.0f - 2.0f * fx);
    const float v = fy * fy * (3.0f - 2.0f * fy);
    const float w = fz * fz * (3.0f - 2.0f * fz);

    const float c000 = hash3(x0, y0, z0, seed);
    const float c100 = hash3(x1, y0, z0, seed);
    const float c010 = hash3(x0, y1, z0, seed);
    const float c110 = hash3(x1, y1, z0, seed);
    const float c001 = hash3(x0, y0, z1, seed);
    const float c101 = hash3(x1, y0, z1, seed);
    const float c011 = hash3(x0, y1, z1, seed);
    const float c111 = hash3(x1, y1, z1, seed);

    const float x00 = c000 + (c100 - c000) * u;
    const float x10 = c010 + (c110 - c010) * u;
    const float x01 = c001 + (c101 - c001) * u;
    const float x11 = c011 + (c111 - c011) * u;

    const float y00 = x00 + (x10 - x00) * v;
    const float y10 = x01 + (x11 - x01) * v;
    return y00 + (y10 - y00) * w;
}

Vec3 potentialField(Vec3 p, std::uint32_t seed) noexcept {
    constexpr int kPeriod = 8;
    const float sx = p.x;
    const float sy = p.y;
    const float sz = p.z;
    const int ix = static_cast<int>(std::floor(sx));
    const int iy = static_cast<int>(std::floor(sy));
    const int iz = static_cast<int>(std::floor(sz));
    const float fx = sx - static_cast<float>(ix);
    const float fy = sy - static_cast<float>(iy);
    const float fz = sz - static_cast<float>(iz);

    return {
        valueNoisePeriodic(ix, iy, iz, fx, fy, fz, seed, kPeriod),
        valueNoisePeriodic(ix, iy, iz, fx, fy, fz, seed + 1949u, kPeriod),
        valueNoisePeriodic(ix, iy, iz, fx, fy, fz, seed + 3541u, kPeriod)
    };
}

} // namespace

LightCurlNoise3D::LightCurlNoise3D(std::uint32_t seed, float scale) noexcept
    : scale_(std::max(0.01f, scale)) {
    constexpr float eps = 0.05f;
    for (std::uint32_t z = 0; z < kGridSize; ++z) {
        for (std::uint32_t y = 0; y < kGridSize; ++y) {
            for (std::uint32_t x = 0; x < kGridSize; ++x) {
                const Vec3 p{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, static_cast<float>(z) + 0.5f};
                const Vec3 px1 = potentialField({p.x + eps, p.y, p.z}, seed);
                const Vec3 px0 = potentialField({p.x - eps, p.y, p.z}, seed);
                const Vec3 py1 = potentialField({p.x, p.y + eps, p.z}, seed);
                const Vec3 py0 = potentialField({p.x, p.y - eps, p.z}, seed);
                const Vec3 pz1 = potentialField({p.x, p.y, p.z + eps}, seed);
                const Vec3 pz0 = potentialField({p.x, p.y, p.z - eps}, seed);

                const float dFz_dy = (py1.z - py0.z) / (2.0f * eps);
                const float dFy_dz = (pz1.y - pz0.y) / (2.0f * eps);
                const float dFx_dz = (pz1.x - pz0.x) / (2.0f * eps);
                const float dFz_dx = (px1.z - px0.z) / (2.0f * eps);
                const float dFy_dx = (px1.y - px0.y) / (2.0f * eps);
                const float dFx_dy = (py1.x - py0.x) / (2.0f * eps);

                Vec3 curl{dFz_dy - dFy_dz, dFx_dz - dFz_dx, dFy_dx - dFx_dy};
                const float len = curl.length();
                if (len > 1e-4f) {
                    curl /= len;
                }
                const std::size_t idx = (static_cast<std::size_t>(z) << 6u) |
                                        (static_cast<std::size_t>(y) << 3u) |
                                        static_cast<std::size_t>(x);
                table_[idx] = curl;
            }
        }
    }
}

Vec3 LightCurlNoise3D::sample(Vec3 worldPos) const noexcept {
    const float sx = worldPos.x * scale_;
    const float sy = worldPos.y * scale_;
    const float sz = worldPos.z * scale_;

    const float fx0 = std::floor(sx);
    const float fy0 = std::floor(sy);
    const float fz0 = std::floor(sz);

    const float tx = sx - fx0;
    const float ty = sy - fy0;
    const float tz = sz - fz0;

    const std::uint32_t x0 = static_cast<std::uint32_t>(static_cast<std::int32_t>(fx0)) & kMask;
    const std::uint32_t y0 = static_cast<std::uint32_t>(static_cast<std::int32_t>(fy0)) & kMask;
    const std::uint32_t z0 = static_cast<std::uint32_t>(static_cast<std::int32_t>(fz0)) & kMask;
    const std::uint32_t x1 = (x0 + 1u) & kMask;
    const std::uint32_t y1 = (y0 + 1u) & kMask;
    const std::uint32_t z1 = (z0 + 1u) & kMask;

    auto at = [&](std::uint32_t xi, std::uint32_t yi, std::uint32_t zi) noexcept -> const Vec3& {
        return table_[(static_cast<std::size_t>(zi) << 6u) |
                      (static_cast<std::size_t>(yi) << 3u) |
                      static_cast<std::size_t>(xi)];
    };

    const Vec3 c00 = Vec3::lerp(at(x0, y0, z0), at(x1, y0, z0), tx);
    const Vec3 c10 = Vec3::lerp(at(x0, y1, z0), at(x1, y1, z0), tx);
    const Vec3 c01 = Vec3::lerp(at(x0, y0, z1), at(x1, y0, z1), tx);
    const Vec3 c11 = Vec3::lerp(at(x0, y1, z1), at(x1, y1, z1), tx);

    const Vec3 cy0 = Vec3::lerp(c00, c10, ty);
    const Vec3 cy1 = Vec3::lerp(c01, c11, ty);
    return Vec3::lerp(cy0, cy1, tz);
}

} // namespace Matrix::FrostCrest
