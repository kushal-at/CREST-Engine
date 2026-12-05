#pragma once

#include "matrix/ecs/components.hpp"
#include "matrix/math/math3d.hpp"
#include "matrix/renderer3d/renderer3d.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace Matrix::Physics3D {

struct PhysicsMaterial3D {
    float density = 1.0f;
    float friction = 0.5f;
    float restitution = 0.2f;
};

struct ColliderShape3D {
    ShapeType3D type = ShapeType3D::Box;
    Vec3 offset{0.0f, 0.0f, 0.0f};
    Vec3 halfExtents{0.5f, 0.5f, 0.5f};
    float radius = 0.5f;
    float halfHeight = 0.5f;
    PhysicsMaterial3D material{};
    bool isTrigger = false;
    std::uint32_t layer = 1u;
    std::uint32_t mask = 0xFFFFFFFFu;
};

struct RigidBody3DDesc {
    BodyType3D type = BodyType3D::Dynamic;
    Vec3 position{0.0f, 0.0f, 0.0f};
    Quat rotation = Quat::identity();
    Vec3 linearVelocity{0.0f, 0.0f, 0.0f};
    Vec3 angularVelocity{0.0f, 0.0f, 0.0f};
    float linearDamping = 0.02f;
    float angularDamping = 0.05f;
    float gravityScale = 1.0f;
    bool fixedRotation = false;
    bool allowSleep = true;
    std::vector<ColliderShape3D> shapes;
    std::uint64_t userData = 0;
};

struct ContactEvent3D {
    BodyHandle3D bodyA{};
    BodyHandle3D bodyB{};
    Vec3 normal{0.0f, 1.0f, 0.0f};
    Vec3 point{0.0f, 0.0f, 0.0f};
    bool isTrigger = false;
};

struct RaycastHit3D {
    BodyHandle3D body{};
    Vec3 point{0.0f, 0.0f, 0.0f};
    Vec3 normal{0.0f, 1.0f, 0.0f};
    float distance = 0.0f;
    bool hit = false;
};

struct PhysicsSettings3D {
    Vec3 gravity{0.0f, -9.81f, 0.0f};
    std::uint32_t velocityIterations = 8;
    std::uint32_t positionIterations = 3;
    float sleepVelocityThreshold = 0.05f;
};

struct PhysicsStats3D {
    std::uint32_t bodyCount = 0;
    std::uint32_t activeBodies = 0;
    std::uint32_t sleepingBodies = 0;
    std::uint32_t contactCount = 0;
    double lastStepMs = 0.0;
};

class IPhysicsWorld3D {
public:
    virtual ~IPhysicsWorld3D() = default;

    virtual void setSettings(const PhysicsSettings3D& settings) noexcept = 0;
    [[nodiscard]] virtual const PhysicsSettings3D& settings() const noexcept = 0;

    [[nodiscard]] virtual BodyHandle3D createBody(const RigidBody3DDesc& desc) = 0;
    virtual void destroyBody(BodyHandle3D handle) noexcept = 0;
    [[nodiscard]] virtual bool isBodyValid(BodyHandle3D handle) const noexcept = 0;

    virtual void setPosition(BodyHandle3D handle, Vec3 pos) noexcept = 0;
    [[nodiscard]] virtual Vec3 position(BodyHandle3D handle) const noexcept = 0;
    virtual void setRotation(BodyHandle3D handle, Quat rot) noexcept = 0;
    [[nodiscard]] virtual Quat rotation(BodyHandle3D handle) const noexcept = 0;
    virtual void setVelocity(BodyHandle3D handle, Vec3 vel) noexcept = 0;
    [[nodiscard]] virtual Vec3 velocity(BodyHandle3D handle) const noexcept = 0;
    virtual void setAngularVelocity(BodyHandle3D handle, Vec3 angVel) noexcept = 0;
    [[nodiscard]] virtual Vec3 angularVelocity(BodyHandle3D handle) const noexcept = 0;
    virtual void applyImpulse(BodyHandle3D handle, Vec3 impulse) noexcept = 0;
    virtual void applyImpulseAtPoint(BodyHandle3D handle, Vec3 impulse, Vec3 worldPoint) noexcept = 0;
    virtual void applyForce(BodyHandle3D handle, Vec3 force) noexcept = 0;
    virtual void applyForceAtPoint(BodyHandle3D handle, Vec3 force, Vec3 worldPoint) noexcept = 0;
    virtual void applyTorque(BodyHandle3D handle, Vec3 torque) noexcept = 0;
    virtual void wakeBody(BodyHandle3D handle) noexcept = 0;

    virtual void step(float fixedDt) = 0;

    [[nodiscard]] virtual RaycastHit3D raycast(Vec3 origin,
                                               Vec3 direction,
                                               float maxDistance,
                                               std::uint32_t layerMask = 0xFFFFFFFFu,
                                               BodyHandle3D ignoreBody = {}) const = 0;
    [[nodiscard]] virtual std::vector<BodyHandle3D> overlapSphere(
        Vec3 center, float radius, std::uint32_t layerMask = 0xFFFFFFFFu) const = 0;

    virtual void setCollisionEnterCallback(std::function<void(const ContactEvent3D&)> cb) = 0;
    virtual void setCollisionExitCallback(std::function<void(const ContactEvent3D&)> cb) = 0;
    virtual void setTriggerEnterCallback(std::function<void(const ContactEvent3D&)> cb) = 0;
    virtual void setTriggerExitCallback(std::function<void(const ContactEvent3D&)> cb) = 0;

    virtual void debugDraw(Renderer3D& renderer) const = 0;
    [[nodiscard]] virtual PhysicsStats3D stats() const noexcept = 0;
};

/// Kinematic Unity-style CharacterController using PhysicsWorld3D sweeps & step-up sliding.
struct CharacterController3D {
    BodyHandle3D body{};
    float radius = 0.4f;
    float halfHeight = 0.5f;
    float stepOffset = 0.35f;
    float slopeLimitDegrees = 50.0f;
    bool isGrounded = false;

    void moveAndSlide(IPhysicsWorld3D& world, Vec3 displacement, float dt);
};

[[nodiscard]] std::unique_ptr<IPhysicsWorld3D> createPhysicsWorld3D(
    const PhysicsSettings3D& settings = {});

} // namespace Matrix::Physics3D

