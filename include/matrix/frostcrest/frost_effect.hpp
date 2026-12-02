#pragma once

#include "matrix/frostcrest/frost_math.hpp"
#include "matrix/renderer/rhi_types.hpp"
#include "matrix/renderer3d/mesh.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace Matrix::FrostCrest {

enum class EffectNodeKind : std::uint8_t {
    Sprite = 0, // Camera-facing, Y-axis, or velocity-aligned textured quad
    Ribbon = 1, // Continuous time-ordered strip connecting sequential sibling instances
    Ring = 2,   // Procedural annulus / shockwave ring with inner/outer curve & arc sweep
    Track = 3,  // Two-edge ribbon slash / blade trail interpolated across time
    Model = 4   // 3D geometric shard / crystal / debris mesh instanced per particle
};

enum class BillboardMode : std::uint8_t {
    CameraFacing = 0,
    RotatedBillboard = 1,
    FixedAxisY = 2,
    VelocityStretched = 3,
    WorldAlignedFlatXZ = 4
};

enum class SpawnShape : std::uint8_t {
    Point = 0,
    Sphere = 1,
    Circle = 2,
    Line = 3,
    Cone = 4
};

enum class BindType : std::uint8_t {
    NotBind = 0,
    WhenCreating = 1,
    Always = 2
};

enum class MotionModel : std::uint8_t {
    PVA = 0,    // Position + Velocity + Acceleration (Effekseer standard)
    Easing = 1, // Direct start -> end interpolation via EasingKind
    FCurve = 2  // Multi-stop normalized lifetime curve
};

enum class ForceFieldKind : std::uint8_t {
    None = 0,
    Gravity = 1,
    Wind = 2,
    Vortex = 3,
    Turbulence = 4,
    Drag = 5,
    Attractor = 6
};

enum class LodLevel : std::uint8_t {
    Full = 0,
    HalfRate = 1,
    Cull = 2
};

enum class FrostPreset : std::uint8_t {
    MuzzleFlash = 0,
    ImpactSparks = 1,
    HeadshotCrit = 2,
    SmokePlume = 3,
    FlashbangNova = 4,
    SonarPulse = 5,
    SwordSlash = 6,
    FrostNova = 7
};

struct ForceFieldDesc {
    ForceFieldKind kind = ForceFieldKind::None;
    Vec3 vector{0.0f, -9.8f, 0.0f}; // Gravity vector, wind vector, or vortex axis
    float power = 1.0f;
    float minDistance = 0.0f;
    float maxDistance = 100.0f;
    float dragStrength = 0.0f;
    float noiseScale = 0.35f;
    std::uint32_t noiseSeed = 42u;
};

struct CollisionRule {
    bool enabled = false;
    bool useExternalRaycast = false;
    float groundHeight = 0.0f;
    float bounce = 0.55f;
    float friction = 0.15f;
    float lifetimeReductionPerBounce = 0.15f;
};

struct UVAnimationDesc {
    std::uint16_t cols = 1u;
    std::uint16_t rows = 1u;
    float fps = 0.0f; // 0 = stretch flipbook over particle lifetime
    Vec2 scrollPerSec{0.0f, 0.0f};
    bool flipbook = false;
};

struct RingParameters {
    float innerRadiusStart = 0.1f;
    float innerRadiusEnd = 1.6f;
    float outerRadiusStart = 0.35f;
    float outerRadiusEnd = 2.1f;
    float viewingAngleDeg = 360.0f;
    std::uint16_t segments = 20u;
    EasingKind easing = EasingKind::EaseOutQuad;
};

struct LodRule {
    std::uint32_t matchingMask = 0xFFFFFFFFu;
    float halfRateDistance = 28.0f;
    float cullDistance = 65.0f;
};

struct TriggerRule {
    std::int32_t spawnOnBirthNode = -1;
    std::int32_t spawnOnDeathNode = -1;
    std::int32_t spawnOnCollisionNode = -1;
    std::uint16_t burstCount = 4u;
};

struct EffectNodeDesc {
    std::string name = "Node";
    std::int32_t parentIndex = -1;
    EffectNodeKind kind = EffectNodeKind::Sprite;
    BillboardMode billboard = BillboardMode::CameraFacing;
    RHI::BlendMode blendMode = RHI::BlendMode::Additive;
    bool depthTest = true;

    // Emission & Timing
    float spawnRate = 24.0f; // particles/sec (0 = burst only)
    std::uint32_t burstCount = 0u;
    std::uint32_t maxInstances = 256u;
    float emitterDelaySec = 0.0f;
    float emitterDurationSec = 0.0f; // 0 = infinite / burst
    RandomRangeFloat lifetimeSec{0.45f, 0.85f};
    bool looping = false;

    // Spawn Geometry (Effekseer GenerationLocation)
    SpawnShape spawnShape = SpawnShape::Point;
    RandomRangeVec3 spawnOffset{};
    RandomRangeFloat spawnRadius{0.0f, 0.4f};
    float coneAngleRad = 0.5f;
    Vec3 spawnLineStart{0.0f, 0.0f, 0.0f};
    Vec3 spawnLineEnd{0.0f, 1.0f, 0.0f};
    float initialSpeed = 2.0f;
    float speedJitter = 0.4f;

    // Parent Inheritance
    BindType inheritPosition = BindType::WhenCreating;
    BindType inheritRotation = BindType::WhenCreating;
    BindType inheritScale = BindType::WhenCreating;
    BindType inheritColor = BindType::NotBind;

    // Motion & Transforms (PVA / Easing / F-Curve)
    MotionModel motionModel = MotionModel::PVA;
    RandomRangeVec3 initialVelocity{};
    RandomRangeVec3 acceleration{};
    EasingKind scaleEasing = EasingKind::EaseOutQuad;
    Vec3 scaleStart{0.25f, 0.25f, 0.25f};
    Vec3 scaleEnd{0.02f, 0.02f, 0.02f};
    FCurve4 scaleCurve{};
    RandomRangeVec3 angularVelocityDeg{};
    float stretchLengthFactor = 0.08f; // For VelocityStretched sprites & Tracks
    float ribbonWidth = 0.22f;

    // Color & HDR Emissive Intensity
    ColorGradient4 colorGradient{};
    float emissiveGain = 1.8f;

    // Texture, ForceFields, Collisions, LOD, Triggers, Ring
    std::uint32_t textureSlot = 0u;
    UVAnimationDesc uvAnim{};
    RingParameters ring{};
    std::vector<ForceFieldDesc> forceFields;
    CollisionRule collision{};
    LodRule lod{};
    TriggerRule triggers{};
    Mesh3D modelMesh{};
};

/// Complete hierarchical VFX blueprint (stripped & streamlined from Effekseer Effect).
struct EffectAsset {
    std::uint32_t schemaVersion = 1u;
    std::string name = "FrostEffect";
    float defaultBoundingRadius = 4.0f;
    std::vector<EffectNodeDesc> nodes;

    [[nodiscard]] std::string toJson() const;
    [[nodiscard]] static bool fromJson(const std::string& jsonText, EffectAsset& outAsset);
    [[nodiscard]] static EffectAsset makePreset(FrostPreset preset, Color tint = Color::white());
};

} // namespace Matrix::FrostCrest
