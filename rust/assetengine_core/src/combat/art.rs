use super::{EffectKind, WeaponKind, combat_catalog};
use crate::{Archetype, sprites::character_fragment};
use serde::{Deserialize, Serialize};
use std::f32::consts::TAU;
use std::fmt::Write;

#[derive(Debug, Clone, Copy, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum MotionKind {
    Idle,
    Walk,
    Run,
    Jump,
    Dash,
    Dodge,
    Guard,
    Hurt,
    Fall,
    Victory,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct AtlasFrame {
    pub clip: String,
    pub index: u32,
    pub rect: [u32; 4],
    pub duration_ms: u32,
}
pub struct CombatAtlas {
    pub svg: String,
    pub frames: Vec<AtlasFrame>,
    pub pivot: [u32; 2],
    pub dimensions: [u32; 2],
}

pub(crate) fn svg_root(width: u32, height: u32, body: &str) -> String {
    format!(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"{width}\" height=\"{height}\" viewBox=\"0 0 {width} {height}\">{body}</svg>"
    )
}
pub(crate) fn line(d: &str, color: &str, width: f32) -> String {
    format!(
        "<path d=\"{d}\" fill=\"none\" stroke=\"{color}\" stroke-width=\"{width:.2}\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>"
    )
}
pub(crate) fn path(d: &str, color: &str) -> String {
    format!(
        "<path d=\"{d}\" fill=\"{color}\" stroke=\"#172132\" stroke-width=\"2\" stroke-linejoin=\"round\"/>"
    )
}
pub(crate) fn circle(x: f32, y: f32, r: f32, color: &str) -> String {
    format!("<circle cx=\"{x:.2}\" cy=\"{y:.2}\" r=\"{r:.2}\" fill=\"{color}\"/>")
}
pub(crate) fn ellipse(x: f32, y: f32, rx: f32, ry: f32, color: &str) -> String {
    format!("<ellipse cx=\"{x:.2}\" cy=\"{y:.2}\" rx=\"{rx:.2}\" ry=\"{ry:.2}\" fill=\"{color}\"/>")
}

pub(crate) fn effect_fragment(kind: EffectKind, progress: f32) -> String {
    let p = progress.clamp(0., 1.);
    let r = 8. + p * 35.;
    let mut s = String::new();
    write!(s, "<g opacity=\"{:.2}\">", (1. - p * 0.8).max(0.)).unwrap();
    match kind {
        EffectKind::Slash => {
            s += &format!("<g transform=\"rotate({:.2})\">", -50. + p * 100.);
            s += &path("M-32 22Q-8-48 38-22Q5-27-32 22Z", "#ffe6a3");
            s += &line("M-27 18Q-5-38 30-23", "#fff9df", 2.);
            s.push_str("</g>");
        }
        EffectKind::Fire => {
            s += &circle(0., 0., r, "#ff7e3933");
            for i in 0..8 {
                let a = i as f32 * TAU / 8. + p;
                let x = a.cos() * r * 0.7;
                let y = a.sin() * r * 0.7;
                s += &format!(
                    "<g transform=\"translate({x:.2} {y:.2}) rotate({:.2})\">",
                    a.to_degrees() + 90.
                );
                s += &path("M-6 6Q-13-3 0-17L2-8Q15 2 6 8Q0 13-6 6Z", "#ff8753");
                s += &ellipse(0., 3., 3., 6., "#ffe69b");
                s.push_str("</g>");
            }
            s += &circle(0., 0., r * 0.4, "#fff1bb");
        }
        EffectKind::Spark => {
            for i in 0..10 {
                let a = i as f32 * TAU / 10.;
                let start = r * 0.4;
                let end = r;
                s += &line(
                    &format!(
                        "M{:.2} {:.2}L{:.2} {:.2}",
                        a.cos() * start,
                        a.sin() * start,
                        a.cos() * end,
                        a.sin() * end
                    ),
                    if i % 2 == 0 { "#ffd479" } else { "#e9ffff" },
                    2.5,
                );
            }
        }
        EffectKind::Shockwave => {
            s += &format!(
                "<ellipse rx=\"{r:.2}\" ry=\"{:.2}\" fill=\"none\" stroke=\"#eec78c\" stroke-width=\"3\"/>",
                r * 0.4
            );
            s += &format!(
                "<ellipse rx=\"{:.2}\" ry=\"{:.2}\" fill=\"none\" stroke=\"#aa8a72\" stroke-width=\"2\"/>",
                r * 0.7,
                r * 0.28
            );
            for i in 0..5 {
                let a = i as f32 * TAU / 5.;
                let x = a.cos() * r;
                let y = a.sin() * r * 0.5 - p * 8.;
                s += &path(&format!("M{x:.2} {y:.2}l-4-5 5-4 4 6Z"), "#af9174");
            }
        }
        EffectKind::Heal => {
            s += &circle(0., 0., r, "#62e2ac20");
            for i in 0..4 {
                let a = i as f32 * TAU / 4. + p * 2.;
                let x = a.cos() * r * 0.6;
                let y = a.sin() * r * 0.6;
                s += &line(
                    &format!("M{:.2} {y:.2}h10M{x:.2} {:.2}v10", x - 5., y - 5.),
                    "#98ffd2",
                    3.,
                );
            }
        }
        EffectKind::Shield => {
            s += &circle(0., 0., 32. + p * 4., "#5cd8ff25");
            s += &line("M0-38 29-20 29 15 0 35-29 15-29-20Z", "#9cecff", 2.5);
            s += &line("M0-20V17M-13-2H13", "#d4faff", 3.);
        }
        EffectKind::Smoke => {
            for i in 0..7 {
                let a = i as f32 * TAU / 7. + p * 0.3;
                let x = a.cos() * r * 0.6;
                let y = a.sin() * r * 0.5 - p * 10.;
                s += &circle(
                    x,
                    y,
                    7. + p * 9.,
                    if i % 2 == 0 { "#967bb657" } else { "#bcc4df57" },
                );
            }
        }
        EffectKind::Arrow => {
            let x = -30. + p * 50.;
            s += &line(&format!("M{:.2} 0H{:.2}", x - 18., x + 16.), "#d9bf82", 2.);
            s += &path(&format!("M{:.2} 0l-10-5v10Z", x + 21.), "#d0eeec");
            s += &line(
                &format!("M{:.2}-4l-6-5M{:.2} 4l-6 5", x - 12., x - 12.),
                "#c8e6bc",
                2.,
            );
        }
    }
    s.push_str("</g>");
    s
}

