#include "matrix/frostcrest/frost_manager.hpp"

#include "matrix/core/clock.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Matrix::FrostCrest {

namespace {

constexpr float kPi = 3.14159265359f;
constexpr float kTwoPi = 6.28318530718f;
constexpr float kDegToRad = kPi / 180.0f;

Vec3 rotateByEuler(Vec3 v, Vec3 eulerRad) noexcept {
    if (std::abs(eulerRad.x) < 1e-5f && std::abs(eulerRad.y) < 1e-5f && std::abs(eulerRad.z) < 1e-5f) {
        return v;
    }
    const Quat q = Quat::fromEulerRadians(eulerRad);
    return q.rotate(v);
}

} // namespace

void ParticlePoolSoA::allocate(std::uint32_t maxParticles) {
    capacity = std::max(64u, maxParticles);
    count = 0u;
    posX.assign(capacity, 0.0f);  posY.assign(capacity, 0.0f);  posZ.assign(capacity, 0.0f);
    prevX.assign(capacity, 0.0f); prevY.assign(capacity, 0.0f); prevZ.assign(capacity, 0.0f);
    velX.assign(capacity, 0.0f);  velY.assign(capacity, 0.0f);  velZ.assign(capacity, 0.0f);
    accX.assign(capacity, 0.0f);  accY.assign(capacity, 0.0f);  accZ.assign(capacity, 0.0f);
    rotX.assign(capacity, 0.0f);  rotY.assign(capacity, 0.0f);  rotZ.assign(capacity, 0.0f);
    angVelX.assign(capacity, 0.0f); angVelY.assign(capacity, 0.0f); angVelZ.assign(capacity, 0.0f);
    scaleX.assign(capacity, 1.0f); scaleY.assign(capacity, 1.0f); scaleZ.assign(capacity, 1.0f);
    age.assign(capacity, 0.0f);
    invLifetime.assign(capacity, 1.0f);
    colR.assign(capacity, 1.0f);  colG.assign(capacity, 1.0f);  colB.assign(capacity, 1.0f);  colA.assign(capacity, 1.0f);
    effectSlot.assign(capacity, 0u);
    nodeIndex.assign(capacity, 0u);
    prevRibbonSlot.assign(capacity, -1);
    nextRibbonSlot.assign(capacity, -1);
    rngSeed.assign(capacity, 1u);
    bounceCount.assign(capacity, 0u);
}

void ParticlePoolSoA::clear() noexcept {
    count = 0u;
}

FrostManager::FrostManager(std::uint32_t maxEffects, std::uint32_t maxParticles) {
    const std::uint32_t capEff = std::max(16u, maxEffects);
    effects_.resize(capEff);
    freeEffectSlots_.reserve(capEff);
    for (std::uint32_t i = capEff; i > 0u; --i) {
        freeEffectSlots_.push_back(i - 1u);
    }
    pool_.allocate(maxParticles);

    alphaVerts_.reserve(4096u);
    alphaIndices_.reserve(6144u);
    addVerts_.reserve(4096u);
    addIndices_.reserve(6144u);
}

EffectHandle FrostManager::play(const EffectAsset& asset,
                                Vec3 position,
                                Vec3 eulerRadians,
                                float scale,
                                Color tint) {
    if (freeEffectSlots_.empty() || asset.nodes.empty()) {
        return EffectHandle{};
    }
    const std::uint32_t slot = freeEffectSlots_.back();
    freeEffectSlots_.pop_back();

    ActiveEffect& eff = effects_[slot];
    eff.alive = true;
    eff.rootStopped = false;
    eff.paused = false;
    eff.speed = 1.0f;
    eff.totalAge = 0.0f;
    eff.position = position;
    eff.eulerRadians = eulerRadians;
    eff.scale = std::max(0.01f, scale);
    eff.tint = tint;
    eff.currentLod = LodLevel::Full;
    eff.asset = asset;

    const std::size_t nc = asset.nodes.size();
    eff.nodeStates.assign(nc, NodeEmitRuntime{});
    eff.nodeNoise.clear();
    eff.nodeNoise.reserve(nc);
    for (const auto& n : asset.nodes) {
        std::uint32_t nSeed = 1337u;
        float nScale = 0.35f;
        for (const auto& ff : n.forceFields) {
            if (ff.kind == ForceFieldKind::Turbulence) {
                nSeed = ff.noiseSeed;
                nScale = ff.noiseScale;
                break;
            }
        }
        eff.nodeNoise.emplace_back(nSeed, nScale);
    }

    return EffectHandle{slot + 1u, eff.generation};
}

EffectHandle FrostManager::playPreset(FrostPreset preset,
                                      Vec3 position,
                                      Color tint,
                                      float scale,
                                      Vec3 eulerRadians) {
    return play(EffectAsset::makePreset(preset, tint), position, eulerRadians, scale, Color::white());
}

void FrostManager::stop(EffectHandle handle) noexcept {
    if (!exists(handle)) return;
    const std::uint32_t slot = handle.id - 1u;
    ActiveEffect& eff = effects_[slot];
    eff.alive = false;
    eff.rootStopped = true;
    ++eff.generation;
    if (eff.generation == 0u) eff.generation = 1u;
    freeEffectSlots_.push_back(slot);

    // Mark owned particles dead (compacted next update)
    for (std::uint32_t i = 0; i < pool_.count; ++i) {
        if (pool_.effectSlot[i] == slot) {
            pool_.age[i] = 1e9f;
        }
    }
}

void FrostManager::stopRoot(EffectHandle handle) noexcept {
    if (!exists(handle)) return;
    effects_[handle.id - 1u].rootStopped = true;
}

