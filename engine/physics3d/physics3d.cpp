#include "matrix/physics3d/physics3d.hpp"
#include "matrix/core/clock.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace Matrix::Physics3D {

namespace {

struct BodyState3D {
    bool alive = false;
    std::uint32_t generation = 1;
    BodyType3D type = BodyType3D::Dynamic;
    Vec3 position{0.0f, 0.0f, 0.0f};
    Quat rotation = Quat::identity();
    Vec3 linearVelocity{0.0f, 0.0f, 0.0f};
    Vec3 angularVelocity{0.0f, 0.0f, 0.0f};
    Vec3 accumulatedForce{0.0f, 0.0f, 0.0f};
    float invMass = 1.0f;
    Vec3 invInertiaLocal{0.0f, 0.0f, 0.0f};
    float linearDamping = 0.02f;
    float angularDamping = 0.05f;
    float gravityScale = 1.0f;
    bool fixedRotation = false;
    bool allowSleep = true;
    bool sleeping = false;
    float sleepTimer = 0.0f;
    std::vector<ColliderShape3D> shapes;
    std::uint64_t userData = 0;
};

Vec3 closestPointOnSegment3D(Vec3 a, Vec3 b, Vec3 p) noexcept {
    const Vec3 ab = b - a;
    const float lenSq = ab.lengthSq();
    if (lenSq < 1e-8f) {
        return a;
    }
    const float t = std::clamp(Vec3::dot(p - a, ab) / lenSq, 0.0f, 1.0f);
    return a + ab * t;
}

Aabb3D computeShapeAabb3D(const BodyState3D& b, const ColliderShape3D& s) noexcept {
    const Vec3 c = b.position + b.rotation.rotate(s.offset);
    if (s.type == ShapeType3D::Sphere) {
        const Vec3 r{s.radius, s.radius, s.radius};
        return {c - r, c + r};
    }
    if (s.type == ShapeType3D::Capsule) {
        const Vec3 axis = b.rotation.rotate({0.0f, s.halfHeight, 0.0f});
        const Vec3 r{s.radius, s.radius, s.radius};
        return {
            Vec3{std::min(c.x - axis.x, c.x + axis.x) - r.x,
                 std::min(c.y - axis.y, c.y + axis.y) - r.y,
                 std::min(c.z - axis.z, c.z + axis.z) - r.z},
            Vec3{std::max(c.x - axis.x, c.x + axis.x) + r.x,
                 std::max(c.y - axis.y, c.y + axis.y) + r.y,
                 std::max(c.z - axis.z, c.z + axis.z) + r.z},
        };
    }
    const Mat4 rotM = Math3D::fromQuat(b.rotation);
    const Vec3 ex = s.halfExtents;
    const Vec3 worldExt{
        std::abs(rotM.m[0]) * ex.x + std::abs(rotM.m[4]) * ex.y + std::abs(rotM.m[8]) * ex.z,
        std::abs(rotM.m[1]) * ex.x + std::abs(rotM.m[5]) * ex.y + std::abs(rotM.m[9]) * ex.z,
        std::abs(rotM.m[2]) * ex.x + std::abs(rotM.m[6]) * ex.y + std::abs(rotM.m[10]) * ex.z,
    };
    return {c - worldExt, c + worldExt};
}

Aabb3D computeBodyAabb3D(const BodyState3D& b) noexcept {
    if (b.shapes.empty()) {
        return {b.position, b.position};
    }
    Aabb3D res = computeShapeAabb3D(b, b.shapes[0]);
    for (std::size_t i = 1; i < b.shapes.size(); ++i) {
        const Aabb3D s = computeShapeAabb3D(b, b.shapes[i]);
        res.min.x = std::min(res.min.x, s.min.x);
        res.min.y = std::min(res.min.y, s.min.y);
        res.min.z = std::min(res.min.z, s.min.z);
        res.max.x = std::max(res.max.x, s.max.x);
        res.max.y = std::max(res.max.y, s.max.y);
        res.max.z = std::max(res.max.z, s.max.z);
    }
    return res;
}

struct Manifold3D {
    bool hit = false;
    Vec3 normal{0.0f, 1.0f, 0.0f}; // From A to B
    float penetration = 0.0f;
    Vec3 point{0.0f, 0.0f, 0.0f};
};

Manifold3D satBoxVsBox3D(const Vec3& cA, const Quat& qA, const Vec3& eA,
                         const Vec3& cB, const Quat& qB, const Vec3& eB) noexcept {
    Manifold3D m;
    const Vec3 axesA[3] = {
        qA.rotate({1.0f, 0.0f, 0.0f}),
        qA.rotate({0.0f, 1.0f, 0.0f}),
        qA.rotate({0.0f, 0.0f, 1.0f}),
    };
    const Vec3 axesB[3] = {
        qB.rotate({1.0f, 0.0f, 0.0f}),
        qB.rotate({0.0f, 1.0f, 0.0f}),
        qB.rotate({0.0f, 0.0f, 1.0f}),
    };

    const Vec3 t = cB - cA;
    float minOverlap = 1e30f;
    Vec3 bestAxis{0.0f, 1.0f, 0.0f};

    auto projectExtent = [](const Vec3& axis, const Vec3 axes[3], const Vec3& ext) -> float {
        return std::abs(Vec3::dot(axis, axes[0])) * ext.x +
               std::abs(Vec3::dot(axis, axes[1])) * ext.y +
               std::abs(Vec3::dot(axis, axes[2])) * ext.z;
    };

    auto tryAxis = [&](Vec3 rawAxis, bool biasFace) -> bool {
        const float lenSq = rawAxis.lengthSq();
        if (lenSq < 1e-6f) {
            return true;
        }
        const Vec3 axis = rawAxis / std::sqrt(lenSq);
        const float dist = std::abs(Vec3::dot(t, axis));
        const float rA = projectExtent(axis, axesA, eA);
        const float rB = projectExtent(axis, axesB, eB);
        const float overlap = (rA + rB) - dist;
        if (overlap <= 0.0f) {
            return false;
        }
        const float weighted = biasFace ? overlap : (overlap * 1.02f);
        if (weighted < minOverlap) {
            minOverlap = overlap;
            bestAxis = (Vec3::dot(t, axis) < 0.0f) ? -axis : axis;
        }
        return true;
    };

    // 6 face axes + 9 cross-product edge axes
    for (int i = 0; i < 3; ++i) {
        if (!tryAxis(axesA[i], true)) return m;
    }
    for (int j = 0; j < 3; ++j) {
        if (!tryAxis(axesB[j], true)) return m;
    }
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            if (!tryAxis(Vec3::cross(axesA[i], axesB[j]), false)) return m;
        }
    }

    // Approximate contact point as midpoint of support points along bestAxis
    auto supportPoint = [&](const Vec3& c, const Vec3 axes[3], const Vec3& ext, Vec3 dir) -> Vec3 {
        Vec3 pt = c;
        pt = pt + axes[0] * (Vec3::dot(dir, axes[0]) >= 0.0f ? ext.x : -ext.x);
        pt = pt + axes[1] * (Vec3::dot(dir, axes[1]) >= 0.0f ? ext.y : -ext.y);
        pt = pt + axes[2] * (Vec3::dot(dir, axes[2]) >= 0.0f ? ext.z : -ext.z);
        return pt;
    };
    const Vec3 supA = supportPoint(cA, axesA, eA, bestAxis);
    const Vec3 supB = supportPoint(cB, axesB, eB, -bestAxis);

    m.hit = true;
    m.penetration = minOverlap;
    m.normal = bestAxis;
    m.point = (supA + supB) * 0.5f;
    return m;
}

