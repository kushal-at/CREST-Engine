#pragma once

#include "matrix/math/math3d.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Matrix {

inline constexpr std::uint32_t kMaxSkinBones = 128u;

struct Joint3D {
    std::string name;
    std::int32_t parentIndex = -1;
    Vec3 restTranslation{0.0f, 0.0f, 0.0f};
    Quat restRotation = Quat::identity();
    Vec3 restScale{1.0f, 1.0f, 1.0f};
    Mat4 inverseBindMatrix = Mat4::identity();
};

class Skeleton3D {
public:
    std::vector<Joint3D> joints;

    [[nodiscard]] bool isEmpty() const noexcept { return joints.empty(); }
    [[nodiscard]] std::size_t jointCount() const noexcept { return joints.size(); }
    [[nodiscard]] std::int32_t findJoint(std::string_view name) const noexcept;

    void computeRestLocalTransforms(std::vector<Mat4>& outLocalTransforms) const;
    void computeSkinMatrices(const std::vector<Mat4>& localTransforms,
                             std::vector<Mat4>& outSkinMatrices,
                             std::vector<Mat4>* outGlobalJoints = nullptr) const;
};

struct AnimationChannel3D {
    enum class Path : std::uint8_t {
        Translation = 0,
        Rotation = 1,
        Scale = 2
    };

    enum class Interpolation : std::uint8_t {
        Linear = 0,
        Step = 1,
        CubicSpline = 2
    };

    std::uint32_t jointIndex = 0;
    Path path = Path::Translation;
    Interpolation interpolation = Interpolation::Linear;
    std::vector<float> times;
    std::vector<Vec4> values;
};

struct AnimationClip3D {
    std::string name = "DefaultClip";
    float durationSeconds = 0.0f;
    std::vector<AnimationChannel3D> channels;

    void samplePose(const Skeleton3D& skeleton,
                    float timeSeconds,
                    bool looping,
                    std::vector<Mat4>& outLocalTransforms) const;

    static void blendLocalPoses(const std::vector<Mat4>& fromLocal,
                                const std::vector<Mat4>& toLocal,
                                float blendAlpha,
                                std::vector<Mat4>& outBlended);
};

class Animator3D {
public:
    void setSkeleton(const Skeleton3D* skeleton) noexcept { skeleton_ = skeleton; }
    void play(const AnimationClip3D* clip, bool loop = true, float speed = 1.0f) noexcept;
    void crossFade(const AnimationClip3D* nextClip, float fadeSeconds = 0.2f, bool loop = true) noexcept;
    void stop() noexcept;

    void update(float dtSeconds);

    [[nodiscard]] const std::vector<Mat4>& skinMatrices() const noexcept { return skinMatrices_; }
    [[nodiscard]] const std::vector<Mat4>& globalJointMatrices() const noexcept { return globalJoints_; }
    [[nodiscard]] float currentTimeSeconds() const noexcept { return currentTime_; }
    [[nodiscard]] bool isPlaying() const noexcept { return activeClip_ != nullptr; }

private:
    const Skeleton3D* skeleton_ = nullptr;
    const AnimationClip3D* activeClip_ = nullptr;
    const AnimationClip3D* blendFromClip_ = nullptr;
    float currentTime_ = 0.0f;
    float blendFromTime_ = 0.0f;
    float speed_ = 1.0f;
    bool loop_ = true;
    bool blendFromLoop_ = true;
    float blendElapsed_ = 0.0f;
    float blendDuration_ = 0.0f;

    std::vector<Mat4> localPose_;
    std::vector<Mat4> blendPose_;
    std::vector<Mat4> globalJoints_;
    std::vector<Mat4> skinMatrices_;
};

} // namespace Matrix