void FrostManager::stopAll() noexcept {
    pool_.clear();
    freeEffectSlots_.clear();
    for (std::uint32_t i = static_cast<std::uint32_t>(effects_.size()); i > 0u; --i) {
        ActiveEffect& eff = effects_[i - 1u];
        if (eff.alive) {
            eff.alive = false;
            ++eff.generation;
            if (eff.generation == 0u) eff.generation = 1u;
        }
        freeEffectSlots_.push_back(i - 1u);
    }
    stats_.activeEffects = 0u;
    stats_.activeParticles = 0u;
}

bool FrostManager::exists(EffectHandle handle) const noexcept {
    if (!handle.isValid()) return false;
    const std::uint32_t slot = handle.id - 1u;
    if (slot >= effects_.size()) return false;
    return effects_[slot].alive && effects_[slot].generation == handle.generation;
}

void FrostManager::setTransform(EffectHandle handle, Vec3 position, Vec3 eulerRadians, float scale) noexcept {
    if (!exists(handle)) return;
    ActiveEffect& eff = effects_[handle.id - 1u];
    eff.position = position;
    eff.eulerRadians = eulerRadians;
    eff.scale = std::max(0.01f, scale);
}

void FrostManager::setColorTint(EffectHandle handle, Color tint) noexcept {
    if (!exists(handle)) return;
    effects_[handle.id - 1u].tint = tint;
}

void FrostManager::setPaused(EffectHandle handle, bool paused) noexcept {
    if (!exists(handle)) return;
    effects_[handle.id - 1u].paused = paused;
}

void FrostManager::setSpeed(EffectHandle handle, float speed) noexcept {
    if (!exists(handle)) return;
    effects_[handle.id - 1u].speed = std::clamp(speed, 0.0f, 10.0f);
}

void FrostManager::spawnParticle(std::uint32_t effSlot,
                                 std::uint32_t nodeIdx,
                                 const EffectNodeDesc& node,
                                 Vec3 originPos,
                                 bool hasVelocityOverride,
                                 Vec3 velOverride) {
    if (pool_.count >= pool_.capacity) return;
    ActiveEffect& eff = effects_[effSlot];
    NodeEmitRuntime& rt = eff.nodeStates[nodeIdx];
    if (node.maxInstances > 0u && rt.spawnedSoFar >= node.maxInstances && !node.looping) {
        // Count check is soft cap via active pool check if looping
    }

    const std::uint32_t pIdx = pool_.count++;
    ++stats_.spawnedTotal;
    ++rt.spawnedSoFar;

    FastRng prng;
    prng.seed(rng_.nextU32() ^ (pIdx * 2654435761u + rt.spawnedSoFar));
    pool_.rngSeed[pIdx] = prng.state;
    pool_.effectSlot[pIdx] = effSlot;
    pool_.nodeIndex[pIdx] = nodeIdx;
    pool_.age[pIdx] = 0.0f;
    pool_.bounceCount[pIdx] = 0u;

    const float life = std::max(0.02f, node.lifetimeSec.sample(prng));
    pool_.invLifetime[pIdx] = 1.0f / life;

    // Sample Effekseer GenerationLocation spawn shape
    Vec3 localOffset = node.spawnOffset.sample(prng);
    Vec3 shapeDir{0.0f, 1.0f, 0.0f};

    switch (node.spawnShape) {
    case SpawnShape::Point:
        shapeDir = Vec3{prng.range(-1.0f, 1.0f), prng.range(-1.0f, 1.0f), prng.range(-1.0f, 1.0f)}.normalized({0, 1, 0});
        break;
    case SpawnShape::Sphere: {
        const float z = prng.range(-1.0f, 1.0f);
        const float phi = prng.range(0.0f, kTwoPi);
        const float rxy = std::sqrt(std::max(0.0f, 1.0f - z * z));
        shapeDir = {rxy * std::cos(phi), z, rxy * std::sin(phi)};
        const float r = node.spawnRadius.sample(prng);
        localOffset += shapeDir * r;
        break;
    }
    case SpawnShape::Circle: {
        const float a = prng.range(0.0f, kTwoPi);
        shapeDir = {std::cos(a), 0.0f, std::sin(a)};
        const float r = node.spawnRadius.sample(prng);
        localOffset += shapeDir * r;
        break;
    }
    case SpawnShape::Line: {
        const float t = prng.next01();
        localOffset += Vec3::lerp(node.spawnLineStart, node.spawnLineEnd, t);
        shapeDir = (node.spawnLineEnd - node.spawnLineStart).normalized({0, 1, 0});
        break;
    }
    case SpawnShape::Cone: {
        const float theta = prng.range(0.0f, kTwoPi);
        const float spread = prng.range(0.0f, std::max(0.01f, node.coneAngleRad));
        const float st = std::sin(spread);
        shapeDir = Vec3{std::cos(theta) * st, std::sin(theta) * st, std::cos(spread)}.normalized();
        break;
    }
    }

    const Vec3 worldOffset = rotateByEuler(localOffset * eff.scale, eff.eulerRadians);
    const Vec3 pos = originPos + worldOffset;
    pool_.posX[pIdx] = pos.x;  pool_.posY[pIdx] = pos.y;  pool_.posZ[pIdx] = pos.z;
    pool_.prevX[pIdx] = pos.x; pool_.prevY[pIdx] = pos.y; pool_.prevZ[pIdx] = pos.z;

    Vec3 vel = hasVelocityOverride ? velOverride : node.initialVelocity.sample(prng);
    if (!hasVelocityOverride) {
        const float spd = node.initialSpeed + prng.range(-node.speedJitter, node.speedJitter);
        vel += shapeDir * spd;
    }
    vel = rotateByEuler(vel * eff.scale, eff.eulerRadians);
    pool_.velX[pIdx] = vel.x; pool_.velY[pIdx] = vel.y; pool_.velZ[pIdx] = vel.z;

    const Vec3 acc = rotateByEuler(node.acceleration.sample(prng) * eff.scale, eff.eulerRadians);
    pool_.accX[pIdx] = acc.x; pool_.accY[pIdx] = acc.y; pool_.accZ[pIdx] = acc.z;

    pool_.rotX[pIdx] = 0.0f; pool_.rotY[pIdx] = 0.0f; pool_.rotZ[pIdx] = prng.range(0.0f, kTwoPi);
    const Vec3 av = node.angularVelocityDeg.sample(prng) * kDegToRad;
    pool_.angVelX[pIdx] = av.x; pool_.angVelY[pIdx] = av.y; pool_.angVelZ[pIdx] = av.z;

    pool_.scaleX[pIdx] = node.scaleStart.x * eff.scale;
    pool_.scaleY[pIdx] = node.scaleStart.y * eff.scale;
    pool_.scaleZ[pIdx] = node.scaleStart.z * eff.scale;

    const Color c0 = node.colorGradient.colors[0];
    pool_.colR[pIdx] = c0.r * eff.tint.r * node.emissiveGain;
    pool_.colG[pIdx] = c0.g * eff.tint.g * node.emissiveGain;
    pool_.colB[pIdx] = c0.b * eff.tint.b * node.emissiveGain;
    pool_.colA[pIdx] = c0.a * eff.tint.a;

    // Intrusive ribbon/track chaining (O(1))
    pool_.prevRibbonSlot[pIdx] = -1;
    pool_.nextRibbonSlot[pIdx] = -1;
    if (node.kind == EffectNodeKind::Ribbon || node.kind == EffectNodeKind::Track) {
        const std::int32_t prev = rt.lastRibbonSlot;
        if (prev >= 0 && static_cast<std::uint32_t>(prev) < pool_.count - 1u &&
            pool_.effectSlot[static_cast<std::uint32_t>(prev)] == effSlot &&
            pool_.nodeIndex[static_cast<std::uint32_t>(prev)] == nodeIdx) {
            pool_.prevRibbonSlot[pIdx] = prev;
            pool_.nextRibbonSlot[static_cast<std::uint32_t>(prev)] = static_cast<std::int32_t>(pIdx);
        }
        rt.lastRibbonSlot = static_cast<std::int32_t>(pIdx);
    }
}

