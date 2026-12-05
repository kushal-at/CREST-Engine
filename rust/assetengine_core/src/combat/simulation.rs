use super::{
    ARENA_HEIGHT, ARENA_WIDTH, EffectKind, MoveDef, MoveKind, TICK_MS, combat_catalog,
    default_weapon,
};
use crate::{Archetype, Error, Result};
use serde::{Deserialize, Serialize};
use std::collections::{BTreeMap, BTreeSet};

#[derive(Debug, Clone, Copy, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct Point {
    pub x: i32,
    pub y: i32,
}
impl Point {
    fn distance2(self, other: Self) -> i64 {
        let dx = i64::from(self.x - other.x);
        let dy = i64::from(self.y - other.y);
        dx * dx + dy * dy
    }
    fn within(self, other: Self, range: u32) -> bool {
        self.distance2(other) <= i64::from(range).pow(2)
    }
    fn bounded(self) -> Self {
        Self {
            x: self.x.clamp(40, ARENA_WIDTH - 40),
            y: self.y.clamp(130, ARENA_HEIGHT - 24),
        }
    }
    fn toward(self, target: Self, step: u32) -> Self {
        let dx = target.x - self.x;
        let dy = target.y - self.y;
        let distance = dx.abs().max(dy.abs());
        if distance == 0 {
            return self;
        }
        let amount = (step as i32).min(distance);
        Self {
            x: self.x + dx * amount / distance,
            y: self.y + dy * amount / distance,
        }
        .bounded()
    }
}

