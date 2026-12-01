#include "matrix/animation/animation.hpp"

#include <algorithm>
#include <cmath>

namespace Matrix::Animation {

float evaluateEasing(Easing easing, float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    switch (easing) {
    case Easing::Linear:
        return t;
    case Easing::InQuad:
        return t * t;
    case Easing::OutQuad:
        return t * (2.0f - t);
    case Easing::InOutQuad:
        return (t < 0.5f) ? (2.0f * t * t) : (-1.0f + (4.0f - 2.0f * t) * t);
    case Easing::OutBack: {
        constexpr float c1 = 1.70158f;
        constexpr float c3 = c1 + 1.0f;
        const float u = t - 1.0f;
        return 1.0f + c3 * u * u * u + c1 * u * u;
    }
    case Easing::OutBounce: {
        constexpr float n1 = 7.5625f;
        constexpr float d1 = 2.75f;
        if (t < 1.0f / d1) {
            return n1 * t * t;
        }
        if (t < 2.0f / d1) {
            const float u = t - 1.5f / d1;
            return n1 * u * u + 0.75f;
        }
        if (t < 2.5f / d1) {
            const float u = t - 2.25f / d1;
            return n1 * u * u + 0.9375f;
        }
        const float u = t - 2.625f / d1;
        return n1 * u * u + 0.984375f;
    }
    }
    return t;
}

float TweenFloat::update(float dt) noexcept {
    if (!finished) {
        elapsed += std::max(0.0f, dt);
        if (elapsed >= duration) {
            elapsed = duration;
            finished = true;
        }
    }
    return value();
}

float TweenFloat::value() const noexcept {
    const float t = (duration > 1e-6f) ? std::clamp(elapsed / duration, 0.0f, 1.0f) : 1.0f;
    const float e = evaluateEasing(easing, t);
    return from + (to - from) * e;
}

float AnimationClip::sampleTrack(const std::vector<AnimationKeyframe>& track, float time) const noexcept {
    if (track.empty()) {
        return 0.0f;
    }
    if (track.size() == 1 || time <= track.front().time) {
        return track.front().value;
    }
    if (time >= track.back().time) {
        return track.back().value;
    }
    for (std::size_t i = 0; i + 1 < track.size(); ++i) {
        const auto& a = track[i];
        const auto& b = track[i + 1];
        if (time >= a.time && time <= b.time) {
            const float span = std::max(1e-6f, b.time - a.time);
            const float u = (time - a.time) / span;
            return a.value + (b.value - a.value) * u;
        }
    }
    return track.back().value;
}

void AnimationStateMachine::addClip(AnimationClip clip) {
    const std::string name = clip.name;
    clips_.insert_or_assign(name, std::move(clip));
    if (currentState_.empty()) {
        currentState_ = name;
    }
}

void AnimationStateMachine::addTransition(const std::string& fromState, StateTransition transition) {
    transitions_[fromState].push_back(std::move(transition));
}

void AnimationStateMachine::setState(const std::string& stateName) {
    if (clips_.contains(stateName)) {
        currentState_ = stateName;
        stateTime_ = 0.0f;
        blendTimer_ = 0.0f;
        blendDuration_ = 0.0f;
    }
}

void AnimationStateMachine::trigger(const std::string& paramName) {
    const auto it = transitions_.find(currentState_);
    if (it == transitions_.end()) {
        return;
    }
    for (const auto& tr : it->second) {
        if (tr.triggerParam == paramName && clips_.contains(tr.targetState)) {
            prevState_ = currentState_;
            prevStateTime_ = stateTime_;
            currentState_ = tr.targetState;
            stateTime_ = 0.0f;
            blendDuration_ = tr.blendDuration;
            blendTimer_ = tr.blendDuration;
            return;
        }
    }
}

void AnimationStateMachine::update(float dt, const std::function<void(const std::string&)>& onEvent) {
    const auto it = clips_.find(currentState_);
    if (it == clips_.end()) {
        return;
    }
    const auto& clip = it->second;
    const float clampedDt = std::max(0.0f, dt);
    const float prevTime = stateTime_;
    const float rawNextTime = prevTime + clampedDt;

    float wrappedNextTime = rawNextTime;
    if (clip.duration > 1e-6f) {
        if (clip.loop) {
            wrappedNextTime = std::fmod(rawNextTime, clip.duration);
        } else {
            wrappedNextTime = std::min(rawNextTime, clip.duration);
        }
    }

    if (onEvent) {
        if (clip.duration > 1e-6f && clip.loop && rawNextTime >= clip.duration) {
            for (const auto& ev : clip.events) {
                if (ev.time > prevTime && ev.time <= clip.duration) {
                    onEvent(ev.name);
                }
            }
            const int extraFullLoops = static_cast<int>((rawNextTime - clip.duration) / clip.duration);
            for (int l = 0; l < extraFullLoops; ++l) {
                for (const auto& ev : clip.events) {
                    if (ev.time >= 0.0f && ev.time <= clip.duration) {
                        onEvent(ev.name);
                    }
                }
            }
            for (const auto& ev : clip.events) {
                if (ev.time >= 0.0f && ev.time <= wrappedNextTime) {
                    onEvent(ev.name);
                }
            }
        } else {
            for (const auto& ev : clip.events) {
                if (ev.time > prevTime && ev.time <= rawNextTime) {
                    onEvent(ev.name);
                }
            }
        }
    }

    stateTime_ = wrappedNextTime;

    Vec2 off{clip.sampleTrack(clip.xTrack, stateTime_),
             clip.sampleTrack(clip.yTrack, stateTime_)};
    float rot = clip.sampleTrack(clip.rotationTrack, stateTime_);

    if (blendTimer_ > 0.0f && blendDuration_ > 1e-6f) {
        if (const auto pit = clips_.find(prevState_); pit != clips_.end()) {
            const auto& pClip = pit->second;
            prevStateTime_ += clampedDt;
            if (pClip.duration > 1e-6f) {
                if (pClip.loop) {
                    prevStateTime_ = std::fmod(prevStateTime_, pClip.duration);
                } else {
                    prevStateTime_ = std::min(prevStateTime_, pClip.duration);
                }
            }
            const float alpha = 1.0f - (blendTimer_ / blendDuration_);
            const Vec2 pOff{pClip.sampleTrack(pClip.xTrack, prevStateTime_),
                            pClip.sampleTrack(pClip.yTrack, prevStateTime_)};
            const float pRot = pClip.sampleTrack(pClip.rotationTrack, prevStateTime_);
            off = pOff + (off - pOff) * alpha;
            rot = pRot + (rot - pRot) * alpha;
        }
        blendTimer_ = std::max(0.0f, blendTimer_ - clampedDt);
    }

    currentOffset_ = off;
    currentRotation_ = rot;
}

void Skeleton2D::updateWorldTransforms() {
    for (std::size_t i = 0; i < bones.size(); ++i) {
        auto& b = bones[i];
        if (b.parentIndex >= 0 && static_cast<std::size_t>(b.parentIndex) < i) {
            const auto& p = bones[static_cast<std::size_t>(b.parentIndex)];
            const float c = std::cos(p.worldRotation);
            const float s = std::sin(p.worldRotation);
            b.worldStart = {
                p.worldStart.x + (b.localPosition.x * c - b.localPosition.y * s),
                p.worldStart.y + (b.localPosition.x * s + b.localPosition.y * c),
            };
            b.worldRotation = p.worldRotation + b.localRotation;
        } else {
            b.worldStart = b.localPosition;
            b.worldRotation = b.localRotation;
        }
        b.worldEnd = {
            b.worldStart.x + std::cos(b.worldRotation) * b.length,
            b.worldStart.y + std::sin(b.worldRotation) * b.length,
        };
    }
}

bool Skeleton2D::solveTwoBoneIK(std::size_t upperBoneIdx,
                                std::size_t lowerBoneIdx,
                                Vec2 targetWorld,
                                bool bendPositive) {
    if (upperBoneIdx >= bones.size() || lowerBoneIdx >= bones.size()) {
        return false;
    }
    updateWorldTransforms();

    auto& upper = bones[upperBoneIdx];
    auto& lower = bones[lowerBoneIdx];
    const float L1 = std::max(0.001f, upper.length);
    const float L2 = std::max(0.001f, lower.length);

    const Vec2 toTarget = targetWorld - upper.worldStart;
    const float rawDist = std::sqrt(toTarget.x * toTarget.x + toTarget.y * toTarget.y);
    const float dist = std::clamp(rawDist, std::abs(L1 - L2) + 1e-4f, (L1 + L2) - 1e-4f);

    const float baseAngle = std::atan2(toTarget.y, toTarget.x);
    const float cosA1 = std::clamp((L1 * L1 + dist * dist - L2 * L2) / (2.0f * L1 * dist), -1.0f, 1.0f);
    const float cosA2 = std::clamp((L1 * L1 + L2 * L2 - dist * dist) / (2.0f * L1 * L2), -1.0f, 1.0f);

    const float angle1 = std::acos(cosA1);
    const float angle2 = std::acos(cosA2);
    const float sign = bendPositive ? 1.0f : -1.0f;

    const float parentWorldRot =
        (upper.parentIndex >= 0 && static_cast<std::size_t>(upper.parentIndex) < bones.size())
            ? bones[static_cast<std::size_t>(upper.parentIndex)].worldRotation
            : 0.0f;

    const float upperWorldRot = baseAngle - sign * angle1;
    upper.localRotation = upperWorldRot - parentWorldRot;
    lower.localRotation = sign * (3.1415926535f - angle2);

    updateWorldTransforms();
    return true;
}

} // namespace Matrix::Animation