void FrostManager::integrateChunk(std::size_t begin,
                                  std::size_t end,
                                  float dt,
                                  std::vector<std::uint32_t>& pendingTriggers) {
    for (std::size_t idx = begin; idx < end; ++idx) {
        const std::uint32_t effSlot = pool_.effectSlot[idx];
        const ActiveEffect& eff = effects_[effSlot];
        if (!eff.alive || eff.paused) continue;

        const float effDt = dt * eff.speed;
        const std::uint32_t nIdx = pool_.nodeIndex[idx];
        const EffectNodeDesc& node = eff.asset.nodes[nIdx];

        const float nextAge = pool_.age[idx] + effDt;
        pool_.age[idx] = nextAge;
        const float normLife = nextAge * pool_.invLifetime[idx];
        if (normLife >= 1.0f) {
            if (node.triggers.spawnOnDeathNode >= 0) {
                pendingTriggers.push_back(static_cast<std::uint32_t>(idx));
            }
            continue;
        }

        // Record previous pos for VelocityStretched billboards & raycast collision
        const Vec3 oldPos{pool_.posX[idx], pool_.posY[idx], pool_.posZ[idx]};
        pool_.prevX[idx] = oldPos.x;
        pool_.prevY[idx] = oldPos.y;
        pool_.prevZ[idx] = oldPos.z;

        Vec3 vel{pool_.velX[idx], pool_.velY[idx], pool_.velZ[idx]};
        const Vec3 acc{pool_.accX[idx], pool_.accY[idx], pool_.accZ[idx]};
        vel += acc * effDt;

        // Apply Effekseer-style ForceFields
        for (const auto& ff : node.forceFields) {
            const float dist = (oldPos - eff.position).length();
            if (dist < ff.minDistance || dist > ff.maxDistance) continue;

            switch (ff.kind) {
            case ForceFieldKind::Gravity:
                vel += ff.vector * (ff.power * effDt);
                break;
            case ForceFieldKind::Wind:
                vel += ff.vector * (ff.power * effDt);
                break;
            case ForceFieldKind::Drag: {
                const float damp = std::exp(-std::max(0.0f, ff.dragStrength) * effDt);
                vel *= damp;
                break;
            }
            case ForceFieldKind::Vortex: {
                const Vec3 axis = ff.vector.normalized({0.0f, 1.0f, 0.0f});
                const Vec3 rel = oldPos - eff.position;
                const Vec3 tang = Vec3::cross(axis, rel).normalized({1.0f, 0.0f, 0.0f});
                vel += tang * (ff.power * effDt);
                break;
            }
            case ForceFieldKind::Turbulence: {
                const Vec3 c = eff.nodeNoise[nIdx].sample(oldPos);
                vel += c * (ff.power * effDt);
                break;
            }
            case ForceFieldKind::Attractor: {
                const Vec3 toCenter = eff.position - oldPos;
                const float d = toCenter.length();
                if (d > 0.05f) {
                    vel += (toCenter / d) * (ff.power * effDt);
                }
                break;
            }
            case ForceFieldKind::None:
                break;
            }
        }

        Vec3 newPos = oldPos + vel * effDt;

        // Ground & optional External Raycast Collision (e.g. TacticalArena walls/crates)
        if (node.collision.enabled) {
            bool hit = false;
            Vec3 hitPos = newPos;
            Vec3 hitNorm{0.0f, 1.0f, 0.0f};

            if (node.collision.useExternalRaycast && externalCollision_) {
                hit = externalCollision_(oldPos, newPos, hitPos, hitNorm);
            }
            if (!hit && newPos.y <= node.collision.groundHeight && vel.y < 0.0f) {
                hit = true;
                hitPos = {newPos.x, node.collision.groundHeight + 0.005f, newPos.z};
                hitNorm = {0.0f, 1.0f, 0.0f};
            }
            if (hit) {
                newPos = hitPos + hitNorm * 0.01f;
                const float vn = Vec3::dot(vel, hitNorm);
                if (vn < 0.0f) {
                    const Vec3 vNorm = hitNorm * vn;
                    const Vec3 vTang = vel - vNorm;
                    vel = vTang * (1.0f - node.collision.friction) - vNorm * node.collision.bounce;
                }
                ++pool_.bounceCount[idx];
                if (node.collision.lifetimeReductionPerBounce > 0.0f) {
                    const float lifeTot = 1.0f / pool_.invLifetime[idx];
                    pool_.age[idx] += lifeTot * node.collision.lifetimeReductionPerBounce;
                }
            }
        }

        pool_.posX[idx] = newPos.x; pool_.posY[idx] = newPos.y; pool_.posZ[idx] = newPos.z;
        pool_.velX[idx] = vel.x;    pool_.velY[idx] = vel.y;    pool_.velZ[idx] = vel.z;

        pool_.rotX[idx] += pool_.angVelX[idx] * effDt;
        pool_.rotY[idx] += pool_.angVelY[idx] * effDt;
        pool_.rotZ[idx] += pool_.angVelZ[idx] * effDt;

        // Evaluate Easing / F-Curve Scale & Color Gradient
        float easeT = normLife;
        if (node.motionModel == MotionModel::FCurve) {
            const float fc = node.scaleCurve.evaluate(normLife);
            pool_.scaleX[idx] = node.scaleStart.x * fc * eff.scale;
            pool_.scaleY[idx] = node.scaleStart.y * fc * eff.scale;
            pool_.scaleZ[idx] = node.scaleStart.z * fc * eff.scale;
        } else {
            easeT = evaluateEasing(node.scaleEasing, normLife);
            const Vec3 sc = Vec3::lerp(node.scaleStart, node.scaleEnd, easeT) * eff.scale;
            pool_.scaleX[idx] = sc.x;
            pool_.scaleY[idx] = sc.y;
            pool_.scaleZ[idx] = sc.z;
        }

        const Color c = node.colorGradient.evaluate(normLife);
        pool_.colR[idx] = c.r * eff.tint.r * node.emissiveGain;
        pool_.colG[idx] = c.g * eff.tint.g * node.emissiveGain;
        pool_.colB[idx] = c.b * eff.tint.b * node.emissiveGain;
        pool_.colA[idx] = c.a * eff.tint.a;
    }
}