Manifold3D intersectShapes3D(const BodyState3D& a, const ColliderShape3D& sa,
                             const BodyState3D& b, const ColliderShape3D& sb) noexcept {
    Manifold3D m;
    const Vec3 ca = a.position + a.rotation.rotate(sa.offset);
    const Vec3 cb = b.position + b.rotation.rotate(sb.offset);

    const bool aRound = (sa.type == ShapeType3D::Sphere || sa.type == ShapeType3D::Capsule);
    const bool bRound = (sb.type == ShapeType3D::Sphere || sb.type == ShapeType3D::Capsule);

    if (aRound && bRound) {
        Vec3 pA = ca;
        Vec3 pB = cb;
        if (sa.type == ShapeType3D::Capsule) {
            const Vec3 axA = a.rotation.rotate({0.0f, sa.halfHeight, 0.0f});
            pA = closestPointOnSegment3D(ca - axA, ca + axA, cb);
        }
        if (sb.type == ShapeType3D::Capsule) {
            const Vec3 axB = b.rotation.rotate({0.0f, sb.halfHeight, 0.0f});
            pB = closestPointOnSegment3D(cb - axB, cb + axB, pA);
        }
        if (sa.type == ShapeType3D::Capsule) {
            const Vec3 axA = a.rotation.rotate({0.0f, sa.halfHeight, 0.0f});
            pA = closestPointOnSegment3D(ca - axA, ca + axA, pB);
        }
        const Vec3 d = pB - pA;
        const float rSum = sa.radius + sb.radius;
        const float distSq = d.lengthSq();
        if (distSq >= rSum * rSum) {
            return m;
        }
        const float dist = std::sqrt(distSq);
        m.hit = true;
        m.normal = (dist > 1e-5f) ? (d / dist) : Vec3{0.0f, 1.0f, 0.0f};
        m.penetration = rSum - dist;
        m.point = pA + m.normal * sa.radius;
        return m;
    }

    if (!aRound && !bRound) {
        return satBoxVsBox3D(ca, a.rotation, sa.halfExtents, cb, b.rotation, sb.halfExtents);
    }

    // Round vs Box in box's local frame
    const BodyState3D& roundBody = aRound ? a : b;
    const ColliderShape3D& roundShape = aRound ? sa : sb;
    const BodyState3D& boxBody = aRound ? b : a;
    const ColliderShape3D& boxShape = aRound ? sb : sa;
    const Vec3 rc = aRound ? ca : cb;
    const Vec3 bc = aRound ? cb : ca;

    Vec3 roundPt = rc;
    if (roundShape.type == ShapeType3D::Capsule) {
        const Vec3 ax = roundBody.rotation.rotate({0.0f, roundShape.halfHeight, 0.0f});
        roundPt = closestPointOnSegment3D(rc - ax, rc + ax, bc);
    }

    const Vec3 localPt = boxBody.rotation.conjugate().rotate(roundPt - bc);
    const Vec3 he = boxShape.halfExtents;
    const Vec3 clamped{
        std::clamp(localPt.x, -he.x, he.x),
        std::clamp(localPt.y, -he.y, he.y),
        std::clamp(localPt.z, -he.z, he.z),
    };
    const Vec3 delta = localPt - clamped;
    const float distSq = delta.lengthSq();
    if (distSq > roundShape.radius * roundShape.radius) {
        return m;
    }
    const float dist = std::sqrt(distSq);
    Vec3 localNormal;
    if (dist > 1e-5f) {
        localNormal = delta / dist;
    } else {
        const float dx = he.x - std::abs(localPt.x);
        const float dy = he.y - std::abs(localPt.y);
        const float dz = he.z - std::abs(localPt.z);
        if (dx <= dy && dx <= dz) {
            localNormal = {localPt.x >= 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f};
        } else if (dy <= dz) {
            localNormal = {0.0f, localPt.y >= 0.0f ? 1.0f : -1.0f, 0.0f};
        } else {
            localNormal = {0.0f, 0.0f, localPt.z >= 0.0f ? 1.0f : -1.0f};
        }
    }
    const Vec3 worldNormalBoxToRound = boxBody.rotation.rotate(localNormal);
    m.hit = true;
    m.normal = aRound ? -worldNormalBoxToRound : worldNormalBoxToRound;
    m.penetration = roundShape.radius - dist;
    m.point = bc + boxBody.rotation.rotate(clamped);
    return m;
}

