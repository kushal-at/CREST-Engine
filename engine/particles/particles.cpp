#include "matrix/particles/particles.hpp"

#include <algorithm>
#include <cmath>

namespace Matrix::Particles {

ParticleEmitter::ParticleEmitter(ParticleEmitterConfig config) : config_(config) {
    pool_.resize(std::max<std::uint32_t>(16u, config_.maxParticles));
}

void ParticleEmitter::setConfig(const ParticleEmitterConfig& config) {
    config_ = config;
    if (pool_.size() != std::max<std::uint32_t>(16u, config_.maxParticles)) {
        pool_.resize(std::max<std::uint32_t>(16u, config_.maxParticles));
    }
}

float ParticleEmitter::nextRand01() noexcept {
    std::uint64_t x = rngState_;
    x ^= x >> 12u;
    x ^= x << 25u;
    x ^= x >> 27u;
    rngState_ = x;
    return static_cast<float>((x * 0x2545F4914F6CDD1DULL) >> 40u) / 16777216.0f;
}

void ParticleEmitter::spawnOne() {
    for (auto& p : pool_) {
        if (!p.alive) {
            p.alive = true;
            p.age = 0.0f;
            p.lifetime = config_.minLife + (config_.maxLife - config_.minLife) * nextRand01();
            p.lifetime = std::max(0.05f, p.lifetime);
            p.rotation = nextRand01() * 6.283185f;
            p.angularVel = config_.angularVelocity * (nextRand01() * 2.0f - 1.0f);
            p.startSize = config_.startSize;
            p.endSize = config_.endSize;
            p.startColor = config_.startColor;
            p.endColor = config_.endColor;

            Vec2 spawnPos = config_.position;
            float dir = config_.directionRadians;
            if (config_.shape == EmissionShape::Circle) {
                const float a = nextRand01() * 6.283185f;
                const float r = std::sqrt(nextRand01()) * config_.shapeRadius;
                spawnPos.x += std::cos(a) * r;
                spawnPos.y += std::sin(a) * r;
                dir = a;
            } else if (config_.shape == EmissionShape::Box) {
                spawnPos.x += (nextRand01() * 2.0f - 1.0f) * config_.boxHalfExtents.x;
                spawnPos.y += (nextRand01() * 2.0f - 1.0f) * config_.boxHalfExtents.y;
            } else if (config_.shape == EmissionShape::Cone) {
                dir += (nextRand01() - 0.5f) * config_.coneAngleRadians;
            }
            p.position = spawnPos;
            const float speed = config_.minSpeed + (config_.maxSpeed - config_.minSpeed) * nextRand01();
            p.velocity = {std::cos(dir) * speed, std::sin(dir) * speed};
            ++activeCount_;
            return;
        }
    }
}

void ParticleEmitter::burst(std::uint32_t count) {
    for (std::uint32_t i = 0; i < count; ++i) {
        spawnOne();
    }
}

void ParticleEmitter::update(float dt, const std::function<void(Vec2 deathPos)>& onDeath) {
    if (dt <= 0.0f) {
        return;
    }
    emitAccumulator_ += config_.emissionRate * dt;
    while (emitAccumulator_ >= 1.0f) {
        emitAccumulator_ -= 1.0f;
        spawnOne();
    }

    std::uint32_t live = 0;
    for (auto& p : pool_) {
        if (!p.alive) {
            continue;
        }
        p.age += dt;
        if (p.age >= p.lifetime) {
            p.alive = false;
            if (onDeath) {
                onDeath(p.position);
            }
            continue;
        }
        p.velocity.x += config_.gravity.x * dt;
        p.velocity.y += config_.gravity.y * dt;
        p.position.x += p.velocity.x * dt;
        p.position.y += p.velocity.y * dt;
        p.rotation += p.angularVel * dt;
        ++live;
    }
    activeCount_ = live;
}

void ParticleEmitter::render(Renderer2D& renderer, Texture2D spriteTex) const {
    const Texture2D tex = spriteTex.isValid() ? spriteTex : renderer.whiteTexture();
    for (const auto& p : pool_) {
        if (!p.alive) {
            continue;
        }
        const float t = std::clamp(p.age / p.lifetime, 0.0f, 1.0f);
        const float sz = p.startSize + (p.endSize - p.startSize) * t;
        Color c;
        c.r = p.startColor.r + (p.endColor.r - p.startColor.r) * t;
        c.g = p.startColor.g + (p.endColor.g - p.startColor.g) * t;
        c.b = p.startColor.b + (p.endColor.b - p.startColor.b) * t;
        c.a = p.startColor.a + (p.endColor.a - p.startColor.a) * t;

        SpriteDesc s;
        s.texture = tex;
        s.position = p.position;
        s.size = {sz, sz};
        s.rotationRadians = p.rotation;
        s.color = c;
        s.layer = config_.layer;
        renderer.drawSprite(s);
    }
}

void ParticleEmitter::clear() noexcept {
    for (auto& p : pool_) {
        p.alive = false;
    }
    activeCount_ = 0;
    emitAccumulator_ = 0.0f;
}

} // namespace Matrix::Particles
