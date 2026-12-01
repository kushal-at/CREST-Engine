#include "matrix/renderer3d/skeleton3d.hpp"

#include <algorithm>
#include <cmath>

namespace Matrix {

namespace {

struct JointTRS {
    Vec3 t{0.0f, 0.0f, 0.0f};
    Quat r = Quat::identity();
    Vec3 s{1.0f, 1.0f, 1.0f};
};

Vec4 sampleChannelValue(const AnimationChannel3D& ch, float t) noexcept {
    if (ch.times.empty() || ch.values.empty()) {
        return {};
    }
    const std::size_t n = ch.times.size();
    const bool isCubic = (ch.interpolation == AnimationChannel3D::Interpolation::CubicSpline);
    const std::size_t stride = isCubic ? 3u : 1u;
    if (ch.values.size() < n * stride) {
        return ch.values[0];
    }
    if (n == 1u || t <= ch.times.front()) {
        return isCubic ? ch.values[1] : ch.values[0];
    }
    if (t >= ch.times.back()) {
        return ch.values[(n - 1u) * stride + (isCubic ? 1u : 0u)];
    }

    auto it = std::upper_bound(ch.times.begin(), ch.times.end(), t);
    const std::size_t idx1 = static_cast<std::size_t>(std::distance(ch.times.begin(), it));
    const std::size_t idx0 = idx1 - 1u;
    const float t0 = ch.times[idx0];
    const float t1 = ch.times[idx1];
    const float span = std::max(1e-6f, t1 - t0);
    const float alpha = std::clamp((t - t0) / span, 0.0f, 1.0f);

    if (ch.interpolation == AnimationChannel3D::Interpolation::Step) {
        return ch.values[idx0 * stride];
    }

    if (isCubic) {
        const Vec4 v0 = ch.values[idx0 * 3u + 1u];
        const Vec4 b0 = ch.values[idx0 * 3u + 2u]; // out-tangent
        const Vec4 a1 = ch.values[idx1 * 3u + 0u]; // in-tangent
        const Vec4 v1 = ch.values[idx1 * 3u + 1u];
        const float u2 = alpha * alpha;
        const float u3 = u2 * alpha;
        const float h00 = 2.0f * u3 - 3.0f * u2 + 1.0f;
        const float h10 = u3 - 2.0f * u2 + alpha;
        const float h01 = -2.0f * u3 + 3.0f * u2;
        const float h11 = u3 - u2;
        return {
            h00 * v0.x + h10 * span * b0.x + h01 * v1.x + h11 * span * a1.x,
            h00 * v0.y + h10 * span * b0.y + h01 * v1.y + h11 * span * a1.y,
            h00 * v0.z + h10 * span * b0.z + h01 * v1.z + h11 * span * a1.z,
            h00 * v0.w + h10 * span * b0.w + h01 * v1.w + h11 * span * a1.w,
        };
    }

    const Vec4& v0 = ch.values[idx0];
    const Vec4& v1 = ch.values[idx1];
    if (ch.path == AnimationChannel3D::Path::Rotation) {
        const Quat q = Quat::slerp(
            Quat{v0.x, v0.y, v0.z, v0.w}.normalized(),
            Quat{v1.x, v1.y, v1.z, v1.w}.normalized(),
            alpha);
        return {q.x, q.y, q.z, q.w};
    }
    return {
        v0.x + (v1.x - v0.x) * alpha,
        v0.y + (v1.y - v0.y) * alpha,
        v0.z + (v1.z - v0.z) * alpha,
        v0.w + (v1.w - v0.w) * alpha,
    };
}

} // namespace

std::int32_t Skeleton3D::findJoint(std::string_view name) const noexcept {
    for (std::size_t i = 0; i < joints.size(); ++i) {
        if (joints[i].name == name) {
            return static_cast<std::int32_t>(i);
        }
    }
    return -1;
}

void Skeleton3D::computeRestLocalTransforms(std::vector<Mat4>& outLocalTransforms) const {
    outLocalTransforms.resize(joints.size());
    for (std::size_t i = 0; i < joints.size(); ++i) {
        const auto& j = joints[i];
        outLocalTransforms[i] =
            Math3D::translation(j.restTranslation) *
            Math3D::fromQuat(j.restRotation) *
            Math3D::scale(j.restScale);
    }
}

void Skeleton3D::computeSkinMatrices(const std::vector<Mat4>& localTransforms,
                                     std::vector<Mat4>& outSkinMatrices,
                                     std::vector<Mat4>* outGlobalJoints) const {
    const std::size_t count = std::min<std::size_t>(joints.size(), kMaxSkinBones);
    std::vector<Mat4> globals(joints.size(), Mat4::identity());
    std::vector<std::uint8_t> state(joints.size(), 0u); // 0=unvisited, 1=visiting, 2=done

    auto resolveGlobal = [&](auto& self, std::size_t idx) -> const Mat4& {
        if (state[idx] == 2u) {
            return globals[idx];
        }
        if (state[idx] == 1u) {
            return globals[idx]; // Cycle guard
        }
        state[idx] = 1u;
        const Mat4& local = (idx < localTransforms.size()) ? localTransforms[idx] : Mat4::identity();
        const std::int32_t p = joints[idx].parentIndex;
        if (p >= 0 && static_cast<std::size_t>(p) < joints.size() && static_cast<std::size_t>(p) != idx) {
            globals[idx] = self(self, static_cast<std::size_t>(p)) * local;
        } else {
            globals[idx] = local;
        }
        state[idx] = 2u;
        return globals[idx];
    };

    outSkinMatrices.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        outSkinMatrices[i] = resolveGlobal(resolveGlobal, i) * joints[i].inverseBindMatrix;
    }
    if (outGlobalJoints != nullptr) {
        for (std::size_t i = count; i < joints.size(); ++i) {
            (void)resolveGlobal(resolveGlobal, i);
        }
        *outGlobalJoints = std::move(globals);
    }
}

