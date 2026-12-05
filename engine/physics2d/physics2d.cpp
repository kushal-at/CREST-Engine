#include "matrix/physics2d/physics2d.hpp"
#include "matrix/core/clock.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace Matrix::Physics2D {

namespace {

struct BodyState {
    bool alive = false;
    std::uint32_t generation = 1;
    BodyType type = BodyType::Dynamic;
    Vec2 position{0.0f, 0.0f};
    Vec2 prevPosition{0.0f, 0.0f};
    float rotation = 0.0f;
    Vec2 linearVelocity{0.0f, 0.0f};
    float angularVelocity = 0.0f;
    Vec2 accumulatedForce{0.0f, 0.0f};
    float invMass = 1.0f;
    float invInertia = 0.0f;
    float linearDamping = 0.05f;
    float angularDamping = 0.05f;
    float gravityScale = 1.0f;
    bool fixedRotation = false;
    bool allowSleep = true;
    bool sleeping = false;
    bool ccd = false;
    float sleepTimer = 0.0f;
    std::vector<ColliderShape2D> shapes;
    std::uint64_t userData = 0;
};

struct Aabb {
    float minX, minY, maxX, maxY;
};

Vec2 rotateVec(Vec2 v, float angle) noexcept {
    if (std::abs(angle) < 1e-6f) {
        return v;
    }
    const float c = std::cos(angle);
    const float s = std::sin(angle);
    return {v.x * c - v.y * s, v.x * s + v.y * c};
}

void gatherWorldPoly(const BodyState& b,
                     const ColliderShape2D& s,
                     std::array<Vec2, 8>& outVerts,
                     std::uint32_t& outCount) noexcept {
    const Vec2 c = b.position + rotateVec(s.offset, b.rotation);
    if (s.type == ShapeType::Box) {
        outCount = 4;
        const Vec2 hx = rotateVec({s.halfExtents.x, 0.0f}, b.rotation);
        const Vec2 hy = rotateVec({0.0f, s.halfExtents.y}, b.rotation);
        outVerts[0] = c - hx - hy;
        outVerts[1] = c + hx - hy;
        outVerts[2] = c + hx + hy;
        outVerts[3] = c - hx + hy;
        return;
    }
    outCount = std::min<std::uint32_t>(s.polygonVertexCount, 8u);
    for (std::uint32_t i = 0; i < outCount; ++i) {
        outVerts[i] = c + rotateVec(s.polygonVertices[i], b.rotation);
    }
}

Aabb computeShapeAabb(const BodyState& b, const ColliderShape2D& s) noexcept {
    const Vec2 c = b.position + rotateVec(s.offset, b.rotation);
    switch (s.type) {
    case ShapeType::Box:
    case ShapeType::Polygon: {
        std::array<Vec2, 8> verts{};
        std::uint32_t count = 0;
        gatherWorldPoly(b, s, verts, count);
        if (count == 0) {
            return {c.x, c.y, c.x, c.y};
        }
        float minX = verts[0].x, maxX = verts[0].x;
        float minY = verts[0].y, maxY = verts[0].y;
        for (std::uint32_t i = 1; i < count; ++i) {
            minX = std::min(minX, verts[i].x);
            maxX = std::max(maxX, verts[i].x);
            minY = std::min(minY, verts[i].y);
            maxY = std::max(maxY, verts[i].y);
        }
        return {minX, minY, maxX, maxY};
    }
    case ShapeType::Circle:
        return {c.x - s.radius, c.y - s.radius, c.x + s.radius, c.y + s.radius};
    case ShapeType::Capsule: {
        const Vec2 axis = rotateVec({0.0f, s.halfHeight}, b.rotation);
        const Vec2 p0 = c - axis;
        const Vec2 p1 = c + axis;
        return {std::min(p0.x, p1.x) - s.radius, std::min(p0.y, p1.y) - s.radius,
                std::max(p0.x, p1.x) + s.radius, std::max(p0.y, p1.y) + s.radius};
    }
    }
    return {c.x, c.y, c.x, c.y};
}

Aabb computeBodyAabb(const BodyState& b) noexcept {
    if (b.shapes.empty()) {
        return {b.position.x, b.position.y, b.position.x, b.position.y};
    }
    Aabb out = computeShapeAabb(b, b.shapes[0]);
    for (std::size_t i = 1; i < b.shapes.size(); ++i) {
        const Aabb s = computeShapeAabb(b, b.shapes[i]);
        out.minX = std::min(out.minX, s.minX);
        out.minY = std::min(out.minY, s.minY);
        out.maxX = std::max(out.maxX, s.maxX);
        out.maxY = std::max(out.maxY, s.maxY);
    }
    return out;
}

Vec2 closestPointOnSegment(Vec2 a, Vec2 b, Vec2 p) noexcept {
    const Vec2 ab = b - a;
    const float lenSq = ab.x * ab.x + ab.y * ab.y;
    if (lenSq < 1e-6f) {
        return a;
    }
    const float t = std::clamp(((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / lenSq, 0.0f, 1.0f);
    return a + ab * t;
}

struct Manifold {
    bool hit = false;
    Vec2 normal{0.0f, 0.0f};
    float penetration = 0.0f;
    Vec2 point{0.0f, 0.0f};
};

Manifold satPolygonVsPolygon(const std::array<Vec2, 8>& vertsA, std::uint32_t countA, Vec2 centerA,
                             const std::array<Vec2, 8>& vertsB, std::uint32_t countB, Vec2 centerB) noexcept {
    Manifold m;
    if (countA < 3 || countB < 3) {
        return m;
    }
    float bestOverlap = 1e30f;
    Vec2 bestAxis{1.0f, 0.0f};

    auto testAxes = [&](const std::array<Vec2, 8>& va, std::uint32_t ca) -> bool {
        for (std::uint32_t i = 0; i < ca; ++i) {
            const Vec2 p0 = va[i];
            const Vec2 p1 = va[(i + 1u) % ca];
            const Vec2 edge = p1 - p0;
            Vec2 axis{-edge.y, edge.x};
            const float len = std::sqrt(axis.x * axis.x + axis.y * axis.y);
            if (len < 1e-6f) {
                continue;
            }
            axis = axis / len;

            float minA = 1e30f, maxA = -1e30f;
            for (std::uint32_t k = 0; k < countA; ++k) {
                const float proj = vertsA[k].x * axis.x + vertsA[k].y * axis.y;
                minA = std::min(minA, proj);
                maxA = std::max(maxA, proj);
            }
            float minB = 1e30f, maxB = -1e30f;
            for (std::uint32_t k = 0; k < countB; ++k) {
                const float proj = vertsB[k].x * axis.x + vertsB[k].y * axis.y;
                minB = std::min(minB, proj);
                maxB = std::max(maxB, proj);
            }

            const float overlap = std::min(maxA, maxB) - std::max(minA, minB);
            if (overlap <= 0.0f) {
                return false;
            }
            if (overlap < bestOverlap) {
                bestOverlap = overlap;
                bestAxis = axis;
            }
        }
        return true;
    };

    if (!testAxes(vertsA, countA) || !testAxes(vertsB, countB)) {
        return m;
    }

    const Vec2 ab = centerB - centerA;
    if ((ab.x * bestAxis.x + ab.y * bestAxis.y) < 0.0f) {
        bestAxis = {-bestAxis.x, -bestAxis.y};
    }

    auto polyCentroid = [](const std::array<Vec2, 8>& v, std::uint32_t c) noexcept -> Vec2 {
        Vec2 sum{};
        for (std::uint32_t i = 0; i < c; ++i) {
            sum = sum + v[i];
        }
        return sum * (1.0f / static_cast<float>(c));
    };
    const Vec2 centA = polyCentroid(vertsA, countA);
    const Vec2 centB = polyCentroid(vertsB, countB);

    struct EdgeInfo {
        Vec2 v0;
        Vec2 v1;
        Vec2 outwardNormal;
        float score = -1e30f;
    };
    auto bestFaceAlong = [](const std::array<Vec2, 8>& v, std::uint32_t c, Vec2 centroid, Vec2 dir) noexcept -> EdgeInfo {
        EdgeInfo best;
        for (std::uint32_t i = 0; i < c; ++i) {
            const Vec2 p0 = v[i];
            const Vec2 p1 = v[(i + 1u) % c];
            const Vec2 edge = p1 - p0;
            Vec2 n{-edge.y, edge.x};
            const float len = std::sqrt(n.x * n.x + n.y * n.y);
            if (len < 1e-6f) continue;
            n = n / len;
            const Vec2 mid = (p0 + p1) * 0.5f;
            if ((n.x * (mid.x - centroid.x) + n.y * (mid.y - centroid.y)) < 0.0f) {
                n = {-n.x, -n.y};
            }
            const float d = n.x * dir.x + n.y * dir.y;
            if (d > best.score) {
                best.score = d;
                best.v0 = p0;
                best.v1 = p1;
                best.outwardNormal = n;
            }
        }
        return best;
    };

    const EdgeInfo faceA = bestFaceAlong(vertsA, countA, centA, bestAxis);
    const EdgeInfo faceB = bestFaceAlong(vertsB, countB, centB, Vec2{-bestAxis.x, -bestAxis.y});
    const bool aIsRef = (faceA.score >= faceB.score);
    const EdgeInfo& ref = aIsRef ? faceA : faceB;
    const EdgeInfo inc = aIsRef
        ? bestFaceAlong(vertsB, countB, centB, Vec2{-ref.outwardNormal.x, -ref.outwardNormal.y})
        : bestFaceAlong(vertsA, countA, centA, Vec2{-ref.outwardNormal.x, -ref.outwardNormal.y});

    Vec2 contactPt = (centerA + centerB) * 0.5f;
    const Vec2 refEdgeVec = ref.v1 - ref.v0;
    const float refLen = std::sqrt(refEdgeVec.x * refEdgeVec.x + refEdgeVec.y * refEdgeVec.y);
    if (refLen > 1e-5f) {
        const Vec2 tangent = refEdgeVec / refLen;
        const float c0 = ref.v0.x * tangent.x + ref.v0.y * tangent.y;
        const float c1 = ref.v1.x * tangent.x + ref.v1.y * tangent.y;

        auto clipSide = [](Vec2& pA, Vec2& pB, Vec2 normalDir, float offset) noexcept -> bool {
            const float d0 = (pA.x * normalDir.x + pA.y * normalDir.y) - offset;
            const float d1 = (pB.x * normalDir.x + pB.y * normalDir.y) - offset;
            if (d0 < 0.0f && d1 < 0.0f) return false;
            if (d0 < 0.0f) {
                const float t = d0 / (d0 - d1);
                pA = pA + (pB - pA) * t;
            } else if (d1 < 0.0f) {
                const float t = d1 / (d1 - d0);
                pB = pB + (pA - pB) * t;
            }
            return true;
        };

        Vec2 cp0 = inc.v0;
        Vec2 cp1 = inc.v1;
        if (clipSide(cp0, cp1, tangent, c0) &&
            clipSide(cp0, cp1, Vec2{-tangent.x, -tangent.y}, -c1)) {
            const float sep0 = (cp0.x - ref.v0.x) * ref.outwardNormal.x +
                               (cp0.y - ref.v0.y) * ref.outwardNormal.y;
            const float sep1 = (cp1.x - ref.v0.x) * ref.outwardNormal.x +
                               (cp1.y - ref.v0.y) * ref.outwardNormal.y;
            constexpr float kSlop = 1e-3f;
            if (sep0 <= kSlop && sep1 <= kSlop) {
                contactPt = (cp0 + cp1) * 0.5f;
            } else if (sep0 <= kSlop) {
                contactPt = cp0;
            } else if (sep1 <= kSlop) {
                contactPt = cp1;
            } else {
                contactPt = (sep0 <= sep1) ? cp0 : cp1;
            }
        }
    }

    m.hit = true;
    m.penetration = bestOverlap;
    m.normal = bestAxis;
    m.point = contactPt;
    return m;
}

Manifold intersectShapes(const BodyState& a, const ColliderShape2D& sa,
                         const BodyState& b, const ColliderShape2D& sb) noexcept {
    Manifold m;
    const Vec2 ca = a.position + rotateVec(sa.offset, a.rotation);
    const Vec2 cb = b.position + rotateVec(sb.offset, b.rotation);

    const bool aRound = (sa.type == ShapeType::Circle || sa.type == ShapeType::Capsule);
    const bool bRound = (sb.type == ShapeType::Circle || sb.type == ShapeType::Capsule);

    if (aRound && bRound) {
        Vec2 pA = ca;
        Vec2 pB = cb;
        if (sa.type == ShapeType::Capsule) {
            const Vec2 axis = rotateVec({0.0f, sa.halfHeight}, a.rotation);
            pA = closestPointOnSegment(ca - axis, ca + axis, cb);
        }
        if (sb.type == ShapeType::Capsule) {
            const Vec2 axis = rotateVec({0.0f, sb.halfHeight}, b.rotation);
            pB = closestPointOnSegment(cb - axis, cb + axis, pA);
        }
        if (sa.type == ShapeType::Capsule) {
            const Vec2 axis = rotateVec({0.0f, sa.halfHeight}, a.rotation);
            pA = closestPointOnSegment(ca - axis, ca + axis, pB);
        }
        const Vec2 d = pB - pA;
        const float r = sa.radius + sb.radius;
        const float distSq = d.x * d.x + d.y * d.y;
        if (distSq >= r * r) {
            return m;
        }
        const float dist = std::sqrt(distSq);
        m.hit = true;
        m.normal = (dist > 1e-5f) ? Vec2{d.x / dist, d.y / dist} : Vec2{0.0f, 1.0f};
        m.penetration = r - dist;
        m.point = pA + m.normal * sa.radius;
        return m;
    }

    if (!aRound && !bRound) {
        std::array<Vec2, 8> va{}, vb{};
        std::uint32_t caCount = 0, cbCount = 0;
        gatherWorldPoly(a, sa, va, caCount);
        gatherWorldPoly(b, sb, vb, cbCount);
        return satPolygonVsPolygon(va, caCount, ca, vb, cbCount, cb);
    }

    // Round (Circle/Capsule) vs Rotated Box/Polygon (transform round center into poly's local frame)
    const BodyState& roundBody = aRound ? a : b;
    const ColliderShape2D& roundShape = aRound ? sa : sb;
    const BodyState& polyBody = aRound ? b : a;
    const ColliderShape2D& polyShape = aRound ? sb : sa;

    const Vec2 rc = aRound ? ca : cb;
    const Vec2 pc = aRound ? cb : ca;
    Vec2 segPoint = rc;
    if (roundShape.type == ShapeType::Capsule) {
        const Vec2 axis = rotateVec({0.0f, roundShape.halfHeight}, roundBody.rotation);
        segPoint = closestPointOnSegment(rc - axis, rc + axis, pc);
    }

    if (polyShape.type == ShapeType::Box) {
        const Vec2 localCenter = rotateVec(segPoint - pc, -polyBody.rotation);
        const float cx = std::clamp(localCenter.x, -polyShape.halfExtents.x, polyShape.halfExtents.x);
        const float cy = std::clamp(localCenter.y, -polyShape.halfExtents.y, polyShape.halfExtents.y);
        const Vec2 localDelta = localCenter - Vec2{cx, cy};
        const float distSq = localDelta.x * localDelta.x + localDelta.y * localDelta.y;
        if (distSq > roundShape.radius * roundShape.radius) {
            return m;
        }
        const float dist = std::sqrt(distSq);
        Vec2 localNormal;
        if (dist > 1e-5f) {
            localNormal = localDelta / dist;
        } else {
            const float dx = polyShape.halfExtents.x - std::abs(localCenter.x);
            const float dy = polyShape.halfExtents.y - std::abs(localCenter.y);
            localNormal = (dx < dy) ? Vec2{(localCenter.x >= 0 ? 1.0f : -1.0f), 0.0f}
                                    : Vec2{0.0f, (localCenter.y >= 0 ? 1.0f : -1.0f)};
        }
        const Vec2 worldNormalFromPolyToRound = rotateVec(localNormal, polyBody.rotation);
        m.hit = true;
        m.normal = aRound ? Vec2{-worldNormalFromPolyToRound.x, -worldNormalFromPolyToRound.y}
                          : worldNormalFromPolyToRound;
        m.penetration = roundShape.radius - dist;
        m.point = pc + rotateVec({cx, cy}, polyBody.rotation);
        return m;
    }

    // Polygon vs Circle/Capsule: exact rotated convex polygon closest edge / interior Voronoi test
    std::array<Vec2, 8> polyVerts{};
    std::uint32_t polyCount = 0;
    gatherWorldPoly(polyBody, polyShape, polyVerts, polyCount);
    if (polyCount < 3u) {
        return m;
    }

    Vec2 polyCenter{0.0f, 0.0f};
    for (std::uint32_t i = 0; i < polyCount; ++i) {
        polyCenter = polyCenter + polyVerts[i];
    }
    polyCenter = polyCenter * (1.0f / static_cast<float>(polyCount));

    bool inside = true;
    float bestInsideDepth = 1e30f;
    Vec2 bestInsideNormal{0.0f, -1.0f};
    float bestDistSq = 1e30f;
    Vec2 bestClosest = polyVerts[0];

    for (std::uint32_t i = 0; i < polyCount; ++i) {
        const Vec2 v0 = polyVerts[i];
        const Vec2 v1 = polyVerts[(i + 1u) % polyCount];
        const Vec2 edge = v1 - v0;
        const float edgeLen = std::sqrt(edge.x * edge.x + edge.y * edge.y);
        if (edgeLen > 1e-6f) {
            Vec2 outN{edge.y / edgeLen, -edge.x / edgeLen};
            const Vec2 toMid = ((v0 + v1) * 0.5f) - polyCenter;
            if ((toMid.x * outN.x + toMid.y * outN.y) < 0.0f) {
                outN = {-outN.x, -outN.y};
            }
            const float signedDist = (segPoint.x - v0.x) * outN.x + (segPoint.y - v0.y) * outN.y;
            if (signedDist > 0.0f) {
                inside = false;
            } else if (-signedDist < bestInsideDepth) {
                bestInsideDepth = -signedDist;
                bestInsideNormal = outN;
            }
        }
        const Vec2 cp = closestPointOnSegment(v0, v1, segPoint);
        const Vec2 d = segPoint - cp;
        const float dSq = d.x * d.x + d.y * d.y;
        if (dSq < bestDistSq) {
            bestDistSq = dSq;
            bestClosest = cp;
        }
    }

    if (!inside && bestDistSq > roundShape.radius * roundShape.radius) {
        return m;
    }
    m.hit = true;
    if (inside) {
        m.normal = aRound ? Vec2{-bestInsideNormal.x, -bestInsideNormal.y} : bestInsideNormal;
        m.penetration = roundShape.radius + bestInsideDepth;
        m.point = segPoint - bestInsideNormal * bestInsideDepth;
    } else {
        const float dist = std::sqrt(bestDistSq);
        const Vec2 outVec = (dist > 1e-5f) ? ((segPoint - bestClosest) / dist) : Vec2{0.0f, -1.0f};
        m.normal = aRound ? Vec2{-outVec.x, -outVec.y} : outVec;
        m.penetration = roundShape.radius - dist;
        m.point = bestClosest;
    }
    return m;
}

struct PairKey2D {
    BodyHandle a{};
    BodyHandle b{};

    static PairKey2D make(BodyHandle x, BodyHandle y) noexcept {
        if (x.id > y.id || (x.id == y.id && x.generation > y.generation)) {
            std::swap(x, y);
        }
        return {x, y};
    }

    bool operator==(const PairKey2D& o) const noexcept {
        return a.id == o.a.id && a.generation == o.a.generation &&
               b.id == o.b.id && b.generation == o.b.generation;
    }
};

struct PairKey2DHash {
    std::size_t operator()(const PairKey2D& k) const noexcept {
        const std::uint64_t p1 = (static_cast<std::uint64_t>(k.a.id) << 32u) | k.a.generation;
        const std::uint64_t p2 = (static_cast<std::uint64_t>(k.b.id) << 32u) | k.b.generation;
        return std::hash<std::uint64_t>{}(p1 ^ (p2 * 0x9E3779B97F4A7C15ull));
    }
};

struct SapEntry2D {
    float minX = 0.0f;
    float maxX = 0.0f;
    std::uint32_t index = 0;
};

} // namespace

class PhysicsWorld2D final : public IPhysicsWorld2D {
public:
    explicit PhysicsWorld2D(const PhysicsSettings& settings) : settings_(settings) {}

    void setSettings(const PhysicsSettings& settings) noexcept override { settings_ = settings; }
    const PhysicsSettings& settings() const noexcept override { return settings_; }

    BodyHandle createBody(const RigidBodyDesc& desc) override {
        std::uint32_t idx = 0;
        if (!freeSlots_.empty()) {
            idx = freeSlots_.back();
            freeSlots_.pop_back();
        } else {
            idx = static_cast<std::uint32_t>(bodies_.size());
            bodies_.push_back(BodyState{});
        }

        auto& b = bodies_[idx];
        b.alive = true;
        if (b.generation == 0) {
            b.generation = 1;
        }
        b.type = desc.type;
        b.position = desc.position;
        b.prevPosition = desc.position;
        b.rotation = desc.rotationRadians;
        b.linearVelocity = desc.linearVelocity;
        b.angularVelocity = desc.angularVelocity;
        b.accumulatedForce = {0.0f, 0.0f};
        b.linearDamping = desc.linearDamping;
        b.angularDamping = desc.angularDamping;
        b.gravityScale = desc.gravityScale;
        b.fixedRotation = desc.fixedRotation;
        b.allowSleep = desc.allowSleep;
        b.sleeping = false;
        b.ccd = desc.continuousCollision;
        b.sleepTimer = 0.0f;
        b.shapes = desc.shapes;
        if (b.shapes.empty()) {
            b.shapes.push_back(ColliderShape2D{});
        }
        b.userData = desc.userData;

        if (b.type == BodyType::Dynamic) {
            float mass = 0.0f;
            float inertia = 0.0f;
            for (const auto& s : b.shapes) {
                const float matDensity = std::max(0.01f, s.material.density);
                float mPart = 0.0f;
                float iLocal = 0.0f;
                if (s.type == ShapeType::Circle) {
                    const float r = std::max(0.5f, s.radius);
                    mPart = 3.14159265f * r * r * matDensity * 0.001f;
                    iLocal = 0.5f * mPart * r * r;
                } else if (s.type == ShapeType::Capsule) {
                    const float r = std::max(0.5f, s.radius);
                    const float h = std::max(0.0f, s.halfHeight * 2.0f);
                    const float diskMass = 3.14159265f * r * r * matDensity * 0.001f;
                    const float rectMass = (2.0f * r * h) * matDensity * 0.001f;
                    mPart = diskMass + rectMass;
                    iLocal = rectMass * (4.0f * r * r + h * h) / 12.0f +
                             diskMass * (0.5f * r * r + s.halfHeight * s.halfHeight);
                } else if (s.type == ShapeType::Polygon && s.polygonVertexCount >= 3u) {
                    const std::uint32_t vc = std::min<std::uint32_t>(s.polygonVertexCount, 8u);
                    float signedArea2 = 0.0f;
                    float momentNum = 0.0f;
                    for (std::uint32_t vi = 0; vi < vc; ++vi) {
                        const Vec2 p0 = s.polygonVertices[vi];
                        const Vec2 p1 = s.polygonVertices[(vi + 1u) % vc];
                        const float cross = p0.x * p1.y - p0.y * p1.x;
                        signedArea2 += cross;
                        momentNum += std::abs(cross) *
                            ((p0.x * p0.x + p0.y * p0.y) +
                             (p0.x * p1.x + p0.y * p1.y) +
                             (p1.x * p1.x + p1.y * p1.y));
                    }
                    const float area = std::max(1.0f, std::abs(signedArea2) * 0.5f);
                    mPart = area * matDensity * 0.001f;
                    iLocal = (std::abs(signedArea2) > 1e-4f)
                        ? (mPart * momentNum / (6.0f * std::abs(signedArea2)))
                        : (0.5f * mPart * 16.0f * 16.0f);
                } else {
                    const float w = s.halfExtents.x * 2.0f;
                    const float h = s.halfExtents.y * 2.0f;
                    mPart = std::max(1.0f, w * h) * matDensity * 0.001f;
                    iLocal = (mPart / 12.0f) * (w * w + h * h);
                }
                const float offSq = s.offset.x * s.offset.x + s.offset.y * s.offset.y;
                mass += mPart;
                inertia += iLocal + mPart * offSq;
            }
            b.invMass = 1.0f / std::max(0.1f, mass);
            b.invInertia = desc.fixedRotation ? 0.0f : (1.0f / std::max(1.0f, inertia));
        } else {
            b.invMass = 0.0f;
            b.invInertia = 0.0f;
        }
        ++aliveCount_;
        return BodyHandle{idx + 1u, b.generation};
    }

    void destroyBody(BodyHandle handle) noexcept override {
        auto* b = resolve(handle);
        if (b == nullptr) {
            return;
        }
        b->alive = false;
        ++b->generation;
        if (b->generation == 0) {
            b->generation = 1;
        }
        freeSlots_.push_back(handle.id - 1u);
        if (aliveCount_ > 0) {
            --aliveCount_;
        }
    }

    bool isBodyValid(BodyHandle handle) const noexcept override {
        return resolveConst(handle) != nullptr;
    }

    void setPosition(BodyHandle handle, Vec2 pos) noexcept override {
        if (auto* b = resolve(handle)) {
            b->position = pos;
            b->prevPosition = pos;
            b->sleeping = false;
        }
    }

    Vec2 position(BodyHandle handle) const noexcept override {
        const auto* b = resolveConst(handle);
        return b ? b->position : Vec2{};
    }

    float rotation(BodyHandle handle) const noexcept override {
        const auto* b = resolveConst(handle);
        return b ? b->rotation : 0.0f;
    }

    Vec2 interpolatedPosition(BodyHandle handle, float alpha) const noexcept override {
        const auto* b = resolveConst(handle);
        if (b == nullptr) {
            return {};
        }
        const float a = std::clamp(alpha, 0.0f, 1.0f);
        return {
            b->prevPosition.x + (b->position.x - b->prevPosition.x) * a,
            b->prevPosition.y + (b->position.y - b->prevPosition.y) * a,
        };
    }

    void setVelocity(BodyHandle handle, Vec2 vel) noexcept override {
        if (auto* b = resolve(handle)) {
            b->linearVelocity = vel;
            b->sleeping = false;
            b->sleepTimer = 0.0f;
        }
    }

    Vec2 velocity(BodyHandle handle) const noexcept override {
        const auto* b = resolveConst(handle);
        return b ? b->linearVelocity : Vec2{};
    }

    void applyImpulse(BodyHandle handle, Vec2 impulse) noexcept override {
        if (auto* b = resolve(handle); b && b->type == BodyType::Dynamic) {
            b->linearVelocity.x += impulse.x * b->invMass;
            b->linearVelocity.y += impulse.y * b->invMass;
            b->sleeping = false;
            b->sleepTimer = 0.0f;
        }
    }

    void applyForce(BodyHandle handle, Vec2 force) noexcept override {
        if (auto* b = resolve(handle); b && b->type == BodyType::Dynamic) {
            b->accumulatedForce.x += force.x;
            b->accumulatedForce.y += force.y;
            b->sleeping = false;
        }
    }

    void wakeBody(BodyHandle handle) noexcept override {
        if (auto* b = resolve(handle)) {
            b->sleeping = false;
            b->sleepTimer = 0.0f;
        }
    }

    void addDistanceSpringJoint(const Joint2DDesc& joint) override {
        joints_.push_back(joint);
    }

    void step(float fixedDt) override {
        if (fixedDt <= 0.0f) {
            return;
        }
        Clock stepClk;

        // 1. Integrate forces/velocities
        bodyAabbs_.resize(bodies_.size());

        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            auto& b = bodies_[i];
            if (!b.alive) {
                continue;
            }
            b.prevPosition = b.position;
            if (b.type == BodyType::Dynamic && !b.sleeping) {
                b.linearVelocity.x += (settings_.gravity.x * b.gravityScale +
                                       b.accumulatedForce.x * b.invMass) * fixedDt;
                b.linearVelocity.y += (settings_.gravity.y * b.gravityScale +
                                       b.accumulatedForce.y * b.invMass) * fixedDt;
                const float linDamp = std::max(0.0f, 1.0f - b.linearDamping * fixedDt);
                const float angDamp = std::max(0.0f, 1.0f - b.angularDamping * fixedDt);
                b.linearVelocity.x *= linDamp;
                b.linearVelocity.y *= linDamp;
                b.angularVelocity *= angDamp;
            }
            b.accumulatedForce = {0.0f, 0.0f};
        }

        // 2. Spring joints
        for (const auto& j : joints_) {
            auto* a = resolve(j.bodyA);
            auto* b = resolve(j.bodyB);
            if (!a || !b) {
                continue;
            }
            const Vec2 d = b->position - a->position;
            const float dist = std::sqrt(d.x * d.x + d.y * d.y);
            if (dist < 1e-5f) {
                continue;
            }
            const Vec2 dir{d.x / dist, d.y / dist};
            const float stretch = dist - j.restLength;
            const Vec2 relVel = b->linearVelocity - a->linearVelocity;
            const float velAlong = relVel.x * dir.x + relVel.y * dir.y;
            const float forceMag = j.stiffness * stretch + j.damping * velAlong;
            const Vec2 impulse{dir.x * forceMag * fixedDt, dir.y * forceMag * fixedDt};
            if (a->type == BodyType::Dynamic) {
                a->linearVelocity = a->linearVelocity + impulse * a->invMass;
                a->sleeping = false;
            }
            if (b->type == BodyType::Dynamic) {
                b->linearVelocity = b->linearVelocity - impulse * b->invMass;
                b->sleeping = false;
            }
        }

        // 3. Integrate positions + compute world bounds / CCD swept bounds
        sapEntries_.clear();
        sapEntries_.reserve(bodies_.size());
        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            auto& b = bodies_[i];
            if (!b.alive) {
                continue;
            }
            if (b.type != BodyType::Static && !b.sleeping) {
                b.position.x += b.linearVelocity.x * fixedDt;
                b.position.y += b.linearVelocity.y * fixedDt;
                b.rotation += b.angularVelocity * fixedDt;
            }
            bodyAabbs_[i] = computeBodyAabb(b);
            sapEntries_.push_back({bodyAabbs_[i].minX, bodyAabbs_[i].maxX, static_cast<std::uint32_t>(i)});
        }

        // Swept CCD substep pass for fast continuous-collision bodies
        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            auto& b = bodies_[i];
            if (!b.alive || !b.ccd || b.type != BodyType::Dynamic || b.sleeping) {
                continue;
            }
            const Vec2 delta = b.position - b.prevPosition;
            const float dist = std::sqrt(delta.x * delta.x + delta.y * delta.y);
            float minCharSize = 1e9f;
            for (const auto& s : b.shapes) {
                if (s.isTrigger) continue;
                if (s.type == ShapeType::Circle || s.type == ShapeType::Capsule) {
                    minCharSize = std::min(minCharSize, std::max(0.5f, s.radius));
                } else {
                    minCharSize = std::min(minCharSize, std::max(0.5f, std::min(s.halfExtents.x, s.halfExtents.y)));
                }
            }
            if (minCharSize > 1e8f || dist <= minCharSize * 0.5f) {
                continue;
            }
            const Vec2 endPos = b.position;
            const float endRot = b.rotation;
            const float startRot = endRot - b.angularVelocity * fixedDt;
            const Aabb prevAabb = computeBodyAabb(b); // includes current endPos
            const BodyState startState = [&]() {
                BodyState s = b;
                s.position = b.prevPosition;
                s.rotation = startRot;
                return s;
            }();
            const Aabb startAabb = computeBodyAabb(startState);
            const Aabb swept{
                std::min(startAabb.minX, prevAabb.minX),
                std::min(startAabb.minY, prevAabb.minY),
                std::max(startAabb.maxX, prevAabb.maxX),
                std::max(startAabb.maxY, prevAabb.maxY)
            };

            const int steps = std::clamp(static_cast<int>(std::ceil(dist / (minCharSize * 0.5f))), 2, 16);
            bool hitAny = false;
            for (int stepIdx = 1; stepIdx <= steps && !hitAny; ++stepIdx) {
                const float frac = static_cast<float>(stepIdx) / static_cast<float>(steps);
                b.position = b.prevPosition + delta * frac;
                b.rotation = startRot + (endRot - startRot) * frac;
                for (std::size_t j = 0; j < bodies_.size() && !hitAny; ++j) {
                    if (j == i || !bodies_[j].alive) continue;
                    const auto& ob = bodies_[j];
                    const auto& oa = bodyAabbs_[j];
                    if (swept.maxX < oa.minX || swept.minX > oa.maxX ||
                        swept.maxY < oa.minY || swept.minY > oa.maxY) {
                        continue;
                    }
                    for (const auto& sa : b.shapes) {
                        if (sa.isTrigger) continue;
                        for (const auto& sb : ob.shapes) {
                            if (sb.isTrigger) continue;
                            if ((sa.layer & sb.mask) == 0u || (sb.layer & sa.mask) == 0u) continue;
                            if (intersectShapes(b, sa, ob, sb).hit) {
                                hitAny = true;
                                break;
                            }
                        }
                        if (hitAny) break;
                    }
                }
            }
            if (!hitAny) {
                b.position = endPos;
                b.rotation = endRot;
            } else {
                bodyAabbs_[i] = computeBodyAabb(b);
            }
        }
        for (auto& entry : sapEntries_) {
            entry.minX = bodyAabbs_[entry.index].minX;
            entry.maxX = bodyAabbs_[entry.index].maxX;
        }
        std::sort(sapEntries_.begin(), sapEntries_.end(),
                  [](const SapEntry2D& a, const SapEntry2D& b) { return a.minX < b.minX; });

