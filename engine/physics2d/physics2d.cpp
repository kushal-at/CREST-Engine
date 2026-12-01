#include "matrix/physics2d/physics2d.hpp"
#include "matrix/core/clock.hpp"
#include "matrix/navigation/navigation.hpp"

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

    m.hit = true;
    m.penetration = bestOverlap;
    m.normal = bestAxis;
    m.point = (centerA + centerB) * 0.5f;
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

std::uint64_t pairKey(std::uint32_t a, std::uint32_t b) noexcept {
    if (a > b) {
        std::swap(a, b);
    }
    return (static_cast<std::uint64_t>(a) << 32u) | b;
}

struct StoredPair {
    BodyHandle a;
    BodyHandle b;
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
                if (s.type == ShapeType::Circle || s.type == ShapeType::Capsule) {
                    const float mPart = 3.14159f * s.radius * s.radius * matDensity * 0.001f;
                    mass += mPart;
                    inertia += 0.5f * mPart * s.radius * s.radius;
                } else {
                    const float w = s.halfExtents.x * 2.0f;
                    const float h = s.halfExtents.y * 2.0f;
                    const float mPart = (w * h) * matDensity * 0.001f;
                    mass += mPart;
                    inertia += (mPart / 12.0f) * (w * w + h * h);
                }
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
        float worldMinX = 0.0f, worldMinY = 0.0f, worldMaxX = 0.0f, worldMaxY = 0.0f;
        bool hasAnyBody = false;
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

        // 3. Integrate positions + compute world bounds for Quadtree broadphase
        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            auto& b = bodies_[i];
            if (!b.alive) {
                continue;
            }
            if (b.type != BodyType::Static && !b.sleeping) {
                const int subSteps = b.ccd ? 4 : 1;
                const float subDt = fixedDt / static_cast<float>(subSteps);
                for (int s = 0; s < subSteps; ++s) {
                    b.position.x += b.linearVelocity.x * subDt;
                    b.position.y += b.linearVelocity.y * subDt;
                    b.rotation += b.angularVelocity * subDt;
                }
            }
            const Aabb aabb = computeBodyAabb(b);
            bodyAabbs_[i] = aabb;
            if (!hasAnyBody) {
                worldMinX = aabb.minX;
                worldMinY = aabb.minY;
                worldMaxX = aabb.maxX;
                worldMaxY = aabb.maxY;
                hasAnyBody = true;
            } else {
                worldMinX = std::min(worldMinX, aabb.minX);
                worldMinY = std::min(worldMinY, aabb.minY);
                worldMaxX = std::max(worldMaxX, aabb.maxX);
                worldMaxY = std::max(worldMaxY, aabb.maxY);
            }
        }

        // 4. Broadphase via Quadtree2D
        struct CandidateManifold {
            std::size_t idxA;
            std::size_t idxB;
            std::size_t shapeA;
            std::size_t shapeB;
            Manifold manifold;
        };
        std::vector<CandidateManifold> solidManifolds;
        std::unordered_map<std::uint64_t, StoredPair> currentContacts;
        std::unordered_map<std::uint64_t, StoredPair> currentTriggers;

        if (hasAnyBody) {
            Navigation::Quadtree2D broadphase(
                {worldMinX - 16.0f, worldMinY - 16.0f,
                 std::max(64.0f, (worldMaxX - worldMinX) + 32.0f),
                 std::max(64.0f, (worldMaxY - worldMinY) + 32.0f)});
            for (std::size_t i = 0; i < bodies_.size(); ++i) {
                if (!bodies_[i].alive) {
                    continue;
                }
                const auto& a = bodyAabbs_[i];
                broadphase.insert({static_cast<std::uint64_t>(i),
                                   {a.minX, a.minY, a.maxX - a.minX, a.maxY - a.minY}});
            }

            for (std::size_t i = 0; i < bodies_.size(); ++i) {
                const auto& ba = bodies_[i];
                if (!ba.alive) {
                    continue;
                }
                const auto& aa = bodyAabbs_[i];
                const auto candidates = broadphase.query(
                    {aa.minX, aa.minY, aa.maxX - aa.minX, aa.maxY - aa.minY});
                for (std::uint64_t candId : candidates) {
                    const std::size_t j = static_cast<std::size_t>(candId);
                    if (j <= i) {
                        continue;
                    }
                    const auto& bb = bodies_[j];
                    if (!bb.alive || (ba.type == BodyType::Static && bb.type == BodyType::Static) ||
                        (ba.sleeping && bb.sleeping)) {
                        continue;
                    }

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
                            const std::uint64_t pk = pairKey(ha.id, hb.id);
                            if (sa.isTrigger || sb.isTrigger) {
                                currentTriggers.emplace(pk, StoredPair{ha, hb});
                                if (!prevTriggers_.contains(pk) && onTriggerEnter_) {
                                    onTriggerEnter_(ContactEvent{ha, hb, m.normal, m.point, true});
                                }
                            } else {
                                currentContacts.emplace(pk, StoredPair{ha, hb});
                                if (!prevContacts_.contains(pk) && onCollisionEnter_) {
                                    onCollisionEnter_(ContactEvent{ha, hb, m.normal, m.point, false});
                                }
                                solidManifolds.push_back({i, j, saIdx, sbIdx, m});
                            }
                        }
                    }
                }
            }
        }

        // 5. Multi-iteration impulse + angular + positional solver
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

                const float e = (iter == 0) ? std::min(sa.material.restitution, sb.material.restitution) : 0.0f;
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

        // Exit callbacks using preserved BodyHandle generations
        for (const auto& [pk, pair] : prevContacts_) {
            if (!currentContacts.contains(pk) && onCollisionExit_) {
                onCollisionExit_(ContactEvent{pair.a, pair.b, {}, {}, false});
            }
        }
        for (const auto& [pk, pair] : prevTriggers_) {
            if (!currentTriggers.contains(pk) && onTriggerExit_) {
                onTriggerExit_(ContactEvent{pair.a, pair.b, {}, {}, true});
            }
        }
        prevContacts_.clear();
        for (const auto& [pk, pair] : currentContacts) {
            prevContacts_.emplace(pk, pair);
        }
        prevTriggers_.clear();
        for (const auto& [pk, pair] : currentTriggers) {
            prevTriggers_.emplace(pk, pair);
        }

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
    std::vector<std::uint32_t> freeSlots_;
    std::uint32_t aliveCount_ = 0;
    std::vector<Joint2DDesc> joints_;
    std::unordered_map<std::uint64_t, StoredPair> prevContacts_;
    std::unordered_map<std::uint64_t, StoredPair> prevTriggers_;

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
