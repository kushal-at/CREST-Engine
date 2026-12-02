#pragma once

#include "matrix/renderer2d/math2d.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace Matrix {

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3() noexcept = default;
    constexpr Vec3(float px, float py, float pz) noexcept : x(px), y(py), z(pz) {}

    constexpr Vec3 operator+(Vec3 rhs) const noexcept { return {x + rhs.x, y + rhs.y, z + rhs.z}; }
    constexpr Vec3 operator-(Vec3 rhs) const noexcept { return {x - rhs.x, y - rhs.y, z - rhs.z}; }
    constexpr Vec3 operator-() const noexcept { return {-x, -y, -z}; }
    constexpr Vec3 operator*(float s) const noexcept { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator*(Vec3 rhs) const noexcept { return {x * rhs.x, y * rhs.y, z * rhs.z}; }
    constexpr Vec3 operator/(float s) const noexcept { return {x / s, y / s, z / s}; }

    constexpr Vec3& operator+=(Vec3 rhs) noexcept { x += rhs.x; y += rhs.y; z += rhs.z; return *this; }
    constexpr Vec3& operator-=(Vec3 rhs) noexcept { x -= rhs.x; y -= rhs.y; z -= rhs.z; return *this; }
    constexpr Vec3& operator*=(float s) noexcept { x *= s; y *= s; z *= s; return *this; }
    constexpr Vec3& operator/=(float s) noexcept { x /= s; y /= s; z /= s; return *this; }

    static constexpr float dot(Vec3 a, Vec3 b) noexcept {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    }

    static constexpr Vec3 cross(Vec3 a, Vec3 b) noexcept {
        return {
            a.y * b.z - a.z * b.y,
            a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x,
        };
    }

    [[nodiscard]] constexpr float lengthSq() const noexcept { return x * x + y * y + z * z; }
    [[nodiscard]] float length() const noexcept { return std::sqrt(lengthSq()); }
    [[nodiscard]] static float distance(Vec3 a, Vec3 b) noexcept { return (b - a).length(); }
    [[nodiscard]] static constexpr float distanceSq(Vec3 a, Vec3 b) noexcept { return (b - a).lengthSq(); }

    [[nodiscard]] static constexpr Vec3 lerp(Vec3 a, Vec3 b, float t) noexcept {
        return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
    }

    [[nodiscard]] static Vec3 damp(Vec3 current, Vec3 target, float lambda, float dt) noexcept {
        return lerp(current, target, 1.0f - std::exp(-std::max(0.0f, lambda) * std::max(0.0f, dt)));
    }

    [[nodiscard]] static Vec3 moveTowards(Vec3 current, Vec3 target, float maxDelta) noexcept {
        const Vec3 delta = target - current;
        const float dist = delta.length();
        if (dist <= maxDelta || dist < 1e-6f) return target;
        return current + delta * (maxDelta / dist);
    }

    [[nodiscard]] static constexpr Vec3 reflect(Vec3 dir, Vec3 normal) noexcept {
        return dir - normal * (2.0f * dot(dir, normal));
    }

    [[nodiscard]] static constexpr Vec3 projectOnPlane(Vec3 vec, Vec3 planeNormal) noexcept {
        return vec - planeNormal * dot(vec, planeNormal);
    }

    [[nodiscard]] Vec3 clampLength(float maxLen) const noexcept {
        const float sq = lengthSq();
        if (sq > maxLen * maxLen && sq > 1e-12f) {
            return *this * (maxLen / std::sqrt(sq));
        }
        return *this;
    }

    [[nodiscard]] Vec3 normalized(Vec3 fallback = {0.0f, 1.0f, 0.0f}) const noexcept {
        const float len = length();
        if (len < 1e-6f) {
            return fallback;
        }
        return *this / len;
    }
};

inline constexpr Vec3 operator*(float s, Vec3 v) noexcept {
    return v * s;
}