void FrostManager::compactDeadParticles() noexcept {
    std::uint32_t i = 0u;
    while (i < pool_.count) {
        const bool dead = (pool_.age[i] * pool_.invLifetime[i]) >= 1.0f;
        if (!dead) {
            ++i;
            continue;
        }

        // Unlink dead particle i from ribbon chain cleanly
        const std::int32_t prevI = pool_.prevRibbonSlot[i];
        const std::int32_t nextI = pool_.nextRibbonSlot[i];
        if (prevI >= 0) pool_.nextRibbonSlot[static_cast<std::uint32_t>(prevI)] = nextI;
        if (nextI >= 0) pool_.prevRibbonSlot[static_cast<std::uint32_t>(nextI)] = prevI;
        {
            ActiveEffect& effI = effects_[pool_.effectSlot[i]];
            if (pool_.nodeIndex[i] < effI.nodeStates.size() &&
                effI.nodeStates[pool_.nodeIndex[i]].lastRibbonSlot == static_cast<std::int32_t>(i)) {
                effI.nodeStates[pool_.nodeIndex[i]].lastRibbonSlot = prevI;
            }
        }

        const std::uint32_t last = pool_.count - 1u;
        if (i != last) {
            pool_.posX[i] = pool_.posX[last]; pool_.posY[i] = pool_.posY[last]; pool_.posZ[i] = pool_.posZ[last];
            pool_.prevX[i] = pool_.prevX[last]; pool_.prevY[i] = pool_.prevY[last]; pool_.prevZ[i] = pool_.prevZ[last];
            pool_.velX[i] = pool_.velX[last]; pool_.velY[i] = pool_.velY[last]; pool_.velZ[i] = pool_.velZ[last];
            pool_.accX[i] = pool_.accX[last]; pool_.accY[i] = pool_.accY[last]; pool_.accZ[i] = pool_.accZ[last];
            pool_.rotX[i] = pool_.rotX[last]; pool_.rotY[i] = pool_.rotY[last]; pool_.rotZ[i] = pool_.rotZ[last];
            pool_.angVelX[i] = pool_.angVelX[last]; pool_.angVelY[i] = pool_.angVelY[last]; pool_.angVelZ[i] = pool_.angVelZ[last];
            pool_.scaleX[i] = pool_.scaleX[last]; pool_.scaleY[i] = pool_.scaleY[last]; pool_.scaleZ[i] = pool_.scaleZ[last];
            pool_.age[i] = pool_.age[last];
            pool_.invLifetime[i] = pool_.invLifetime[last];
            pool_.colR[i] = pool_.colR[last]; pool_.colG[i] = pool_.colG[last]; pool_.colB[i] = pool_.colB[last]; pool_.colA[i] = pool_.colA[last];
            pool_.effectSlot[i] = pool_.effectSlot[last];
            pool_.nodeIndex[i] = pool_.nodeIndex[last];
            pool_.prevRibbonSlot[i] = pool_.prevRibbonSlot[last];
            pool_.nextRibbonSlot[i] = pool_.nextRibbonSlot[last];
            pool_.rngSeed[i] = pool_.rngSeed[last];
            pool_.bounceCount[i] = pool_.bounceCount[last];

            // Patch ribbon neighbors pointing to moved `last` -> `i`
            if (pool_.prevRibbonSlot[i] >= 0) {
                pool_.nextRibbonSlot[static_cast<std::uint32_t>(pool_.prevRibbonSlot[i])] = static_cast<std::int32_t>(i);
            }
            if (pool_.nextRibbonSlot[i] >= 0) {
                pool_.prevRibbonSlot[static_cast<std::uint32_t>(pool_.nextRibbonSlot[i])] = static_cast<std::int32_t>(i);
            }
            ActiveEffect& effL = effects_[pool_.effectSlot[i]];
            if (pool_.nodeIndex[i] < effL.nodeStates.size() &&
                effL.nodeStates[pool_.nodeIndex[i]].lastRibbonSlot == static_cast<std::int32_t>(last)) {
                effL.nodeStates[pool_.nodeIndex[i]].lastRibbonSlot = static_cast<std::int32_t>(i);
            }
        }
        --pool_.count;
    }
}

