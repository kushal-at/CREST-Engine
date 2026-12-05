//! Original shooter UI components. Typography is converted into portable vector paths.
mod icons;
mod typeface;
use crate::{Error, Result};
use icons::{icon, weapon};
use serde::{Deserialize, Serialize};
use typeface::{text, width};

pub const INK: &str = "#111A21";
pub const PANEL: &str = "#18252E";
pub const LINE: &str = "#40545F";
pub const WHITE: &str = "#EDF3F3";
pub const MUTED: &str = "#A1B2BA";
pub const AMBER: &str = "#FFC46B";
pub const ALLY: &str = "#70C6FF";
pub const ENEMY: &str = "#FF858B";
pub const HEALTH: &str = "#9ADABF";

#[derive(Debug, Clone, Copy, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum UiState {
    #[default]
    Normal,
    Hover,
    Pressed,
    Focus,
    Disabled,
    Active,
    Warning,
    Cooldown,
    Empty,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(deny_unknown_fields)]
pub struct UiSpec {
    pub component: String,
    #[serde(default)]
    pub state: UiState,
    #[serde(default)]
    pub preview: bool,
    #[serde(default)]
    pub no_text: bool,
}
#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct UiDefinition {
    pub id: String,
    pub family: String,
    pub dimensions: [u32; 2],
    pub nine_slice: Option<[u32; 4]>,
    pub states: Vec<UiState>,
    pub text_slots: serde_json::Value,
}
pub struct UiAsset {
    pub svg: String,
    pub definition: UiDefinition,
}