struct Vec4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;

    constexpr Vec4() noexcept = default;
    constexpr Vec4(float px, float py, float pz, float pw) noexcept : x(px), y(py), z(pz), w(pw) {}
    constexpr Vec4(Vec3 v, float pw) noexcept : x(v.x), y(v.y), z(v.z), w(pw) {}
};

struct Quat {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;

    static constexpr Quat identity() noexcept { return {0.0f, 0.0f, 0.0f, 1.0f}; }

    [[nodiscard]] float length() const noexcept {
        return std::sqrt(x * x + y * y + z * z + w * w);
    }

    [[nodiscard]] Quat normalized() const noexcept {
        const float len = length();
        if (len < 1e-6f) {
            return identity();
        }
        const float inv = 1.0f / len;
        return {x * inv, y * inv, z * inv, w * inv};
    }

    [[nodiscard]] constexpr Quat conjugate() const noexcept { return {-x, -y, -z, w}; }

    [[nodiscard]] constexpr Quat operator*(Quat r) const noexcept {
        return {
            w * r.x + x * r.w + y * r.z - z * r.y,
            w * r.y - x * r.z + y * r.w + z * r.x,
            w * r.z + x * r.y - y * r.x + z * r.w,
            w * r.w - x * r.x - y * r.y - z * r.z,
        };
    }

    [[nodiscard]] Vec3 rotate(Vec3 v) const noexcept {
        const Vec3 u{x, y, z};
        const float s = w;
        return 2.0f * Vec3::dot(u, v) * u + (s * s - Vec3::dot(u, u)) * v + 2.0f * s * Vec3::cross(u, v);
    }

    static Quat fromAxisAngle(Vec3 axis, float radians) noexcept {
        const Vec3 n = axis.normalized({0.0f, 1.0f, 0.0f});
        const float half = radians * 0.5f;
        const float s = std::sin(half);
        return {n.x * s, n.y * s, n.z * s, std::cos(half)};
    }

    static Quat fromEulerRadians(Vec3 pitchYawRoll) noexcept {
        const float cx = std::cos(pitchYawRoll.x * 0.5f);
        const float sx = std::sin(pitchYawRoll.x * 0.5f);
        const float cy = std::cos(pitchYawRoll.y * 0.5f);
        const float sy = std::sin(pitchYawRoll.y * 0.5f);
        const float cz = std::cos(pitchYawRoll.z * 0.5f);
        const float sz = std::sin(pitchYawRoll.z * 0.5f);
        // Intrinsic YXZ order matching intuitive game pitch(X)/yaw(Y)/roll(Z)
        return Quat{
            sy * cx * sz + cy * sx * cz,
            sy * cx * cz - cy * sx * sz,
            cy * cx * sz - sy * sx * cz,
            cy * cx * cz + sy * sx * sz,
        }.normalized();
    }

    [[nodiscard]] Vec3 toEulerRadians() const noexcept {
        const Quat q = normalized();
        const float sinp = std::clamp(2.0f * (q.w * q.x - q.y * q.z), -1.0f, 1.0f);
        const float pitch = std::asin(sinp);
        const float yaw = std::atan2(2.0f * (q.w * q.y + q.x * q.z), 1.0f - 2.0f * (q.x * q.x + q.y * q.y));
        const float roll = std::atan2(2.0f * (q.w * q.z + q.x * q.y), 1.0f - 2.0f * (q.x * q.x + q.z * q.z));
        return {pitch, yaw, roll};
    }

    static Quat slerp(Quat a, Quat b, float t) noexcept {
        const float clampedT = std::clamp(t, 0.0f, 1.0f);
        float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
        if (dot < 0.0f) {
            b = {-b.x, -b.y, -b.z, -b.w};
            dot = -dot;
        }
        if (dot > 0.9995f) {
            return Quat{
                a.x + (b.x - a.x) * clampedT,
                a.y + (b.y - a.y) * clampedT,
                a.z + (b.z - a.z) * clampedT,
                a.w + (b.w - a.w) * clampedT,
            }.normalized();
        }
        const float theta0 = std::acos(std::clamp(dot, -1.0f, 1.0f));
        const float theta = theta0 * clampedT;
        const float sinTheta = std::sin(theta);
        const float sinTheta0 = std::sin(theta0);
        const float s0 = std::cos(theta) - dot * sinTheta / sinTheta0;
        const float s1 = sinTheta / sinTheta0;
        return Quat{
            s0 * a.x + s1 * b.x,
            s0 * a.y + s1 * b.y,
            s0 * a.z + s1 * b.z,
            s0 * a.w + s1 * b.w,
        }.normalized();
    }
};

