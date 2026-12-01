#pragma once

#include "matrix/renderer2d/math2d.hpp"

#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Matrix::Animation {

enum class Easing : std::uint8_t {
    Linear = 0,
    InQuad,
    OutQuad,
    InOutQuad,
    OutBack,
    OutBounce
};

[[nodiscard]] float evaluateEasing(Easing easing, float t) noexcept;

struct TweenFloat {
    float from = 0.0f;
    float to = 1.0f;
    float duration = 1.0f;
    float elapsed = 0.0f;
    Easing easing = Easing::InOutQuad;
    bool finished = false;

    float update(float dt) noexcept;
    [[nodiscard]] float value() const noexcept;
};

struct AnimationKeyframe {
    float time = 0.0f;
    float value = 0.0f;
};

struct AnimationEventMarker {
    float time = 0.0f;
    std::string name;
};

struct AnimationClip {
    std::string name = "Idle";
    float duration = 1.0f;
    bool loop = true;
    std::vector<AnimationKeyframe> xTrack;
    std::vector<AnimationKeyframe> yTrack;
    std::vector<AnimationKeyframe> rotationTrack;
    std::vector<AnimationEventMarker> events;

    [[nodiscard]] float sampleTrack(const std::vector<AnimationKeyframe>& track, float time) const noexcept;
};

struct StateTransition {
    std::string targetState;
    std::string triggerParam;
    float blendDuration = 0.15f;
};

class AnimationStateMachine {
public:
    void addClip(AnimationClip clip);
    void addTransition(const std::string& fromState, StateTransition transition);
    void setState(const std::string& stateName);
    void trigger(const std::string& paramName);

    void update(float dt, const std::function<void(const std::string&)>& onEvent = nullptr);

    [[nodiscard]] const std::string& currentState() const noexcept { return currentState_; }
    [[nodiscard]] Vec2 currentOffset() const noexcept { return currentOffset_; }
    [[nodiscard]] float currentRotation() const noexcept { return currentRotation_; }

private:
    std::unordered_map<std::string, AnimationClip> clips_;
    std::unordered_map<std::string, std::vector<StateTransition>> transitions_;
    std::string currentState_;
    std::string prevState_;
    float stateTime_ = 0.0f;
    float prevStateTime_ = 0.0f;
    float blendTimer_ = 0.0f;
    float blendDuration_ = 0.0f;
    Vec2 currentOffset_{0.0f, 0.0f};
    float currentRotation_ = 0.0f;
};

struct Bone2D {
    std::string name;
    std::int32_t parentIndex = -1;
    Vec2 localPosition{0.0f, 0.0f};
    float localRotation = 0.0f;
    float length = 32.0f;

    Vec2 worldStart{0.0f, 0.0f};
    Vec2 worldEnd{0.0f, 0.0f};
    float worldRotation = 0.0f;
};

/// 2D skeletal rig with FK propagation and analytic 2-bone Inverse Kinematics (IK).
class Skeleton2D {
public:
    std::vector<Bone2D> bones;

    void updateWorldTransforms();

    /// Solves 2-bone IK for `upperBoneIdx` -> `lowerBoneIdx` toward `targetWorld`.
    bool solveTwoBoneIK(std::size_t upperBoneIdx,
                        std::size_t lowerBoneIdx,
                        Vec2 targetWorld,
                        bool bendPositive = true);
};

} // namespace Matrix::Animation
