use super::art::{circle, effect_fragment, ellipse, line};
use super::{CombatPose, CombatReplay, EffectKind, validate_replay};
use crate::{Artifact, Engine, Error, Result, sprites::character_fragment, svg};
use std::fmt::Write;
use uuid::Uuid;

pub fn render_combat_frame(replay: &CombatReplay, tick: u32) -> Result<String> {
    validate_replay(replay)?;
    if tick as usize >= replay.snapshots.len() {
        return Err(Error::Invalid(
            "combat frame tick is outside the replay".into(),
        ));
    }
    Ok(scene(replay, tick as usize, 640, 360))
}

fn scene(replay: &CombatReplay, index: usize, width: u32, height: u32) -> String {
    let snapshot = &replay.snapshots[index];
    let mut s = String::from(
        "<rect width=\"640\" height=\"360\" fill=\"#111b30\"/><path d=\"M0 120 75 90 145 108 250 65 360 110 455 73 560 105 640 82V230H0Z\" fill=\"#20354a\"/><path d=\"M0 160 120 140 245 166 370 134 510 154 640 132V360H0Z\" fill=\"#35464e\"/><rect y=\"204\" width=\"640\" height=\"156\" fill=\"#3c484c\"/>",
    );
    for y in (214..360).step_by(24) {
        s += &line(&format!("M0 {y}H640"), "#485459", 1.);
        for x in (0..640).step_by(64) {
            s += &line(
                &format!("M{} {y}v24", x + if y % 48 == 22 { 32 } else { 0 }),
                "#485459",
                1.,
            );
        }
    }
    for x in [35, 600] {
        write!(s,"<rect x=\"{x}\" y=\"92\" width=\"15\" height=\"116\" rx=\"3\" fill=\"#536267\"/><rect x=\"{}\" y=\"85\" width=\"27\" height=\"12\" rx=\"3\" fill=\"#6e7a7a\"/>",x-6).unwrap();
        s += &circle(x as f32 + 7., 121., 3., "#74dfde");
    }
    s += &ellipse(320., 278., 129., 43., "#64747620");
    s += "<ellipse cx=\"320\" cy=\"278\" rx=\"129\" ry=\"43\" fill=\"none\" stroke=\"#78908d\" stroke-width=\"2\" opacity=\"0.5\"/>";
    for e in &snapshot.effects {
        if e.kind == EffectKind::Shockwave {
            write!(
                s,
                "<g transform=\"translate({} {})\">{}</g>",
                e.position.x,
                e.position.y,
                effect_fragment(
                    e.kind,
                    snapshot.tick.saturating_sub(e.started) as f32 / e.duration as f32
                )
            )
            .unwrap();
        }
    }
    let mut fighters: Vec<_> = snapshot.fighters.iter().collect();
    fighters.sort_by_key(|f| (f.position.y, &f.id));
    for f in fighters {
        let elapsed = snapshot.tick.saturating_sub(f.pose_started);
        let (row, frame) = match f.pose {
            CombatPose::Walk => (1, elapsed / 2 % 8),
            CombatPose::Attack => (2, (elapsed / 2).min(7)),
            CombatPose::Ability => (3, elapsed / 2 % 8),
            _ => (0, snapshot.tick / 3 % 8),
        };
        let (angle, dy) = match f.pose {
            CombatPose::Dead => (88., -12.),
            CombatPose::Hurt => (-10., 0.),
            CombatPose::Dodge => (-24., -3.),
            _ => (0., 0.),
        };
        let color = team_color(f.team);
        s += &ellipse(
            f.position.x as f32,
            f.position.y as f32 + 2.,
            24.,
            6.,
            color,
        );
        write!(s,"<g transform=\"translate({} {}) scale({} 1) translate(0 {dy}) scale(0.82) rotate({angle} 0 -30)\" opacity=\"{}\">{}</g>",f.position.x,f.position.y,f.facing,if f.health==0 {"0.45"}else{"1"},character_fragment(f.archetype,row,frame)).unwrap();
        if f.guard_until > snapshot.tick {
            write!(
                s,
                "<g transform=\"translate({} {}) scale(0.9)\">{}</g>",
                f.position.x,
                f.position.y - 42,
                effect_fragment(EffectKind::Shield, 0.2)
            )
            .unwrap();
        }
        if f.health > 0 {
            write!(s,"<rect x=\"{}\" y=\"{}\" width=\"46\" height=\"5\" rx=\"2\" fill=\"#162230\"/><rect x=\"{}\" y=\"{}\" width=\"{:.2}\" height=\"5\" rx=\"2\" fill=\"{}\"/>",f.position.x-23,f.position.y-108,f.position.x-23,f.position.y-108,46.*f.health as f32/f.max_health as f32,color).unwrap();
        }
    }
    for p in &snapshot.projectiles {
        write!(
            s,
            "<g transform=\"translate({} {}) scale(0.35)\">{}</g>",
            p.position.x,
            p.position.y - 46,
            effect_fragment(p.effect, 0.3)
        )
        .unwrap();
    }
    for e in &snapshot.effects {
        if e.kind != EffectKind::Shockwave {
            write!(
                s,
                "<g transform=\"translate({} {}) scale(0.8)\">{}</g>",
                e.position.x,
                e.position.y - 40,
                effect_fragment(
                    e.kind,
                    snapshot.tick.saturating_sub(e.started) as f32 / e.duration as f32
                )
            )
            .unwrap();
        }
    }
    // Clock and team health use vector bars, with no font dependency.
    let progress = index as f32 / (replay.snapshots.len() - 1) as f32;
    s.push_str("<rect x=\"20\" y=\"17\" width=\"600\" height=\"5\" rx=\"2\" fill=\"#304158\"/>");
    write!(
        s,
        "<rect x=\"20\" y=\"17\" width=\"{:.2}\" height=\"5\" rx=\"2\" fill=\"#a7ded4\"/>",
        600. * progress
    )
    .unwrap();
    for team in 0..4 {
        let total: u32 = snapshot
            .fighters
            .iter()
            .filter(|f| f.team == team)
            .map(|f| f.max_health)
            .sum();
        if total == 0 {
            continue;
        }
        let hp: u32 = snapshot
            .fighters
            .iter()
            .filter(|f| f.team == team)
            .map(|f| f.health)
            .sum();
        let x = 20 + team as i32 * 155;
        write!(s,"<rect x=\"{x}\" y=\"34\" width=\"135\" height=\"8\" rx=\"3\" fill=\"#25354b\"/><rect x=\"{x}\" y=\"34\" width=\"{:.2}\" height=\"8\" rx=\"3\" fill=\"{}\"/>",135.*hp as f32/total as f32,team_color(team)).unwrap();
    }
    format!(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"{width}\" height=\"{height}\" viewBox=\"0 0 640 360\">{s}</svg>"
    )
}

