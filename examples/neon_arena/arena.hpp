#pragma once

#include "matrix/renderer2d/math2d.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <string_view>
#include <vector>

namespace Neon {

using Matrix::Vec2;

inline constexpr Vec2 arenaHalfSize{19.0f, 11.0f};
inline constexpr int waveCount = 5;
inline constexpr float bossHealth = 560.0f;

enum class Mode { Title, Playing, Upgrade, Paused, Defeat, Victory, Benchmark };
enum class EnemyType { Crawler, Sentinel, Juggernaut, Warden };
enum class Effect { Pulse, Scatter, Hit, Break, Dash, Special, Pickup, Upgrade, Boss, PillarBreak };
enum class Upgrade { Overclock, Armor, Overload, Multishot, QuantumDash, Magnet };

struct Weapon {
    std::string_view name;
    float damage;
    float fireRate;
    int pellets;
    int capacity;
    float reloadTime;
};

inline constexpr std::array weapons{
    Weapon{"PULSE RIFLE", 10.0f, 8.0f, 1, 24, 0.9f},
    Weapon{"PLASMA SCATTERGUN", 8.0f, 1.5f, 7, 6, 1.15f},
};

struct UpgradeCard { Upgrade id; std::string_view name; std::string_view description; };
inline constexpr std::array upgrades{
    UpgradeCard{Upgrade::Overclock, "OVERCLOCK", "+25% FIRE RATE"},
    UpgradeCard{Upgrade::Armor, "ENERGY ARMOR", "+30 MAX SHIELD"},
    UpgradeCard{Upgrade::Overload, "OVERLOAD", "+20% DAMAGE"},
    UpgradeCard{Upgrade::Multishot, "MULTISHOT", "+1 PROJECTILE"},
    UpgradeCard{Upgrade::QuantumDash, "QUANTUM DASH", "-20% DASH COOLDOWN"},
    UpgradeCard{Upgrade::Magnet, "MAGNET FIELD", "+1.5 PICKUP RANGE"},
};

struct Controls {
    Vec2 move{};
    Vec2 aim{0.0f, 1.0f};
    bool fire = false;
    bool dash = false;
    bool special = false;
    bool reload = false;
    int weapon = -1;
};

struct Pilot {
    Vec2 position{};
    Vec2 aim{0.0f, 1.0f};
    Vec2 dashDirection{};
    float hp = 100.0f;
    float shield = 50.0f;
    float maxShield = 50.0f;
    float dashCooldown = 0.0f;
    float dashDuration = 0.0f;
    float specialCooldown = 0.0f;
    float damageFlash = 0.0f;
    float shieldDelay = 0.0f;
    float fireCooldown = 0.0f;
    float reloadTime = 0.0f;
    float attackSpeed = 1.0f;
    float damage = 1.0f;
    float dashRate = 2.0f;
    float magnet = 2.0f;
    int extraProjectiles = 0;
    int level = 1;
    int xp = 0;
    int energy = 0;
    int weapon = 0;
    std::array<int, weapons.size()> ammo{weapons[0].capacity, weapons[1].capacity};
};

struct Enemy {
    Vec2 position;
    Vec2 facing{0.0f, 1.0f};
    EnemyType type;
    float hp;
    float cooldown;
    float windup = 0.0f;
    float flash = 0.0f;
};

struct Shot { Vec2 position; Vec2 velocity; float damage; float life; bool hostile; };
struct Pillar { Vec2 position; float radius; float hp = 65.0f; };
struct Crystal { Vec2 position; int xp; };
struct Spark { Vec2 position; Vec2 velocity; float life; Effect effect; };
struct Ring { Vec2 center; float radius; float age; float duration; Effect effect; };
struct Cue { Vec2 position; Effect effect; };

[[nodiscard]] float enemyRadius(EnemyType type);

class Arena {
public:
    void start(const std::vector<Pillar>& pillars, const std::array<Vec2, 4>& portals,
               int benchmarkCount = 0);
    void step(const Controls& input, float dt);
    void chooseUpgrade(std::size_t index);
    void togglePause();
    [[nodiscard]] int nextLevelXp() const { return 5 + (pilot.level - 1) * 3; }
    [[nodiscard]] int awaitingSpawn() const { return remaining_; }
    [[nodiscard]] float intermission() const { return intermission_; }
    [[nodiscard]] bool bossDefeated() const { return bossDefeated_; }

    Mode mode = Mode::Title;
    Pilot pilot;
    std::vector<Enemy> enemies;
    std::vector<Shot> shots;
    std::vector<Pillar> pillars;
    std::vector<Crystal> crystals;
    std::vector<Spark> sparks;
    std::vector<Ring> rings;
    std::vector<Cue> cues;
    std::array<std::size_t, 3> cards{};
    int wave = 0;
    int kills = 0;
    int score = 0;
    float elapsed = 0.0f;

private:
    void advanceWave();
    void spawnEnemy(EnemyType type, Vec2 position);
    void spawnWaveEnemy();
    void movePilot(const Controls& input, float dt);
    void fireWeapon(const Controls& input, float dt);
    void updateEnemies(float dt);
    void updateShots(float dt);
    void updateProgress(float dt);
    void hurt(float damage);
    void burst(Vec2 position, Effect effect, int count);
    void rollCards();

    std::mt19937 random_{2189u};
    std::mt19937 effectsRandom_{901u};
    std::array<Vec2, 4> portals_{};
    int remaining_ = 0;
    float spawnTimer_ = 0.0f;
    float intermission_ = 0.0f;
    bool bossDefeated_ = false;
};

} // namespace Neon
