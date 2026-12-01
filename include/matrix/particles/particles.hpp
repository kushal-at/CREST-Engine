#pragma once

#include "matrix/renderer2d/math2d.hpp"
#include "matrix/renderer2d/renderer2d.hpp"

#include <cstdint>
#include <functional>
#include <vector>

namespace Matrix::Particles {

enum class EmissionShape : std::uint8_t {
    Point = 0,
    Circle = 1,
    Box = 2,
    Cone = 3
};

struct ParticleEmitterConfig {
    Vec2 position{0.0f, 0.0f};
    EmissionShape shape = EmissionShape::Cone;
    float shapeRadius = 12.0f;
    Vec2 boxHalfExtents{16.0f, 16.0f};
    float coneAngleRadians = 0.6f;
    float directionRadians = -1.570796f; // Upwards

    float emissionRate = 40.0f; // Particles per second
    float minSpeed = 60.0f;
    float maxSpeed = 140.0f;
    float minLife = 0.4f;
    float maxLife = 1.2f;
    float startSize = 10.0f;
    float endSize = 2.0f;
    float angularVelocity = 1.5f;
    Vec2 gravity{0.0f, 200.0f};
    Color startColor = Color::amber();
    Color endColor{1.0f, 0.2f, 0.1f, 0.0f};
    std::uint32_t maxParticles = 2048;
    std::int16_t layer = 2;
};

struct Particle {
    Vec2 position;
    Vec2 velocity;
    float rotation = 0.0f;
    float angularVel = 0.0f;
    float age = 0.0f;
    float lifetime = 1.0f;
    float startSize = 8.0f;
    float endSize = 2.0f;
    Color startColor = Color::white();
    Color endColor = Color::white();
    bool alive = false;
};

/// Pooled CPU particle emitter with emission shapes, gravity, color/size curves,
/// sub-emitter death hooks, and batched Renderer2D submission.
class ParticleEmitter {
public:
    explicit ParticleEmitter(ParticleEmitterConfig config = {});

    void setConfig(const ParticleEmitterConfig& config);
    [[nodiscard]] const ParticleEmitterConfig& config() const noexcept { return config_; }

    void burst(std::uint32_t count);
    void update(float dt, const std::function<void(Vec2 deathPos)>& onDeath = nullptr);
    void render(Renderer2D& renderer, Texture2D spriteTex = {}) const;

    [[nodiscard]] std::uint32_t activeCount() const noexcept { return activeCount_; }
    void clear() noexcept;

private:
    float nextRand01() noexcept;
    void spawnOne();

    ParticleEmitterConfig config_;
    std::vector<Particle> pool_;
    std::uint32_t activeCount_ = 0;
    float emitAccumulator_ = 0.0f;
    std::uint64_t rngState_ = 0x9e3779b97f4a7c15ULL;
};

} // namespace Matrix::Particles