struct Math3D {
    static Mat4 translation(Vec3 t) noexcept {
        Mat4 out = Mat4::identity();
        out.m[12] = t.x;
        out.m[13] = t.y;
        out.m[14] = t.z;
        return out;
    }

    static Mat4 scale(Vec3 s) noexcept {
        Mat4 out = Mat4::identity();
        out.m[0] = s.x;
        out.m[5] = s.y;
        out.m[10] = s.z;
        return out;
    }

    static Mat4 fromQuat(Quat qIn) noexcept {
        const Quat q = qIn.normalized();
        const float xx = q.x * q.x;
        const float yy = q.y * q.y;
        const float zz = q.z * q.z;
        const float xy = q.x * q.y;
        const float xz = q.x * q.z;
        const float yz = q.y * q.z;
        const float wx = q.w * q.x;
        const float wy = q.w * q.y;
        const float wz = q.w * q.z;

        Mat4 out = Mat4::identity();
        out.m[0] = 1.0f - 2.0f * (yy + zz);
        out.m[1] = 2.0f * (xy + wz);
        out.m[2] = 2.0f * (xz - wy);

        out.m[4] = 2.0f * (xy - wz);
        out.m[5] = 1.0f - 2.0f * (xx + zz);
        out.m[6] = 2.0f * (yz + wx);

        out.m[8] = 2.0f * (xz + wy);
        out.m[9] = 2.0f * (yz - wx);
        out.m[10] = 1.0f - 2.0f * (xx + yy);
        return out;
    }

    static Mat4 trs(Vec3 t, Quat r, Vec3 s) noexcept {
        Mat4 rot = fromQuat(r);
        rot.m[0] *= s.x;
        rot.m[1] *= s.x;
        rot.m[2] *= s.x;
        rot.m[4] *= s.y;
        rot.m[5] *= s.y;
        rot.m[6] *= s.y;
        rot.m[8] *= s.z;
        rot.m[9] *= s.z;
        rot.m[10] *= s.z;
        rot.m[12] = t.x;
        rot.m[13] = t.y;
        rot.m[14] = t.z;
        return rot;
    }

    static Mat4 perspectiveFovLH(float fovRadians, float aspect, float nearZ, float farZ) noexcept {
        const float safeAspect = std::max(0.01f, aspect);
        const float yScale = 1.0f / std::tan(std::clamp(fovRadians, 0.05f, 3.05f) * 0.5f);
        const float xScale = yScale / safeAspect;
        const float range = farZ - nearZ;
        Mat4 out{};
        out.m[0] = xScale;
        out.m[5] = yScale;
        out.m[10] = farZ / range;
        out.m[11] = 1.0f;
        out.m[14] = -(nearZ * farZ) / range;
        return out;
    }

    static Mat4 lookAtLH(Vec3 eye, Vec3 target, Vec3 up = {0.0f, 1.0f, 0.0f}) noexcept {
        const Vec3 zAxis = (target - eye).normalized({0.0f, 0.0f, 1.0f});
        const Vec3 xAxis = Vec3::cross(up, zAxis).normalized({1.0f, 0.0f, 0.0f});
        const Vec3 yAxis = Vec3::cross(zAxis, xAxis);

        Mat4 out = Mat4::identity();
        out.m[0] = xAxis.x;
        out.m[4] = xAxis.y;
        out.m[8] = xAxis.z;
        out.m[1] = yAxis.x;
        out.m[5] = yAxis.y;
        out.m[9] = yAxis.z;
        out.m[2] = zAxis.x;
        out.m[6] = zAxis.y;
        out.m[10] = zAxis.z;
        out.m[12] = -Vec3::dot(xAxis, eye);
        out.m[13] = -Vec3::dot(yAxis, eye);
        out.m[14] = -Vec3::dot(zAxis, eye);
        return out;
    }

