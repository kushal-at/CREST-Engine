use crate::Archetype;
use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum WeaponKind {
    Sword,
    Bow,
    Staff,
    Hammer,
    Daggers,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum EffectKind {
    Slash,
    Fire,
    Spark,
    Shockwave,
    Heal,
    Shield,
    Smoke,
    Arrow,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum MoveKind {
    Melee,
    Projectile,
    Area,
    Guard,
    Heal,
    Dash,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct MoveDef {
    pub id: String,
    pub kind: MoveKind,
    /// None means usable with any weapon.
    pub weapon: Option<WeaponKind>,
    pub damage: u32,
    pub range: u32,
    pub radius: u32,
    pub windup: u32,
    pub recovery: u32,
    pub cooldown: u32,
    pub stamina: u32,
    pub projectile_speed: u32,
    pub knockback: u32,
    pub stun: u32,
    pub duration: u32,
    pub effect: EffectKind,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct WeaponDef {
    pub kind: WeaponKind,
    pub primary_move: String,
    pub grip: [i32; 2],
    pub reach: u32,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct CombatCatalog {
    pub schema_version: u32,
    pub tick_ms: u32,
    pub weapons: Vec<WeaponDef>,
    pub moves: Vec<MoveDef>,
    pub effects: Vec<EffectKind>,
    pub motion_clips: Vec<String>,
}

pub fn default_weapon(archetype: Archetype) -> WeaponKind {
    match archetype {
        Archetype::Knight => WeaponKind::Sword,
        Archetype::ElfRanger => WeaponKind::Bow,
        Archetype::FireMage => WeaponKind::Staff,
        Archetype::DwarfGuardian => WeaponKind::Hammer,
        Archetype::OrcRogue => WeaponKind::Daggers,
    }
}

pub(crate) fn primary_move(weapon: WeaponKind) -> &'static str {
    match weapon {
        WeaponKind::Sword => "sword_slash",
        WeaponKind::Bow => "piercing_arrow",
        WeaponKind::Staff => "firebolt",
        WeaponKind::Hammer => "hammer_strike",
        WeaponKind::Daggers => "dagger_flurry",
    }
}

pub fn combat_catalog() -> CombatCatalog {
    use EffectKind::*;
    use MoveKind::*;
    use WeaponKind::*;
    let mut moves = Vec::new();
    for (id, weapon, kind, damage, range, windup, recovery, cooldown, stamina, effect) in [
        (
            "sword_slash",
            Some(Sword),
            Melee,
            18,
            66,
            4,
            7,
            6,
            12,
            Slash,
        ),
        (
            "piercing_arrow",
            Some(Bow),
            Projectile,
            14,
            330,
            5,
            5,
            9,
            10,
            Arrow,
        ),
        (
            "firebolt",
            Some(Staff),
            Projectile,
            22,
            300,
            8,
            6,
            12,
            16,
            Fire,
        ),
        (
            "hammer_strike",
            Some(Hammer),
            Melee,
            25,
            74,
            7,
            9,
            10,
            18,
            Spark,
        ),
        (
            "dagger_flurry",
            Some(Daggers),
            Melee,
            11,
            56,
            2,
            4,
            5,
            7,
            Slash,
        ),
        ("whirlwind", Some(Sword), Area, 15, 80, 6, 9, 24, 26, Slash),
        (
            "earth_slam",
            Some(Hammer),
            Area,
            20,
            115,
            10,
            12,
            30,
            30,
            Shockwave,
        ),
        (
            "flame_burst",
            Some(Staff),
            Area,
            18,
            140,
            8,
            10,
            30,
            28,
            Fire,
        ),
        ("aegis", None, Guard, 0, 90, 2, 4, 35, 15, Shield),
        (
            "mend",
            None,
            MoveKind::Heal,
            24,
            180,
            6,
            6,
            30,
            20,
            EffectKind::Heal,
        ),
        ("dodge", None, Dash, 0, 88, 1, 3, 18, 14, Smoke),
        ("dash", None, Dash, 0, 130, 2, 4, 24, 18, Spark),
    ] {
        moves.push(MoveDef {
            id: id.into(),
            kind,
            weapon,
            damage,
            range,
            radius: if kind == Area { range } else { 0 },
            windup,
            recovery,
            cooldown,
            stamina,
            projectile_speed: if kind == Projectile { 32 } else { 0 },
            knockback: if weapon == Some(Hammer) {
                18
            } else if kind == Melee {
                6
            } else {
                2
            },
            stun: if weapon == Some(Hammer) { 5 } else { 0 },
            duration: if kind == Guard {
                35
            } else if kind == Dash {
                5
            } else {
                10
            },
            effect,
        });
    }
    CombatCatalog {
        schema_version: 1,
        tick_ms: super::TICK_MS,
        weapons: [
            (Sword, "sword_slash", 66),
            (Bow, "piercing_arrow", 330),
            (Staff, "firebolt", 300),
            (Hammer, "hammer_strike", 74),
            (Daggers, "dagger_flurry", 56),
        ]
        .into_iter()
        .map(|(kind, id, reach)| WeaponDef {
            kind,
            primary_move: id.into(),
            grip: [0, 12],
            reach,
        })
        .collect(),
        moves,
        effects: vec![
            Slash,
            Fire,
            Spark,
            Shockwave,
            EffectKind::Heal,
            Shield,
            Smoke,
            Arrow,
        ],
        motion_clips: [
            "idle", "walk", "run", "jump", "dash", "dodge", "guard", "hurt", "fall", "victory",
        ]
        .into_iter()
        .map(String::from)
        .collect(),
    }
}