void FrostManager::update(float dtSeconds, Vec3 cameraPos) {
    Clock clk;
    const float dt = std::clamp(dtSeconds, 0.0f, 0.1f);
    if (dt <= 0.0f) return;

    // 1. Spawn pass per active effect node + LOD classification
    std::uint32_t activeEff = 0u;
    std::vector<std::uint32_t> aliveParticlesPerEff(effects_.size(), 0u);
    for (std::uint32_t i = 0; i < pool_.count; ++i) {
        ++aliveParticlesPerEff[pool_.effectSlot[i]];
    }

    for (std::uint32_t eSlot = 0; eSlot < static_cast<std::uint32_t>(effects_.size()); ++eSlot) {
        ActiveEffect& eff = effects_[eSlot];
        if (!eff.alive) continue;
        ++activeEff;
        if (eff.paused) continue;

        const float distCam = Vec3::distance(eff.position, cameraPos);
        eff.totalAge += dt * eff.speed;

        bool anyNodeStillEmitting = false;
        for (std::size_t ni = 0; ni < eff.asset.nodes.size(); ++ni) {
            const EffectNodeDesc& node = eff.asset.nodes[ni];
            NodeEmitRuntime& rt = eff.nodeStates[ni];

            if ((node.lod.matchingMask & lodMask_) == 0u || distCam > node.lod.cullDistance) {
                continue;
            }
            const bool isTriggeredOnlyChild = false;
            (void)isTriggeredOnlyChild;

            const float effDt = dt * eff.speed;
            rt.nodeAge += effDt;
            if (rt.nodeAge < node.emitterDelaySec) {
                anyNodeStillEmitting = true;
                continue;
            }

            const float activeElapsed = rt.nodeAge - node.emitterDelaySec;
            const bool pastDuration = (node.emitterDurationSec > 0.0f) && (activeElapsed > node.emitterDurationSec);
            if (!eff.rootStopped && (!pastDuration || node.looping)) {
                anyNodeStillEmitting = true;

                if (!rt.burstFired && node.burstCount > 0u) {
                    rt.burstFired = true;
                    const std::uint32_t bCount = (distCam > node.lod.halfRateDistance)
                        ? std::max(1u, node.burstCount / 2u) : node.burstCount;
                    for (std::uint32_t b = 0; b < bCount; ++b) {
                        spawnParticle(eSlot, static_cast<std::uint32_t>(ni), node, eff.position);
                    }
                }
                if (node.spawnRate > 0.0f) {
                    const float rateScale = (distCam > node.lod.halfRateDistance) ? 0.5f : 1.0f;
                    rt.emitAccum += node.spawnRate * rateScale * effDt;
                    while (rt.emitAccum >= 1.0f) {
                        rt.emitAccum -= 1.0f;
                        spawnParticle(eSlot, static_cast<std::uint32_t>(ni), node, eff.position);
                    }
                }
            }
        }

        if (!anyNodeStillEmitting && aliveParticlesPerEff[eSlot] == 0u && eff.totalAge > 0.05f) {
            eff.alive = false;
            ++eff.generation;
            if (eff.generation == 0u) eff.generation = 1u;
            freeEffectSlots_.push_back(eSlot);
            --activeEff;
        }
    }

    // 2. Contiguous SoA particle physics integration
    pendingDeathSlots_.clear();
    integrateChunk(0u, pool_.count, dt, pendingDeathSlots_);

    // 3. Fire sub-emitter triggers (OnDeath) before compacting
    for (std::uint32_t pSlot : pendingDeathSlots_) {
        const std::uint32_t eSlot = pool_.effectSlot[pSlot];
        const ActiveEffect& eff = effects_[eSlot];
        if (!eff.alive) continue;
        const EffectNodeDesc& srcNode = eff.asset.nodes[pool_.nodeIndex[pSlot]];
        const std::int32_t childIdx = srcNode.triggers.spawnOnDeathNode;
        if (childIdx >= 0 && static_cast<std::size_t>(childIdx) < eff.asset.nodes.size()) {
            const Vec3 deadPos{pool_.posX[pSlot], pool_.posY[pSlot], pool_.posZ[pSlot]};
            const EffectNodeDesc& childNode = eff.asset.nodes[static_cast<std::size_t>(childIdx)];
            for (std::uint16_t k = 0; k < srcNode.triggers.burstCount; ++k) {
                spawnParticle(eSlot, static_cast<std::uint32_t>(childIdx), childNode, deadPos);
            }
        }
    }

    // 4. O(1) swap-remove compaction
    compactDeadParticles();

    stats_.activeEffects = activeEff;
    stats_.activeParticles = pool_.count;
    stats_.peakParticles = std::max(stats_.peakParticles, pool_.count);
    stats_.updateMs = clk.elapsedSeconds() * 1000.0;
}