        // 4. Broadphase (Sweep-and-Prune) + Narrowphase
        struct CandidateManifold {
            std::size_t idxA;
            std::size_t idxB;
            std::size_t shapeA;
            std::size_t shapeB;
            Manifold manifold;
        };
        std::vector<CandidateManifold> solidManifolds;
        std::unordered_map<PairKey2D, std::uint8_t, PairKey2DHash> currentContacts;
        std::unordered_map<PairKey2D, std::uint8_t, PairKey2DHash> currentTriggers;
        std::vector<ContactEvent> pendingEnters;

        for (std::size_t si = 0; si < sapEntries_.size(); ++si) {
            const auto& saEntry = sapEntries_[si];
            const std::size_t idxA = saEntry.index;
            const auto& rawA = bodies_[idxA];
            for (std::size_t sj = si + 1; sj < sapEntries_.size(); ++sj) {
                const auto& sbEntry = sapEntries_[sj];
                if (sbEntry.minX > saEntry.maxX) {
                    break;
                }
                const std::size_t idxB = sbEntry.index;
                const auto& rawB = bodies_[idxB];
                if ((rawA.type == BodyType::Static && rawB.type == BodyType::Static) ||
                    (rawA.sleeping && rawB.sleeping)) {
                    continue;
                }
                const auto& aa = bodyAabbs_[idxA];
                const auto& ab = bodyAabbs_[idxB];
                if (aa.maxY < ab.minY || ab.maxY < aa.minY) {
                    continue;
                }
                const std::size_t i = std::min(idxA, idxB);
                const std::size_t j = std::max(idxA, idxB);
                const auto& ba = bodies_[i];
                const auto& bb = bodies_[j];

                for (std::size_t saIdx = 0; saIdx < ba.shapes.size(); ++saIdx) {
                    for (std::size_t sbIdx = 0; sbIdx < bb.shapes.size(); ++sbIdx) {
                        const auto& sa = ba.shapes[saIdx];
                        const auto& sb = bb.shapes[sbIdx];
                        if ((sa.layer & sb.mask) == 0u || (sb.layer & sa.mask) == 0u) {
                            continue;
                        }
                        const Manifold m = intersectShapes(ba, sa, bb, sb);
                        if (!m.hit) {
                            continue;
                        }
                        const BodyHandle ha{static_cast<std::uint32_t>(i + 1u), ba.generation};
                        const BodyHandle hb{static_cast<std::uint32_t>(j + 1u), bb.generation};
                        const PairKey2D pk = PairKey2D::make(ha, hb);
                        if (sa.isTrigger || sb.isTrigger) {
                            currentTriggers[pk] = 1u;
                            if (!prevTriggers_.contains(pk) && onTriggerEnter_) {
                                pendingEnters.push_back(ContactEvent{ha, hb, m.normal, m.point, true});
                            }
                        } else {
                            currentContacts[pk] = 1u;
                            if (!prevContacts_.contains(pk) && onCollisionEnter_) {
                                pendingEnters.push_back(ContactEvent{ha, hb, m.normal, m.point, false});
                            }
                            solidManifolds.push_back({i, j, saIdx, sbIdx, m});
                        }
                    }
                }
            }
        }