std::uint64_t pairKey(std::uint32_t a, std::uint32_t b) noexcept {
    if (a > b) {
        std::swap(a, b);
    }
    return (static_cast<std::uint64_t>(a) << 32u) | b;
}

struct StoredPair3D {
    BodyHandle3D a;
    BodyHandle3D b;
};

} // namespace

class PhysicsWorld3D final : public IPhysicsWorld3D {
public:
    explicit PhysicsWorld3D(const PhysicsSettings3D& settings) : settings_(settings) {}

    void setSettings(const PhysicsSettings3D& settings) noexcept override { settings_ = settings; }
    const PhysicsSettings3D& settings() const noexcept override { return settings_; }

    BodyHandle3D createBody(const RigidBody3DDesc& desc) override {
        std::uint32_t idx = 0;
        if (!freeSlots_.empty()) {
            idx = freeSlots_.back();
            freeSlots_.pop_back();
        } else {
            idx = static_cast<std::uint32_t>(bodies_.size());
            bodies_.emplace_back();
        }

        auto& b = bodies_[idx];
        const std::uint32_t gen = std::max(1u, b.generation);
        b = BodyState3D{};
        b.alive = true;
        b.generation = gen;
        b.type = desc.type;
        b.position = desc.position;
        b.rotation = desc.rotation.normalized();
        b.linearVelocity = desc.linearVelocity;
        b.angularVelocity = desc.angularVelocity;
        b.linearDamping = desc.linearDamping;
        b.angularDamping = desc.angularDamping;
        b.gravityScale = desc.gravityScale;
        b.fixedRotation = desc.fixedRotation;
        b.allowSleep = desc.allowSleep;
        b.shapes = desc.shapes.empty() ? std::vector<ColliderShape3D>{ColliderShape3D{}} : desc.shapes;
        b.userData = desc.userData;

        if (b.type == BodyType3D::Dynamic) {
            float totalMass = 0.0f;
            Vec3 inertia{0.0f, 0.0f, 0.0f};
            for (const auto& s : b.shapes) {
                const float d = std::max(0.01f, s.material.density);
                if (s.type == ShapeType3D::Sphere || s.type == ShapeType3D::Capsule) {
                    const float m = std::max(0.1f, (4.18879f * s.radius * s.radius * s.radius) * d);
                    totalMass += m;
                    const float iSphere = 0.4f * m * s.radius * s.radius;
                    inertia.x += iSphere;
                    inertia.y += iSphere;
                    inertia.z += iSphere;
                } else {
                    const float sx = s.halfExtents.x * 2.0f;
                    const float sy = s.halfExtents.y * 2.0f;
                    const float sz = s.halfExtents.z * 2.0f;
                    const float m = std::max(0.1f, sx * sy * sz * d);
                    totalMass += m;
                    inertia.x += (m / 12.0f) * (sy * sy + sz * sz);
                    inertia.y += (m / 12.0f) * (sx * sx + sz * sz);
                    inertia.z += (m / 12.0f) * (sx * sx + sy * sy);
                }
            }
            b.invMass = 1.0f / std::max(0.1f, totalMass);
            if (!b.fixedRotation) {
                b.invInertiaLocal = {
                    1.0f / std::max(0.05f, inertia.x),
                    1.0f / std::max(0.05f, inertia.y),
                    1.0f / std::max(0.05f, inertia.z),
                };
            }
        }
        ++aliveCount_;
        return BodyHandle3D{idx + 1u, b.generation};
    }