void FrostManager::updateParallel(float dtSeconds, Jobs::JobSystem& jobs, Vec3 cameraPos) {
    if (!jobs.isInitialized() || pool_.count < 1024u) {
        update(dtSeconds, cameraPos);
        return;
    }

    Clock clk;
    const float dt = std::clamp(dtSeconds, 0.0f, 0.1f);
    if (dt <= 0.0f) return;

    // Step 1: Emission + retirement (fast, main-thread deterministic)
    std::uint32_t activeEff = 0u;
    std::vector<std::uint32_t> aliveParticlesPerEff(effects_.size(), 0u);
    for (std::uint32_t i = 0; i < pool_.count; ++i) {
        ++aliveParticlesPerEff[pool_.effectSlot[i]];
    }
    for (std::uint32_t eSlot = 0; eSlot < static_cast<std::uint32_t>(effects_.size()); ++eSlot) {
        ActiveEffect& eff = effects_[eSlot];
        if (!eff.alive) continue;
        ++activeEff;
        if (eff.paused) continue;

        const float distCam = Vec3::distance(eff.position, cameraPos);
        eff.totalAge += dt * eff.speed;

        bool anyNodeStillEmitting = false;
        for (std::size_t ni = 0; ni < eff.asset.nodes.size(); ++ni) {
            const EffectNodeDesc& node = eff.asset.nodes[ni];
            NodeEmitRuntime& rt = eff.nodeStates[ni];
            if ((node.lod.matchingMask & lodMask_) == 0u || distCam > node.lod.cullDistance) continue;

            const float effDt = dt * eff.speed;
            rt.nodeAge += effDt;
            if (rt.nodeAge < node.emitterDelaySec) {
                anyNodeStillEmitting = true;
                continue;
            }
            const float activeElapsed = rt.nodeAge - node.emitterDelaySec;
            const bool pastDuration = (node.emitterDurationSec > 0.0f) && (activeElapsed > node.emitterDurationSec);
            if (!eff.rootStopped && (!pastDuration || node.looping)) {
                anyNodeStillEmitting = true;
                if (!rt.burstFired && node.burstCount > 0u) {
                    rt.burstFired = true;
                    for (std::uint32_t b = 0; b < node.burstCount; ++b) {
                        spawnParticle(eSlot, static_cast<std::uint32_t>(ni), node, eff.position);
                    }
                }
                if (node.spawnRate > 0.0f) {
                    rt.emitAccum += node.spawnRate * effDt;
                    while (rt.emitAccum >= 1.0f) {
                        rt.emitAccum -= 1.0f;
                        spawnParticle(eSlot, static_cast<std::uint32_t>(ni), node, eff.position);
                    }
                }
            }
        }
        if (!anyNodeStillEmitting && aliveParticlesPerEff[eSlot] == 0u && eff.totalAge > 0.05f) {
            eff.alive = false;
            ++eff.generation;
            if (eff.generation == 0u) eff.generation = 1u;
            freeEffectSlots_.push_back(eSlot);
            --activeEff;
        }
    }

    // Step 2: Parallel SoA integration across worker threads (grainSize = 1024)
    constexpr std::size_t kGrain = 1024u;
    const std::size_t totalP = pool_.count;
    const std::size_t numBuckets = (totalP + kGrain - 1u) / kGrain;
    std::vector<std::vector<std::uint32_t>> bucketTriggers(numBuckets);

    jobs.parallelFor(totalP, kGrain, [&](std::size_t begin, std::size_t end) {
        const std::size_t bIdx = begin / kGrain;
        integrateChunk(begin, end, dt, bucketTriggers[bIdx < numBuckets ? bIdx : 0u]);
    });

    for (const auto& bucket : bucketTriggers) {
        for (std::uint32_t pSlot : bucket) {
            const std::uint32_t eSlot = pool_.effectSlot[pSlot];
            const ActiveEffect& eff = effects_[eSlot];
            if (!eff.alive) continue;
            const EffectNodeDesc& srcNode = eff.asset.nodes[pool_.nodeIndex[pSlot]];
            const std::int32_t childIdx = srcNode.triggers.spawnOnDeathNode;
            if (childIdx >= 0 && static_cast<std::size_t>(childIdx) < eff.asset.nodes.size()) {
                const Vec3 deadPos{pool_.posX[pSlot], pool_.posY[pSlot], pool_.posZ[pSlot]};
                const EffectNodeDesc& childNode = eff.asset.nodes[static_cast<std::size_t>(childIdx)];
                for (std::uint16_t k = 0; k < srcNode.triggers.burstCount; ++k) {
                    spawnParticle(eSlot, static_cast<std::uint32_t>(childIdx), childNode, deadPos);
                }
            }
        }
    }

    compactDeadParticles();
    stats_.activeEffects = activeEff;
    stats_.activeParticles = pool_.count;
    stats_.peakParticles = std::max(stats_.peakParticles, pool_.count);
    stats_.updateMs = clk.elapsedSeconds() * 1000.0;
}

