use assetengine_core::{Archetype, Engine, JobKind, JobState, StructuredKind, combat::*, validate};
use resvg::tiny_skia::Pixmap;
use serde_json::json;

fn fighter(id: &str, team: u8, archetype: Archetype, x: i32, y: i32) -> FighterSpec {
    FighterSpec {
        id: id.into(),
        team,
        archetype,
        position: Point { x, y },
        health: 120,
        speed: 5,
        armor: 0,
        controller: Controller::Scripted,
    }
}
fn command(tick: u32, actor: &str, m: &str, target: Option<&str>) -> CombatCommand {
    CombatCommand {
        tick,
        actor: actor.into(),
        action: CombatAction::UseMove {
            move_id: m.into(),
            target: target.map(String::from),
            destination: None,
        },
    }
}
fn fixture() -> CombatSpec {
    CombatSpec {
        fighters: vec![
            fighter("knight", 0, Archetype::Knight, 260, 240),
            fighter("enemy", 1, Archetype::OrcRogue, 310, 240),
        ],
        max_ticks: 45,
        commands: vec![],
        moves: vec![],
    }
}

#[test]
fn deterministic_melee_cooldown_and_friendly_fire() {
    let mut spec = fixture();
    spec.fighters
        .push(fighter("ally", 0, Archetype::Knight, 270, 240));
    spec.commands = vec![
        command(0, "knight", "sword_slash", Some("enemy")),
        command(1, "knight", "sword_slash", Some("enemy")),
        command(20, "knight", "sword_slash", Some("ally")),
    ];
    let replay = simulate_combat(spec.clone()).unwrap();
    assert_eq!(
        serde_json::to_value(&replay).unwrap(),
        serde_json::to_value(simulate_combat(spec).unwrap()).unwrap()
    );
    assert_eq!(
        replay.events.iter().filter(|e| e.kind == "damage").count(),
        1
    );
    assert_eq!(
        replay
            .events
            .iter()
            .filter(|e| e.kind == "rejected")
            .count(),
        2
    );
    assert_eq!(
        replay
            .snapshots
            .last()
            .unwrap()
            .fighters
            .iter()
            .find(|f| f.id == "ally")
            .unwrap()
            .health,
        120
    );
    validate_replay(&replay).unwrap();
}

#[test]
fn incremental_inputs_match_batch_and_invalid_steps_are_atomic() {
    let base = fixture();
    let mut engine = FightEngine::new(base.clone()).unwrap();
    let command = command(0, "knight", "sword_slash", Some("enemy"));
    let mut spec = base;
    spec.commands.push(command.clone());
    let mut future = command.clone();
    future.tick = 12;
    assert!(engine.step(vec![future]).is_err());
    assert_eq!(engine.snapshot().tick, 0);
    engine.step(vec![command]).unwrap();
    while !engine.is_finished() {
        engine.step(vec![]).unwrap();
    }
    assert!(engine.step(vec![]).is_err());
    let replay = engine.into_replay().unwrap();
    assert_eq!(
        serde_json::to_value(replay).unwrap(),
        serde_json::to_value(simulate_combat(spec).unwrap()).unwrap()
    );
}

#[test]
fn protection_healing_combos_and_assists_are_resolved_rules() {
    let mut spec = fixture();
    spec.fighters
        .push(fighter("helper", 0, Archetype::Knight, 265, 250));
    spec.fighters[1].health = 35;
    spec.commands = vec![
        command(0, "knight", "sword_slash", Some("enemy")),
        command(1, "helper", "sword_slash", Some("enemy")),
    ];
    let replay = simulate_combat(spec).unwrap();
    let combo = replay.events.iter().find(|e| e.kind == "combo").unwrap();
    assert_eq!(combo.amount, 4);
    assert_eq!(combo.participants, vec!["knight", "helper"]);
    let defeat = replay.events.iter().find(|e| e.kind == "defeated").unwrap();
    assert_eq!(defeat.participants, vec!["knight"]);
    assert_eq!(replay.winner, Some(0));

    let mut guarded = fixture();
    guarded
        .fighters
        .push(fighter("protector", 1, Archetype::Knight, 345, 250));
    guarded
        .fighters
        .push(fighter("healer", 1, Archetype::FireMage, 370, 240));
    guarded.commands = vec![
        command(0, "protector", "aegis", None),
        command(0, "knight", "sword_slash", Some("enemy")),
        command(10, "healer", "mend", Some("enemy")),
    ];
    let replay = simulate_combat(guarded).unwrap();
    assert_eq!(
        replay
            .events
            .iter()
            .find(|e| e.kind == "damage")
            .unwrap()
            .amount,
        9
    );
    assert_eq!(
        replay
            .events
            .iter()
            .find(|e| e.kind == "protected")
            .unwrap()
            .actor,
        "protector"
    );
    assert_eq!(
        replay
            .events
            .iter()
            .find(|e| e.kind == "heal")
            .unwrap()
            .amount,
        9
    );
}