fn team_color(team: u8) -> &'static str {
    ["#6cd5d0", "#f19c8e", "#c6a1ee", "#e4cf7e"][team as usize % 4]
}

pub fn export_combat_bundle(
    engine: &Engine,
    asset: Uuid,
    revision: Option<Uuid>,
) -> Result<Vec<Artifact>> {
    let revision = engine.document(asset, revision)?.id;
    engine.require_design_review(asset, Some(revision))?;
    let mut artifacts = export_combat_preview(engine, asset, Some(revision))?;
    for a in &mut artifacts {
        a.quality_state = "REVIEWED".into();
    }
    Ok(artifacts)
}

pub fn export_combat_preview(
    engine: &Engine,
    asset: Uuid,
    revision: Option<Uuid>,
) -> Result<Vec<Artifact>> {
    let doc = engine.document(asset, revision)?;
    let replay = engine.combat_replay(asset, Some(doc.id))?;
    let json = serde_json::to_vec_pretty(&replay)?;
    let mut gif_bytes = Vec::new();
    {
        let mut encoder = gif::Encoder::new(&mut gif_bytes, 480, 270, &[]).map_err(gif_error)?;
        encoder
            .set_repeat(gif::Repeat::Infinite)
            .map_err(gif_error)?;
        let mut frames: Vec<_> = (0..replay.snapshots.len()).step_by(2).collect();
        if frames.last().copied() != Some(replay.snapshots.len() - 1) {
            frames.push(replay.snapshots.len() - 1);
        }
        for index in frames {
            let png = svg::render(&scene(&replay, index, 480, 270))?;
            let pixmap = resvg::tiny_skia::Pixmap::decode_png(&png)
                .map_err(|e| Error::Invalid(e.to_string()))?;
            let mut rgba = pixmap.data().to_vec(); // Arena is opaque, so premultiplication does not change channels.
            let mut frame = gif::Frame::from_rgba_speed(480, 270, &mut rgba, 20);
            frame.delay = if index == replay.snapshots.len() - 1 {
                70
            } else {
                10
            };
            encoder.write_frame(&frame).map_err(gif_error)?;
        }
    }
    let poster_index = replay
        .events
        .iter()
        .find(|e| e.kind == "combo")
        .map(|e| e.tick as usize + 1)
        .unwrap_or(replay.snapshots.len() / 2)
        .min(replay.snapshots.len() - 1);
    let poster_svg = scene(&replay, poster_index, 640, 360);
    let poster = svg::render(&poster_svg)?;
    let html = viewer(&replay)?;
    Ok(vec![
        engine.write_artifact(doc.id, "json", "application/json", &json)?,
        engine.write_artifact(doc.id, "gif", "image/gif", &gif_bytes)?,
        engine.write_artifact(doc.id, "png", "image/png", &poster)?,
        engine.write_artifact(doc.id, "svg", "image/svg+xml", poster_svg.as_bytes())?,
        engine.write_artifact(doc.id, "html", "text/html", html.as_bytes())?,
    ])
}