void AnimationClip3D::samplePose(const Skeleton3D& skeleton,
                                 float timeSeconds,
                                 bool looping,
                                 std::vector<Mat4>& outLocalTransforms) const {
    const std::size_t count = skeleton.joints.size();
    std::vector<JointTRS> trs(count);
    for (std::size_t i = 0; i < count; ++i) {
        trs[i].t = skeleton.joints[i].restTranslation;
        trs[i].r = skeleton.joints[i].restRotation;
        trs[i].s = skeleton.joints[i].restScale;
    }

    float evalT = timeSeconds;
    if (durationSeconds > 1e-5f) {
        if (looping) {
            evalT = std::fmod(evalT, durationSeconds);
            if (evalT < 0.0f) evalT += durationSeconds;
        } else {
            evalT = std::clamp(evalT, 0.0f, durationSeconds);
        }
    } else {
        evalT = 0.0f;
    }

    for (const auto& ch : channels) {
        if (ch.jointIndex >= count || ch.times.empty() || ch.values.empty()) {
            continue;
        }
        const Vec4 v = sampleChannelValue(ch, evalT);
        switch (ch.path) {
        case AnimationChannel3D::Path::Translation:
            trs[ch.jointIndex].t = {v.x, v.y, v.z};
            break;
        case AnimationChannel3D::Path::Rotation:
            trs[ch.jointIndex].r = Quat{v.x, v.y, v.z, v.w}.normalized();
            break;
        case AnimationChannel3D::Path::Scale:
            trs[ch.jointIndex].s = {v.x, v.y, v.z};
            break;
        }
    }

    outLocalTransforms.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        outLocalTransforms[i] =
            Math3D::translation(trs[i].t) *
            Math3D::fromQuat(trs[i].r) *
            Math3D::scale(trs[i].s);
    }
}

void AnimationClip3D::blendLocalPoses(const std::vector<Mat4>& fromLocal,
                                      const std::vector<Mat4>& toLocal,
                                      float blendAlpha,
                                      std::vector<Mat4>& outBlended) {
    const float w = std::clamp(blendAlpha, 0.0f, 1.0f);
    const std::size_t count = std::max(fromLocal.size(), toLocal.size());
    outBlended.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        const Mat4 a = (i < fromLocal.size()) ? fromLocal[i] : Mat4::identity();
        const Mat4 b = (i < toLocal.size()) ? toLocal[i] : Mat4::identity();
        Mat4 out{};
        for (std::size_t k = 0; k < 16u; ++k) {
            out.m[k] = a.m[k] + (b.m[k] - a.m[k]) * w;
        }
        outBlended[i] = out;
    }
}

void Animator3D::play(const AnimationClip3D* clip, bool loop, float speed) noexcept {
    activeClip_ = clip;
    blendFromClip_ = nullptr;
    currentTime_ = 0.0f;
    blendElapsed_ = 0.0f;
    blendDuration_ = 0.0f;
    loop_ = loop;
    speed_ = speed;
}

void Animator3D::crossFade(const AnimationClip3D* nextClip, float fadeSeconds, bool loop) noexcept {
    if (nextClip == activeClip_ || activeClip_ == nullptr || fadeSeconds <= 1e-4f) {
        play(nextClip, loop, speed_);
        return;
    }
    blendFromClip_ = activeClip_;
    blendFromTime_ = currentTime_;
    blendFromLoop_ = loop_;
    activeClip_ = nextClip;
    currentTime_ = 0.0f;
    loop_ = loop;
    blendElapsed_ = 0.0f;
    blendDuration_ = fadeSeconds;
}

void Animator3D::stop() noexcept {
    activeClip_ = nullptr;
    blendFromClip_ = nullptr;
    currentTime_ = 0.0f;
    blendDuration_ = 0.0f;
}

void Animator3D::update(float dtSeconds) {
    if (skeleton_ == nullptr || skeleton_->isEmpty()) {
        skinMatrices_.clear();
        globalJoints_.clear();
        return;
    }

    currentTime_ += dtSeconds * speed_;
    blendFromTime_ += dtSeconds * speed_;

    if (activeClip_ != nullptr) {
        activeClip_->samplePose(*skeleton_, currentTime_, loop_, localPose_);
        if (blendFromClip_ != nullptr && blendDuration_ > 1e-4f) {
            blendElapsed_ += std::max(0.0f, dtSeconds);
            if (blendElapsed_ >= blendDuration_) {
                blendFromClip_ = nullptr;
            } else {
                blendFromClip_->samplePose(*skeleton_, blendFromTime_, blendFromLoop_, blendPose_);
                AnimationClip3D::blendLocalPoses(blendPose_, localPose_, blendElapsed_ / blendDuration_, localPose_);
            }
        }
    } else {
        skeleton_->computeRestLocalTransforms(localPose_);
    }

    skeleton_->computeSkinMatrices(localPose_, skinMatrices_, &globalJoints_);
}

} // namespace Matrix