pub(crate) fn weapon_fragment(kind: WeaponKind) -> String {
    let mut s = String::new();
    match kind {
        WeaponKind::Sword => {
            s += &path("M-4 8-6-32 0-47 6-32 4 8Z", "#d5f0ef");
            s += &line("M0-35V7", "#8faebf", 2.);
            s += &path("M-13 8H13V13H-13Z", "#ebc67e");
            s += &path("M-3 14H3V35H-3Z", "#865c48");
            s += &circle(0., 38., 5., "#ebc67e");
        }
        WeaponKind::Bow => {
            s += &line("M-9-43Q39 0-9 43", "#bc8959", 7.);
            s += &line("M-9-43 0 0-9 43", "#f5dca1", 1.5);
            s += &line("M-28 0H31", "#dfcda3", 2.);
            s += &path("M38 0l-12-6v12Z", "#cdeae9");
        }
        WeaponKind::Staff => {
            s += &path("M-4 44-4-29H4V44Z", "#9b664e");
            s += &path("M-12-24-17-40-7-48 0-37 7-48 17-40 12-24Z", "#e7bc75");
            s += &ellipse(0., -35., 8., 11., "#ff8856");
            s += &ellipse(-2., -37., 3., 5., "#fff0b9");
        }
        WeaponKind::Hammer => {
            s += &path("M-4 42V-25H4V42Z", "#986c50");
            s += &path("M-23-41H23L28-34V-12L21-6H-23L-28-13V-34Z", "#88a6b1");
            s += &path("M-19-35H19V-13H-19Z", "#d2e2df");
            s += &path("M-4-40H4V-7H-4Z", "#e6bc75");
            s += &line("M-12-29-7-32-7-19-12-23M11-31V-19", "#344956", 2.);
        }
        WeaponKind::Daggers => {
            for sign in [-1., 1.] {
                s += &format!(
                    "<g transform=\"translate({} 0) rotate({})\">",
                    sign * 13.,
                    sign * 18.
                );
                s += &path("M-3 8-5-20 0-36 5-20 3 8Z", "#d1e7e4");
                s += &path("M-9 8H9V12H-9Z", "#e6b77d");
                s += &path("M-3 13H3V31H-3Z", "#976268");
                s.push_str("</g>");
            }
        }
    }
    s
}