fn gif_error(error: gif::EncodingError) -> Error {
    Error::Invalid(format!("GIF encoding failed: {error}"))
}

fn base64(bytes: &[u8]) -> String {
    const CHARS: &[u8] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    let mut out = String::with_capacity(bytes.len().div_ceil(3) * 4);
    for chunk in bytes.chunks(3) {
        let n = (u32::from(chunk[0]) << 16)
            | (u32::from(*chunk.get(1).unwrap_or(&0)) << 8)
            | u32::from(*chunk.get(2).unwrap_or(&0));
        out.push(CHARS[((n >> 18) & 63) as usize] as char);
        out.push(CHARS[((n >> 12) & 63) as usize] as char);
        out.push(if chunk.len() > 1 {
            CHARS[((n >> 6) & 63) as usize] as char
        } else {
            '='
        });
        out.push(if chunk.len() > 2 {
            CHARS[(n & 63) as usize] as char
        } else {
            '='
        });
    }
    out
}

fn viewer(replay: &CombatReplay) -> Result<String> {
    let mut sprites = std::collections::BTreeMap::new();
    for f in &replay.spec.fighters {
        let key = serde_json::to_value(f.archetype)?
            .as_str()
            .unwrap()
            .to_owned();
        if let std::collections::btree_map::Entry::Vacant(entry) = sprites.entry(key) {
            let sheet = crate::generate_sprite_sheet(crate::SpriteSpec {
                archetype: f.archetype,
                frame_size: 128,
            })?;
            entry.insert(format!(
                "data:image/png;base64,{}",
                base64(&svg::render(&sheet.svg)?)
            ));
        }
    }
    let payload = serde_json::json!({"replay":replay,"sprites":sprites})
        .to_string()
        .replace('<', "\\u003c")
        .replace('>', "\\u003e")
        .replace('&', "\\u0026");
    Ok(include_str!("viewer.html").replace("__ASSETENGINE_DATA__", &payload))
}