pub fn ui_catalog() -> Vec<UiDefinition> {
    let mut out = Vec::new();
    for name in icons::ICONS {
        out.push(def(&format!("icon_{name}"), "icon", 64, 64));
    }
    for name in icons::WEAPONS {
        out.push(def(&format!("weapon_{name}"), "weapon", 256, 96));
    }
    for (id, w, h) in [
        ("button_primary", 280, 64),
        ("button_secondary", 280, 64),
        ("button_danger", 280, 64),
        ("tab", 180, 52),
        ("input", 360, 64),
        ("dropdown", 360, 64),
        ("checkbox", 48, 48),
        ("toggle", 96, 48),
        ("slider", 360, 48),
        ("radio", 48, 48),
        ("keycap", 48, 48),
        ("panel", 512, 256),
        ("tooltip", 320, 92),
        ("toast", 400, 84),
        ("health", 304, 104),
        ("shield", 304, 76),
        ("ammo", 300, 112),
        ("ability", 96, 112),
        ("inventory_slot", 120, 112),
        ("weapon_card", 300, 172),
        ("killfeed", 440, 56),
        ("teammate", 300, 76),
        ("nameplate", 240, 64),
        ("objective", 320, 76),
        ("interaction", 360, 72),
        ("round_timer", 320, 88),
        ("xp_progress", 440, 64),
        ("rarity", 160, 40),
        ("crosshair", 128, 128),
        ("hitmarker", 128, 128),
        ("damage_direction", 256, 256),
        ("minimap", 256, 288),
        ("compass", 600, 56),
        ("scoreboard_row", 1080, 64),
        ("loading", 96, 96),
        ("rank_badge", 128, 128),
        ("combat_report", 440, 384),
        ("spectator", 420, 84),
        ("respawn", 420, 128),
        ("match_banner", 720, 160),
        ("damage_number", 128, 80),
        ("world_ping", 160, 120),
        ("quest_tracker", 400, 112),
        ("pickup", 400, 84),
        ("resource_counter", 320, 76),
        ("scrollbar", 24, 240),
        ("reticle_dot", 128, 128),
        ("reticle_circle", 128, 128),
        ("reticle_shotgun", 128, 128),
    ] {
        out.push(def(id, "component", w, h));
    }
    for id in [
        "hud_tactical",
        "hud_battle_royale",
        "armory",
        "inventory",
        "scoreboard",
        "settings",
        "pause",
        "lobby",
        "results",
        "style_board",
        "icon_atlas",
    ] {
        out.push(def(id, "screen", 1920, 1080));
    }
    out
}
fn def(id: &str, family: &str, w: u32, h: u32) -> UiDefinition {
    UiDefinition {
        id: id.into(),
        family: family.into(),
        text_slots: match id {
            "health" => {
                serde_json::json!([{"role":"value","x":42,"baseline":58,"size":54,"align":"left"},{"role":"maximum","x":135,"baseline":54,"size":18,"align":"left"},{"role":"label","x":0,"baseline":102,"size":15,"align":"left"}])
            }
            "ammo" => {
                serde_json::json!([{"role":"magazine","x":150,"baseline":56,"size":58,"align":"left"},{"role":"reserve","x":226,"baseline":53,"size":25,"align":"left"},{"role":"weapon_name","x":150,"baseline":83,"size":16,"align":"left"}])
            }
            "button_primary" | "button_secondary" | "button_danger" => {
                serde_json::json!([{"role":"label","x":140,"baseline":41,"size":24,"align":"center"}])
            }
            "round_timer" => {
                serde_json::json!([{"role":"ally_score","x":26,"baseline":57,"size":48,"align":"left"},{"role":"clock","x":160,"baseline":54,"size":36,"align":"center"},{"role":"enemy_score","x":251,"baseline":57,"size":48,"align":"left"}])
            }
            "input" | "dropdown" => {
                serde_json::json!([{"role":"value","x":20,"baseline":40,"size":22,"align":"left"}])
            }
            _ => serde_json::json!([]),
        },
        dimensions: [w, h],
        nine_slice: if id == "panel" {
            Some([12, 12, 12, 12])
        } else {
            None
        },
        states: match id {
            "button_primary" | "button_secondary" | "button_danger" => vec![
                UiState::Normal,
                UiState::Hover,
                UiState::Pressed,
                UiState::Focus,
                UiState::Disabled,
            ],
            "checkbox" | "radio" | "toggle" | "tab" => vec![
                UiState::Normal,
                UiState::Hover,
                UiState::Focus,
                UiState::Disabled,
                UiState::Active,
            ],
            "input" => vec![
                UiState::Normal,
                UiState::Hover,
                UiState::Focus,
                UiState::Disabled,
                UiState::Warning,
            ],
            "dropdown" | "slider" => vec![
                UiState::Normal,
                UiState::Hover,
                UiState::Focus,
                UiState::Disabled,
            ],
            "ability" => vec![
                UiState::Normal,
                UiState::Active,
                UiState::Disabled,
                UiState::Cooldown,
            ],
            "inventory_slot" => vec![
                UiState::Normal,
                UiState::Active,
                UiState::Disabled,
                UiState::Empty,
            ],
            "weapon_card" => vec![
                UiState::Normal,
                UiState::Hover,
                UiState::Active,
                UiState::Disabled,
            ],
            "health" | "ammo" | "toast" | "objective" | "hitmarker" | "damage_number"
            | "world_ping" => {
                vec![UiState::Normal, UiState::Warning]
            }
            _ => vec![UiState::Normal],
        },
    }
}
pub fn ui_tokens() -> serde_json::Value {
    serde_json::json!({"schema_version":1,"name":"RELAY","colors":{"ink":INK,"panel":PANEL,"stroke":LINE,"text":WHITE,"muted":MUTED,"interactive":AMBER,"ally":ALLY,"enemy":ENEMY,"health":HEALTH},"font":"Rajdhani SemiBold; exported as paths","spacing":[4,8,12,16,24,32,48,64],"corner_cut":8,"icon_grid":24,"icon_stroke":1.8,"safe_area_1080p":64,"rarity":["#9BA9B0","#93CCAE","#70C6FF","#BC9BEB","#FFC46B","#FF858B"],"anchors":{"minimap":"top-left or top-right","combat":"bottom edges","reticle":"center","notifications":"top-right"},"notes":["Icons and patterns accompany color coding.","Use native text at runtime for localization; outline previews are English.","Only panel backgrounds are nine-slice safe; never stretch labels or icons."]})
}
fn rect(x: f32, y: f32, w: f32, h: f32, c: &str) -> String {
    format!("<rect x=\"{x}\" y=\"{y}\" width=\"{w}\" height=\"{h}\" fill=\"{c}\"/>")
}
fn stroke(d: &str, c: &str, w: f32) -> String {
    format!("<path d=\"{d}\" fill=\"none\" stroke=\"{c}\" stroke-width=\"{w}\"/>")
}
fn frame(x: f32, y: f32, w: f32, h: f32, c: &str, edge: &str) -> String {
    format!(
        "<path d=\"M{x} {y}H{}L{} {}V{}H{x}Z\" fill=\"{c}\" stroke=\"{edge}\" stroke-width=\"1\"/>",
        x + w - 8.,
        x + w,
        y + 8.,
        y + h
    )
}
fn place(x: f32, y: f32, body: String) -> String {
    format!("<g transform=\"translate({x} {y})\">{body}</g>")
}
fn center(x: f32, y: f32, size: f32, label: &str, c: &str) -> String {
    text(x - width(label, size) / 2., y, size, label, c)
}
fn tag(x: f32, y: f32, label: &str, color: &str) -> String {
    frame(x, y, width(label, 16.) + 24., 26., INK, LINE)
        + &text(x + 12., y + 18., 16., label, color)
}