#[derive(Debug, Clone, Copy, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Controller {
    #[default]
    Scripted,
    Aggressive,
    Support,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct FighterSpec {
    pub id: String,
    pub team: u8,
    pub archetype: Archetype,
    pub position: Point,
    #[serde(default = "default_hp")]
    pub health: u32,
    #[serde(default = "default_speed")]
    pub speed: u32,
    #[serde(default)]
    pub armor: u32,
    #[serde(default)]
    pub controller: Controller,
}
fn default_hp() -> u32 {
    120
}
fn default_speed() -> u32 {
    5
}
fn default_ticks() -> u32 {
    200
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(tag = "type", rename_all = "snake_case", deny_unknown_fields)]
pub enum CombatAction {
    Move {
        destination: Point,
    },
    Stop,
    UseMove {
        move_id: String,
        #[serde(default)]
        target: Option<String>,
        #[serde(default)]
        destination: Option<Point>,
    },
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CombatCommand {
    pub tick: u32,
    pub actor: String,
    pub action: CombatAction,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct CombatSpec {
    pub fighters: Vec<FighterSpec>,
    #[serde(default = "default_ticks")]
    pub max_ticks: u32,
    #[serde(default)]
    pub commands: Vec<CombatCommand>,
    /// Additional move definitions. IDs may not shadow built-ins.
    #[serde(default)]
    pub moves: Vec<MoveDef>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum CombatPose {
    Idle,
    Walk,
    Attack,
    Ability,
    Hurt,
    Dodge,
    Dead,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct FighterState {
    pub id: String,
    pub team: u8,
    pub archetype: Archetype,
    pub position: Point,
    pub health: u32,
    pub max_health: u32,
    pub stamina: u32,
    pub facing: i32,
    pub pose: CombatPose,
    pub pose_started: u32,
    pub guard_until: u32,
    pub guard_range: u32,
    pub invulnerable_until: u32,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct CombatEvent {
    pub tick: u32,
    pub kind: String,
    pub actor: String,
    pub target: Option<String>,
    pub move_id: Option<String>,
    pub amount: u32,
    pub participants: Vec<String>,
    pub message: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct EffectState {
    pub kind: EffectKind,
    pub position: Point,
    pub started: u32,
    pub duration: u32,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ProjectileState {
    pub actor: String,
    pub team: u8,
    pub position: Point,
    pub origin: Point,
    pub destination: Point,
    pub started: u32,
    pub travel_ticks: u32,
    pub move_id: String,
    pub effect: EffectKind,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct CombatSnapshot {
    pub tick: u32,
    pub fighters: Vec<FighterState>,
    pub projectiles: Vec<ProjectileState>,
    pub effects: Vec<EffectState>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct CombatReplay {
    pub schema_version: u32,
    pub engine: String,
    pub tick_ms: u32,
    pub arena: [i32; 2],
    pub spec: CombatSpec,
    pub snapshots: Vec<CombatSnapshot>,
    pub events: Vec<CombatEvent>,
    pub winner: Option<u8>,
    pub outcome: String,
}

#[derive(Clone)]
struct Pending {
    resolve: u32,
    def: MoveDef,
    target: Option<usize>,
    destination: Option<Point>,
}
struct Fighter {
    state: FighterState,
    spec: FighterSpec,
    destination: Option<Point>,
    pending: Option<Pending>,
    busy_until: u32,
    stunned_until: u32,
    cooldowns: BTreeMap<String, u32>,
    hits: Vec<(u32, usize)>,
}

struct World {
    fighters: Vec<Fighter>,
    moves: BTreeMap<String, MoveDef>,
    projectiles: Vec<ProjectileState>,
    effects: Vec<EffectState>,
    events: Vec<CombatEvent>,
    tick: u32,
}

fn identifier(id: &str) -> bool {
    !id.is_empty() && id.len() <= 32 && id.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'_')
}

fn validate_spec(spec: &CombatSpec) -> Result<BTreeMap<String, MoveDef>> {
    if !(2..=8).contains(&spec.fighters.len())
        || !(1..=400).contains(&spec.max_ticks)
        || spec.commands.len() > 256
        || spec.moves.len() > 24
    {
        return Err(Error::Invalid(
            "combat budgets: 2..8 fighters, 1..400 ticks, <=256 commands, <=24 custom moves".into(),
        ));
    }
    let mut ids = BTreeSet::new();
    let mut teams = BTreeSet::new();
    for f in &spec.fighters {
        if !identifier(&f.id)
            || !ids.insert(f.id.as_str())
            || f.team > 3
            || !(1..=500).contains(&f.health)
            || !(1..=16).contains(&f.speed)
            || f.armor > 40
            || f.position != f.position.bounded()
        {
            return Err(Error::Invalid(format!(
                "invalid fighter {} (IDs unique; team 0..3, HP 1..500, speed 1..16, armor <=40, position inside arena)",
                f.id
            )));
        }
        teams.insert(f.team);
    }
    if teams.len() < 2 {
        return Err(Error::Invalid("a fight needs at least two teams".into()));
    }
    let mut moves: BTreeMap<_, _> = combat_catalog()
        .moves
        .into_iter()
        .map(|m| (m.id.clone(), m))
        .collect();
    for m in &spec.moves {
        if !identifier(&m.id)
            || moves.contains_key(&m.id)
            || m.damage > 200
            || m.range > 600
            || m.radius > 200
            || m.windup == 0
            || m.windup > 40
            || m.recovery > 80
            || m.cooldown > 200
            || m.stamina > 100
            || m.knockback > 40
            || m.stun > 20
            || m.duration > 100
            || m.duration == 0
            || m.projectile_speed > 100
            || m.kind == MoveKind::Projectile && m.projectile_speed == 0
            || m.range == 0
        {
            return Err(Error::Invalid(format!(
                "invalid/custom move budget or duplicate ID: {}",
                m.id
            )));
        }
        moves.insert(m.id.clone(), m.clone());
    }
    let mut commands = BTreeSet::new();
    for c in &spec.commands {
        if c.tick >= spec.max_ticks
            || !ids.contains(c.actor.as_str())
            || !commands.insert((c.tick, c.actor.as_str()))
        {
            return Err(Error::Invalid(
                "invalid command actor/tick or duplicate command per actor/tick".into(),
            ));
        }
        match &c.action {
            CombatAction::Move { destination } if *destination != destination.bounded() => {
                return Err(Error::Invalid("movement destination outside arena".into()));
            }
            CombatAction::UseMove {
                move_id,
                target,
                destination,
            } => {
                let m = moves
                    .get(move_id)
                    .ok_or_else(|| Error::Invalid(format!("unknown move {move_id}")))?;
                if target.as_ref().is_some_and(|id| !ids.contains(id.as_str()))
                    || destination.is_some_and(|p| p != p.bounded())
                    || m.kind == MoveKind::Dash && destination.is_none()
                    || matches!(
                        m.kind,
                        MoveKind::Melee | MoveKind::Projectile | MoveKind::Heal
                    ) && target.is_none()
                {
                    return Err(Error::Invalid(format!(
                        "invalid target/destination for {move_id}"
                    )));
                }
            }
            _ => {}
        }
    }
    Ok(moves)
}

/// Incremental fixed-step runtime for game loops and cooperating local controllers.
/// Inputs are recorded into the specification, so a completed session can be replayed exactly.
pub struct FightEngine {
    spec: CombatSpec,
    world: World,
    snapshots: Vec<CombatSnapshot>,
    winner: Option<u8>,
    outcome: String,
    finished: bool,
}

impl FightEngine {
    pub fn new(spec: CombatSpec) -> Result<Self> {
        let moves = validate_spec(&spec)?;
        let mut fighters = spec.fighters.clone();
        fighters.sort_by(|a, b| a.id.cmp(&b.id));
        let fighters = fighters
            .into_iter()
            .map(|f| Fighter {
                state: FighterState {
                    id: f.id.clone(),
                    team: f.team,
                    archetype: f.archetype,
                    position: f.position,
                    health: f.health,
                    max_health: f.health,
                    stamina: 100,
                    facing: if f.team % 2 == 0 { 1 } else { -1 },
                    pose: CombatPose::Idle,
                    pose_started: 0,
                    guard_until: 0,
                    guard_range: 0,
                    invulnerable_until: 0,
                },
                spec: f,
                destination: None,
                pending: None,
                busy_until: 0,
                stunned_until: 0,
                cooldowns: BTreeMap::new(),
                hits: vec![],
            })
            .collect();
        let world = World {
            fighters,
            moves,
            projectiles: vec![],
            effects: vec![],
            events: vec![],
            tick: 0,
        };
        let snapshots = vec![world.snapshot(0)];
        Ok(Self {
            spec,
            world,
            snapshots,
            winner: None,
            outcome: "in_progress".into(),
            finished: false,
        })
    }

    pub fn is_finished(&self) -> bool {
        self.finished
    }
    pub fn snapshot(&self) -> &CombatSnapshot {
        self.snapshots.last().expect("initial snapshot exists")
    }

    pub fn step(&mut self, inputs: Vec<CombatCommand>) -> Result<&CombatSnapshot> {
        if self.finished {
            return Err(Error::Invalid("fight has already finished".into()));
        }
        let tick = self.snapshot().tick;
        if !inputs.is_empty() {
            if inputs.iter().any(|c| c.tick != tick) {
                return Err(Error::Invalid(
                    "live inputs must use the current simulation tick".into(),
                ));
            }
            let mut candidate = self.spec.clone();
            candidate.commands.extend(inputs);
            validate_spec(&candidate)?;
            self.spec = candidate;
        }
        let world = &mut self.world;
        let spec = &self.spec;
        world.tick = tick;
        world.effects.retain(|e| tick < e.started + e.duration);
        for f in &mut world.fighters {
            f.state.stamina = (f.state.stamina + 1).min(100);
            if f.state.health > 0
                && tick >= f.busy_until
                && tick >= f.stunned_until
                && f.pending.is_none()
            {
                f.state.pose = if f.destination.is_some() {
                    CombatPose::Walk
                } else {
                    CombatPose::Idle
                };
            }
        }
        for i in 0..world.fighters.len() {
            let command = spec
                .commands
                .iter()
                .find(|c| c.tick == tick && c.actor == world.fighters[i].state.id);
            if let Some(c) = command {
                world.act(i, c.action.clone());
            } else if let Some(action) = world.ai(i) {
                world.act(i, action);
            }
        }
        world.move_fighters();
        for i in 0..world.fighters.len() {
            if world.fighters[i]
                .pending
                .as_ref()
                .is_some_and(|p| p.resolve <= tick)
            {
                let pending = world.fighters[i].pending.take().unwrap();
                if world.fighters[i].state.health > 0 {
                    world.resolve(i, pending);
                }
            }
        }
        world.move_projectiles();
        self.snapshots.push(world.snapshot(tick + 1));
        let alive: BTreeSet<_> = world
            .fighters
            .iter()
            .filter(|f| f.state.health > 0)
            .map(|f| f.state.team)
            .collect();
        if alive.len() <= 1 && world.projectiles.is_empty() {
            self.winner = alive.first().copied();
            self.outcome = if self.winner.is_some() {
                "victory"
            } else {
                "draw"
            }
            .into();
            self.finished = true;
        } else if tick + 1 >= self.spec.max_ticks {
            self.outcome = "tick_budget_reached".into();
            self.finished = true;
        }
        Ok(self.snapshot())
    }

    pub fn into_replay(self) -> Result<CombatReplay> {
        if !self.finished {
            return Err(Error::Invalid(
                "finish stepping before exporting a complete replay".into(),
            ));
        }
        let replay = CombatReplay {
            schema_version: 1,
            engine: "assetengine.combat/v1".into(),
            tick_ms: TICK_MS,
            arena: [ARENA_WIDTH, ARENA_HEIGHT],
            spec: self.spec,
            snapshots: self.snapshots,
            events: self.world.events,
            winner: self.winner,
            outcome: self.outcome,
        };
        if serde_json::to_vec(&replay)?.len() > 8 * 1024 * 1024 {
            return Err(Error::Invalid("combat replay exceeds 8 MiB".into()));
        }
        Ok(replay)
    }
}

pub fn simulate_combat(spec: CombatSpec) -> Result<CombatReplay> {
    let mut engine = FightEngine::new(spec)?;
    while !engine.is_finished() {
        engine.step(vec![])?;
    }
    engine.into_replay()
}

/// Validate stored/imported replay shape and resource bounds before rendering.
/// This checks the document contract; simulation determinism is verified separately.
pub fn validate_replay(replay: &CombatReplay) -> Result<()> {
    let moves = validate_spec(&replay.spec)?;
    if replay.schema_version != 1
        || replay.engine != "assetengine.combat/v1"
        || replay.tick_ms != TICK_MS
        || replay.arena != [ARENA_WIDTH, ARENA_HEIGHT]
        || replay.snapshots.len() < 2
        || replay.snapshots.len() > replay.spec.max_ticks as usize + 1
        || replay.events.len() > 20_000
    {
        return Err(Error::Invalid(
            "invalid replay version, clock, dimensions or frame/event budget".into(),
        ));
    }
    for (index, snapshot) in replay.snapshots.iter().enumerate() {
        if snapshot.tick != index as u32
            || snapshot.fighters.len() != replay.spec.fighters.len()
            || snapshot.effects.len() > 128
            || snapshot.projectiles.len() > 64
        {
            return Err(Error::Invalid("invalid snapshot shape".into()));
        }
        let mut ids = BTreeSet::new();
        for f in &snapshot.fighters {
            let spec = replay
                .spec
                .fighters
                .iter()
                .find(|s| s.id == f.id)
                .ok_or_else(|| Error::Invalid("unknown fighter in snapshot".into()))?;
            if !ids.insert(&f.id)
                || f.team != spec.team
                || f.archetype != spec.archetype
                || f.max_health != spec.health
                || f.health > f.max_health
                || f.stamina > 100
                || f.position != f.position.bounded()
                || ![-1, 1].contains(&f.facing)
                || f.pose_started > snapshot.tick
                || f.guard_until > 500
                || f.guard_range > 600
                || f.invulnerable_until > 500
            {
                return Err(Error::Invalid("invalid fighter snapshot".into()));
            }
        }
        for e in &snapshot.effects {
            if e.duration == 0
                || e.duration > 100
                || e.started > snapshot.tick
                || e.position != e.position.bounded()
            {
                return Err(Error::Invalid("invalid effect snapshot".into()));
            }
        }
        for p in &snapshot.projectiles {
            if !ids.contains(&p.actor)
                || !moves.contains_key(&p.move_id)
                || p.started > snapshot.tick
                || p.travel_ticks == 0
                || p.travel_ticks > 600
                || p.position != p.position.bounded()
                || p.origin != p.origin.bounded()
                || p.destination != p.destination.bounded()
            {
                return Err(Error::Invalid("invalid projectile snapshot".into()));
            }
        }
    }
    Ok(())
}

impl World {
    fn snapshot(&self, tick: u32) -> CombatSnapshot {
        CombatSnapshot {
            tick,
            fighters: self.fighters.iter().map(|f| f.state.clone()).collect(),
            projectiles: self.projectiles.clone(),
            effects: self.effects.clone(),
        }
    }
    #[allow(
        clippy::too_many_arguments,
        reason = "Records the fixed replay event fields without introducing an untyped event payload"
    )]
    fn event(
        &mut self,
        kind: &str,
        actor: usize,
        target: Option<usize>,
        move_id: Option<&str>,
        amount: u32,
        participants: Vec<String>,
        message: &str,
    ) {
        self.events.push(CombatEvent {
            tick: self.tick,
            kind: kind.into(),
            actor: self.fighters[actor].state.id.clone(),
            target: target.map(|i| self.fighters[i].state.id.clone()),
            move_id: move_id.map(String::from),
            amount,
            participants,
            message: message.into(),
        });
    }
    fn effect(&mut self, kind: EffectKind, position: Point, duration: u32) {
        if self.effects.len() < 128 {
            self.effects.push(EffectState {
                kind,
                position,
                started: self.tick,
                duration,
            });
        }
    }
    fn ai(&self, i: usize) -> Option<CombatAction> {
        let f = &self.fighters[i];
        if f.spec.controller == Controller::Scripted
            || f.state.health == 0
            || self.tick < f.busy_until
            || self.tick < f.stunned_until
            || f.pending.is_some()
        {
            return None;
        }
        if f.spec.controller == Controller::Support {
            let ally = self
                .fighters
                .iter()
                .enumerate()
                .filter(|(_, a)| {
                    a.state.team == f.state.team
                        && a.state.health > 0
                        && a.state.health + 16 < a.state.max_health
                        && f.state.position.within(a.state.position, 180)
                })
                .min_by_key(|(_, a)| a.state.health);
            if let Some((target, _)) = ally
                && f.cooldowns.get("mend").copied().unwrap_or(0) <= self.tick
                && f.state.stamina >= 20
            {
                return Some(CombatAction::UseMove {
                    move_id: "mend".into(),
                    target: Some(self.fighters[target].state.id.clone()),
                    destination: None,
                });
            }
        }
        // Shared team focus: every teammate chooses the same lowest-health enemy, with ID tie-break.
        let target = self
            .fighters
            .iter()
            .enumerate()
            .filter(|(_, a)| a.state.team != f.state.team && a.state.health > 0)
            .min_by_key(|(_, a)| (a.state.health, &a.state.id))?
            .0;
        let weapon = default_weapon(f.spec.archetype);
        let primary = super::catalog::primary_move(weapon);
        let m = self.moves.get(primary)?;
        if f.state
            .position
            .within(self.fighters[target].state.position, m.range)
        {
            if f.cooldowns.get(primary).copied().unwrap_or(0) <= self.tick
                && f.state.stamina >= m.stamina
            {
                Some(CombatAction::UseMove {
                    move_id: primary.into(),
                    target: Some(self.fighters[target].state.id.clone()),
                    destination: None,
                })
            } else {
                None
            }
        } else {
            Some(CombatAction::Move {
                destination: self.fighters[target].state.position,
            })
        }
    }
    fn act(&mut self, i: usize, action: CombatAction) {
        if self.fighters[i].state.health == 0 {
            self.event("rejected", i, None, None, 0, vec![], "actor is defeated");
            return;
        }
        if self.tick < self.fighters[i].busy_until
            || self.tick < self.fighters[i].stunned_until
            || self.fighters[i].pending.is_some()
        {
            self.event(
                "rejected",
                i,
                None,
                None,
                0,
                vec![],
                "actor is busy or stunned",
            );
            return;
        }
        match action {
            CombatAction::Move { destination } => {
                let f = &mut self.fighters[i];
                f.destination = Some(destination);
                if f.state.pose != CombatPose::Walk {
                    f.state.pose_started = self.tick;
                }
                f.state.pose = CombatPose::Walk;
            }
            CombatAction::Stop => {
                self.fighters[i].destination = None;
            }
            CombatAction::UseMove {
                move_id,
                target,
                destination,
            } => {
                let m = self.moves[&move_id].clone();
                let target =
                    target.and_then(|id| self.fighters.iter().position(|f| f.state.id == id));
                let f = &self.fighters[i];
                let friendly = target.is_some_and(|t| self.fighters[t].state.team == f.state.team);
                let target_dead = target.is_some_and(|t| self.fighters[t].state.health == 0);
                let offensive = matches!(
                    m.kind,
                    MoveKind::Melee | MoveKind::Projectile | MoveKind::Area
                );
                if m.weapon
                    .is_some_and(|w| w != default_weapon(f.spec.archetype))
                    || f.cooldowns.get(&move_id).copied().unwrap_or(0) > self.tick
                    || f.state.stamina < m.stamina
                    || target_dead
                    || offensive && friendly
                    || m.kind == MoveKind::Heal && !friendly
                {
                    self.event(
                        "rejected",
                        i,
                        target,
                        Some(&move_id),
                        0,
                        vec![],
                        "weapon, team, target, stamina or cooldown precondition failed",
                    );
                    return;
                }
                let f = &mut self.fighters[i];
                f.destination = None;
                f.state.stamina -= m.stamina;
                f.busy_until = self.tick + m.windup + m.recovery;
                f.cooldowns
                    .insert(move_id.clone(), f.busy_until + m.cooldown);
                f.state.pose = if matches!(m.kind, MoveKind::Melee | MoveKind::Projectile) {
                    CombatPose::Attack
                } else {
                    CombatPose::Ability
                };
                f.state.pose_started = self.tick;
                if let Some(t) = target {
                    let dx = self.fighters[t].state.position.x - self.fighters[i].state.position.x;
                    if dx != 0 {
                        self.fighters[i].state.facing = dx.signum();
                    }
                }
                self.fighters[i].pending = Some(Pending {
                    resolve: self.tick + m.windup,
                    def: m,
                    target,
                    destination,
                });
                self.event(
                    "move_started",
                    i,
                    target,
                    Some(&move_id),
                    0,
                    vec![],
                    "windup started",
                );
            }
        }
    }
    fn move_fighters(&mut self) {
        for f in &mut self.fighters {
            if f.state.health == 0 || self.tick < f.busy_until || self.tick < f.stunned_until {
                continue;
            }
            if let Some(destination) = f.destination {
                let next = f.state.position.toward(destination, f.spec.speed);
                let dx = next.x - f.state.position.x;
                if dx != 0 {
                    f.state.facing = dx.signum();
                }
                f.state.position = next;
                f.state.pose = CombatPose::Walk;
                if next == destination {
                    f.destination = None;
                    f.state.pose = CombatPose::Idle;
                }
            }
        }
    }
    fn resolve(&mut self, i: usize, p: Pending) {
        let pos = self.fighters[i].state.position;
        let m = &p.def;
        match m.kind {
            MoveKind::Melee => {
                if let Some(t) = p.target {
                    if pos.within(self.fighters[t].state.position, m.range) {
                        self.hit(i, t, m);
                    } else {
                        self.event(
                            "miss",
                            i,
                            Some(t),
                            Some(&m.id),
                            0,
                            vec![],
                            "target moved out of reach",
                        );
                    }
                }
            }
            MoveKind::Projectile => {
                if let Some(t) = p.target {
                    let aim = self.fighters[t].state.position;
                    if self.fighters[t].state.health > 0
                        && pos.within(aim, m.range)
                        && self.projectiles.len() < 64
                    {
                        let steps = (aim.x - pos.x)
                            .abs()
                            .max((aim.y - pos.y).abs())
                            .unsigned_abs()
                            .div_ceil(m.projectile_speed)
                            .max(1);
                        self.projectiles.push(ProjectileState {
                            actor: self.fighters[i].state.id.clone(),
                            team: self.fighters[i].state.team,
                            position: pos,
                            origin: pos,
                            destination: aim,
                            started: self.tick,
                            travel_ticks: steps,
                            move_id: m.id.clone(),
                            effect: m.effect,
                        });
                        self.event(
                            "projectile",
                            i,
                            Some(t),
                            Some(&m.id),
                            0,
                            vec![],
                            "projectile launched toward captured target position",
                        );
                    } else {
                        self.event(
                            "miss",
                            i,
                            Some(t),
                            Some(&m.id),
                            0,
                            vec![],
                            "target unavailable or outside range",
                        );
                    }
                }
            }
            MoveKind::Area => {
                self.effect(m.effect, pos, m.duration);
                let targets: Vec<_> = self
                    .fighters
                    .iter()
                    .enumerate()
                    .filter(|(_, t)| {
                        t.state.team != self.fighters[i].state.team
                            && t.state.health > 0
                            && pos.within(t.state.position, m.radius)
                    })
                    .map(|(i, _)| i)
                    .collect();
                for t in targets {
                    self.hit(i, t, m);
                }
            }
            MoveKind::Guard => {
                self.fighters[i].state.guard_until = self.tick + m.duration;
                self.fighters[i].state.guard_range = m.range;
                self.effect(m.effect, pos, m.duration);
                self.event(
                    "guard",
                    i,
                    None,
                    Some(&m.id),
                    0,
                    vec![],
                    "protects self and nearby teammates",
                );
            }
            MoveKind::Heal => {
                if let Some(t) = p.target {
                    if self.fighters[t].state.health > 0
                        && pos.within(self.fighters[t].state.position, m.range)
                    {
                        let heal = m
                            .damage
                            .min(self.fighters[t].state.max_health - self.fighters[t].state.health);
                        self.fighters[t].state.health += heal;
                        self.effect(
                            EffectKind::Heal,
                            self.fighters[t].state.position,
                            m.duration,
                        );
                        self.event(
                            "heal",
                            i,
                            Some(t),
                            Some(&m.id),
                            heal,
                            vec![],
                            "ally restored without resurrection",
                        );
                    } else {
                        self.event(
                            "miss",
                            i,
                            Some(t),
                            Some(&m.id),
                            0,
                            vec![],
                            "healing target unavailable or out of range",
                        );
                    }
                }
            }
            MoveKind::Dash => {
                if let Some(dest) = p.destination {
                    let end = pos.toward(dest, m.range);
                    self.fighters[i].state.position = end;
                    self.fighters[i].state.invulnerable_until = self.tick + m.duration;
                    self.fighters[i].state.pose = CombatPose::Dodge;
                    self.effect(m.effect, pos, m.duration);
                    self.event(
                        "dash",
                        i,
                        None,
                        Some(&m.id),
                        0,
                        vec![],
                        "bounded displacement with temporary evasion",
                    );
                }
            }
        }
    }
    fn hit(&mut self, actor: usize, target: usize, m: &MoveDef) {
        if self.fighters[target].state.health == 0 {
            return;
        }
        if self.fighters[target].state.invulnerable_until > self.tick {
            self.event(
                "evade",
                actor,
                Some(target),
                Some(&m.id),
                0,
                vec![],
                "target is evading",
            );
            return;
        }
        let defender = self
            .fighters
            .iter()
            .enumerate()
            .filter(|(_, f)| {
                f.state.health > 0
                    && f.state.team == self.fighters[target].state.team
                    && f.state.guard_until > self.tick
                    && f.state
                        .position
                        .within(self.fighters[target].state.position, f.state.guard_range)
            })
            .map(|(i, _)| i)
            .next();
        let partner = self.fighters[target]
            .hits
            .iter()
            .rev()
            .find(|(tick, i)| {
                *i != actor
                    && self.tick.saturating_sub(*tick) <= 10
                    && self.fighters[*i].state.team == self.fighters[actor].state.team
            })
            .map(|(_, i)| *i);
        let bonus = if partner.is_some() { m.damage / 4 } else { 0 };
        let mut damage = (m.damage + bonus)
            .saturating_sub(self.fighters[target].spec.armor)
            .max(u32::from(m.damage > 0));
        if let Some(guard) = defender {
            damage = damage.div_ceil(2);
            self.event(
                "protected",
                guard,
                Some(target),
                Some(&m.id),
                0,
                vec![],
                "nearby guard halved incoming damage",
            );
        }
        damage = damage.min(self.fighters[target].state.health);
        if let Some(partner) = partner
            && m.damage > 0
        {
            self.event(
                "combo",
                actor,
                Some(target),
                Some(&m.id),
                bonus,
                vec![
                    self.fighters[partner].state.id.clone(),
                    self.fighters[actor].state.id.clone(),
                ],
                "allied hits within 10 ticks add 25% base damage before armor",
            );
        }
        let source = self.fighters[actor].state.position;
        let tick = self.tick;
        let t = &mut self.fighters[target];
        t.state.health -= damage;
        if damage > 0 {
            t.hits.push((tick, actor));
        }
        t.hits.retain(|(at, _)| tick.saturating_sub(*at) <= 40);
        t.state.pose = if t.state.health == 0 {
            CombatPose::Dead
        } else {
            CombatPose::Hurt
        };
        t.state.pose_started = tick;
        let interrupted = if m.stun > 0 {
            t.pending.as_ref().map(|p| p.def.id.clone())
        } else {
            None
        };
        if m.stun > 0 {
            t.stunned_until = tick + m.stun;
            t.pending = None;
            t.destination = None;
        }
        let dx = t.state.position.x - source.x;
        let dy = t.state.position.y - source.y;
        let distance = dx.abs().max(dy.abs()).max(1);
        t.state.position = Point {
            x: t.state.position.x + dx * m.knockback as i32 / distance,
            y: t.state.position.y + dy * m.knockback as i32 / distance,
        }
        .bounded();
        if let Some(interrupted) = interrupted {
            self.event(
                "interrupted",
                target,
                Some(actor),
                Some(&interrupted),
                0,
                vec![],
                "stun interrupted the pending move",
            );
        }
        self.effect(m.effect, self.fighters[target].state.position, m.duration);
        self.event(
            "damage",
            actor,
            Some(target),
            Some(&m.id),
            damage,
            vec![],
            "resolved damage after armor/protection",
        );
        if self.fighters[target].state.health == 0 {
            self.fighters[target].pending = None;
            self.fighters[target].destination = None;
            let assists: BTreeSet<_> = self.fighters[target]
                .hits
                .iter()
                .filter(|(_, i)| {
                    *i != actor && self.fighters[*i].state.team == self.fighters[actor].state.team
                })
                .map(|(_, i)| self.fighters[*i].state.id.clone())
                .collect();
            self.event(
                "defeated",
                actor,
                Some(target),
                Some(&m.id),
                0,
                assists.into_iter().collect(),
                "recent teammates receive assist attribution",
            );
        }
    }
    fn move_projectiles(&mut self) {
        let projectiles = std::mem::take(&mut self.projectiles);
        for mut p in projectiles {
            let elapsed = self.tick.saturating_sub(p.started) + 1;
            let step = elapsed.min(p.travel_ticks) as i32;
            let total = p.travel_ticks as i32;
            let previous = p.position;
            p.position = Point {
                x: p.origin.x + (p.destination.x - p.origin.x) * step / total,
                y: p.origin.y + (p.destination.y - p.origin.y) * step / total,
            };
            let hit = self
                .fighters
                .iter()
                .enumerate()
                .filter(|(_, f)| {
                    f.state.health > 0
                        && f.state.team != p.team
                        && segment_hits(previous, p.position, f.state.position, 15)
                })
                .min_by_key(|(_, f)| previous.distance2(f.state.position))
                .map(|(i, _)| i);
            if let Some(target) = hit {
                if let Some(actor) = self.fighters.iter().position(|f| f.state.id == p.actor) {
                    let m = self.moves[&p.move_id].clone();
                    self.hit(actor, target, &m);
                }
            } else if elapsed < p.travel_ticks {
                self.projectiles.push(p);
            }
        }
    }
}

fn segment_hits(a: Point, b: Point, p: Point, radius: i64) -> bool {
    let dx = i64::from(b.x - a.x);
    let dy = i64::from(b.y - a.y);
    let px = i64::from(p.x - a.x);
    let py = i64::from(p.y - a.y);
    let length = dx * dx + dy * dy;
    if length == 0 {
        return a.distance2(p) <= radius * radius;
    }
    let dot = px * dx + py * dy;
    if dot <= 0 {
        return a.distance2(p) <= radius * radius;
    }
    if dot >= length {
        return b.distance2(p) <= radius * radius;
    }
    let cross = px * dy - py * dx;
    cross * cross <= radius * radius * length
}
