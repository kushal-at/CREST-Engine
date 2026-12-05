#include "arena.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace Neon {
namespace {

constexpr float pilotRadius = 0.52f;
constexpr float dashDuration = 0.18f;
constexpr float pulseRadius = 4.8f;

struct EnemySpec { float hp, speed, radius, damage; int xp; };
constexpr std::array enemySpecs{
    EnemySpec{20.0f, 3.6f, 0.48f, 9.0f, 1},
    EnemySpec{40.0f, 2.8f, 0.56f, 11.0f, 2},
    EnemySpec{250.0f, 1.8f, 0.90f, 22.0f, 4},
    EnemySpec{bossHealth, 2.1f, 1.55f, 27.0f, 8},
};
struct Wave { int enemies; float interval; };
constexpr std::array<Wave, waveCount> waves{{
    {16, 2.15f}, {22, 1.85f}, {28, 1.60f}, {34, 1.40f}, {12, 1.45f},
}};

const EnemySpec& spec(EnemyType type) { return enemySpecs[static_cast<std::size_t>(type)]; }

Vec2 rotate(Vec2 direction, float angle) {
    const float s = std::sin(angle);
    const float c = std::cos(angle);
    return {c * direction.x - s * direction.y, s * direction.x + c * direction.y};
}

bool overlaps(Vec2 a, Vec2 b, float radius) {
    return Vec2::distanceSq(a, b) < radius * radius;
}

void move(Vec2& position, Vec2 delta, float radius, const std::vector<Pillar>& pillars) {
    position += delta;
    for (const auto& pillar : pillars) {
        const float clearance = radius + pillar.radius;
        if (pillar.hp > 0.0f && overlaps(position, pillar.position, clearance)) {
            position = pillar.position + (position - pillar.position).normalized(delta.normalized() * -1.0f) * clearance;
        }
    }
    position.x = std::clamp(position.x, -arenaHalfSize.x + radius, arenaHalfSize.x - radius);
    position.y = std::clamp(position.y, -arenaHalfSize.y + radius, arenaHalfSize.y - radius);
}

// First contact along a shot step. A hit beyond this step has infinite distance.
float impactTime(Vec2 from, Vec2 delta, Vec2 center, float radius) {
    const Vec2 offset = from - center;
    const float c = offset.lengthSq() - radius * radius;
    if (c <= 0.0f) return 0.0f;
    const float a = delta.lengthSq();
    const float b = Vec2::dot(offset, delta);
    const float discriminant = b * b - a * c;
    if (a > 0.0f && b < 0.0f && discriminant >= 0.0f) {
        const float t = (-b - std::sqrt(discriminant)) / a;
        if (t <= 1.0f) return t;
    }
    return std::numeric_limits<float>::infinity();
}

} // namespace

float enemyRadius(EnemyType type) { return spec(type).radius; }

void Arena::start(const std::vector<Pillar>& layout, const std::array<Vec2, 4>& portals, int benchmarkCount) {
    *this = Arena{};
    pillars = layout;
    portals_ = portals;
    if (benchmarkCount > 0) {
        mode = Mode::Benchmark;
        for (int i = 0; i < benchmarkCount; ++i) {
            const auto type = (i % 3 == 0) ? EnemyType::Sentinel : EnemyType::Crawler;
            const float angle = static_cast<float>(i) * 2.399963f;
            const float radius = 3.0f + static_cast<float>(i % 14) * 0.48f;
            spawnEnemy(type, {std::cos(angle) * radius * 1.65f, std::sin(angle) * radius});
        }
        return;
    }
    mode = Mode::Playing;
    advanceWave();
}

void Arena::advanceWave() {
    ++wave;
    intermission_ = 0.0f;
    remaining_ = waves[static_cast<std::size_t>(wave - 1)].enemies;
    spawnTimer_ = 1.2f;
    if (wave == waveCount) {
        spawnEnemy(EnemyType::Warden, {0.0f, 8.0f});
        cues.push_back({{0.0f, 8.0f}, Effect::Boss});
    }
}

void Arena::spawnEnemy(EnemyType type, Vec2 position) {
    const float delay = std::uniform_real_distribution<float>{0.65f, 1.6f}(random_);
    enemies.push_back({position, (pilot.position - position).normalized(), type, spec(type).hp, delay});
}

void Arena::spawnWaveEnemy() {
    const auto portal = std::uniform_int_distribution<std::size_t>{0, portals_.size() - 1}(random_);
    EnemyType type = EnemyType::Crawler;
    if (wave >= 3 && remaining_ % 9 == 0) type = EnemyType::Juggernaut;
    else if (wave >= 2 && remaining_ % 3 == 0) type = EnemyType::Sentinel;
    spawnEnemy(type, portals_[portal]);
    rings.push_back({portals_[portal], 1.4f, 0.0f, 0.6f, Effect::Boss});
    --remaining_;
    spawnTimer_ = waves[static_cast<std::size_t>(wave - 1)].interval;
}