void FrostManager::emitQuad(std::vector<FrostVertex>& vBuf,
                            std::vector<std::uint32_t>& iBuf,
                            Vec3 c0, Vec3 c1, Vec3 c2, Vec3 c3,
                            Vec2 uv0, Vec2 uv1,
                            const float col[4]) const {
    if (vBuf.size() + 4u > FrostRenderer::kMaxBatchVertices) return;
    const auto base = static_cast<std::uint32_t>(vBuf.size());
    vBuf.push_back({{c0.x, c0.y, c0.z}, {uv0.x, uv0.y}, {col[0], col[1], col[2], col[3]}});
    vBuf.push_back({{c1.x, c1.y, c1.z}, {uv1.x, uv0.y}, {col[0], col[1], col[2], col[3]}});
    vBuf.push_back({{c2.x, c2.y, c2.z}, {uv1.x, uv1.y}, {col[0], col[1], col[2], col[3]}});
    vBuf.push_back({{c3.x, c3.y, c3.z}, {uv0.x, uv1.y}, {col[0], col[1], col[2], col[3]}});
    iBuf.push_back(base + 0u); iBuf.push_back(base + 1u); iBuf.push_back(base + 2u);
    iBuf.push_back(base + 2u); iBuf.push_back(base + 3u); iBuf.push_back(base + 0u);
}