#[test]
fn projectiles_use_swept_collision_and_can_miss_moving_targets() {
    let mut spec = fixture();
    spec.fighters[0] = fighter("archer", 0, Archetype::ElfRanger, 100, 240);
    spec.fighters[1].position = Point { x: 400, y: 240 };
    spec.max_ticks = 80;
    spec.commands = vec![command(0, "archer", "piercing_arrow", Some("enemy"))];
    let replay = simulate_combat(spec.clone()).unwrap();
    assert!(replay.events.iter().any(|e| e.kind == "projectile"));
    assert!(replay.events.iter().any(|e| e.kind == "damage"));
    spec.commands.push(CombatCommand {
        tick: 6,
        actor: "enemy".into(),
        action: CombatAction::Move {
            destination: Point { x: 400, y: 330 },
        },
    });
    let replay = simulate_combat(spec).unwrap();
    assert!(!replay.events.iter().any(|e| e.kind == "damage"));
}

#[test]
fn dodge_evasion_stun_interrupt_and_custom_move() {
    let mut spec = fixture();
    spec.commands = vec![
        command(0, "knight", "sword_slash", Some("enemy")),
        CombatCommand {
            tick: 2,
            actor: "enemy".into(),
            action: CombatAction::UseMove {
                move_id: "dodge".into(),
                target: None,
                destination: Some(Point { x: 310, y: 240 }),
            },
        },
    ];
    let replay = simulate_combat(spec).unwrap();
    assert!(replay.events.iter().any(|e| e.kind == "evade"));
    assert!(!replay.events.iter().any(|e| e.kind == "damage"));
    let mut spec = fixture();
    spec.fighters[0].archetype = Archetype::DwarfGuardian;
    spec.fighters[1].archetype = Archetype::FireMage;
    let mut custom = combat_catalog()
        .moves
        .into_iter()
        .find(|m| m.id == "hammer_strike")
        .unwrap();
    custom.id = "fast_stun".into();
    custom.windup = 1;
    spec.moves.push(custom);
    spec.commands = vec![
        command(0, "knight", "fast_stun", Some("enemy")),
        command(0, "enemy", "firebolt", Some("knight")),
    ];
    let replay = simulate_combat(spec).unwrap();
    assert!(replay.events.iter().any(|e| e.kind == "damage"));
    assert!(!replay.events.iter().any(|e| e.kind == "projectile"));
}

#[test]
fn area_damage_targets_enemies_only_and_movement_is_bounded() {
    let mut spec = fixture();
    spec.fighters[0].archetype = Archetype::DwarfGuardian;
    spec.fighters
        .push(fighter("ally", 0, Archetype::Knight, 280, 250));
    spec.fighters
        .push(fighter("enemy2", 1, Archetype::OrcRogue, 330, 260));
    spec.commands = vec![command(0, "knight", "earth_slam", None)];
    let replay = simulate_combat(spec).unwrap();
    assert_eq!(
        replay.events.iter().filter(|e| e.kind == "damage").count(),
        2
    );
    assert!(
        !replay
            .events
            .iter()
            .any(|e| e.kind == "damage" && e.target.as_deref() == Some("ally"))
    );
    let mut spec = fixture();
    spec.commands.push(CombatCommand {
        tick: 0,
        actor: "knight".into(),
        action: CombatAction::Move {
            destination: Point { x: 580, y: 330 },
        },
    });
    let replay = simulate_combat(spec).unwrap();
    for s in replay.snapshots {
        for f in s.fighters {
            assert!((40..=600).contains(&f.position.x) && (130..=336).contains(&f.position.y));
        }
    }
}

#[test]
fn bounds_and_bad_input_fail_before_simulation_or_render() {
    let mut spec = fixture();
    spec.max_ticks = 401;
    assert!(simulate_combat(spec).is_err());
    let mut spec = fixture();
    spec.fighters[1].id = "knight".into();
    assert!(simulate_combat(spec).is_err());
    let mut spec = fixture();
    spec.commands = vec![command(0, "knight", "unknown", Some("enemy"))];
    assert!(simulate_combat(spec).is_err());
    let mut spec = fixture();
    spec.commands = vec![
        command(0, "knight", "sword_slash", Some("enemy")),
        command(0, "knight", "aegis", None),
    ];
    assert!(simulate_combat(spec).is_err());
    let mut replay = simulate_combat(fixture()).unwrap();
    replay.snapshots[1].fighters[0].max_health = 0;
    assert!(render_combat_frame(&replay, 1).is_err());
}