void Arena::step(const Controls& input, float dt) {
    if (mode != Mode::Playing && mode != Mode::Benchmark) return;
    elapsed += dt;
    if (remaining_ > 0 && (spawnTimer_ -= dt) <= 0.0f) spawnWaveEnemy();

    movePilot(input, dt);
    fireWeapon(input, dt);
    updateEnemies(dt);
    updateShots(dt);
    for (auto& spark : sparks) {
        spark.position += spark.velocity * dt;
        spark.velocity *= std::max(0.0f, 1.0f - 3.5f * dt);
        spark.life -= dt;
    }
    std::erase_if(sparks, [](const Spark& spark) { return spark.life <= 0.0f; });
    for (auto& ring : rings) ring.age += dt;
    std::erase_if(rings, [](const Ring& ring) { return ring.age >= ring.duration; });
    updateProgress(dt);
}

void Arena::movePilot(const Controls& input, float dt) {
    pilot.aim = input.aim.normalized(pilot.aim);
    pilot.dashCooldown = std::max(0.0f, pilot.dashCooldown - dt);
    pilot.specialCooldown = std::max(0.0f, pilot.specialCooldown - dt);
    pilot.damageFlash = std::max(0.0f, pilot.damageFlash - dt);
    pilot.shieldDelay = std::max(0.0f, pilot.shieldDelay - dt);
    if (pilot.shieldDelay == 0.0f) pilot.shield = std::min(pilot.maxShield, pilot.shield + 12.0f * dt);

    if (input.dash && pilot.dashCooldown == 0.0f) {
        pilot.dashDirection = input.move.normalized(pilot.aim);
        pilot.dashCooldown = pilot.dashRate;
        pilot.dashDuration = dashDuration;
        burst(pilot.position, Effect::Dash, 18);
    }
    const float dashStep = std::min(dt, pilot.dashDuration);
    const Vec2 delta = pilot.dashDirection * (dashStep * 5.0f / dashDuration) +
                       input.move.clampLength(1.0f) * ((dt - dashStep) * 6.0f);
    move(pilot.position, delta, pilotRadius, pillars);
    pilot.dashDuration -= dashStep;

    if (input.special && pilot.specialCooldown == 0.0f) {
        pilot.specialCooldown = 12.0f;
        rings.push_back({pilot.position, pulseRadius, 0.0f, 0.45f, Effect::Special});
        burst(pilot.position, Effect::Special, 28);
        for (auto& enemy : enemies) {
            if (overlaps(enemy.position, pilot.position, pulseRadius + spec(enemy.type).radius)) {
                enemy.hp -= 45.0f * pilot.damage;
                enemy.flash = 0.12f;
            }
        }
        std::erase_if(shots, [&](const Shot& shot) {
            return shot.hostile && overlaps(shot.position, pilot.position, pulseRadius);
        });
    }
}

void Arena::fireWeapon(const Controls& input, float dt) {
    if (input.weapon >= 0 && input.weapon < static_cast<int>(weapons.size()) && input.weapon != pilot.weapon) {
        pilot.weapon = input.weapon;
        pilot.reloadTime = 0.0f;
    }
    const auto index = static_cast<std::size_t>(pilot.weapon);
    const auto& weapon = weapons[index];
    auto& ammo = pilot.ammo[index];
    pilot.fireCooldown = std::max(0.0f, pilot.fireCooldown - dt);
    if (pilot.reloadTime > 0.0f) {
        pilot.reloadTime = std::max(0.0f, pilot.reloadTime - dt);
        if (pilot.reloadTime == 0.0f) ammo = weapon.capacity;
        return;
    }
    if ((input.reload || (input.fire && ammo == 0)) && ammo < weapon.capacity) {
        pilot.reloadTime = weapon.reloadTime;
        return;
    }
    if (!input.fire || pilot.fireCooldown > 0.0f) return;

    --ammo;
    pilot.fireCooldown = 1.0f / (weapon.fireRate * pilot.attackSpeed);
    const int pellets = weapon.pellets + pilot.extraProjectiles;
    const auto origin = pilot.position + pilot.aim * 0.7f;
    const float spread = (pilot.weapon == 0) ? 0.045f : 0.10f;
    const float damage = weapon.damage * pilot.damage;
    for (int i = 0; i < pellets; ++i) {
        const float angle = (static_cast<float>(i) - static_cast<float>(pellets - 1) * 0.5f) * spread;
        const bool critical = std::uniform_int_distribution<int>{1, 100}(random_) <= 5;
        shots.push_back({origin, rotate(pilot.aim, angle) * 30.0f, damage * (critical ? 2.0f : 1.0f),
                         (pilot.weapon == 0) ? 1.65f : 0.34f, false});
    }
    burst(origin, (pilot.weapon == 0) ? Effect::Pulse : Effect::Scatter, 3);
}