    void destroyBody(BodyHandle3D handle) noexcept override {
        auto* b = resolve(handle);
        if (b == nullptr) return;
        b->alive = false;
        b->generation = std::max(1u, b->generation + 1u);
        freeSlots_.push_back(handle.id - 1u);
        if (aliveCount_ > 0) --aliveCount_;
    }

    bool isBodyValid(BodyHandle3D handle) const noexcept override {
        return resolveConst(handle) != nullptr;
    }

    void setPosition(BodyHandle3D handle, Vec3 pos) noexcept override {
        if (auto* b = resolve(handle)) {
            b->position = pos;
            b->sleeping = false;
        }
    }

    Vec3 position(BodyHandle3D handle) const noexcept override {
        const auto* b = resolveConst(handle);
        return b ? b->position : Vec3{};
    }

    void setRotation(BodyHandle3D handle, Quat rot) noexcept override {
        if (auto* b = resolve(handle)) {
            b->rotation = rot.normalized();
            b->sleeping = false;
        }
    }

    Quat rotation(BodyHandle3D handle) const noexcept override {
        const auto* b = resolveConst(handle);
        return b ? b->rotation : Quat::identity();
    }

    void setVelocity(BodyHandle3D handle, Vec3 vel) noexcept override {
        if (auto* b = resolve(handle)) {
            b->linearVelocity = vel;
            b->sleeping = false;
            b->sleepTimer = 0.0f;
        }
    }

    Vec3 velocity(BodyHandle3D handle) const noexcept override {
        const auto* b = resolveConst(handle);
        return b ? b->linearVelocity : Vec3{};
    }

    void applyImpulse(BodyHandle3D handle, Vec3 impulse) noexcept override {
        if (auto* b = resolve(handle); b != nullptr && b->type == BodyType3D::Dynamic) {
            b->linearVelocity = b->linearVelocity + impulse * b->invMass;
            b->sleeping = false;
            b->sleepTimer = 0.0f;
        }
    }

    void applyForce(BodyHandle3D handle, Vec3 force) noexcept override {
        if (auto* b = resolve(handle); b != nullptr && b->type == BodyType3D::Dynamic) {
            b->accumulatedForce = b->accumulatedForce + force;
            b->sleeping = false;
            b->sleepTimer = 0.0f;
        }
    }

    void wakeBody(BodyHandle3D handle) noexcept override {
        if (auto* b = resolve(handle)) {
            b->sleeping = false;
            b->sleepTimer = 0.0f;
        }
    }

    void step(float fixedDt) override {
        if (fixedDt <= 0.0f) return;
        Clock stepClk;
        bodyAabbs_.resize(bodies_.size());

        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            auto& b = bodies_[i];
            if (!b.alive) continue;
            if (b.type == BodyType3D::Dynamic && !b.sleeping) {
                b.linearVelocity = b.linearVelocity + (settings_.gravity * b.gravityScale + b.accumulatedForce * b.invMass) * fixedDt;
                const float linDamp = std::max(0.0f, 1.0f - b.linearDamping * fixedDt);
                const float angDamp = std::max(0.0f, 1.0f - b.angularDamping * fixedDt);
                b.linearVelocity = b.linearVelocity * linDamp;
                b.angularVelocity = b.angularVelocity * angDamp;
            }
            b.accumulatedForce = {0.0f, 0.0f, 0.0f};
            if (b.type != BodyType3D::Static && !b.sleeping) {
                b.position = b.position + b.linearVelocity * fixedDt;
                const float angSpeed = b.angularVelocity.length();
                if (angSpeed > 1e-6f && !b.fixedRotation) {
                    const Quat dq = Quat::fromAxisAngle(b.angularVelocity / angSpeed, angSpeed * fixedDt);
                    b.rotation = (dq * b.rotation).normalized();
                }
            }
            bodyAabbs_[i] = computeBodyAabb3D(b);
        }