#[test]
fn assets_persist_job_exports_real_gif_json_and_offline_viewer() {
    let dir = tempfile::tempdir().unwrap();
    let mut engine = Engine::open(dir.path()).unwrap();
    let project = engine.create_project("Combat").unwrap();
    let mut spec = fixture();
    spec.max_ticks = 16;
    spec.commands
        .push(command(0, "knight", "sword_slash", Some("enemy")));
    let replay = simulate_combat(spec).unwrap();
    let asset = engine
        .create_document(
            project.id,
            "Fight",
            StructuredKind::CombatReplay,
            serde_json::to_value(&replay).unwrap(),
        )
        .unwrap();
    assert_eq!(engine.asset(asset.id).unwrap().asset_type, "combat_replay");
    assert!(engine.render(asset.id, None).is_err());
    assert!(
        engine
            .modify(asset.id, asset.head, "<svg/>", "wrong type")
            .is_err()
    );
    assert!(
        engine
            .submit_job(asset.id, None, JobKind::DraftExport, 30_000)
            .is_err()
    );
    let job = engine
        .submit_job(asset.id, None, JobKind::CombatPreview, 60_000)
        .unwrap();
    drop(engine);
    let mut engine = Engine::open(dir.path()).unwrap();
    assert_eq!(
        engine
            .combat_replay(asset.id, None)
            .unwrap()
            .snapshots
            .len(),
        17
    );
    let lease = engine.claim_job().unwrap().unwrap();
    let job = engine.execute_job(job.id, lease.token).unwrap();
    assert_eq!(job.state, JobState::Succeeded);
    assert_eq!(job.artifacts.len(), 5);
    let gif = job
        .artifacts
        .iter()
        .find(|a| a.media_type == "image/gif")
        .unwrap();
    let data = std::fs::read(&gif.path).unwrap();
    assert_eq!(&data[..6], b"GIF89a");
    let mut opts = gif::DecodeOptions::new();
    opts.set_color_output(gif::ColorOutput::RGBA);
    let mut decoder = opts.read_info(data.as_slice()).unwrap();
    assert_eq!((decoder.width(), decoder.height()), (480, 270));
    let mut frames = 0;
    while decoder.read_next_frame().unwrap().is_some() {
        frames += 1;
    }
    assert!(frames >= 8);
    let html = std::fs::read_to_string(
        &job.artifacts
            .iter()
            .find(|a| a.media_type == "text/html")
            .unwrap()
            .path,
    )
    .unwrap();
    assert!(!html.contains("__ASSETENGINE_DATA__"));
    assert!(html.contains("data:image/png;base64,"));
    assert!(!html.contains("https://"));
    let poster = job
        .artifacts
        .iter()
        .find(|a| a.media_type == "image/png")
        .unwrap();
    assert_eq!(Pixmap::load_png(&poster.path).unwrap().width(), 640);
    assert!(
        engine
            .create_document(
                project.id,
                "Invalid",
                StructuredKind::CombatReplay,
                json!({})
            )
            .is_err()
    );
}

#[test]
fn native_effect_weapon_and_motion_atlases_render() {
    let dir = tempfile::tempdir().unwrap();
    let mut engine = Engine::open(dir.path()).unwrap();
    let project = engine.create_project("Atlases").unwrap();
    let mut atlases = vec![generate_effect_atlas(), generate_weapon_atlas()];
    for archetype in [
        Archetype::Knight,
        Archetype::ElfRanger,
        Archetype::FireMage,
        Archetype::DwarfGuardian,
        Archetype::OrcRogue,
    ] {
        atlases.push(generate_motion_atlas(archetype));
    }
    for atlas in atlases {
        assert_eq!(validate(&atlas.svg).status, "PASS");
        let asset = engine
            .create_asset(project.id, "Atlas", &atlas.svg)
            .unwrap();
        let png = engine.render(asset.id, None).unwrap();
        let pixmap = Pixmap::load_png(&png.path).unwrap();
        assert_eq!([pixmap.width(), pixmap.height()], atlas.dimensions);
        for frame in atlas.frames {
            let mut count = 0;
            for y in frame.rect[1]..frame.rect[1] + 128 {
                for x in frame.rect[0]..frame.rect[0] + 128 {
                    let a = pixmap.pixel(x, y).unwrap().alpha();
                    if a > 0 {
                        count += 1;
                    }
                    if x % 128 < 2 || y % 128 < 2 || x % 128 > 125 || y % 128 > 125 {
                        assert_eq!(
                            a, 0,
                            "atlas cell bleed: {} {} at {x},{y}",
                            frame.clip, frame.index
                        );
                    }
                }
            }
            assert!(count > 10, "empty {} {}", frame.clip, frame.index);
        }
    }
}
