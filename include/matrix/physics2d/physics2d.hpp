#pragma once

#include "matrix/renderer2d/math2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"
#include "matrix/scene/scene.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_set>
#include <vector>

namespace Matrix::Physics2D {

struct PhysicsMaterial {
    float density = 1.0f;
    float friction = 0.4f;
    float restitution = 0.2f;
};

struct ColliderShape2D {
    ShapeType type = ShapeType::Box;
    Vec2 offset{0.0f, 0.0f};
    Vec2 halfExtents{16.0f, 16.0f}; // Box
    float radius = 16.0f;             // Circle / Capsule
    float halfHeight = 16.0f;         // Capsule
    std::array<Vec2, 8> polygonVertices{};
    std::uint32_t polygonVertexCount = 0;
    PhysicsMaterial material{};
    bool isTrigger = false;
    std::uint32_t layer = 1u;
    std::uint32_t mask = 0xFFFFFFFFu;
};

struct RigidBodyDesc {
    BodyType type = BodyType::Dynamic;
    Vec2 position{0.0f, 0.0f};
    float rotationRadians = 0.0f;
    Vec2 linearVelocity{0.0f, 0.0f};
    float angularVelocity = 0.0f;
    float linearDamping = 0.05f;
    float angularDamping = 0.05f;
    float gravityScale = 1.0f;
    bool fixedRotation = false;
    bool allowSleep = true;
    bool continuousCollision = false;
    std::vector<ColliderShape2D> shapes; // Supports compound colliders
    std::uint64_t userData = 0;
};

struct Joint2DDesc {
    BodyHandle bodyA{};
    BodyHandle bodyB{};
    float restLength = 64.0f;
    float stiffness = 40.0f;
    float damping = 4.0f;
};

struct ContactEvent {
    BodyHandle bodyA{};
    BodyHandle bodyB{};
    Vec2 normal{0.0f, 0.0f};
    Vec2 point{0.0f, 0.0f};
    bool isTrigger = false;
};

struct RaycastHit2D {
    BodyHandle body{};
    Vec2 point{0.0f, 0.0f};
    Vec2 normal{0.0f, 0.0f};
    float distance = 0.0f;
    bool hit = false;
};

struct PhysicsSettings {
    Vec2 gravity{0.0f, 980.0f};
    std::uint32_t velocityIterations = 6;
    std::uint32_t positionIterations = 2;
    float sleepVelocityThreshold = 2.0f;
};

struct PhysicsStats {
    std::uint32_t bodyCount = 0;
    std::uint32_t activeBodies = 0;
    std::uint32_t sleepingBodies = 0;
    std::uint32_t contactCount = 0;
    double lastStepMs = 0.0;
};

/// Replaceable 2D physics world interface.
/// Determinism note: Simulation is deterministic on a single platform/architecture
/// for identical body creation order, fixed `dt`, and single-threaded `step()`.
class IPhysicsWorld2D {
public:
    virtual ~IPhysicsWorld2D() = default;

    virtual void setSettings(const PhysicsSettings& settings) noexcept = 0;
    [[nodiscard]] virtual const PhysicsSettings& settings() const noexcept = 0;

    [[nodiscard]] virtual BodyHandle createBody(const RigidBodyDesc& desc) = 0;
    virtual void destroyBody(BodyHandle handle) noexcept = 0;
    [[nodiscard]] virtual bool isBodyValid(BodyHandle handle) const noexcept = 0;

    virtual void setPosition(BodyHandle handle, Vec2 pos) noexcept = 0;
    [[nodiscard]] virtual Vec2 position(BodyHandle handle) const noexcept = 0;
    [[nodiscard]] virtual Vec2 interpolatedPosition(BodyHandle handle, float alpha) const noexcept = 0;
    [[nodiscard]] virtual float rotation(BodyHandle handle) const noexcept {
        (void)handle;
        return 0.0f;
    }
    virtual void setVelocity(BodyHandle handle, Vec2 vel) noexcept = 0;
    [[nodiscard]] virtual Vec2 velocity(BodyHandle handle) const noexcept = 0;
    virtual void applyImpulse(BodyHandle handle, Vec2 impulse) noexcept = 0;
    virtual void applyForce(BodyHandle handle, Vec2 force) noexcept = 0;
    virtual void wakeBody(BodyHandle handle) noexcept = 0;

    virtual void addDistanceSpringJoint(const Joint2DDesc& joint) = 0;

    virtual void step(float fixedDt) = 0;

    [[nodiscard]] virtual RaycastHit2D raycast(Vec2 origin,
                                               Vec2 direction,
                                               float maxDistance,
                                               std::uint32_t layerMask = 0xFFFFFFFFu) const = 0;
    [[nodiscard]] virtual std::vector<BodyHandle> overlapCircle(
        Vec2 center, float radius, std::uint32_t layerMask = 0xFFFFFFFFu) const = 0;
    [[nodiscard]] virtual std::vector<BodyHandle> overlapBox(
        Vec2 center, Vec2 halfExtents, std::uint32_t layerMask = 0xFFFFFFFFu) const = 0;

    virtual void setCollisionEnterCallback(std::function<void(const ContactEvent&)> cb) = 0;
    virtual void setCollisionExitCallback(std::function<void(const ContactEvent&)> cb) = 0;
    virtual void setTriggerEnterCallback(std::function<void(const ContactEvent&)> cb) = 0;
    virtual void setTriggerExitCallback(std::function<void(const ContactEvent&)> cb) = 0;

    virtual void debugDraw(Renderer2D& renderer) const = 0;
    [[nodiscard]] virtual PhysicsStats stats() const noexcept = 0;
};

[[nodiscard]] std::unique_ptr<IPhysicsWorld2D> createPhysicsWorld2D(
    const PhysicsSettings& settings = {});

} // namespace Matrix::Physics2D