    static Vec3 transformPoint(const Mat4& mat, Vec3 p) noexcept {
        return {
            mat.m[0] * p.x + mat.m[4] * p.y + mat.m[8] * p.z + mat.m[12],
            mat.m[1] * p.x + mat.m[5] * p.y + mat.m[9] * p.z + mat.m[13],
            mat.m[2] * p.x + mat.m[6] * p.y + mat.m[10] * p.z + mat.m[14],
        };
    }

    static Vec3 transformVector(const Mat4& mat, Vec3 v) noexcept {
        return {
            mat.m[0] * v.x + mat.m[4] * v.y + mat.m[8] * v.z,
            mat.m[1] * v.x + mat.m[5] * v.y + mat.m[9] * v.z,
            mat.m[2] * v.x + mat.m[6] * v.y + mat.m[10] * v.z,
        };
    }

    static Mat4 inverse(const Mat4& a) noexcept {
        const float* m = a.m.data();
        Mat4 inv{};
        float* o = inv.m.data();
        o[0] = m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
        o[4] = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
        o[8] = m[4]*m[9]*m[15] - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
        o[12] = -m[4]*m[9]*m[14] + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
        o[1] = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
        o[5] = m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
        o[9] = -m[0]*m[9]*m[15] + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
        o[13] = m[0]*m[9]*m[14] - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
        o[2] = m[1]*m[6]*m[15] - m[1]*m[7]*m[14] - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7] - m[13]*m[3]*m[6];
        o[6] = -m[0]*m[6]*m[15] + m[0]*m[7]*m[14] + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7] + m[12]*m[3]*m[6];
        o[10] = m[0]*m[5]*m[15] - m[0]*m[7]*m[13] - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7] - m[12]*m[3]*m[5];
        o[14] = -m[0]*m[5]*m[14] + m[0]*m[6]*m[13] + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6] + m[12]*m[2]*m[5];
        o[3] = -m[1]*m[6]*m[11] + m[1]*m[7]*m[10] + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7] + m[9]*m[3]*m[6];
        o[7] = m[0]*m[6]*m[11] - m[0]*m[7]*m[10] - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7] - m[8]*m[3]*m[6];
        o[11] = -m[0]*m[5]*m[11] + m[0]*m[7]*m[9] + m[4]*m[1]*m[11] - m[4]*m[3]*m[9] - m[8]*m[1]*m[7] + m[8]*m[3]*m[5];
        o[15] = m[0]*m[5]*m[10] - m[0]*m[6]*m[9] - m[4]*m[1]*m[10] + m[4]*m[2]*m[9] + m[8]*m[1]*m[6] - m[8]*m[2]*m[5];

        float det = m[0]*o[0] + m[1]*o[4] + m[2]*o[8] + m[3]*o[12];
        if (std::abs(det) < 1e-8f) {
            return Mat4::identity();
        }
        det = 1.0f / det;
        for (int i = 0; i < 16; ++i) {
            o[i] *= det;
        }
        return inv;
    }

    static bool intersectRaySphere(Vec3 orig, Vec3 dirNorm, Vec3 center, float radius,
                                   float maxDist, float& outT) noexcept {
        const Vec3 oc = orig - center;
        const float b = Vec3::dot(oc, dirNorm);
        const float c = Vec3::dot(oc, oc) - radius * radius;
        const float disc = b * b - c;
        if (disc < 0.0f) return false;
        const float sq = std::sqrt(disc);
        float t = -b - sq;
        if (t <= 0.001f) {
            t = -b + sq;
        }
        if (t > 0.001f && t <= maxDist) {
            outT = t;
            return true;
        }
        return false;
    }
};