void Arena::updateEnemies(float dt) {
    for (auto& enemy : enemies) {
        if (enemy.hp <= 0.0f) continue;
        const auto& stats = spec(enemy.type);
        const Vec2 toPilot = pilot.position - enemy.position;
        const float distance = toPilot.length();
        enemy.facing = toPilot.normalized(enemy.facing);
        enemy.flash = std::max(0.0f, enemy.flash - dt);
        enemy.cooldown -= dt;
        Vec2 direction = enemy.facing;

        switch (enemy.type) {
        case EnemyType::Crawler:
            if (distance < stats.radius + pilotRadius + 0.14f && enemy.cooldown <= 0.0f) {
                hurt(stats.damage);
                enemy.cooldown = 0.8f;
            }
            break;
        case EnemyType::Sentinel:
            if (distance < 6.0f) direction *= -1.0f;
            else if (distance < 9.0f) direction = rotate(direction, 1.57f) * 0.6f;
            if (distance < 16.0f && enemy.cooldown <= 0.0f) {
                shots.push_back({enemy.position + enemy.facing * stats.radius, enemy.facing * 9.0f,
                                 stats.damage, 3.0f, true});
                enemy.cooldown = 1.8f;
            }
            break;
        case EnemyType::Juggernaut:
        case EnemyType::Warden: {
            const bool boss = enemy.type == EnemyType::Warden;
            const float slamRadius = boss ? 4.5f : 2.8f;
            if (enemy.windup > 0.0f) {
                direction = {};
                enemy.windup -= dt;
                if (enemy.windup <= 0.0f) {
                    if (distance < slamRadius) hurt(stats.damage);
                    burst(enemy.position, Effect::Boss, boss ? 32 : 14);
                    if (boss) {
                        const int count = (enemy.hp < bossHealth * 0.5f) ? 18 : 12;
                        for (int i = 0; i < count; ++i) {
                            const Vec2 ray = rotate(enemy.facing, static_cast<float>(i) * Matrix::Math::kTwoPi /
                                                                                              static_cast<float>(count));
                            shots.push_back({enemy.position + ray * stats.radius, ray * 8.0f, 13.0f, 3.2f, true});
                        }
                    }
                }
            } else if (enemy.cooldown <= 0.0f && (boss || distance < slamRadius - 0.3f)) {
                enemy.windup = boss ? 0.95f : 0.72f;
                enemy.cooldown = boss ? 3.4f : 2.8f;
                direction = {};
                rings.push_back({enemy.position, slamRadius, 0.0f, enemy.windup, Effect::Boss});
            }
            break;
        }
        }

        if (enemy.windup > 0.0f) continue;
        for (const auto& other : enemies) {
            const float clearance = stats.radius + spec(other.type).radius + 0.2f;
            if (&other != &enemy && overlaps(enemy.position, other.position, clearance)) {
                direction += (enemy.position - other.position).normalized(rotate(enemy.facing, 1.57f)) * 0.62f;
            }
        }
        for (const auto& pillar : pillars) {
            if (pillar.hp > 0.0f && overlaps(enemy.position, pillar.position, stats.radius + pillar.radius + 0.65f)) {
                const Vec2 away = (enemy.position - pillar.position).normalized();
                if (Vec2::dot(away, direction) < 0.0f) direction += rotate(away, 0.72f) * 1.3f;
            }
        }
        move(enemy.position, direction.clampLength(1.0f) * (stats.speed * dt), stats.radius, pillars);
    }
}

void Arena::updateShots(float dt) {
    for (auto& shot : shots) {
        const Vec2 delta = shot.velocity * dt;
        float first = std::numeric_limits<float>::infinity();
        Pillar* hitPillar = nullptr;
        Enemy* hitEnemy = nullptr;
        for (auto& pillar : pillars) {
            if (pillar.hp <= 0.0f) continue;
            const float time = impactTime(shot.position, delta, pillar.position, pillar.radius);
            if (time < first) {
                first = time;
                hitPillar = &pillar;
            }
        }

        if (shot.hostile) {
            const float time = impactTime(shot.position, delta, pilot.position, pilotRadius);
            if (time < first) {
                first = time;
                hitPillar = nullptr;
                hurt(shot.damage);
            }
        } else {
            for (auto& enemy : enemies) {
                if (enemy.hp <= 0.0f) continue;
                const float time = impactTime(shot.position, delta, enemy.position, spec(enemy.type).radius);
                if (time < first) {
                    first = time;
                    hitEnemy = &enemy;
                    hitPillar = nullptr;
                }
            }
        }

        if (first <= 1.0f) {
            shot.life = 0.0f;
            if (hitEnemy) {
                hitEnemy->hp -= shot.damage;
                hitEnemy->flash = 0.12f;
            }
            if (hitPillar && !shot.hostile && mode != Mode::Benchmark) {
                hitPillar->hp -= shot.damage;
                if (hitPillar->hp <= 0.0f) burst(hitPillar->position, Effect::PillarBreak, 22);
            }
            burst(shot.position + delta * first, Effect::Hit, 4);
        } else {
            shot.position += delta;
            shot.life -= dt;
        }
    }
    std::erase_if(shots, [](const Shot& shot) {
        return shot.life <= 0.0f || std::abs(shot.position.x) > arenaHalfSize.x ||
               std::abs(shot.position.y) > arenaHalfSize.y;
    });
}