void FrostManager::buildBatches(const Camera3D& camera, Renderer3D* meshRenderer) {
    Clock clk;
    alphaVerts_.clear();
    alphaIndices_.clear();
    addVerts_.clear();
    addIndices_.clear();

    const Frustum3D frustum = camera.frustum();
    const Vec3 camPos = camera.position;
    const Vec3 camFwd = camera.forward();
    const Vec3 camRight = camera.right();
    const Vec3 camUp = camera.up();

    // Per-effect frustum culling pass
    std::vector<std::uint8_t> effVisible(effects_.size(), 0u);
    std::uint32_t culledEff = 0u;
    for (std::uint32_t s = 0; s < static_cast<std::uint32_t>(effects_.size()); ++s) {
        const ActiveEffect& eff = effects_[s];
        if (!eff.alive) continue;
        const float r = std::max(1.5f, eff.asset.defaultBoundingRadius * eff.scale);
        if (frustum.intersectsAabb({eff.position - Vec3{r, r, r}, eff.position + Vec3{r, r, r}})) {
            effVisible[s] = 1u;
        } else {
            ++culledEff;
        }
    }
    stats_.culledEffects = culledEff;

    std::uint32_t culledP = 0u;

    for (std::uint32_t i = 0; i < pool_.count; ++i) {
        const std::uint32_t eSlot = pool_.effectSlot[i];
        if (!effVisible[eSlot]) {
            ++culledP;
            continue;
        }
        const ActiveEffect& eff = effects_[eSlot];
        const EffectNodeDesc& node = eff.asset.nodes[pool_.nodeIndex[i]];

        const float age = pool_.age[i];
        const float normLife = std::clamp(age * pool_.invLifetime[i], 0.0f, 1.0f);
        if (Vec3::distance(eff.position, camPos) > node.lod.cullDistance) {
            ++culledP;
            continue;
        }

        const Vec3 p{pool_.posX[i], pool_.posY[i], pool_.posZ[i]};
        const Vec3 v{pool_.velX[i], pool_.velY[i], pool_.velZ[i]};
        const Vec3 sc{pool_.scaleX[i], pool_.scaleY[i], pool_.scaleZ[i]};
        const float col[4] = {pool_.colR[i], pool_.colG[i], pool_.colB[i], pool_.colA[i]};

        std::vector<FrostVertex>& vBuf = (node.blendMode == RHI::BlendMode::Additive) ? addVerts_ : alphaVerts_;
        std::vector<std::uint32_t>& iBuf = (node.blendMode == RHI::BlendMode::Additive) ? addIndices_ : alphaIndices_;

        if (node.kind == EffectNodeKind::Sprite) {
            Vec2 uv0{0.0f, 0.0f}, uv1{1.0f, 1.0f};
            if (node.uvAnim.flipbook && node.uvAnim.cols > 0u && node.uvAnim.rows > 0u) {
                const std::uint32_t totalFrames = static_cast<std::uint32_t>(node.uvAnim.cols) * node.uvAnim.rows;
                const std::uint32_t frame = (node.uvAnim.fps > 0.0f)
                    ? (static_cast<std::uint32_t>(age * node.uvAnim.fps) % totalFrames)
                    : std::min(totalFrames - 1u, static_cast<std::uint32_t>(normLife * static_cast<float>(totalFrames)));
                const float fw = 1.0f / static_cast<float>(node.uvAnim.cols);
                const float fh = 1.0f / static_cast<float>(node.uvAnim.rows);
                uv0 = {static_cast<float>(frame % node.uvAnim.cols) * fw, static_cast<float>(frame / node.uvAnim.cols) * fh};
                uv1 = {uv0.x + fw, uv0.y + fh};
            }
            uv0 += node.uvAnim.scrollPerSec * age;
            uv1 += node.uvAnim.scrollPerSec * age;

            Vec3 rx = camRight * sc.x;
            Vec3 uy = camUp * sc.y;

            if (node.billboard == BillboardMode::VelocityStretched && v.lengthSq() > 1e-4f) {
                const Vec3 vDir = v.normalized();
                const Vec3 side = Vec3::cross(camFwd, vDir).normalized(camRight);
                const float halfW = sc.x;
                const float halfLen = std::max(sc.y, v.length() * node.stretchLengthFactor);
                rx = side * halfW;
                uy = vDir * halfLen;
            } else if (node.billboard == BillboardMode::WorldAlignedFlatXZ) {
                rx = Vec3{sc.x, 0.0f, 0.0f};
                uy = Vec3{0.0f, 0.0f, sc.y};
            } else if (node.billboard == BillboardMode::FixedAxisY) {
                const Vec3 horizRight = Vec3::cross({0.0f, 1.0f, 0.0f}, camPos - p).normalized(camRight);
                rx = horizRight * sc.x;
                uy = Vec3{0.0f, sc.y, 0.0f};
            } else if (std::abs(pool_.rotZ[i]) > 1e-4f) {
                const float cr = std::cos(pool_.rotZ[i]);
                const float sr = std::sin(pool_.rotZ[i]);
                const Vec3 rr = (camRight * cr + camUp * sr) * sc.x;
                const Vec3 ru = (camUp * cr - camRight * sr) * sc.y;
                rx = rr;
                uy = ru;
            }

            emitQuad(vBuf, iBuf, p - rx - uy, p + rx - uy, p + rx + uy, p - rx + uy, uv0, uv1, col);
        } else if (node.kind == EffectNodeKind::Ring) {
            const float easeT = evaluateEasing(node.ring.easing, normLife);
            const float rIn  = Matrix::Math::lerp(node.ring.innerRadiusStart, node.ring.innerRadiusEnd, easeT) * eff.scale;
            const float rOut = Matrix::Math::lerp(node.ring.outerRadiusStart, node.ring.outerRadiusEnd, easeT) * eff.scale;
            const std::uint16_t segs = std::clamp<std::uint16_t>(node.ring.segments, 6u, 64u);
            if (vBuf.size() + static_cast<std::size_t>(segs + 1u) * 2u <= FrostRenderer::kMaxBatchVertices) {
                const float sweep = std::clamp(node.ring.viewingAngleDeg, 10.0f, 360.0f) * kDegToRad;
                const auto base = static_cast<std::uint32_t>(vBuf.size());
                const Quat effRot = Quat::fromEulerRadians(eff.eulerRadians);

                for (std::uint16_t s = 0; s <= segs; ++s) {
                    const float frac = static_cast<float>(s) / static_cast<float>(segs);
                    const float ang = frac * sweep;
                    const Vec3 radial = effRot.rotate({std::cos(ang), 0.0f, std::sin(ang)});
                    const Vec3 pIn  = p + radial * rIn;
                    const Vec3 pOut = p + radial * rOut;
                    vBuf.push_back({{pIn.x, pIn.y, pIn.z}, {frac, 0.5f}, {col[0], col[1], col[2], col[3]}});
                    vBuf.push_back({{pOut.x, pOut.y, pOut.z}, {frac, 0.5f}, {col[0], col[1], col[2], col[3]}});
                }
                for (std::uint16_t s = 0; s < segs; ++s) {
                    const std::uint32_t v0 = base + static_cast<std::uint32_t>(s) * 2u;
                    iBuf.push_back(v0 + 0u); iBuf.push_back(v0 + 1u); iBuf.push_back(v0 + 3u);
                    iBuf.push_back(v0 + 0u); iBuf.push_back(v0 + 3u); iBuf.push_back(v0 + 2u);
                }
            }
        } else if (node.kind == EffectNodeKind::Ribbon || node.kind == EffectNodeKind::Track) {
            const std::int32_t prevSlot = pool_.prevRibbonSlot[i];
            if (prevSlot >= 0 && static_cast<std::uint32_t>(prevSlot) < pool_.count) {
                const std::uint32_t ps = static_cast<std::uint32_t>(prevSlot);
                const Vec3 pPrev{pool_.posX[ps], pool_.posY[ps], pool_.posZ[ps]};
                const Vec3 segDir = (p - pPrev).normalized(camFwd);
                const Vec3 side = Vec3::cross(camPos - p, segDir).normalized(camRight);
                const float hwCur = node.ribbonWidth * 0.5f * sc.x;
                const float hwPrev = node.ribbonWidth * 0.5f * pool_.scaleX[ps];
                emitQuad(vBuf, iBuf,
                         pPrev - side * hwPrev, pPrev + side * hwPrev,
                         p + side * hwCur, p - side * hwCur,
                         {0.25f, 0.5f}, {0.75f, 0.5f}, col);
            }
        } else if (node.kind == EffectNodeKind::Model && meshRenderer != nullptr) {
            MeshDrawDesc md;
            md.mesh = (node.modelMesh.indexCount > 0u) ? node.modelMesh : meshRenderer->cubeMesh();
            md.model = Math3D::translation(p) *
                       Math3D::fromQuat(Quat::fromEulerRadians({pool_.rotX[i], pool_.rotY[i], pool_.rotZ[i]})) *
                       Math3D::scale(sc);
            md.castShadows = false;
            md.material.albedoColor = {std::min(1.0f, col[0]), std::min(1.0f, col[1]), std::min(1.0f, col[2]), col[3]};
            md.material.emissiveColor = md.material.albedoColor;
            md.material.emissiveIntensity = node.emissiveGain;
            meshRenderer->submitMesh(md);
        }
    }

    stats_.culledParticles = culledP;
    stats_.renderBuildMs = clk.elapsedSeconds() * 1000.0;
}

Result<void> FrostManager::render(FrostRenderer& renderer,
                                  const Camera3D& camera,
                                  const RHI::RenderPassDesc& passDesc,
                                  Renderer3D* meshRenderer) {
    buildBatches(camera, meshRenderer);
    auto res = renderer.renderBatches(camera, alphaVerts_, alphaIndices_, addVerts_, addIndices_, passDesc);
    stats_.drawCalls = renderer.lastDrawCalls();
    stats_.verticesSubmitted = renderer.lastVerticesSubmitted();
    return res;
}

} // namespace Matrix::FrostCrest