struct Aabb3D {
    Vec3 min{0.0f, 0.0f, 0.0f};
    Vec3 max{0.0f, 0.0f, 0.0f};

    [[nodiscard]] Vec3 center() const noexcept { return (min + max) * 0.5f; }
    [[nodiscard]] Vec3 extents() const noexcept { return (max - min) * 0.5f; }

    [[nodiscard]] bool intersects(const Aabb3D& o) const noexcept {
        return min.x <= o.max.x && max.x >= o.min.x &&
               min.y <= o.max.y && max.y >= o.min.y &&
               min.z <= o.max.z && max.z >= o.min.z;
    }

    [[nodiscard]] Aabb3D transformed(const Mat4& m) const noexcept {
        const Vec3 c = center();
        const Vec3 e = extents();
        const Vec3 wc = Math3D::transformPoint(m, c);
        const Vec3 we{
            std::abs(m.m[0]) * e.x + std::abs(m.m[4]) * e.y + std::abs(m.m[8]) * e.z,
            std::abs(m.m[1]) * e.x + std::abs(m.m[5]) * e.y + std::abs(m.m[9]) * e.z,
            std::abs(m.m[2]) * e.x + std::abs(m.m[6]) * e.y + std::abs(m.m[10]) * e.z,
        };
        return {wc - we, wc + we};
    }
};

struct Plane3D {
    Vec3 normal{0.0f, 1.0f, 0.0f};
    float d = 0.0f;

    [[nodiscard]] Plane3D normalized() const noexcept {
        const float len = normal.length();
        if (len < 1e-6f) {
            return *this;
        }
        return {normal / len, d / len};
    }
};

struct Frustum3D {
    std::array<Plane3D, 6> planes{};

    static Frustum3D fromViewProj(const Mat4& vp) noexcept {
        // Column-major matrix rows: r0 = (m[0], m[4], m[8], m[12]), etc.
        auto row = [&](int r) -> Vec4 {
            return {vp.m[static_cast<std::size_t>(r)],
                    vp.m[static_cast<std::size_t>(4 + r)],
                    vp.m[static_cast<std::size_t>(8 + r)],
                    vp.m[static_cast<std::size_t>(12 + r)]};
        };
        const Vec4 r0 = row(0), r1 = row(1), r2 = row(2), r3 = row(3);
        Frustum3D f;
        f.planes[0] = Plane3D{{r3.x + r0.x, r3.y + r0.y, r3.z + r0.z}, r3.w + r0.w}.normalized(); // Left
        f.planes[1] = Plane3D{{r3.x - r0.x, r3.y - r0.y, r3.z - r0.z}, r3.w - r0.w}.normalized(); // Right
        f.planes[2] = Plane3D{{r3.x + r1.x, r3.y + r1.y, r3.z + r1.z}, r3.w + r1.w}.normalized(); // Bottom
        f.planes[3] = Plane3D{{r3.x - r1.x, r3.y - r1.y, r3.z - r1.z}, r3.w - r1.w}.normalized(); // Top
        f.planes[4] = Plane3D{{r2.x, r2.y, r2.z}, r2.w}.normalized();                             // Near (D3D LH z>=0)
        f.planes[5] = Plane3D{{r3.x - r2.x, r3.y - r2.y, r3.z - r2.z}, r3.w - r2.w}.normalized(); // Far
        return f;
    }

    [[nodiscard]] bool intersectsAabb(const Aabb3D& box) const noexcept {
        const Vec3 c = box.center();
        const Vec3 e = box.extents();
        for (const auto& p : planes) {
            const float r = e.x * std::abs(p.normal.x) + e.y * std::abs(p.normal.y) + e.z * std::abs(p.normal.z);
            const float dist = Vec3::dot(p.normal, c) + p.d;
            if (dist + r < 0.0f) {
                return false;
            }
        }
        return true;
    }
};

} // namespace Matrix
