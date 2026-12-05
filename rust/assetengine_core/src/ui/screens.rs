use super::*;

fn heading(title: &str, subtitle: &str) -> String {
    text(72., 92., 46., title, WHITE)
        + &text(74., 126., 19., subtitle, MUTED)
        + &text(1620., 88., 24., "RELAY / ZERO", AMBER)
        + &rect(72., 151., 1776., 1., LINE)
}
fn footer() -> String {
    text(72., 1032., 16., "[ESC] BACK     [TAB] DETAILS", MUTED)
        + &text(1550., 1032., 16., "RELAY / INTERFACE 01", MUTED)
}
fn background() -> String {
    rect(0., 0., 1920., 1080., INK)
        + "<path d=\"M1250 0H1920V1080H1740Z\" fill=\"#15232B\"/>"
        + &rect(1847., 0., 1., 1080., "#263841")
}
fn range(x: f32, y: f32, label: &str, value: f32) -> String {
    text(x, y, 17., label, MUTED)
        + &rect(x, y + 14., 250., 3., LINE)
        + &rect(x, y + 14., 250. * value, 3., WHITE)
}
fn action_label(label: &str) -> String {
    frame(1., 1., 278., 62., AMBER, LINE) + &center(140., 41., 24., label, INK)
}
fn team_card(name: &str, number: u32, hp: f32) -> String {
    frame(1., 1., 298., 74., "#111A21E6", LINE)
        + &text(16., 29., 22., &format!("{number:02} / {name}"), WHITE)
        + &icon("voice", 263., 15., 20., ALLY)
        + &rect(16., 43., 260., 4., LINE)
        + &rect(16., 43., 260. * hp, 4., HEALTH)
        + &rect(16., 52., 260., 3., ALLY)
        + &text(16., 69., 13., "SQUAD LINK / ACTIVE", MUTED)
}
fn backdrop() -> String {
    // Purpose-built neutral first-person test fixture; not a gameplay screenshot.
    let mut s = rect(0., 0., 1920., 1080., "#A8B4B2");
    for (d, c) in [
        ("M0 0H1920V496H0Z", "#B7C7CB"),
        ("M0 650 952 516 1920 620V1080H0Z", "#A99E89"),
        ("M0 60 650 220V780L0 1000Z", "#6B7C7D"),
        ("M0 60 650 220 725 180 190 0Z", "#96A3A0"),
        ("M650 220 725 180V706L650 780Z", "#465F64"),
        ("M1280 180 1920 75V925L1280 700Z", "#84938B"),
        ("M1200 260 1280 180V700L1200 650Z", "#4C6468"),
        ("M832 333H1130V646H832Z", "#677A79"),
        ("M866 356H1098V639H866Z", "#344D56"),
        ("M0 1000 650 780 1210 641 1920 925V1080H0Z", "#BBB09A"),
        ("M1375 768 1740 849V1060L1375 951Z", "#4C6264"),
        ("M1360 745 1728 820 1740 849 1375 768Z", "#91A09B"),
    ] {
        s += &format!("<path d=\"{d}\" fill=\"{c}\"/>");
    }
    for y in [250, 360, 470, 580] {
        s += &stroke(&format!("M0 {y} 650 {}", y + 55), "#91A09A", 2.);
    }
    s += &rect(1098., 352., 18., 289., "#C0A575");
    s += &stroke("M725 760 965 646 1200 710M960 1080 968 646", "#8B8A7D", 2.);
    s += "<path d=\"M0 0H1920V1080H0Z\" fill=\"#0A152933\"/>";
    s
}