fn widget(id: &str, state: UiState) -> String {
    let disabled = matches!(state, UiState::Disabled | UiState::Empty);
    let active = matches!(state, UiState::Hover | UiState::Focus | UiState::Active);
    let warning = matches!(state, UiState::Warning);
    let fg = if disabled { "#65757E" } else { WHITE };
    let accent = if warning { ENEMY } else { AMBER };
    let edge = if active { accent } else { LINE };
    let fill = if matches!(state, UiState::Pressed) {
        "#273A46"
    } else {
        PANEL
    };
    let mut s = String::new();
    match id {
        "combat_report" => {
            s += &frame(1., 1., 438., 382., INK, LINE);
            s += &text(22., 38., 28., "COMBAT REPORT", WHITE);
            s += &rect(22., 54., 396., 1., LINE);
            s += &text(22., 89., 18., "ELIMINATED BY / STATIC", ENEMY);
            s += &weapon("rifle", 24., 112., 200., WHITE);
            s += &text(24., 239., 60., "156", ENEMY);
            s += &text(232., 239., 60., "124", WHITE);
            s += &text(24., 268., 17., "RECEIVED", MUTED);
            s += &text(232., 268., 17., "DEALT", MUTED);
            s += &rect(22., 289., 396., 1., LINE);
            s += &text(
                24.,
                320.,
                17.,
                "HEAD  1        BODY  3        LEGS  0",
                MUTED,
            );
            s += &text(24., 359., 17., "[N] HIDE REPORT", AMBER);
        }
        "spectator" => {
            s += &frame(1., 1., 418., 82., INK, LINE);
            s += &text(18., 27., 16., "SPECTATING / TEAM NORTH", MUTED);
            s += &text(18., 61., 28., "ECHO", ALLY);
            s += &text(240., 58., 16., "[A] PREV  [D] NEXT", MUTED);
        }
        "respawn" => {
            s += &frame(1., 1., 418., 126., INK, LINE);
            s += &center(210., 35., 20., "RETURNING TO DEPLOYMENT", MUTED);
            s += &center(210., 98., 60., "00:08", WHITE);
        }
        "match_banner" => {
            s += &frame(1., 1., 718., 158., INK, LINE);
            s += &rect(1., 1., 5., 158., HEALTH);
            s += &center(360., 81., 62., "ROUND SECURED", WHITE);
            s += &center(360., 125., 20., "UPLINK HELD / TEAM NORTH", HEALTH);
        }
        "damage_number" => {
            s += &center(
                64.,
                53.,
                48.,
                if warning { "156" } else { "42" },
                if warning { AMBER } else { WHITE },
            );
        }
        "world_ping" => {
            s += &icon("ping", 58., 5., 44., if warning { ENEMY } else { AMBER });
            s += &center(80., 85., 23., "UPLINK", WHITE);
            s += &center(80., 111., 17., "42m", MUTED);
        }
        "quest_tracker" => {
            s += &frame(1., 1., 398., 110., INK, LINE);
            s += &icon("objective", 18., 22., 28., AMBER);
            s += &text(64., 38., 22., "CAPTURE THE RELAY", WHITE);
            s += &text(64., 64., 17., "01 / 03 TERMINALS", MUTED);
            s += &rect(18., 87., 364., 4., LINE);
            s += &rect(18., 87., 121., 4., AMBER);
        }
        "pickup" => {
            s += &frame(1., 1., 398., 82., INK, LINE);
            s += &icon("ammo", 18., 23., 32., WHITE);
            s += &text(72., 39., 25., "+ 36 RIFLE AMMO", WHITE);
            s += &text(72., 64., 16., "INVENTORY UPDATED", MUTED);
        }
        "resource_counter" => {
            s += &frame(1., 1., 318., 74., INK, LINE);
            for (x, name, value) in [
                (14., "barrier", "180"),
                (118., "shield", "120"),
                (222., "currency", "450"),
            ] {
                s += &icon(name, x, 13., 22., MUTED);
                s += &text(x + 29., 34., 23., value, WHITE);
            }
            s += &text(
                14.,
                63.,
                13.,
                "WOOD             METAL            CREDITS",
                MUTED,
            );
        }
        "scrollbar" => {
            s += &rect(10., 4., 4., 232., LINE);
            s += &rect(6., 54., 12., 70., MUTED);
        }
        "reticle_dot" => {
            s += &format!(
                "<circle cx=\"64\" cy=\"64\" r=\"3\" fill=\"{WHITE}\" stroke=\"{INK}\" stroke-width=\"1.5\"/>"
            );
        }
        "reticle_circle" => {
            s += &format!(
                "<circle cx=\"64\" cy=\"64\" r=\"18\" fill=\"none\" stroke=\"{INK}\" stroke-width=\"4\"/><circle cx=\"64\" cy=\"64\" r=\"18\" fill=\"none\" stroke=\"{WHITE}\" stroke-width=\"2\"/>"
            );
        }
        "reticle_shotgun" => {
            s += &stroke("M34 50V34H50M78 34H94V50M94 78V94H78M50 94H34V78", INK, 4.);
            s += &stroke(
                "M34 50V34H50M78 34H94V50M94 78V94H78M50 94H34V78",
                WHITE,
                2.,
            );
        }
        "button_primary" | "button_secondary" | "button_danger" => {
            let primary = id == "button_primary";
            let bg = if disabled {
                PANEL
            } else if id == "button_danger" {
                if matches!(state, UiState::Pressed) {
                    "#512D35"
                } else {
                    "#733F49"
                }
            } else if primary {
                match state {
                    UiState::Pressed => "#D8A254",
                    UiState::Hover => "#FFD392",
                    _ => accent,
                }
            } else {
                fill
            };
            let color = if primary && !disabled { INK } else { fg };
            s += &frame(1., 1., 278., 62., bg, edge);
            s += &center(
                140.,
                41.,
                24.,
                if id == "button_danger" {
                    "LEAVE MATCH"
                } else if primary {
                    "CONFIRM"
                } else {
                    "BACK"
                },
                color,
            );
            if matches!(state, UiState::Focus) {
                s += &stroke("M5 48V5H263", WHITE, 2.);
            }
        }
        "tab" => {
            s += &rect(0., 0., 180., 52., fill);
            s += &center(90., 33., 21., "LOADOUT", fg);
            s += &rect(0., 49., 180., 3., if active { accent } else { LINE });
        }
        "input" | "dropdown" => {
            s += &frame(1., 1., 358., 62., INK, edge);
            s += &text(
                20.,
                40.,
                22.,
                if id == "input" {
                    "CALLSIGN"
                } else {
                    "FULLSCREEN"
                },
                fg,
            );
            if id == "dropdown" {
                s += &place(
                    316.,
                    24.,
                    format!(
                        "<g transform=\"rotate(90 10 10)\">{}</g>",
                        icon("chevron", 0., 0., 20., fg)
                    ),
                );
            }
            if warning {
                s += &rect(1., 60., 358., 3., ENEMY);
            }
        }
        "checkbox" | "radio" => {
            if id == "radio" {
                s += &format!(
                    "<circle cx=\"24\" cy=\"24\" r=\"16\" fill=\"{fill}\" stroke=\"{edge}\" stroke-width=\"1.5\"/>"
                );
            } else {
                s += &frame(8., 8., 32., 32., fill, edge);
            }
            if matches!(state, UiState::Active) {
                if id == "radio" {
                    s += &format!("<circle cx=\"24\" cy=\"24\" r=\"6\" fill=\"{accent}\"/>");
                } else {
                    s += &icon(
                        if id == "checkbox" { "check" } else { "scope" },
                        12.,
                        12.,
                        24.,
                        accent,
                    );
                }
            }
        }
        "toggle" => {
            s += &frame(1., 9., 94., 30., INK, edge);
            s += &rect(
                if matches!(state, UiState::Active) {
                    57.
                } else {
                    7.
                },
                14.,
                30.,
                20.,
                if matches!(state, UiState::Active) {
                    accent
                } else {
                    LINE
                },
            );
        }
        "slider" => {
            s += &rect(8., 22., 344., 4., LINE);
            s += &rect(8., 22., 228., 4., if disabled { LINE } else { accent });
            s += &frame(229., 12., 14., 24., fg, INK);
        }
        "keycap" => {
            s += &frame(3., 3., 42., 42., INK, edge);
            s += &center(24., 32., 25., "E", fg);
        }
        "panel" => {
            s += &frame(1., 1., 510., 254., "#111A21EB", edge);
        }
        "tooltip" => {
            s += &frame(1., 1., 318., 90., INK, LINE);
            s += &text(18., 31., 22., "PRECISION RIFLE", WHITE);
            s += &text(18., 58., 17., "Controlled bursts. Medium range.", MUTED);
            s += &text(18., 79., 16., "[E] INSPECT", AMBER);
        }
        "toast" => {
            s += &frame(1., 1., 398., 82., INK, LINE);
            s += &rect(1., 1., 4., 82., accent);
            s += &icon("check", 20., 25., 28., accent);
            s += &text(66., 35., 23., "LOADOUT SAVED", WHITE);
            s += &text(66., 59., 17., "Available next round", MUTED);
        }
        "health" => {
            s += &icon("health", 0., 25., 28., if warning { ENEMY } else { WHITE });
            s += &text(42., 58., 54., if warning { "24" } else { "100" }, fg);
            s += &text(135., 54., 18., "/ 100", MUTED);
            s += &rect(0., 78., 304., 7., LINE);
            s += &rect(
                0.,
                78.,
                if warning { 73. } else { 304. },
                7.,
                if warning { ENEMY } else { HEALTH },
            );
            s += &text(0., 102., 15., "VITALS", MUTED);
        }
        "shield" => {
            s += &icon("shield", 0., 10., 24., ALLY);
            s += &text(36., 34., 32., "75", fg);
            s += &rect(0., 48., 304., 6., LINE);
            s += &rect(0., 48., 228., 6., ALLY);
            s += &text(0., 73., 15., "ARMOR", MUTED);
        }
        "ammo" => {
            s += &weapon("rifle", 0., 8., 120., fg);
            s += &text(
                150.,
                56.,
                58.,
                if warning { "03" } else { "24" },
                if warning { ENEMY } else { fg },
            );
            s += &text(226., 53., 25., "/ 096", MUTED);
            s += &text(150., 83., 16., "AR-04 / AUTO", MUTED);
            if warning {
                s += &text(150., 108., 18., "[R] RELOAD", ENEMY);
            }
        }
        "ability" => {
            s += &frame(
                3.,
                3.,
                90.,
                76.,
                if matches!(state, UiState::Cooldown) {
                    "#0B1219"
                } else {
                    fill
                },
                edge,
            );
            s += &icon("scan", 29., 24., 36., if disabled { LINE } else { fg });
            if matches!(state, UiState::Cooldown) {
                s += &rect(4., 4., 88., 45., "#111A21CC");
                s += &center(48., 53., 30., "08", WHITE);
            }
            s += &rect(3., 76., 90., 3., if active { AMBER } else { LINE });
            s += &center(48., 106., 18., "Q / SCAN", MUTED);
        }
        "inventory_slot" => {
            s += &frame(2., 2., 116., 108., fill, edge);
            s += &rect(2., 106., 116., 4., if disabled { LINE } else { ALLY });
            if !matches!(state, UiState::Empty) {
                s += &weapon("rifle", 14., 29., 92., fg);
                s += &text(12., 96., 17., "24", fg);
            }
            s += &tag(8., 7., "1", fg);
        }
        "weapon_card" => {
            s += &frame(1., 1., 298., 170., fill, edge);
            s += &text(18., 29., 22., "AR-04 / RELAY", fg);
            s += &weapon("rifle", 43., 43., 210., fg);
            s += &text(
                18.,
                145.,
                19.,
                "2,800",
                if disabled { MUTED } else { AMBER },
            );
            s += &icon("currency", 92., 130., 18., MUTED);
            s += &text(183., 145., 16., "ASSAULT", MUTED);
        }
        "killfeed" => {
            s += &frame(1., 1., 438., 54., "#111A21E6", LINE);
            s += &rect(1., 1., 3., 54., ALLY);
            s += &text(18., 35., 22., "NORTH", ALLY);
            s += &weapon("rifle", 134., 13., 102., WHITE);
            s += &icon("headshot", 257., 16., 24., AMBER);
            s += &text(303., 35., 22., "STATIC", ENEMY);
        }
        "teammate" => {
            s += &frame(1., 1., 298., 74., "#111A21D9", LINE);
            s += &text(16., 29., 22., "02 / ECHO", fg);
            s += &icon("voice", 263., 15., 20., ALLY);
            s += &rect(16., 43., 260., 4., LINE);
            s += &rect(16., 43., 210., 4., HEALTH);
            s += &rect(16., 52., 260., 3., ALLY);
            s += &text(16., 69., 13., "100 HP                  75 SHIELD", MUTED);
        }
        "nameplate" => {
            s += &text(14., 23., 20., "ECHO", ALLY);
            s += &text(172., 23., 16., "24m", WHITE);
            s += &rect(14., 33., 210., 3., LINE);
            s += &rect(14., 33., 175., 3., HEALTH);
            s += &icon("chevron", 106., 45., 16., ALLY);
        }
        "objective" => {
            s += &frame(1., 1., 318., 74., INK, edge);
            s += &icon("objective", 16., 20., 32., AMBER);
            s += &text(66., 30., 16., "RELAY / SITE B", MUTED);
            s += &text(66., 57., 25., "SECURE THE UPLINK", fg);
        }
        "interaction" => {
            s += &frame(1., 1., 358., 70., "#111A21DC", LINE);
            s += &place(12., 10., widget("keycap", UiState::Normal));
            s += &text(74., 32., 22., "HOLD TO INTERACT", fg);
            s += &text(74., 53., 16., "UPLINK TERMINAL", MUTED);
            s += &rect(1., 66., 220., 4., AMBER);
        }
        "round_timer" => {
            s += &frame(1., 1., 318., 86., "#111A21E6", LINE);
            s += &text(26., 57., 48., "08", ALLY);
            s += &center(160., 54., 36., "01:24", WHITE);
            s += &text(251., 57., 48., "06", ENEMY);
            s += &center(160., 76., 13., "ROUND 15 / FIRST TO 13", MUTED);
        }
        "xp_progress" => {
            s += &text(0., 22., 20., "LEVEL 24", fg);
            s += &text(302., 22., 17., "4,800 / 6,000", MUTED);
            s += &rect(0., 37., 440., 5., LINE);
            s += &rect(0., 37., 352., 5., AMBER);
        }
        "rarity" => {
            s += &frame(1., 1., 158., 38., fill, LINE);
            s += &rect(1., 1., 4., 38., ALLY);
            s += &text(18., 27., 19., "III / RARE", ALLY);
        }
        "crosshair" => {
            for d in ["M64 44V55", "M64 73V84", "M44 64H55", "M73 64H84"] {
                s += &stroke(d, INK, 4.);
                s += &stroke(d, WHITE, 2.);
            }
            s += &rect(63., 63., 2., 2., AMBER);
        }
        "hitmarker" => {
            for d in [
                "M45 45 55 55",
                "M73 73 83 83",
                "M83 45 73 55",
                "M55 73 45 83",
            ] {
                s += &stroke(d, INK, 5.);
                s += &stroke(d, if warning { AMBER } else { WHITE }, 2.);
            }
        }
        "damage_direction" => {
            s += &stroke("M61 48Q128-5 195 48", ENEMY, 7.);
            s += &stroke("M74 55Q128 14 182 55", "#FF858B66", 3.);
        }
        "minimap" => {
            s += &frame(1., 1., 254., 286., "#111A21E6", LINE);
            s += &stroke(
                "M26 24H100V61H142V26H225V91H190V119H223V223H153V181H110V226H27V150H65V102H26Z",
                "#71848F",
                2.,
            );
            s += &stroke(
                "M26 102H65V151H27M100 24V62H142M153 181H109V225M190 91V119H222",
                "#71848F",
                2.,
            );
            s += &rect(47., 41., 29., 32., "#344A55");
            s += &rect(166., 143., 35., 45., "#344A55");
            s += &text(50., 63., 22., "A", MUTED);
            s += &text(176., 169., 22., "B", AMBER);
            s += &icon("ping", 128., 82., 24., AMBER);
            s += &icon("chevron", 93., 150., 20., ALLY);
            s += &rect(168., 198., 6., 6., ENEMY);
            s += &rect(183., 208., 6., 6., ENEMY);
            s += &text(2., 283., 16., "SECTOR 04 / UPLINK", MUTED);
        }
        "compass" => {
            for i in 0..25 {
                let x = i as f32 * 24.;
                s += &rect(x, 32., 1., if i % 5 == 0 { 12. } else { 5. }, MUTED);
            }
            for (x, v) in [
                (60., "NW"),
                (180., "N"),
                (300., "030"),
                (420., "NE"),
                (540., "E"),
            ] {
                s += &center(x, 21., 18., v, WHITE);
            }
            s += &stroke("M294 49 300 43 306 49", AMBER, 2.);
        }
        "scoreboard_row" => {
            s += &rect(0., 0., 1080., 62., fill);
            s += &rect(0., 0., 3., 62., ALLY);
            s += &text(26., 40., 23., "01", MUTED);
            s += &text(85., 40., 24., "NORTH", fg);
            s += &weapon("rifle", 330., 12., 112., fg);
            for (x, v) in [
                (565., "24"),
                (660., "12"),
                (755., "08"),
                (845., "4,800"),
                (1005., "24"),
            ] {
                s += &text(x, 40., 23., v, fg);
            }
        }
        "loading" => {
            s += &stroke("M48 8A40 40 0 1 1 8 48", LINE, 3.);
            s += &stroke("M48 8A40 40 0 0 1 88 48", AMBER, 4.);
            s += &center(48., 56., 21., "68", WHITE);
        }
        "rank_badge" => {
            s += &stroke("M27 28 64 12 101 28V67L64 111 27 67Z", MUTED, 3.);
            s += &stroke("M43 66V40L64 30 85 40V66L64 91Z", AMBER, 3.);
            s += &text(55., 68., 26., "IV", WHITE);
        }
        _ => {}
    }
    s
}