        // 5. Multi-iteration impulse + angular + positional solver
        const float gravMag = std::sqrt(settings_.gravity.x * settings_.gravity.x +
                                        settings_.gravity.y * settings_.gravity.y);
        const float bounceThreshold = std::max(0.5f, gravMag * fixedDt * 1.25f);
        const std::uint32_t velIters = std::max(1u, settings_.velocityIterations);
        for (std::uint32_t iter = 0; iter < velIters; ++iter) {
            for (const auto& cm : solidManifolds) {
                auto& ba = bodies_[cm.idxA];
                auto& bb = bodies_[cm.idxB];
                const auto& sa = ba.shapes[cm.shapeA];
                const auto& sb = bb.shapes[cm.shapeB];
                const Manifold& m = cm.manifold;

                const Vec2 rA = m.point - ba.position;
                const Vec2 rB = m.point - bb.position;
                const Vec2 velA = ba.linearVelocity + Vec2{-ba.angularVelocity * rA.y, ba.angularVelocity * rA.x};
                const Vec2 velB = bb.linearVelocity + Vec2{-bb.angularVelocity * rB.y, bb.angularVelocity * rB.x};
                const Vec2 rv = velB - velA;
                const float velAlongNormal = rv.x * m.normal.x + rv.y * m.normal.y;
                if (velAlongNormal > 0.0f) {
                    continue;
                }

                const float rACrossN = rA.x * m.normal.y - rA.y * m.normal.x;
                const float rBCrossN = rB.x * m.normal.y - rB.y * m.normal.x;
                const float denom = ba.invMass + bb.invMass +
                                    rACrossN * rACrossN * ba.invInertia +
                                    rBCrossN * rBCrossN * bb.invInertia;
                if (denom <= 1e-6f) {
                    continue;
                }

                const float e = (iter == 0 && velAlongNormal < -bounceThreshold)
                    ? std::min(sa.material.restitution, sb.material.restitution)
                    : 0.0f;
                const float jImpulse = -(1.0f + e) * velAlongNormal / denom;
                const Vec2 impulse{m.normal.x * jImpulse, m.normal.y * jImpulse};
                if (ba.type == BodyType::Dynamic) {
                    ba.linearVelocity = ba.linearVelocity - impulse * ba.invMass;
                    ba.angularVelocity -= rACrossN * jImpulse * ba.invInertia;
                    ba.sleeping = false;
                }
                if (bb.type == BodyType::Dynamic) {
                    bb.linearVelocity = bb.linearVelocity + impulse * bb.invMass;
                    bb.angularVelocity += rBCrossN * jImpulse * bb.invInertia;
                    bb.sleeping = false;
                }

                // Friction (with angular torque r x F)
                const Vec2 rvAfter = (bb.linearVelocity + Vec2{-bb.angularVelocity * rB.y, bb.angularVelocity * rB.x}) -
                                     (ba.linearVelocity + Vec2{-ba.angularVelocity * rA.y, ba.angularVelocity * rA.x});
                Vec2 tangent = rvAfter - m.normal * (rvAfter.x * m.normal.x + rvAfter.y * m.normal.y);
                const float tLen = std::sqrt(tangent.x * tangent.x + tangent.y * tangent.y);
                if (tLen > 1e-5f) {
                    tangent = tangent / tLen;
                    const float rACrossT = rA.x * tangent.y - rA.y * tangent.x;
                    const float rBCrossT = rB.x * tangent.y - rB.y * tangent.x;
                    const float denomT = ba.invMass + bb.invMass +
                                         rACrossT * rACrossT * ba.invInertia +
                                         rBCrossT * rBCrossT * bb.invInertia;
                    if (denomT > 1e-6f) {
                        const float jt = -(rvAfter.x * tangent.x + rvAfter.y * tangent.y) / denomT;
                        const float mu = std::sqrt(sa.material.friction * sb.material.friction);
                        const float clampedJt = std::clamp(jt, -jImpulse * mu, jImpulse * mu);
                        const Vec2 fricImp = tangent * clampedJt;
                        if (ba.type == BodyType::Dynamic) {
                            ba.linearVelocity = ba.linearVelocity - fricImp * ba.invMass;
                            ba.angularVelocity -= rACrossT * clampedJt * ba.invInertia;
                        }
                        if (bb.type == BodyType::Dynamic) {
                            bb.linearVelocity = bb.linearVelocity + fricImp * bb.invMass;
                            bb.angularVelocity += rBCrossT * clampedJt * bb.invInertia;
                        }
                    }
                }
            }
        }