pub fn generate_effect_atlas() -> CombatAtlas {
    let mut body = String::new();
    let mut frames = Vec::new();
    for (row, kind) in combat_catalog().effects.into_iter().enumerate() {
        let name = serde_json::to_value(kind)
            .unwrap()
            .as_str()
            .unwrap()
            .to_owned();
        for col in 0..8 {
            write!(
                body,
                "<g transform=\"translate({} {})\">{}</g>",
                col * 128 + 64,
                row * 128 + 64,
                effect_fragment(kind, col as f32 / 8.)
            )
            .unwrap();
            frames.push(AtlasFrame {
                clip: name.clone(),
                index: col,
                rect: [col * 128, row as u32 * 128, 128, 128],
                duration_ms: 70,
            });
        }
    }
    CombatAtlas {
        svg: svg_root(1024, 1024, &body),
        frames,
        pivot: [64, 64],
        dimensions: [1024, 1024],
    }
}

pub fn generate_weapon_atlas() -> CombatAtlas {
    let mut body = String::new();
    let mut frames = Vec::new();
    for (row, w) in combat_catalog().weapons.into_iter().enumerate() {
        let name = serde_json::to_value(w.kind)
            .unwrap()
            .as_str()
            .unwrap()
            .to_owned();
        for col in 0..8 {
            write!(
                body,
                "<g transform=\"translate({} {}) scale(0.8) rotate({})\">{}</g>",
                col * 128 + 64,
                row * 128 + 64,
                -65. + col as f32 * 18.,
                weapon_fragment(w.kind)
            )
            .unwrap();
            frames.push(AtlasFrame {
                clip: name.clone(),
                index: col,
                rect: [col * 128, row as u32 * 128, 128, 128],
                duration_ms: 80,
            });
        }
    }
    CombatAtlas {
        svg: svg_root(1024, 640, &body),
        frames,
        pivot: [64, 64],
        dimensions: [1024, 640],
    }
}

pub fn generate_motion_atlas(archetype: Archetype) -> CombatAtlas {
    let motions = [
        MotionKind::Idle,
        MotionKind::Walk,
        MotionKind::Run,
        MotionKind::Jump,
        MotionKind::Dash,
        MotionKind::Dodge,
        MotionKind::Guard,
        MotionKind::Hurt,
        MotionKind::Fall,
        MotionKind::Victory,
    ];
    let mut body = String::new();
    let mut frames = Vec::new();
    for (row, motion) in motions.into_iter().enumerate() {
        let name = serde_json::to_value(motion)
            .unwrap()
            .as_str()
            .unwrap()
            .to_owned();
        for col in 0..8 {
            let p = col as f32 / 7.;
            let wave = (p * std::f32::consts::PI).sin();
            let (sprite_row, sprite_col, dy, angle) = match motion {
                MotionKind::Idle => (0, col, 0., 0.),
                MotionKind::Walk => (1, col, 0., 0.),
                MotionKind::Run => (1, (col * 2) % 8, 0., 12.),
                MotionKind::Jump => (1, col, -wave * 25., -wave * 8.),
                MotionKind::Dash => (1, col, 0., 20. + wave * 4.),
                MotionKind::Dodge => (1, col, 0., -wave * 45.),
                MotionKind::Guard => (3, col, 0., 0.),
                MotionKind::Hurt => (0, col, 0., -wave * 16.),
                MotionKind::Fall => (0, col, -p * 12., p * 90.),
                MotionKind::Victory => (3, col, -wave * 10., -wave * 5.),
            };
            write!(body,"<g transform=\"translate({} {})\"><g transform=\"translate(0 {dy:.2}) scale(0.67) rotate({angle:.2} 0 -32)\">{}</g>",col*128+64,row*128+109,character_fragment(archetype,sprite_row,sprite_col)).unwrap();
            if matches!(motion, MotionKind::Dash | MotionKind::Dodge) {
                write!(
                    body,
                    "<g transform=\"translate(-20 -35) scale(0.5)\">{}</g>",
                    effect_fragment(EffectKind::Smoke, p)
                )
                .unwrap();
            }
            if matches!(motion, MotionKind::Guard) {
                write!(
                    body,
                    "<g transform=\"translate(0 -36) scale(0.7)\">{}</g>",
                    effect_fragment(EffectKind::Shield, p)
                )
                .unwrap();
            }
            body.push_str("</g>");
            frames.push(AtlasFrame {
                clip: name.clone(),
                index: col,
                rect: [col * 128, row as u32 * 128, 128, 128],
                duration_ms: if matches!(motion, MotionKind::Run | MotionKind::Dash) {
                    60
                } else {
                    90
                },
            });
        }
    }
    CombatAtlas {
        svg: svg_root(1024, 1280, &body),
        frames,
        pivot: [64, 109],
        dimensions: [1024, 1280],
    }
}
