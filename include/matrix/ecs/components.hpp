#pragma once

#include "matrix/ecs/ecs.hpp"
#include "matrix/math/math3d.hpp"
#include "matrix/renderer2d/math2d.hpp"
#include "matrix/renderer3d/skeleton3d.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace Matrix::ECS {

struct NameComponent {
    std::string name = "Entity";
};

struct Transform2D {
    Vec2 position{0.0f, 0.0f};
    float rotationRadians = 0.0f;
    Vec2 scale{1.0f, 1.0f};

    // Computed by Scene::updateTransforms()
    Vec2 worldPosition{0.0f, 0.0f};
    float worldRotationRadians = 0.0f;
    Vec2 worldScale{1.0f, 1.0f};
};

struct Hierarchy {
    EntityId parent = EntityId::null();
    EntityId firstChild = EntityId::null();
    EntityId nextSibling = EntityId::null();
    EntityId prevSibling = EntityId::null();
};

struct SpriteComponent {
    Vec2 size{32.0f, 32.0f};
    Vec2 origin{0.5f, 0.5f};
    Color color = Color::white();
    std::int16_t layer = 0;
    float depth = 0.0f;
    std::string texturePath;
    bool visible = true;
    RectF uv{0.0f, 0.0f, 1.0f, 1.0f};
};

struct CameraComponent {
    float zoom = 1.0f;
    bool primary = true;
    bool pixelPerfect = false;
};

struct TagComponent {
    std::uint64_t tags = 0;
};

enum class MeshPrimitive3D : std::uint8_t {
    Cube = 0,
    Sphere = 1,
    Plane = 2,
    Capsule = 3,
    Cylinder = 4,
    CustomObj = 5,
    SkinnedGlb = 6
};

enum class LightType3D : std::uint8_t {
    Directional = 0,
    Point = 1
};

struct Transform3D {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Quat rotation = Quat::identity();
    Vec3 scale{1.0f, 1.0f, 1.0f};

    // Computed by Scene::updateTransforms()
    Vec3 worldPosition{0.0f, 0.0f, 0.0f};
    Quat worldRotation = Quat::identity();
    Vec3 worldScale{1.0f, 1.0f, 1.0f};
    Mat4 worldMatrix = Mat4::identity();
};

struct MeshRenderer3DComponent {
    MeshPrimitive3D primitive = MeshPrimitive3D::Cube;
    std::string meshPath;
    Color albedoColor = Color::white();
    float metallic = 0.1f;
    float roughness = 0.5f;
    Color emissiveColor = Color::black();
    float emissiveIntensity = 0.0f;
    std::string albedoTexturePath;
    bool castShadows = true;
    bool receiveShadows = true;
    bool doubleSided = false;
    bool visible = true;
};

struct Camera3DComponent {
    float fovDegrees = 60.0f;
    float nearPlane = 0.1f;
    float farPlane = 400.0f;
    float yawRadians = 0.0f;
    float pitchRadians = 0.25f;
    bool primary = true;
};

struct Light3DComponent {
    LightType3D type = LightType3D::Directional;
    Color color = Color::fromRgba8(255, 248, 232);
    float intensity = 2.6f;
    float range = 15.0f;
    bool castShadows = true;
};

struct AudioSource3DComponent {
    std::string clipUri = "sfx:UiClick";
    float volume = 1.0f;
    float pitch = 1.0f;
    float maxDistance = 30.0f;
    std::uint32_t seed = 1337u;
    float variation = 0.08f;
    bool loop = false;
    bool spatial = true;
    bool playing = false;
    bool playOnStart = false;
    bool triggeredOnce = false;
    std::uint32_t activeVoiceSlot = 0;
    std::uint32_t activeVoiceGen = 0;
};

struct Animator3DComponent {
    Skeleton3D skeleton;
    std::vector<AnimationClip3D> clips;
    std::uint32_t activeClipIndex = 0;
    float currentTime = 0.0f;
    float speed = 1.0f;
    bool loop = true;
    bool playing = true;
    std::vector<Mat4> skinMatrices;
};

} // namespace Matrix::ECS

namespace Matrix::Physics3D {

enum class BodyType3D : std::uint8_t {
    Static = 0,
    Dynamic = 1,
    Kinematic = 2
};

enum class ShapeType3D : std::uint8_t {
    Box = 0,
    Sphere = 1,
    Capsule = 2
};

struct BodyHandle3D {
    std::uint32_t id = 0;
    std::uint32_t generation = 0;
    [[nodiscard]] bool isValid() const noexcept { return id != 0; }
    [[nodiscard]] bool operator==(BodyHandle3D o) const noexcept {
        return id == o.id && generation == o.generation;
    }
};

struct RigidBody3DComponent {
    BodyType3D type = BodyType3D::Dynamic;
    ShapeType3D shape = ShapeType3D::Box;
    float mass = 1.0f;
    float friction = 0.5f;
    float restitution = 0.2f;
    float gravityScale = 1.0f;
    Vec3 halfExtents{0.5f, 0.5f, 0.5f};
    float radius = 0.5f;
    float halfHeight = 0.5f;
    bool fixedRotation = false;
    bool isTrigger = false;
    BodyHandle3D runtimeHandle{};
};

} // namespace Matrix::Physics3D

namespace Matrix::Physics2D {

enum class BodyType : std::uint8_t {
    Static = 0,
    Dynamic = 1,
    Kinematic = 2
};

enum class ShapeType : std::uint8_t {
    Box = 0,
    Circle = 1,
    Capsule = 2,
    Polygon = 3
};

struct BodyHandle {
    std::uint32_t id = 0;
    std::uint32_t generation = 0;
    [[nodiscard]] bool isValid() const noexcept { return id != 0; }
    [[nodiscard]] bool operator==(BodyHandle o) const noexcept {
        return id == o.id && generation == o.generation;
    }
};

struct RigidBody2DComponent {
    BodyType type = BodyType::Dynamic;
    float mass = 1.0f;
    float friction = 0.4f;
    float restitution = 0.2f;
    float gravityScale = 1.0f;
    Vec2 halfExtents{16.0f, 16.0f};
    float circleRadius = 16.0f;
    ShapeType shape = ShapeType::Box;
    bool fixedRotation = false;
    bool isTrigger = false;
    BodyHandle runtimeHandle{};
};

} // namespace Matrix::Physics2D