        // Positional correction
        const std::uint32_t posIters = std::max(1u, settings_.positionIterations);
        for (std::uint32_t pIter = 0; pIter < posIters; ++pIter) {
            for (const auto& cm : solidManifolds) {
                auto& ba = bodies_[cm.idxA];
                auto& bb = bodies_[cm.idxB];
                const float invMassSum = ba.invMass + bb.invMass;
                if (invMassSum <= 0.0f) {
                    continue;
                }
                constexpr float kSlop = 0.05f;
                const float kPercent = 0.6f / static_cast<float>(posIters);
                const float corrMag = std::max(0.0f, cm.manifold.penetration - kSlop) / invMassSum * kPercent;
                const Vec2 corr{cm.manifold.normal.x * corrMag, cm.manifold.normal.y * corrMag};
                if (ba.type == BodyType::Dynamic) ba.position = ba.position - corr * ba.invMass;
                if (bb.type == BodyType::Dynamic) bb.position = bb.position + corr * bb.invMass;
            }
        }

        // Collect exit events using preserved BodyHandle generations, update sets, then dispatch safely
        std::vector<ContactEvent> pendingExits;
        for (const auto& [pk, unused] : prevContacts_) {
            (void)unused;
            if (!currentContacts.contains(pk) && onCollisionExit_) {
                pendingExits.push_back(ContactEvent{pk.a, pk.b, {}, {}, false});
            }
        }
        for (const auto& [pk, unused] : prevTriggers_) {
            (void)unused;
            if (!currentTriggers.contains(pk) && onTriggerExit_) {
                pendingExits.push_back(ContactEvent{pk.a, pk.b, {}, {}, true});
            }
        }
        prevContacts_ = std::move(currentContacts);
        prevTriggers_ = std::move(currentTriggers);