pub(super) fn screen(id: &str, preview: bool) -> String {
    let mut s = if id.starts_with("hud_") {
        if preview { backdrop() } else { String::new() }
    } else {
        background()
    };
    if id.starts_with("hud_") {
        s += "<defs><linearGradient id=\"hudveil\" x2=\"0\" y2=\"1\"><stop offset=\"0\" stop-color=\"#111A21\" stop-opacity=\"0\"/><stop offset=\"1\" stop-color=\"#111A21\" stop-opacity=\"0.90\"/></linearGradient></defs><rect y=\"808\" width=\"1920\" height=\"272\" fill=\"url(#hudveil)\"/>";
    }
    match id {
        "hud_tactical" => {
            s += &place(72., 62., widget("minimap", UiState::Normal));
            s += &place(800., 48., widget("round_timer", UiState::Normal));
            for (i, color) in [(0, ALLY), (1, ENEMY)] {
                for n in 0..5 {
                    let x = if i == 0 {
                        505. + n as f32 * 48.
                    } else {
                        1174. + n as f32 * 48.
                    };
                    s += &frame(x, 66., 36., 42., "#111A21D9", LINE);
                    s += &icon(
                        if i == 0 { "defend" } else { "attack" },
                        x + 8.,
                        77.,
                        20.,
                        color,
                    );
                }
            }
            s += &place(
                1520.,
                115.,
                format!(
                    "<g transform=\"scale(0.75)\">{}</g>",
                    widget("killfeed", UiState::Normal)
                ),
            );
            s += &place(800., 163., widget("objective", UiState::Normal));
            s += &place(80., 898., widget("health", UiState::Normal));
            s += &place(
                80.,
                846.,
                format!(
                    "<g transform=\"scale(0.7)\">{}</g>",
                    widget("shield", UiState::Normal)
                ),
            );
            for (n, name, key) in [
                (0, "smoke", "C"),
                (1, "flash", "Q"),
                (2, "scan", "E"),
                (3, "dash", "X"),
            ] {
                let x = 746. + n as f32 * 109.;
                s += &frame(x, 936., 88., 68., "#111A21D9", LINE);
                s += &icon(name, x + 28., 952., 32., if n == 2 { AMBER } else { WHITE });
                s += &center(x + 44., 1027., 18., key, MUTED);
            }
            s += &place(1530., 909., widget("ammo", UiState::Normal));
            s += &place(896., 476., widget("crosshair", UiState::Normal));
            s += &place(1380., 1022., icon("currency", 0., 0., 19., WHITE));
            s += &text(1410., 1039., 20., "4,800", WHITE);
        }
        "hud_battle_royale" => {
            s += &place(1600., 64., widget("minimap", UiState::Normal));
            s += &place(660., 50., widget("compass", UiState::Normal));
            s += &tag(1610., 365., "SAFE ZONE / 01:42", AMBER);
            s += &text(1620., 414., 20., "32 ALIVE      04 ELIMS", WHITE);
            for n in 0..3 {
                s += &place(
                    72.,
                    128. + n as f32 * 84.,
                    team_card(
                        ["ECHO", "KESTREL", "ROOK"][n as usize],
                        n + 2,
                        1. - n as f32 * 0.15,
                    ),
                );
            }
            s += &place(80., 900., widget("health", UiState::Normal));
            s += &place(80., 833., widget("shield", UiState::Normal));
            for n in 0..5 {
                let x = 1240. + n as f32 * 121.;
                s += &place(
                    x,
                    926.,
                    widget(
                        "inventory_slot",
                        if n == 0 {
                            UiState::Active
                        } else {
                            UiState::Normal
                        },
                    ),
                );
                s += &center(x + 60., 1058., 17., &format!("{}", n + 1), WHITE);
            }
            s += &text(1530., 897., 40., "24 / 096", WHITE);
            s += &place(896., 476., widget("crosshair", UiState::Normal));
            s += &place(754., 720., widget("interaction", UiState::Normal));
        }
        "armory" => {
            s += &heading("ARMORY", "ROUND 15 / PREPARE YOUR LOADOUT");
            for (n, label) in ["SIDEARMS", "SMGS", "RIFLES", "PRECISION", "EQUIPMENT"]
                .iter()
                .enumerate()
            {
                s += &frame(
                    72.,
                    210. + n as f32 * 70.,
                    240.,
                    54.,
                    if n == 2 { PANEL } else { INK },
                    if n == 2 { AMBER } else { LINE },
                );
                s += &text(
                    94.,
                    245. + n as f32 * 70.,
                    24.,
                    label,
                    if n == 2 { AMBER } else { MUTED },
                );
            }
            for (n, name) in ["rifle", "smg", "shotgun", "sniper", "pistol", "knife"]
                .iter()
                .enumerate()
            {
                let x = 360. + (n % 3) as f32 * 324.;
                let y = 208. + (n / 3) as f32 * 204.;
                let mut card = widget(
                    "weapon_card",
                    if n == 0 {
                        UiState::Active
                    } else {
                        UiState::Normal
                    },
                );
                if *name != "rifle" {
                    card = frame(1., 1., 298., 170., PANEL, LINE)
                        + &text(
                            18.,
                            29.,
                            22.,
                            &format!("{} / 0{}", name.to_uppercase(), n + 1),
                            WHITE,
                        )
                        + &weapon(name, 43., 43., 210., WHITE)
                        + &text(18., 145., 19., &format!("{},400", n + 1), AMBER);
                }
                s += &place(x, y, card);
            }
            s += &frame(1370., 208., 478., 650., PANEL, LINE);
            s += &text(1402., 259., 32., "AR-04 / RELAY", WHITE);
            s += &text(1402., 293., 18., "ASSAULT / CONTROLLED BURSTS", MUTED);
            s += &weapon("rifle", 1400., 355., 410., WHITE);
            for (n, label, value) in [
                (0, "DAMAGE", 0.72),
                (1, "FIRE RATE", 0.84),
                (2, "MOBILITY", 0.61),
                (3, "CONTROL", 0.79),
            ] {
                s += &range(1402., 540. + n as f32 * 60., label, value);
            }
            s += &place(360., 720., widget("shield", UiState::Normal));
            s += &place(360., 947., widget("button_secondary", UiState::Normal));
            s += &place(1568., 947., widget("button_primary", UiState::Normal));
            s += &text(1402., 837., 22., "BALANCE 4,800  /  COST 2,800", AMBER);
            s += &footer();
        }
        "inventory" => {
            s += &heading("LOADOUT", "EQUIPPED / DRAG ITEMS TO REORDER");
            s += &text(74., 211., 19., "WEAPON SLOTS", MUTED);
            for (n, name) in icons::WEAPONS[..5].iter().enumerate() {
                let x = 72. + n as f32 * 350.;
                s += &frame(
                    x,
                    245.,
                    326.,
                    218.,
                    PANEL,
                    if n == 0 { AMBER } else { LINE },
                );
                s += &weapon(name, x + 28., 293., 270., WHITE);
                s += &text(x + 24., 427., 26., &name.to_uppercase(), WHITE);
                s += &tag(x + 24., 260., &format!("0{}", n + 1), MUTED);
            }
            s += &text(74., 557., 22., "UTILITIES", MUTED);
            for (n, name) in ["grenade", "smoke", "heal", "shield"].iter().enumerate() {
                let x = 72. + n as f32 * 220.;
                s += &frame(x, 592., 196., 176., PANEL, LINE);
                s += &icon(name, x + 73., 620., 48., WHITE);
                s += &center(x + 98., 741., 20., &name.to_uppercase(), MUTED);
            }
            s += &text(1130., 577., 22., "EQUIPMENT", MUTED);
            s += &place(1130., 610., widget("health", UiState::Normal));
            s += &place(1510., 610., widget("shield", UiState::Normal));
            s += &place(1568., 947., widget("button_primary", UiState::Normal));
            s += &footer();
        }
        "scoreboard" => {
            s += &heading("MATCH / SCOREBOARD", "UPLINK / SECTOR 04 / ROUND 15");
            s += &text(74., 251., 82., "08", ALLY);
            s += &text(74., 298., 22., "YOUR TEAM", WHITE);
            s += &text(74., 642., 82., "06", ENEMY);
            s += &text(74., 689., 22., "OPPOSITION", WHITE);
            for (x, l) in [
                (425., "PLAYER"),
                (745., "EQUIPMENT"),
                (980., "K"),
                (1075., "D"),
                (1170., "A"),
                (1260., "CREDITS"),
                (1420., "PING"),
            ] {
                s += &text(x, 207., 17., l, MUTED);
            }
            for n in 0..10 {
                let y = 230. + n as f32 * 68. + if n >= 5 { 32. } else { 0. };
                let color = if n < 5 { ALLY } else { ENEMY };
                let names = [
                    "NORTH", "ECHO", "KESTREL", "ROOK", "SABLE", "STATIC", "EMBER", "CIPHER",
                    "GHOST", "FLINT",
                ];
                let mut row = rect(0., 0., 1080., 62., PANEL)
                    + &rect(0., 0., 3., 62., color)
                    + &text(26., 40., 23., &format!("{:02}", n % 5 + 1), MUTED)
                    + &text(85., 40., 24., names[n], WHITE)
                    + &weapon(icons::WEAPONS[n % 5], 330., 12., 112., WHITE);
                for (x, value) in [
                    (565., format!("{}", 24 - n)),
                    (660., format!("{}", 12 + n % 4)),
                    (755., format!("{:02}", 8 - n % 5)),
                    (845., format!("{},800", 4 - n % 4)),
                    (1005., format!("{}", 24 + n * 3)),
                ] {
                    row += &text(x, 40., 23., &value, WHITE);
                }
                s += &place(414., y, row);
            }
            s += &footer();
        }
        "settings" => {
            s += &heading("SETTINGS", "GAME UI / READABILITY AND INPUT");
            for (n, l) in [
                "GENERAL",
                "CONTROLS",
                "GAME UI",
                "AUDIO",
                "VIDEO",
                "ACCESSIBILITY",
            ]
            .iter()
            .enumerate()
            {
                s += &text(
                    74.,
                    237. + n as f32 * 62.,
                    24.,
                    l,
                    if n == 2 { AMBER } else { MUTED },
                );
            }
            for (n, label, control) in [
                (0, "HUD SCALE", "slider"),
                (1, "RETICLE COLOR", "dropdown"),
                (2, "DAMAGE NUMBERS", "toggle"),
                (3, "TEAM NAMEPLATES", "toggle"),
                (4, "SUBTITLE SIZE", "dropdown"),
                (5, "REDUCED MOTION", "toggle"),
                (6, "HIGH CONTRAST PANELS", "toggle"),
                (7, "SHOW INPUT PROMPTS", "checkbox"),
            ] {
                let y = 204. + n as f32 * 85.;
                s += &rect(458., y, 1320., 1., LINE);
                s += &text(482., y + 40., 23., label, WHITE);
                s += &place(
                    1370.,
                    y + 5.,
                    if control == "dropdown" {
                        frame(1., 1., 358., 62., INK, AMBER)
                            + &text(
                                20.,
                                40.,
                                22.,
                                if n == 1 { "AMBER" } else { "MEDIUM" },
                                WHITE,
                            )
                            + &place(
                                316.,
                                24.,
                                format!(
                                    "<g transform=\"rotate(90 10 10)\">{}</g>",
                                    icon("chevron", 0., 0., 20., WHITE)
                                ),
                            )
                    } else {
                        widget(
                            control,
                            if n == 5 {
                                UiState::Normal
                            } else {
                                UiState::Active
                            },
                        )
                    },
                );
            }
            s += &place(1498., 947., widget("button_primary", UiState::Normal));
            s += &footer();
        }
        "pause" => {
            s += &heading(
                "MATCH PAUSED",
                "YOUR INPUT IS LOCKED / GAMEPLAY MAY CONTINUE ONLINE",
            );
            s += &frame(644., 240., 632., 606., PANEL, LINE);
            s += &center(960., 317., 42., "TAKE A BREATH", WHITE);
            for (n, label) in ["RESUME", "SETTINGS", "MATCH DETAILS", "LEAVE MATCH"]
                .iter()
                .enumerate()
            {
                let y = 370. + n as f32 * 102.;
                s += &frame(720., y, 480., 72., if n == 0 { AMBER } else { INK }, LINE);
                s += &center(960., y + 45., 26., label, if n == 0 { INK } else { WHITE });
            }
            s += &footer();
        }
        "lobby" => {
            s += &heading("RELAY / ZERO", "TACTICAL / TEAM PLAY / FIRST-PERSON");
            s += &text(74., 270., 80., "HOLD THE LINE.", WHITE);
            s += &text(78., 321., 25., "UPLINK  /  5v5  /  SECTOR 04", AMBER);
            s += &text(
                78.,
                370.,
                21.,
                "Coordinate. Take space. Secure the objective.",
                MUTED,
            );
            s += &frame(902., 208., 872., 610., PANEL, LINE);
            s += &weapon("rifle", 960., 335., 760., WHITE);
            s += &text(950., 710., 44., "AR-04 / RELAY", WHITE);
            s += &text(950., 752., 20., "EQUIPPED / STANDARD ISSUE", MUTED);
            for n in 0..3 {
                s += &place(
                    76.,
                    460. + n as f32 * 88.,
                    team_card(["NORTH", "ECHO", "KESTREL"][n as usize], n + 1, 1.),
                );
            }
            s += &place(78., 900., action_label("FIND MATCH"));
            s += &place(902., 902., widget("xp_progress", UiState::Normal));
            s += &footer();
        }
        "results" => {
            s += &heading("MATCH COMPLETE", "UPLINK / SECTOR 04");
            s += &text(75., 337., 132., "VICTORY", WHITE);
            s += &text(81., 405., 49., "13  -  08", ALLY);
            s += &text(81., 459., 23., "OBJECTIVE SECURED / TEAM NORTH", MUTED);
            s += &place(
                1470.,
                245.,
                format!(
                    "<g transform=\"scale(2.1)\">{}</g>",
                    widget("rank_badge", UiState::Active)
                ),
            );
            for (x, n, label) in [
                (80., "24", "ELIMINATIONS"),
                (420., "08", "ASSISTS"),
                (760., "+32", "RATING"),
                (1100., "6,400", "MATCH XP"),
            ] {
                s += &text(x, 677., 68., n, WHITE);
                s += &text(x, 718., 19., label, MUTED);
            }
            s += &place(80., 832., widget("xp_progress", UiState::Normal));
            s += &place(1568., 947., action_label("CONTINUE"));
            s += &footer();
        }
        "icon_atlas" => {
            s += &heading(
                "ICON SYSTEM",
                "48 SEMANTIC MARKS / 24 UNIT GRID / 1.8 UNIT STROKE",
            );
            for (n, name) in icons::ICONS.iter().enumerate() {
                let x = 80. + (n % 12) as f32 * 148.;
                let y = 195. + (n / 12) as f32 * 202.;
                s += &icon(name, x + 32., y + 24., 56., WHITE);
                s += &center(x + 60., y + 118., 17., &name.to_uppercase(), MUTED);
            }
            s += &footer();
        }
        "style_board" => {
            s += &heading(
                "RELAY / INTERFACE SYSTEM",
                "ORIGINAL SHOOTER UI / NATIVE VECTOR ASSETS / 1080p",
            );
            s += &text(74., 219., 20., "01 / CORE PALETTE", MUTED);
            for (n, c) in [INK, PANEL, WHITE, AMBER, ALLY, ENEMY, HEALTH]
                .iter()
                .enumerate()
            {
                let x = 74. + n as f32 * 112.;
                s += &frame(x, 243., 92., 63., c, LINE);
                s += &text(x, 332., 17., c, MUTED);
            }
            s += &text(1050., 219., 20., "02 / TYPOGRAPHY", MUTED);
            s += &text(1050., 291., 52., "READY FOR DEPLOYMENT", WHITE);
            s += &text(
                1050.,
                331.,
                20.,
                "RAJDHANI / 16 - 64 / VECTOR OUTLINES",
                MUTED,
            );
            s += &text(74., 420., 20., "03 / INPUT STATES", MUTED);
            for (n, state) in [
                UiState::Normal,
                UiState::Hover,
                UiState::Pressed,
                UiState::Focus,
                UiState::Disabled,
            ]
            .iter()
            .enumerate()
            {
                s += &place(
                    74. + n as f32 * 350.,
                    451.,
                    widget("button_primary", *state),
                );
                s += &text(
                    74. + n as f32 * 350.,
                    546.,
                    17.,
                    ["DEFAULT", "HOVER", "PRESSED", "FOCUS", "DISABLED"][n],
                    MUTED,
                );
            }
            s += &text(74., 615., 20., "04 / COMBAT READOUTS", MUTED);
            s += &place(74., 650., widget("health", UiState::Normal));
            s += &place(470., 650., widget("shield", UiState::Normal));
            s += &place(870., 650., widget("ammo", UiState::Normal));
            s += &place(1290., 655., widget("ability", UiState::Active));
            s += &place(1420., 655., widget("ability", UiState::Cooldown));
            s += &place(1550., 655., widget("inventory_slot", UiState::Active));
            s += &text(74., 851., 20., "05 / WEAPON SILHOUETTES", MUTED);
            for (n, name) in icons::WEAPONS.iter().enumerate() {
                let x = 74. + n as f32 * 296.;
                s += &weapon(name, x, 886., 240., WHITE);
                s += &text(x, 1000., 18., &name.to_uppercase(), MUTED);
            }
        }
        _ => {}
    }
    s
}