pub fn generate_ui(spec: UiSpec) -> Result<UiAsset> {
    let definition = ui_catalog()
        .into_iter()
        .find(|d| d.id == spec.component)
        .ok_or_else(|| Error::Invalid("unknown UI component; query ui_catalog".into()))?;
    if !definition.states.contains(&spec.state) {
        return Err(Error::Invalid(
            "UI state is not supported by this component; query ui_catalog".into(),
        ));
    }
    let body = if let Some(id) = spec.component.strip_prefix("icon_") {
        if id == "atlas" {
            screens::screen("icon_atlas", spec.preview)
        } else {
            icon(id, 8., 8., 48., WHITE)
        }
    } else if let Some(id) = spec.component.strip_prefix("weapon_") {
        if id == "card" {
            widget(&spec.component, spec.state)
        } else {
            weapon(id, 14., 2., 228., WHITE)
        }
    } else if definition.family == "screen" {
        screens::screen(&spec.component, spec.preview)
    } else {
        widget(&spec.component, spec.state)
    };
    let body = if spec.no_text {
        without_text(&body)
    } else {
        body
    };
    let [w, h] = definition.dimensions;
    Ok(UiAsset {
        svg: format!(
            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"{w}\" height=\"{h}\" viewBox=\"0 0 {w} {h}\">{body}</svg>"
        ),
        definition,
    })
}
mod screens;

fn without_text(body: &str) -> String {
    // The native typeface writer emits this unique prefix for every outlined glyph.
    // Other UI geometry uses group transforms, so label removal preserves the artwork.
    let marker = "<path transform=\"translate(";
    let mut rest = body;
    let mut out = String::new();
    while let Some(start) = rest.find(marker) {
        out.push_str(&rest[..start]);
        if let Some(end) = rest[start..].find("/>") {
            rest = &rest[start + end + 2..];
        } else {
            break;
        }
    }
    out.push_str(rest);
    out
}