        // Sleep tracking & stats
        std::uint32_t active = 0;
        std::uint32_t sleeping = 0;
        for (auto& b : bodies_) {
            if (!b.alive) {
                continue;
            }
            if (b.type == BodyType::Dynamic && b.allowSleep) {
                const float speedSq = b.linearVelocity.x * b.linearVelocity.x +
                                      b.linearVelocity.y * b.linearVelocity.y;
                if (speedSq < settings_.sleepVelocityThreshold * settings_.sleepVelocityThreshold) {
                    b.sleepTimer += fixedDt;
                    if (b.sleepTimer >= 0.5f) {
                        b.sleeping = true;
                        b.linearVelocity = {0.0f, 0.0f};
                        b.angularVelocity = 0.0f;
                    }
                } else {
                    b.sleepTimer = 0.0f;
                    b.sleeping = false;
                }
            }
            if (b.sleeping) ++sleeping;
            else ++active;
        }

        stats_.bodyCount = aliveCount_;
        stats_.activeBodies = active;
        stats_.sleepingBodies = sleeping;
        stats_.contactCount = static_cast<std::uint32_t>(solidManifolds.size());
        stats_.lastStepMs = stepClk.elapsedSeconds() * 1000.0;

        // Dispatch user callbacks after internal vectors/indices are done (callbacks may call createBody/destroyBody)
        for (const auto& ev : pendingEnters) {
            if (ev.isTrigger) {
                if (onTriggerEnter_) onTriggerEnter_(ev);
            } else {
                if (onCollisionEnter_) onCollisionEnter_(ev);
            }
        }
        for (const auto& ev : pendingExits) {
            if (ev.isTrigger) {
                if (onTriggerExit_) onTriggerExit_(ev);
            } else {
                if (onCollisionExit_) onCollisionExit_(ev);
            }
        }
    }

    RaycastHit2D raycast(Vec2 origin,
                         Vec2 direction,
                         float maxDistance,
                         std::uint32_t layerMask) const override {
        RaycastHit2D best;
        best.distance = maxDistance;
        const float dLen = std::sqrt(direction.x * direction.x + direction.y * direction.y);
        if (dLen < 1e-6f || maxDistance <= 0.0f) {
            return best;
        }
        const Vec2 dir = direction / dLen;

        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            const auto& b = bodies_[i];
            if (!b.alive) continue;
            for (const auto& s : b.shapes) {
                if ((s.layer & layerMask) == 0u) continue;
                auto testRayCircle = [&](Vec2 c, float radius) {
                    const Vec2 oc = origin - c;
                    const float proj = oc.x * dir.x + oc.y * dir.y;
                    const float cVal = oc.x * oc.x + oc.y * oc.y - radius * radius;
                    const float disc = proj * proj - cVal;
                    if (disc >= 0.0f) {
                        const float sqrtDisc = std::sqrt(disc);
                        float t = -proj - sqrtDisc;
                        if (t < 0.0f) {
                            t = -proj + sqrtDisc;
                        }
                        if (t >= 0.0f && t < best.distance) {
                            best.hit = true;
                            best.distance = t;
                            best.body = BodyHandle{static_cast<std::uint32_t>(i + 1u), b.generation};
                            best.point = origin + dir * t;
                            const Vec2 n = best.point - c;
                            const float nl = std::sqrt(n.x * n.x + n.y * n.y);
                            best.normal = (nl > 1e-5f) ? (n / nl) : Vec2{0.0f, -1.0f};
                        }
                    }
                };

                auto testRayLocalBox = [&](Vec2 center, float rotation, Vec2 halfExt) {
                    const Vec2 localOrig = rotateVec(origin - center, -rotation);
                    const Vec2 localDir = rotateVec(dir, -rotation);
                    float tMin = 0.0f;
                    float tMax = best.distance;
                    Vec2 hitNormalLocal{0.0f, 0.0f};
                    auto slab = [&](float origC, float dirC, float minB, float maxB, Vec2 negN, Vec2 posN) {
                        if (std::abs(dirC) < 1e-6f) return origC >= minB && origC <= maxB;
                        float t1 = (minB - origC) / dirC;
                        float t2 = (maxB - origC) / dirC;
                        Vec2 n = negN;
                        if (t1 > t2) { std::swap(t1, t2); n = posN; }
                        if (t1 > tMin) { tMin = t1; hitNormalLocal = n; }
                        tMax = std::min(tMax, t2);
                        return tMin <= tMax;
                    };
                    if (slab(localOrig.x, localDir.x, -halfExt.x, halfExt.x, {-1.0f, 0.0f}, {1.0f, 0.0f}) &&
                        slab(localOrig.y, localDir.y, -halfExt.y, halfExt.y, {0.0f, -1.0f}, {0.0f, 1.0f})) {
                        if (tMin >= 0.0f && tMin < best.distance) {
                            best.hit = true;
                            best.distance = tMin;
                            best.body = BodyHandle{static_cast<std::uint32_t>(i + 1u), b.generation};
                            best.point = origin + dir * tMin;
                            best.normal = rotateVec(hitNormalLocal, rotation);
                        }
                    }
                };

                if (s.type == ShapeType::Circle) {
                    const Vec2 c = b.position + rotateVec(s.offset, b.rotation);
                    testRayCircle(c, s.radius);
                } else if (s.type == ShapeType::Box) {
                    const Vec2 c = b.position + rotateVec(s.offset, b.rotation);
                    testRayLocalBox(c, b.rotation, s.halfExtents);
                } else if (s.type == ShapeType::Capsule) {
                    const Vec2 c = b.position + rotateVec(s.offset, b.rotation);
                    const Vec2 axis = rotateVec({0.0f, s.halfHeight}, b.rotation);
                    testRayLocalBox(c, b.rotation, {s.radius, s.halfHeight});
                    testRayCircle(c - axis, s.radius);
                    testRayCircle(c + axis, s.radius);
                } else {
                    std::array<Vec2, 8> verts{};
                    std::uint32_t count = 0;
                    gatherWorldPoly(b, s, verts, count);
                    if (count >= 3u) {
                        Vec2 center{0.0f, 0.0f};
                        for (std::uint32_t k = 0; k < count; ++k) {
                            center = center + verts[k];
                        }
                        center = center * (1.0f / static_cast<float>(count));

                        float tEnter = 0.0f;
                        float tLeave = best.distance;
                        Vec2 enterNormal{0.0f, -1.0f};
                        bool valid = true;
                        for (std::uint32_t k = 0; k < count; ++k) {
                            const Vec2 v0 = verts[k];
                            const Vec2 v1 = verts[(k + 1u) % count];
                            const Vec2 edge = v1 - v0;
                            const float edgeLen = std::sqrt(edge.x * edge.x + edge.y * edge.y);
                            if (edgeLen < 1e-6f) continue;
                            Vec2 outN{edge.y / edgeLen, -edge.x / edgeLen};
                            const Vec2 toMid = ((v0 + v1) * 0.5f) - center;
                            if ((toMid.x * outN.x + toMid.y * outN.y) < 0.0f) {
                                outN = {-outN.x, -outN.y};
                            }
                            const float num = -((origin.x - v0.x) * outN.x + (origin.y - v0.y) * outN.y);
                            const float den = dir.x * outN.x + dir.y * outN.y;
                            if (std::abs(den) < 1e-6f) {
                                if (num < 0.0f) { valid = false; break; }
                            } else {
                                const float t = num / den;
                                if (den < 0.0f) {
                                    if (t > tEnter) { tEnter = t; enterNormal = outN; }
                                } else {
                                    tLeave = std::min(tLeave, t);
                                }
                                if (tEnter > tLeave) { valid = false; break; }
                            }
                        }
                        if (valid && tEnter >= 0.0f && tEnter < best.distance) {
                            best.hit = true;
                            best.distance = tEnter;
                            best.body = BodyHandle{static_cast<std::uint32_t>(i + 1u), b.generation};
                            best.point = origin + dir * tEnter;
                            best.normal = enterNormal;
                        }
                    }
                }
            }
        }
        return best;
    }

    std::vector<BodyHandle> overlapCircle(Vec2 center,
                                          float radius,
                                          std::uint32_t layerMask) const override {
        BodyState probe;
        probe.position = center;
        ColliderShape2D probeShape;
        probeShape.type = ShapeType::Circle;
        probeShape.radius = radius;

        std::vector<BodyHandle> hits;
        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            const auto& b = bodies_[i];
            if (!b.alive) continue;
            for (const auto& s : b.shapes) {
                if ((s.layer & layerMask) != 0u && intersectShapes(probe, probeShape, b, s).hit) {
                    hits.push_back(BodyHandle{static_cast<std::uint32_t>(i + 1u), b.generation});
                    break;
                }
            }
        }
        return hits;
    }

    std::vector<BodyHandle> overlapBox(Vec2 center,
                                       Vec2 halfExtents,
                                       std::uint32_t layerMask) const override {
        BodyState probe;
        probe.position = center;
        ColliderShape2D probeShape;
        probeShape.type = ShapeType::Box;
        probeShape.halfExtents = halfExtents;

        std::vector<BodyHandle> hits;
        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            const auto& b = bodies_[i];
            if (!b.alive) continue;
            for (const auto& s : b.shapes) {
                if ((s.layer & layerMask) != 0u && intersectShapes(probe, probeShape, b, s).hit) {
                    hits.push_back(BodyHandle{static_cast<std::uint32_t>(i + 1u), b.generation});
                    break;
                }
            }
        }
        return hits;
    }

    void setCollisionEnterCallback(std::function<void(const ContactEvent&)> cb) override {
        onCollisionEnter_ = std::move(cb);
    }
    void setCollisionExitCallback(std::function<void(const ContactEvent&)> cb) override {
        onCollisionExit_ = std::move(cb);
    }
    void setTriggerEnterCallback(std::function<void(const ContactEvent&)> cb) override {
        onTriggerEnter_ = std::move(cb);
    }
    void setTriggerExitCallback(std::function<void(const ContactEvent&)> cb) override {
        onTriggerExit_ = std::move(cb);
    }

    void debugDraw(Renderer2D& renderer) const override {
        for (const auto& b : bodies_) {
            if (!b.alive) continue;
            const Color col = (b.type == BodyType::Static)
                                  ? Color::cyan()
                                  : (b.sleeping ? Color::amber() : Color::green());
            for (const auto& s : b.shapes) {
                const Vec2 c = b.position + rotateVec(s.offset, b.rotation);
                if (s.type == ShapeType::Circle || s.type == ShapeType::Capsule) {
                    renderer.drawCircle(c, s.radius, col, 20, 5);
                } else {
                    std::array<Vec2, 8> verts{};
                    std::uint32_t count = 0;
                    gatherWorldPoly(b, s, verts, count);
                    for (std::uint32_t k = 0; k < count; ++k) {
                        renderer.drawLine(verts[k], verts[(k + 1u) % count], 2.0f, col, 5);
                    }
                }
            }
        }
    }

    PhysicsStats stats() const noexcept override { return stats_; }

