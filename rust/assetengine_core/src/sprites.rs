//! Deterministic vector characters, authored as editable articulated parts.
//! No model calls, external images, fonts or external renderer processes.
use crate::{Error, Result};
use serde::{Deserialize, Serialize};
use std::f32::consts::TAU;
use std::fmt::Write;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Archetype {
    Knight,
    ElfRanger,
    FireMage,
    DwarfGuardian,
    OrcRogue,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct SpriteSpec {
    pub archetype: Archetype,
    #[serde(default = "default_size")]
    pub frame_size: u32,
}
fn default_size() -> u32 {
    128
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SpriteFrame {
    pub index: u32,
    pub x: u32,
    pub y: u32,
    pub width: u32,
    pub height: u32,
    pub duration_ms: u32,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SpriteAnimation {
    pub name: String,
    pub row: u32,
    pub looping: bool,
    pub frames: Vec<SpriteFrame>,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct SpriteMetadata {
    pub schema_version: u32,
    pub generator: String,
    pub spec: SpriteSpec,
    pub sheet_width: u32,
    pub sheet_height: u32,
    pub columns: u32,
    pub rows: u32,
    pub pivot: [f32; 2],
    pub facing: String,
    pub ability: String,
    pub animations: Vec<SpriteAnimation>,
}
pub struct SpriteSheet {
    pub svg: String,
    pub metadata: SpriteMetadata,
}

const INK: &str = "#172132";
const SKIN: &str = "#e8b48d";

pub(crate) fn character_fragment(archetype: Archetype, row: u32, frame: u32) -> String {
    let mut draw = Draw(String::new());
    character(&mut draw, archetype, row.min(3), frame % 8);
    draw.0
}

struct Draw(String);
impl Draw {
    fn path(&mut self, d: &str, fill: &str) {
        write!(self.0,"<path d=\"{d}\" fill=\"{fill}\" stroke=\"{INK}\" stroke-width=\"2\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>").unwrap();
    }
    fn line(&mut self, d: &str, color: &str, width: f32) {
        write!(self.0,"<path d=\"{d}\" fill=\"none\" stroke=\"{color}\" stroke-width=\"{width}\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>").unwrap();
    }
    fn ellipse(&mut self, x: f32, y: f32, rx: f32, ry: f32, color: &str) {
        write!(
            self.0,
            "<ellipse cx=\"{x:.2}\" cy=\"{y:.2}\" rx=\"{rx:.2}\" ry=\"{ry:.2}\" fill=\"{color}\"/>"
        )
        .unwrap();
    }
    fn group(&mut self, transform: &str) {
        write!(self.0, "<g transform=\"{transform}\">").unwrap();
    }
    fn end(&mut self) {
        self.0.push_str("</g>");
    }
    fn limb(&mut self, x: f32, y: f32, angle: f32, fill: &str, hand: &str) {
        self.group(&format!("translate({x} {y}) rotate({angle:.2})"));
        self.path("M-5 0Q-8 9-5 18L4 19 6 3Z", fill);
        self.path("M-5 16Q-7 24-1 25Q6 25 5 18Z", hand);
        self.end();
    }
}

pub fn generate_sprite_sheet(spec: SpriteSpec) -> Result<SpriteSheet> {
    if ![64, 128, 256].contains(&spec.frame_size) {
        return Err(Error::Invalid(
            "sprite frame_size must be 64, 128 or 256".into(),
        ));
    }
    let size = spec.frame_size;
    let scale = size as f32 / 128.;
    let mut out = Draw(format!(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"{}\" height=\"{}\" viewBox=\"0 0 {} {}\"><title>AssetEngine fantasy sprite sheet</title>",
        size * 8,
        size * 4,
        size * 8,
        size * 4
    ));
    let mut animations = Vec::new();
    for row in 0..4 {
        let mut frames = Vec::new();
        for col in 0..8 {
            out.group(&format!(
                "translate({} {}) scale({scale}) translate(64 109) scale(0.84)",
                col * size,
                row * size
            ));
            character(&mut out, spec.archetype, row, col);
            out.end();
            frames.push(SpriteFrame {
                index: row * 8 + col,
                x: col * size,
                y: row * size,
                width: size,
                height: size,
                duration_ms: match row {
                    0 => 140,
                    1 => 85,
                    2 => 90,
                    _ => 110,
                },
            });
        }
        animations.push(SpriteAnimation {
            name: ["idle", "walk", "attack", "ability"][row as usize].into(),
            row,
            looping: row < 2,
            frames,
        });
    }
    out.0.push_str("</svg>");
    let ability = match spec.archetype {
        Archetype::Knight => "aegis_guard",
        Archetype::ElfRanger => "wind_volley",
        Archetype::FireMage => "flame_orb",
        Archetype::DwarfGuardian => "earth_shock",
        Archetype::OrcRogue => "shadow_blades",
    };
    Ok(SpriteSheet {
        svg: out.0,
        metadata: SpriteMetadata {
            schema_version: 1,
            generator: "assetengine.procedural.fantasy_sprites/v1".into(),
            spec,
            sheet_width: size * 8,
            sheet_height: size * 4,
            columns: 8,
            rows: 4,
            pivot: [64. * scale, 109. * scale],
            facing: "front-three-quarter-right; one direction".into(),
            ability: ability.into(),
            animations,
        },
    })
}

fn character(d: &mut Draw, archetype: Archetype, row: u32, frame: u32) {
    let phase = frame as f32 / 8.;
    let wave = (phase * TAU).sin();
    let attack = (phase * std::f32::consts::PI).sin();
    let walking = row == 1;
    let striking = row == 2;
    let ability = row == 3;
    let stride = if walking { wave * 20. } else { wave * 1.5 };
    let bob = if walking {
        -(wave * 2.).abs()
    } else {
        wave * 1.2
    };
    let lean = if striking { attack * 7. } else { 0. };
    let (cloth, dark, trim, skin) = match archetype {
        Archetype::Knight => ("#5399be", "#234864", "#efce7b", SKIN),
        Archetype::ElfRanger => ("#509b70", "#254b48", "#d8bc75", SKIN),
        Archetype::FireMage => ("#8f64b5", "#49376f", "#ffba63", SKIN),
        Archetype::DwarfGuardian => ("#ba6c4e", "#653e3d", "#e9b86d", SKIN),
        Archetype::OrcRogue => ("#596077", "#2f344a", "#e18576", "#8ebd83"),
    };
    let dwarf = matches!(archetype, Archetype::DwarfGuardian);
    // Ground anchors are fixed for every cell, including ability frames.
    d.ellipse(0., 1., 22., 4., "#17213230");
    d.group(&format!("translate({lean:.2} {bob:.2})"));
    // Back silhouette and equipment.
    if !dwarf {
        d.path(
            &format!(
                "M-17-51Q-31-24 {}-8L{}-4Q27-19 16-51Z",
                -26. + wave * 2.,
                23. + wave * 3.
            ),
            dark,
        );
        d.line("M-18-43-22-14M15-39 21-12", cloth, 1.5);
    }
    if matches!(archetype, Archetype::ElfRanger) {
        d.group("translate(-19 -48) rotate(-18)");
        d.path("M-6-21H6V15Q0 19-6 15Z", "#8a5c45");
        for x in [-4., 0., 4.] {
            d.line(&format!("M{x}-12V-35"), "#d5c2a0", 1.5);
            d.path(&format!("M{x}-32l-3-5 3 1 3-3v6Z"), "#d8c283");
        }
        d.end();
    }
    // Boots: independent rotations give actual footfall, not whole-body translation.
    for (x, sign) in [(-10., 1.), (10., -1.)] {
        let lift = if walking {
            -((phase * TAU).cos() * sign).max(0.) * 3.
        } else {
            0.
        };
        d.group(&format!(
            "translate({x} {:.2}) rotate({:.2})",
            -18. + lift,
            stride * sign
        ));
        d.path("M-6-3H6L7 11 10 15Q11 18 7 18H-7L-8 12Z", dark);
        d.path("M-6 8H6V12H-6Z", cloth);
        d.line("M-4 16H7", trim, 1.5);
        d.end();
    }
    // Torso, collar, layered fabric and utility belt.
    if matches!(archetype, Archetype::FireMage) {
        d.path("M-15-51 14-51 23-10Q3-3-23-10Z", cloth);
        d.path("M-3-47 5-47 13-9 1-8Z", dark);
        d.line("M-18-12Q0-6 18-12", trim, 2.);
        d.line("M-10-38-15-18M10-33 15-17", "#ae8acc", 1.5);
    } else if dwarf {
        d.path("M-22-48 21-48 25-19Q0-11-25-19Z", cloth);
        d.path("M-18-43H18V-22H-18Z", "#798b91");
        d.line("M-12-40V-24M-4-40V-24M4-40V-24M12-40V-24", "#a7b5b0", 2.);
    } else {
        d.path("M-16-52 15-52 19-23 13-13H-16L-20-23Z", cloth);
        d.path("M-14-48-5-46-9-20-17-22Z", dark);
        d.line("M-3-44 7-42 12-26", trim, 1.5);
    }
    if matches!(archetype, Archetype::Knight) {
        d.path("M-13-46 0-49 14-45 13-29 0-24-13-29Z", "#a6c6d4");
        d.path("M0-46 10-43 9-32 0-28Z", "#d9edf0");
        d.path("M-3-41H3V-36H7V-32H3V-27H-3V-32H-7V-36H-3Z", trim);
    }
    if matches!(archetype, Archetype::ElfRanger | Archetype::OrcRogue) {
        d.path("M-12-49-17-43 12-21 17-25Z", "#8a6249");
        d.line("M-10-44 12-26", trim, 1.5);
    }
    d.path("M-18-22 17-22 17-16-18-16Z", "#4d3940");
    d.path("M-3-23H5V-15H-3Z", trim);
    d.path("M-16-17-8-17-7-6Q-12-3-17-6Z", "#825e49");
    // Shoulder guards and articulated arms.
    let arm_swing = if walking {
        stride
    } else if striking {
        attack * 22.
    } else {
        wave * 3.
    };
    d.limb(
        -20.,
        if dwarf { -43. } else { -48. },
        arm_swing,
        cloth,
        skin,
    );
    if matches!(archetype, Archetype::Knight | Archetype::DwarfGuardian) {
        d.path("M-24-51Q-14-55-12-44L-24-41-28-44Z", "#a9c4ce");
    }
    // Face and class-defining head silhouette.
    let head_y = if dwarf { -57. } else { -66. };
    d.group(&format!("translate(0 {head_y})"));
    if matches!(archetype, Archetype::ElfRanger | Archetype::OrcRogue) {
        d.path("M-13-4-23-11-19 3-12 5Z", skin);
        d.path("M13-4 24-12 20 3 12 5Z", skin);
    }
    d.path("M-14-14Q-2-24 12-14L16-2Q17 16 3 20Q-11 19-15 8Z", skin);
    d.path(
        "M-13-10Q-6-14-3-15L-8 9-13 5Z",
        if matches!(archetype, Archetype::OrcRogue) {
            "#71916b"
        } else {
            "#c98e70"
        },
    );
    let blink = row == 0 && frame == 5;
    if blink {
        d.line("M-6 2H-2M6 2H10", INK, 2.);
    } else {
        d.ellipse(-4., 1., 2., 2.7, INK);
        d.ellipse(8., 1., 2., 2.7, INK);
        d.ellipse(-3.5, 0.3, 0.7, 0.8, "#f7f0d6");
        d.ellipse(8.5, 0.3, 0.7, 0.8, "#f7f0d6");
    }
    d.line("M1 5 0 8 3 8", "#ad7866", 1.2);
    match archetype {
        Archetype::Knight => {
            d.path(
                "M-17 0-18-14Q-12-25 0-25Q16-25 18-13L16 0 11-5 10-15-9-15-11-4Z",
                "#a6c6d4",
            );
            d.path("M-2-27H4V-14H-2Z", trim);
            d.path("M-2-25Q-14-38-19-24L-10-21Z", "#d3546a");
            d.line("M-11 11Q1 17 10 11", "#8f5a50", 1.5);
        }
        Archetype::ElfRanger => {
            d.path(
                "M-18 3Q-25-19-4-29L13-23Q26-13 18 5L12-5 8-17-8-15-13-4Z",
                dark,
            );
            d.line("M-18-7Q-16-24-4-26L12-21", cloth, 3.);
            d.path("M-3-21Q1-31 10-29Q9-23-3-21Z", trim);
            d.line("M1 12 7 11", "#8f5a50", 1.5);
        }
        Archetype::FireMage => {
            d.path("M-25-14Q-6-21 22-13L23-8Q0-4-25-9Z", dark);
            d.path("M-16-15-8-39 5-37 15-14Z", cloth);
            d.path("M-8-39 10-41 17-34 5-35Z", cloth);
            d.line("M-14-15Q0-12 13-14", trim, 3.);
            d.path(
                "M-12 8Q-9 23-3 23L-1 13 3 23Q10 21 13 7L6 13 1 11-4 13Z",
                "#e8d9c6",
            );
        }
        Archetype::DwarfGuardian => {
            d.path(
                "M-19 5Q-23 26-9 35L1 39 14 32Q23 21 16 4L7 14 0 9-6 14Z",
                "#a65d3e",
            );
            d.line(
                "M-12 14-10 27M-4 18-3 32M6 18 6 32M13 14 13 26",
                "#e49d65",
                2.,
            );
            d.path("M-8 29H-1V34H-8ZM6 28H12V33H6Z", trim);
            d.path(
                "M-21-1-21-16Q0-33 20-16V-1L12-5 10-15H-11L-13-4Z",
                "#81989f",
            );
            d.path(
                "M-21-12Q-34-16-29-29L-23-21-16-20ZM19-12Q33-16 27-29L23-22 15-20Z",
                "#dfc69a",
            );
            d.path("M-4-25H4V-9H-4Z", trim);
        }
        Archetype::OrcRogue => {
            d.path(
                "M-16-4-20-13-10-14-8-25 1-20 10-27 13-16 19-13 16-2 8-10-4-10Z",
                dark,
            );
            d.path("M-9 12-7 5-2 13ZM7 13 12 4 12 13Z", "#f5e6ba");
            d.line("M-8-3-1-2M6-3 12-5", INK, 2.);
            d.path("M-13 15Q0 21 14 14L16 21Q0 28-16 21Z", "#bd5c64");
        }
    }
    d.end();
    // Front arm plus equipment has its own joint, separate from the torso.
    let weapon_angle = if striking {
        -65. + attack * 115.
    } else if ability {
        -25. + wave * 10.
    } else if dwarf {
        30. + arm_swing * 0.4
    } else {
        -10. + arm_swing * 0.4
    };
    d.group(&format!("translate(23 -42) rotate({weapon_angle:.2})"));
    d.path("M-5-5H5L6 12Q1 18-5 12Z", cloth);
    d.path("M-4 9Q-8 17-2 19L5 17 5 10Z", skin);
    match archetype {
        Archetype::Knight => {
            d.path("M-2 9-4-26 1-37 6-26 4 9Z", "#cfebed");
            d.line("M1-28V6", "#7897ac", 1.5);
            d.path("M-9 6H10V10H-9Z", trim);
            d.path("M-2 11H4V22H-2Z", "#6e4b40");
        }
        Archetype::ElfRanger => {
            d.line("M0-33Q27-7 1 26", "#d9b47b", 4.);
            d.line("M0-33 4-2 1 26", "#e3d6b2", 1.);
            let pull = if striking { attack * 7. } else { 0. };
            d.line(&format!("M{} 0H29", -9. - pull), "#dfceab", 1.7);
            d.path("M30 0 24-3V3Z", "#c5e0db");
        }
        Archetype::FireMage => {
            d.path("M-3 28-3-38 3-38 3 28Z", "#9a6047");
            d.path("M-9-32-11-42-5-50 0-42 6-49 11-40 8-32Z", trim);
            d.ellipse(0., -38., 6., 8., "#ff754e");
            d.ellipse(0., -40., 3., 4., "#ffe7a3");
        }
        Archetype::DwarfGuardian => {
            d.path("M-3 22-3-24 3-24 3 22Z", "#7d5845");
            d.path("M-16-40H16L19-33V-18L14-14H-16L-20-20V-33Z", "#8da9b4");
            d.path("M-13-36H12V-21H-13Z", "#c0d6d7");
            d.path("M-3-39H3V-16H-3Z", trim);
            d.line("M-10-30-5-33-5-24-10-27M7-33V-24", INK, 1.5);
        }
        Archetype::OrcRogue => {
            d.path("M-3 6-5-13 1-24 5-12 3 6Z", "#d4e3e2");
            d.path("M-7 5H7V9H-7Z", trim);
            d.line("M0 11V19", "#7d514f", 4.);
        }
    }
    d.end();
    // Shield occupies the foreground, preserving the knight's readable silhouette.
    if matches!(archetype, Archetype::Knight) {
        let raise = if ability { -attack * 8. } else { 0. };
        d.group(&format!(
            "translate(-23 {:.2}) rotate({:.2})",
            -29. + raise,
            wave * 3.
        ));
        d.path("M-13-15 0-19 13-15 11 4Q6 13 0 17Q-7 13-12 4Z", trim);
        d.path("M-9-12 0-15 9-12 8 2Q5 9 0 12Q-5 8-8 2Z", cloth);
        d.line("M0-9V6M-5-3H5", "#e7eff0", 2.5);
        d.end();
    }
    if matches!(archetype, Archetype::OrcRogue) {
        d.group(&format!(
            "translate(-26 -28) rotate({:.2})",
            -20. - arm_swing
        ));
        d.path("M-2 8-5-9 0-20 5-8 2 8Z", "#a9c2c7");
        d.line("M-6 7H6", trim, 3.);
        d.end();
    }
    // Effects vary per action frame and stay inside each 128x128 cell.
    if striking {
        let opacity = 0.2 + attack * 0.55;
        write!(d.0, "<g opacity=\"{opacity:.2}\">").unwrap();
        if frame > 1 && frame < 7 {
            d.line(
                &format!("M27-75Q{}-62 46-20", 44. + attack * 9.),
                trim,
                2. + attack * 2.,
            );
            d.line("M32-70Q49-54 48-34", "#fff0c0", 1.);
        }
        d.end();
    }
    if ability {
        effect(d, archetype, phase, attack);
    }
    d.end();
}

fn effect(d: &mut Draw, archetype: Archetype, phase: f32, strength: f32) {
    match archetype {
        Archetype::Knight => {
            d.ellipse(
                -24.,
                -30.,
                18. + strength * 2.,
                25. + strength * 2.,
                "#90e6fa20",
            );
            d.line("M-42-41Q-50-19-32-4", "#9de8f5", 1. + strength * 1.5);
        }
        Archetype::ElfRanger => {
            for i in 0..3 {
                let x = 22. + phase * 18. - i as f32 * 5.;
                let y = -64. + i as f32 * 12.;
                d.line(&format!("M{x} {y}h15"), "#d8edb0", 1.4);
                d.path(&format!("M{} {y}l-5-3v6Z", x + 18.), "#e8ffd5");
            }
        }
        Archetype::FireMage => {
            let x = 39.;
            let y = -65.;
            let r = 8. + strength * 5.;
            d.ellipse(x, y, r + 5., r + 5., "#ff92442a");
            d.group(&format!("translate({x} {y}) scale({})", r / 10.));
            d.path("M-10 0Q-11-9-2-18L1-9 5-13Q18-1 10 7Q0 19-10 0Z", "#ff784b");
            d.end();
            d.ellipse(x, y + 3., r * 0.5, r * 0.7, "#ffd97f");
            d.ellipse(x - 2., y + 2., r * 0.23, r * 0.4, "#fff5cf");
        }
        Archetype::DwarfGuardian => {
            d.line(
                &format!("M-39 0Q0 {} 40 0", -10. - strength * 5.),
                "#ebbe7a",
                1. + strength * 2.,
            );
            for sign in [-1., 1.] {
                let x = sign * (25. + phase * 14.);
                d.path(&format!("M{x} 0l-4-9 6-4 3 10Z"), "#a4927b");
            }
        }
        Archetype::OrcRogue => {
            for i in 0..3 {
                let angle = phase * TAU + i as f32 * 2.;
                let x = angle.cos() * 36.;
                let y = -35. + angle.sin() * 20.;
                d.ellipse(x, y, 5. + strength * 3., 3. + strength * 3., "#b89ce04a");
                d.line(&format!("M{} {}l6-8", x - 2., y + 3.), "#d0b6f4", 1.4);
            }
        }
    }
}