void Arena::updateProgress(float dt) {
    std::erase_if(enemies, [&](const Enemy& enemy) {
        if (enemy.hp > 0.0f) return false;
        const auto& stats = spec(enemy.type);
        ++kills;
        score += stats.xp * 100;
        if (enemy.type == EnemyType::Warden) bossDefeated_ = true;
        if (mode != Mode::Benchmark) crystals.push_back({enemy.position, stats.xp});
        burst(enemy.position, Effect::Break, 16 + stats.xp * 2);
        return true;
    });
    if (mode == Mode::Benchmark) return;
    if (pilot.hp <= 0.0f) {
        mode = Mode::Defeat;
        return;
    }

    std::erase_if(crystals, [&](Crystal& crystal) {
        const Vec2 offset = pilot.position - crystal.position;
        if (offset.lengthSq() > pilot.magnet * pilot.magnet) return false;
        if (offset.lengthSq() > 0.32f) {
            crystal.position += offset.clampLength(1.0f) * (11.0f * dt);
            return false;
        }
        pilot.xp += crystal.xp;
        pilot.energy += crystal.xp;
        cues.push_back({crystal.position, Effect::Pickup});
        return true;
    });
    if (pilot.xp >= nextLevelXp()) {
        pilot.xp -= nextLevelXp();
        ++pilot.level;
        rollCards();
        mode = Mode::Upgrade;
        return;
    }
    if (remaining_ == 0 && enemies.empty()) {
        if (wave == waveCount) mode = Mode::Victory;
        else if ((intermission_ += dt) >= 3.5f) advanceWave();
    }
}

void Arena::hurt(float damage) {
    if (mode == Mode::Benchmark || pilot.dashDuration > 0.0f || pilot.damageFlash > 0.0f) return;
    const float absorbed = std::min(pilot.shield, damage);
    pilot.shield -= absorbed;
    pilot.hp = std::max(0.0f, pilot.hp - (damage - absorbed));
    pilot.shieldDelay = 3.2f;
    pilot.damageFlash = 0.34f;
    burst(pilot.position, Effect::Hit, 9);
}

void Arena::burst(Vec2 position, Effect effect, int count) {
    if (effect != Effect::Hit || count > 4) cues.push_back({position, effect});
    std::uniform_real_distribution<float> angle{0.0f, Matrix::Math::kTwoPi};
    std::uniform_real_distribution<float> speed{1.0f, 8.0f};
    std::uniform_real_distribution<float> duration{0.10f, 0.50f};
    for (int i = 0; i < count && sparks.size() < 1000; ++i) {
        const Vec2 velocity = rotate({speed(effectsRandom_), 0.0f}, angle(effectsRandom_));
        sparks.push_back({position, velocity, duration(effectsRandom_), effect});
    }
}

void Arena::rollCards() {
    std::array<std::size_t, upgrades.size()> pool{0, 1, 2, 3, 4, 5};
    std::shuffle(pool.begin(), pool.end(), random_);
    std::copy_n(pool.begin(), cards.size(), cards.begin());
}

void Arena::chooseUpgrade(std::size_t index) {
    if (mode != Mode::Upgrade || index >= cards.size()) return;
    switch (upgrades[cards[index]].id) {
    case Upgrade::Overclock: pilot.attackSpeed *= 1.25f; break;
    case Upgrade::Armor: pilot.maxShield += 30.0f; pilot.shield += 30.0f; break;
    case Upgrade::Overload: pilot.damage *= 1.20f; break;
    case Upgrade::Multishot: ++pilot.extraProjectiles; break;
    case Upgrade::QuantumDash: pilot.dashRate *= 0.80f; break;
    case Upgrade::Magnet: pilot.magnet += 1.5f; break;
    }
    cues.push_back({pilot.position, Effect::Upgrade});
    mode = Mode::Playing;
}

void Arena::togglePause() {
    if (mode == Mode::Playing) mode = Mode::Paused;
    else if (mode == Mode::Paused) mode = Mode::Playing;
}

} // namespace Neon