private:
    BodyState* resolve(BodyHandle h) noexcept {
        if (h.id == 0 || h.id > bodies_.size()) return nullptr;
        auto& b = bodies_[h.id - 1u];
        return (b.alive && b.generation == h.generation) ? &b : nullptr;
    }

    const BodyState* resolveConst(BodyHandle h) const noexcept {
        if (h.id == 0 || h.id > bodies_.size()) return nullptr;
        const auto& b = bodies_[h.id - 1u];
        return (b.alive && b.generation == h.generation) ? &b : nullptr;
    }

    PhysicsSettings settings_{};
    std::vector<BodyState> bodies_;
    std::vector<Aabb> bodyAabbs_;
    std::vector<SapEntry2D> sapEntries_;
    std::vector<std::uint32_t> freeSlots_;
    std::uint32_t aliveCount_ = 0;
    std::vector<Joint2DDesc> joints_;
    std::unordered_map<PairKey2D, std::uint8_t, PairKey2DHash> prevContacts_;
    std::unordered_map<PairKey2D, std::uint8_t, PairKey2DHash> prevTriggers_;

    std::function<void(const ContactEvent&)> onCollisionEnter_;
    std::function<void(const ContactEvent&)> onCollisionExit_;
    std::function<void(const ContactEvent&)> onTriggerEnter_;
    std::function<void(const ContactEvent&)> onTriggerExit_;

    PhysicsStats stats_{};
};

std::unique_ptr<IPhysicsWorld2D> createPhysicsWorld2D(const PhysicsSettings& settings) {
    return std::make_unique<PhysicsWorld2D>(settings);
}

} // namespace Matrix::Physics2D