        struct CandidateManifold3D {
            std::size_t idxA, idxB, shapeA, shapeB;
            Manifold3D m;
        };
        std::vector<CandidateManifold3D> solidManifolds;
        std::unordered_map<std::uint64_t, StoredPair3D> currentContacts;
        std::unordered_map<std::uint64_t, StoredPair3D> currentTriggers;

        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            const auto& ba = bodies_[i];
            if (!ba.alive) continue;
            for (std::size_t j = i + 1; j < bodies_.size(); ++j) {
                const auto& bb = bodies_[j];
                if (!bb.alive || (ba.type == BodyType3D::Static && bb.type == BodyType3D::Static) ||
                    (ba.sleeping && bb.sleeping)) {
                    continue;
                }
                if (!bodyAabbs_[i].intersects(bodyAabbs_[j])) {
                    continue;
                }
                for (std::size_t saIdx = 0; saIdx < ba.shapes.size(); ++saIdx) {
                    for (std::size_t sbIdx = 0; sbIdx < bb.shapes.size(); ++sbIdx) {
                        const auto& sa = ba.shapes[saIdx];
                        const auto& sb = bb.shapes[sbIdx];
                        if ((sa.layer & sb.mask) == 0u || (sb.layer & sa.mask) == 0u) continue;
                        const Manifold3D m = intersectShapes3D(ba, sa, bb, sb);
                        if (!m.hit) continue;

                        const std::uint64_t key = pairKey(static_cast<std::uint32_t>(i + 1u),
                                                          static_cast<std::uint32_t>(j + 1u));
                        const BodyHandle3D ha{static_cast<std::uint32_t>(i + 1u), ba.generation};
                        const BodyHandle3D hb{static_cast<std::uint32_t>(j + 1u), bb.generation};
                        const bool isTrig = sa.isTrigger || sb.isTrigger;
                        if (isTrig) {
                            currentTriggers[key] = {ha, hb};
                            if (prevTriggers_.find(key) == prevTriggers_.end() && onTriggerEnter_) {
                                onTriggerEnter_({ha, hb, m.normal, m.point, true});
                            }
                        } else {
                            currentContacts[key] = {ha, hb};
                            if (prevContacts_.find(key) == prevContacts_.end() && onCollisionEnter_) {
                                onCollisionEnter_({ha, hb, m.normal, m.point, false});
                            }
                            solidManifolds.push_back({i, j, saIdx, sbIdx, m});
                        }
                    }
                }
            }
        }

        for (const auto& [k, pair] : prevContacts_) {
            if (currentContacts.find(k) == currentContacts.end() && onCollisionExit_) {
                onCollisionExit_({pair.a, pair.b, {}, {}, false});
            }
        }
        for (const auto& [k, pair] : prevTriggers_) {
            if (currentTriggers.find(k) == currentTriggers.end() && onTriggerExit_) {
                onTriggerExit_({pair.a, pair.b, {}, {}, true});
            }
        }
        prevContacts_ = std::move(currentContacts);
        prevTriggers_ = std::move(currentTriggers);

        auto applyAngular = [](BodyState3D& b, Vec3 tau) {
            if (b.fixedRotation || b.type != BodyType3D::Dynamic) return;
            const Vec3 localTau = b.rotation.conjugate().rotate(tau);
            const Vec3 localDw{localTau.x * b.invInertiaLocal.x,
                               localTau.y * b.invInertiaLocal.y,
                               localTau.z * b.invInertiaLocal.z};
            b.angularVelocity = b.angularVelocity + b.rotation.rotate(localDw);
        };
        auto worldInvInertiaTerm = [](const BodyState3D& b, Vec3 r, Vec3 dir) -> float {
            if (b.fixedRotation || b.type != BodyType3D::Dynamic) return 0.0f;
            const Vec3 rCrossD = Vec3::cross(r, dir);
            const Vec3 local = b.rotation.conjugate().rotate(rCrossD);
            const Vec3 scaled{local.x * b.invInertiaLocal.x,
                              local.y * b.invInertiaLocal.y,
                              local.z * b.invInertiaLocal.z};
            const Vec3 worldAng = b.rotation.rotate(scaled);
            return Vec3::dot(Vec3::cross(worldAng, r), dir);
        };

        const std::uint32_t velIters = std::max(1u, settings_.velocityIterations);
        for (std::uint32_t iter = 0; iter < velIters; ++iter) {
            for (const auto& cm : solidManifolds) {
                auto& ba = bodies_[cm.idxA];
                auto& bb = bodies_[cm.idxB];
                const auto& sa = ba.shapes[cm.shapeA];
                const auto& sb = bb.shapes[cm.shapeB];
                const Manifold3D& m = cm.m;

                const Vec3 rA = m.point - ba.position;
                const Vec3 rB = m.point - bb.position;
                const Vec3 velA = ba.linearVelocity + Vec3::cross(ba.angularVelocity, rA);
                const Vec3 velB = bb.linearVelocity + Vec3::cross(bb.angularVelocity, rB);
                const Vec3 relVel = velB - velA;

                const float velAlongN = Vec3::dot(relVel, m.normal);
                if (velAlongN > 0.0f) continue;

                const float denom = ba.invMass + bb.invMass +
                                    worldInvInertiaTerm(ba, rA, m.normal) +
                                    worldInvInertiaTerm(bb, rB, m.normal);
                if (denom <= 1e-6f) continue;

                const float e = (iter == 0 && velAlongN < -0.5f) ? std::min(sa.material.restitution, sb.material.restitution) : 0.0f;
                const float jImp = -(1.0f + e) * velAlongN / denom;
                const Vec3 impulse = m.normal * jImp;

                if (ba.type == BodyType3D::Dynamic) {
                    ba.linearVelocity = ba.linearVelocity - impulse * ba.invMass;
                    applyAngular(ba, Vec3::cross(rA, -impulse));
                    ba.sleeping = false;
                }
                if (bb.type == BodyType3D::Dynamic) {
                    bb.linearVelocity = bb.linearVelocity + impulse * bb.invMass;
                    applyAngular(bb, Vec3::cross(rB, impulse));
                    bb.sleeping = false;
                }

                // 3D Coulomb friction with angular torque
                const Vec3 velAAfter = ba.linearVelocity + Vec3::cross(ba.angularVelocity, rA);
                const Vec3 velBAfter = bb.linearVelocity + Vec3::cross(bb.angularVelocity, rB);
                const Vec3 rvAfter = velBAfter - velAAfter;
                const Vec3 tangentRaw = rvAfter - m.normal * Vec3::dot(rvAfter, m.normal);
                const float tLen = tangentRaw.length();
                if (tLen > 1e-5f) {
                    const Vec3 tangent = tangentRaw / tLen;
                    const float denomT = ba.invMass + bb.invMass +
                                         worldInvInertiaTerm(ba, rA, tangent) +
                                         worldInvInertiaTerm(bb, rB, tangent);
                    if (denomT > 1e-6f) {
                        const float jt = -Vec3::dot(rvAfter, tangent) / denomT;
                        const float mu = std::sqrt(sa.material.friction * sb.material.friction);
                        const float clampedJt = std::clamp(jt, -jImp * mu, jImp * mu);
                        const Vec3 fricImp = tangent * clampedJt;
                        if (ba.type == BodyType3D::Dynamic) {
                            ba.linearVelocity = ba.linearVelocity - fricImp * ba.invMass;
                            applyAngular(ba, Vec3::cross(rA, -fricImp));
                        }
                        if (bb.type == BodyType3D::Dynamic) {
                            bb.linearVelocity = bb.linearVelocity + fricImp * bb.invMass;
                            applyAngular(bb, Vec3::cross(rB, fricImp));
                        }
                    }
                }
            }
        }

        const std::uint32_t posIters = std::max(1u, settings_.positionIterations);
        for (std::uint32_t pIter = 0; pIter < posIters; ++pIter) {
            for (const auto& cm : solidManifolds) {
                auto& ba = bodies_[cm.idxA];
                auto& bb = bodies_[cm.idxB];
                const float invMassSum = ba.invMass + bb.invMass;
                if (invMassSum <= 0.0f) continue;
                const float corr = (std::max(cm.m.penetration - 0.003f, 0.0f) / invMassSum) * 0.45f;
                const Vec3 push = cm.m.normal * corr;
                if (ba.type == BodyType3D::Dynamic) ba.position = ba.position - push * ba.invMass;
                if (bb.type == BodyType3D::Dynamic) bb.position = bb.position + push * bb.invMass;
            }
        }

        std::uint32_t active = 0, sleeping = 0;
        for (auto& b : bodies_) {
            if (!b.alive) continue;
            if (b.type == BodyType3D::Dynamic && b.allowSleep) {
                const float spdSq = b.linearVelocity.lengthSq() + b.angularVelocity.lengthSq();
                if (spdSq < settings_.sleepVelocityThreshold * settings_.sleepVelocityThreshold) {
                    b.sleepTimer += fixedDt;
                    if (b.sleepTimer >= 0.5f) {
                        b.sleeping = true;
                        b.linearVelocity = {};
                        b.angularVelocity = {};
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

    RaycastHit3D raycast(Vec3 origin,
                         Vec3 direction,
                         float maxDistance,
                         std::uint32_t layerMask,
                         BodyHandle3D ignoreBody) const override {
        RaycastHit3D best;
        best.distance = maxDistance;
        const float dLen = direction.length();
        if (dLen < 1e-6f || maxDistance <= 0.0f) return best;
        const Vec3 dir = direction / dLen;

        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            const auto& b = bodies_[i];
            if (!b.alive) continue;
            const BodyHandle3D handle{static_cast<std::uint32_t>(i + 1u), b.generation};
            if (ignoreBody.isValid() && handle == ignoreBody) continue;
            for (const auto& s : b.shapes) {
                if ((s.layer & layerMask) == 0u) continue;
                auto testSphere = [&](Vec3 c, float r) {
                    const Vec3 oc = origin - c;
                    const float proj = Vec3::dot(oc, dir);
                    const float cVal = oc.lengthSq() - r * r;
                    const float disc = proj * proj - cVal;
                    if (disc >= 0.0f) {
                        const float sq = std::sqrt(disc);
                        float t = -proj - sq;
                        if (t < 0.0f) t = -proj + sq;
                        if (t >= 0.0f && t < best.distance) {
                            best.hit = true;
                            best.distance = t;
                            best.body = BodyHandle3D{static_cast<std::uint32_t>(i + 1u), b.generation};
                            best.point = origin + dir * t;
                            best.normal = (best.point - c).normalized({0.0f, 1.0f, 0.0f});
                        }
                    }
                };

                const Vec3 sc = b.position + b.rotation.rotate(s.offset);
                if (s.type == ShapeType3D::Sphere) {
                    testSphere(sc, s.radius);
                } else {
                    const Vec3 he = (s.type == ShapeType3D::Capsule)
                                        ? Vec3{s.radius, s.halfHeight + s.radius, s.radius}
                                        : s.halfExtents;
                    const Vec3 localOrig = b.rotation.conjugate().rotate(origin - sc);
                    const Vec3 localDir = b.rotation.conjugate().rotate(dir);
                    float tMin = 0.0f, tMax = best.distance;
                    Vec3 hitNormLocal{0.0f, 1.0f, 0.0f};
                    auto slab = [&](float o, float d, float mn, float mx, Vec3 nN, Vec3 pN) {
                        if (std::abs(d) < 1e-6f) return o >= mn && o <= mx;
                        float t1 = (mn - o) / d;
                        float t2 = (mx - o) / d;
                        Vec3 n = nN;
                        if (t1 > t2) { std::swap(t1, t2); n = pN; }
                        if (t1 > tMin) { tMin = t1; hitNormLocal = n; }
                        tMax = std::min(tMax, t2);
                        return tMin <= tMax;
                    };
                    if (slab(localOrig.x, localDir.x, -he.x, he.x, {-1, 0, 0}, {1, 0, 0}) &&
                        slab(localOrig.y, localDir.y, -he.y, he.y, {0, -1, 0}, {0, 1, 0}) &&
                        slab(localOrig.z, localDir.z, -he.z, he.z, {0, 0, -1}, {0, 0, 1})) {
                        if (tMin >= 0.0f && tMin < best.distance) {
                            best.hit = true;
                            best.distance = tMin;
                            best.body = BodyHandle3D{static_cast<std::uint32_t>(i + 1u), b.generation};
                            best.point = origin + dir * tMin;
                            best.normal = b.rotation.rotate(hitNormLocal);
                        }
                    }
                }
            }
        }
        return best;
    }

    std::vector<BodyHandle3D> overlapSphere(Vec3 center,
                                            float radius,
                                            std::uint32_t layerMask) const override {
        BodyState3D probe;
        probe.position = center;
        ColliderShape3D ps;
        ps.type = ShapeType3D::Sphere;
        ps.radius = radius;

        std::vector<BodyHandle3D> hits;
        for (std::size_t i = 0; i < bodies_.size(); ++i) {
            const auto& b = bodies_[i];
            if (!b.alive) continue;
            for (const auto& s : b.shapes) {
                if ((s.layer & layerMask) == 0u) continue;
                if (intersectShapes3D(probe, ps, b, s).hit) {
                    hits.push_back(BodyHandle3D{static_cast<std::uint32_t>(i + 1u), b.generation});
                    break;
                }
            }
        }
        return hits;
    }

    void setCollisionEnterCallback(std::function<void(const ContactEvent3D&)> cb) override { onCollisionEnter_ = std::move(cb); }
    void setCollisionExitCallback(std::function<void(const ContactEvent3D&)> cb) override { onCollisionExit_ = std::move(cb); }
    void setTriggerEnterCallback(std::function<void(const ContactEvent3D&)> cb) override { onTriggerEnter_ = std::move(cb); }
    void setTriggerExitCallback(std::function<void(const ContactEvent3D&)> cb) override { onTriggerExit_ = std::move(cb); }

    void debugDraw(Renderer3D& renderer) const override {
        for (const auto& b : bodies_) {
            if (!b.alive) continue;
            const Color col = (b.type == BodyType3D::Static)
                                  ? Color::fromRgba8(90, 210, 120)
                                  : (b.sleeping ? Color::fromRgba8(120, 130, 150) : Color::amber());
            for (const auto& s : b.shapes) {
                const Vec3 c = b.position + b.rotation.rotate(s.offset);
                if (s.type == ShapeType3D::Sphere) {
                    renderer.drawWireSphere3D(c, s.radius, col);
                } else if (s.type == ShapeType3D::Capsule) {
                    renderer.drawWireBox3D(c, {s.radius, s.halfHeight + s.radius, s.radius}, b.rotation, col);
                } else {
                    renderer.drawWireBox3D(c, s.halfExtents, b.rotation, col);
                }
            }
        }
    }

    PhysicsStats3D stats() const noexcept override { return stats_; }

private:
    BodyState3D* resolve(BodyHandle3D h) noexcept {
        if (h.id == 0 || h.id > bodies_.size()) return nullptr;
        auto& b = bodies_[h.id - 1u];
        return (b.alive && b.generation == h.generation) ? &b : nullptr;
    }
    const BodyState3D* resolveConst(BodyHandle3D h) const noexcept {
        if (h.id == 0 || h.id > bodies_.size()) return nullptr;
        const auto& b = bodies_[h.id - 1u];
        return (b.alive && b.generation == h.generation) ? &b : nullptr;
    }

    PhysicsSettings3D settings_{};
    std::vector<BodyState3D> bodies_;
    std::vector<Aabb3D> bodyAabbs_;
    std::vector<std::uint32_t> freeSlots_;
    std::uint32_t aliveCount_ = 0;
    std::unordered_map<std::uint64_t, StoredPair3D> prevContacts_;
    std::unordered_map<std::uint64_t, StoredPair3D> prevTriggers_;
    std::function<void(const ContactEvent3D&)> onCollisionEnter_;
    std::function<void(const ContactEvent3D&)> onCollisionExit_;
    std::function<void(const ContactEvent3D&)> onTriggerEnter_;
    std::function<void(const ContactEvent3D&)> onTriggerExit_;
    PhysicsStats3D stats_{};
};

void CharacterController3D::moveAndSlide(IPhysicsWorld3D& world, Vec3 displacement, float /*dt*/) {
    if (!body.isValid() || !world.isBodyValid(body)) return;
    Vec3 pos = world.position(body);
    isGrounded = false;

    const float rayDist = halfHeight + radius + 0.08f;
    const auto downHit = world.raycast(pos, {0.0f, -1.0f, 0.0f}, rayDist, 0xFFFFFFFFu, body);
    if (downHit.hit) {
        constexpr float kDegToRad = 3.14159265359f / 180.0f;
        const float minY = std::cos(slopeLimitDegrees * kDegToRad);
        if (downHit.normal.y >= minY) {
            isGrounded = true;
            const float targetY = downHit.point.y + halfHeight + radius;
            if (displacement.y <= 0.0f && pos.y + displacement.y <= targetY) {
                pos.y = targetY;
                displacement.y = 0.0f;
            }
        }
    }

    const Vec3 horiz{displacement.x, 0.0f, displacement.z};
    const float hLen = horiz.length();
    if (hLen > 1e-5f) {
        const Vec3 hDir = horiz / hLen;
        const auto fwdHit = world.raycast(pos, hDir, radius + hLen + 0.02f, 0xFFFFFFFFu, body);
        if (fwdHit.hit) {
            // Check step-up clearance
            const Vec3 stepOrigin = pos + Vec3{0.0f, stepOffset, 0.0f};
            const auto stepClear = world.raycast(stepOrigin, hDir, radius + hLen + 0.02f, 0xFFFFFFFFu, body);
            if (!stepClear.hit) {
                pos.y += stepOffset * 0.5f;
            } else {
                const float vn = Vec3::dot(horiz, fwdHit.normal);
                if (vn < 0.0f) {
                    const Vec3 slid = horiz - fwdHit.normal * vn;
                    displacement.x = slid.x;
                    displacement.z = slid.z;
                }
            }
        }
    }
    pos = pos + displacement;
    world.setPosition(body, pos);
}

std::unique_ptr<IPhysicsWorld3D> createPhysicsWorld3D(const PhysicsSettings3D& settings) {
    return std::make_unique<PhysicsWorld3D>(settings);
}

} // namespace Matrix::Physics3D

