pub const ICONS: &[&str] = &[
    "health",
    "shield",
    "armor",
    "ammo",
    "reload",
    "heal",
    "sprint",
    "slide",
    "jump",
    "crouch",
    "scope",
    "headshot",
    "elimination",
    "revive",
    "objective",
    "plant",
    "defuse",
    "ping",
    "danger",
    "attack",
    "defend",
    "eye",
    "sound",
    "mute",
    "voice",
    "network",
    "settings",
    "close",
    "check",
    "chevron",
    "lock",
    "currency",
    "medal",
    "xp",
    "bag",
    "team",
    "smoke",
    "flash",
    "grenade",
    "scan",
    "dash",
    "barrier",
    "trap",
    "drone",
    "fire",
    "shock",
    "star",
    "map",
];
pub fn icon(name: &str, x: f32, y: f32, size: f32, color: &str) -> String {
    let d = match name {
        "health" => "M9 2H15V9H22V15H15V22H9V15H2V9H9Z",
        "shield" => "M12 2 21 6V13L18 19 12 23 6 19 3 13V6ZM12 5V19",
        "armor" => "M7 2 10 5H14L17 2 22 7 18 11V22H6V11L2 7ZM8 13H16M8 17H16",
        "ammo" => "M5 22V7L8 2 11 7V22ZM15 22V10L18 5 21 10V22ZM5 18H11M15 18H21",
        "reload" => "M20 8A9 9 0 1 0 20 17M20 2V8H14",
        "heal" => "M6 6H18V22H6ZM9 2H15V6M9 14H15M12 11V17",
        "sprint" => "M16 4L12 8 18 12 22 11M12 8 8 14 13 17 11 23M8 14 3 19M4 6H9M1 10H6M18 1V3",
        "slide" => "M15 5 11 10 17 14 22 14M11 10 6 16 15 18 19 22M6 16 2 22M1 23H23",
        "jump" => "M12 3V17M6 9 12 3 18 9M3 21H21",
        "crouch" => "M14 3 11 8 17 12 21 12M11 8 6 14 13 18V22M6 14 3 22M13 22H20",
        "scope" => {
            "M12 1V6M12 18V23M1 12H6M18 12H23M5 5A10 10 0 0 1 19 19M5 19A10 10 0 0 1 19 5M10 12H14M12 10V14"
        }
        "headshot" => "M7 13V7L10 3H15L18 7V13L15 17H10ZM12 17V21M5 21H20M1 2 5 6M19 18 23 22",
        "elimination" => "M4 4 20 20M20 4 4 20M4 8V4H8M16 20H20V16",
        "revive" => "M4 20 8 12H15L18 8 22 12 18 18H12L9 22M4 9H10M7 6V12",
        "objective" => "M6 2H18V8L21 12 18 16V22H6V16L3 12 6 8ZM9 8H15V16H9Z",
        "plant" => "M7 20H20V10H14M3 3 12 12M3 3V9M3 3H9M10 16H16",
        "defuse" => "M8 20H20V8H14M3 3 8 8M14 3 3 14M9 18 15 12",
        "ping" => "M12 23 4 11V7L8 2H16L20 7V11ZM9 7H15V12H9Z",
        "danger" => "M12 2 23 22H1ZM12 8V14M12 18V19",
        "attack" => "M4 20 20 4M12 4H20V12M4 14V20H10",
        "defend" => "M4 4H20V12L12 22 4 12ZM8 10H16M12 6V16",
        "eye" => "M1 12 7 5H17L23 12 17 19H7ZM9 9H15V15H9Z",
        "sound" => "M2 9H6L12 3V21L6 15H2ZM16 7Q22 12 16 17M19 3Q29 12 19 21",
        "mute" => "M2 9H6L12 3V21L6 15H2ZM17 8 23 16M23 8 17 16",
        "voice" => "M8 3H16V14L13 17H11L8 14ZM4 12V15L9 20H15L20 15V12M12 20V24",
        "network" => "M1 6Q12-2 23 6M5 10Q12 5 19 10M9 15Q12 12 15 15M11 20H13",
        "settings" => {
            "M9 2H15L16 6 20 7 23 12 20 17 16 18 15 22H9L8 18 4 17 1 12 4 7 8 6ZM9 9H15V15H9Z"
        }
        "close" => "M4 4 20 20M20 4 4 20",
        "check" => "M3 12 9 18 22 5",
        "chevron" => "M8 3 17 12 8 21",
        "lock" => "M5 10H19V23H5ZM8 10V5L10 2H14L16 5V10M12 15V18",
        "currency" => "M7 2H17L22 7V17L17 22H7L2 17V7ZM16 7H9L7 10V15L10 17H16",
        "medal" => "M5 1H10L14 8H8ZM14 1H20L16 8M7 10H17L21 15 17 22H7L3 15ZM12 12V19M9 15H15",
        "xp" => "M2 6 9 19M9 6 2 19M13 19V6H19L22 9 19 12H13",
        "bag" => "M3 7H21V22H3ZM8 7V2H16V7M3 12H21M10 11V15H14V11",
        "team" => {
            "M9 3H15V9H9ZM7 23V16L10 13H14L17 16V23M1 10H5V15H1M19 10H23V15H19M1 23V19L4 17M23 23V19L20 17"
        }
        "smoke" => "M3 19Q-2 12 5 10Q4 2 12 3Q20 0 20 9Q28 11 23 18L19 21H6ZM7 15Q10 10 15 13",
        "flash" => "M12 1 14 8 22 4 17 11 24 13 16 15 20 23 12 18 5 23 8 15 1 12 8 9 4 2Z",
        "grenade" => {
            "M9 7H16L21 13V20L17 24H8L4 20V13ZM10 2H17V6M17 2 22 8M7 13H18M6 18H19M12 9V22"
        }
        "scan" => "M1 8V2H7M17 2H23V8M23 17V23H17M7 23H1V17M6 12 10 8H15L19 12 15 16H10ZM12 9V15",
        "dash" => "M2 9H12L9 3 23 12 9 21 12 15H2ZM1 4H6M1 20H6",
        "barrier" => "M2 22V8L7 3 12 8 17 3 22 8V22M7 3V22M17 3V22M2 13H22",
        "trap" => "M2 3 8 12H16L22 3M2 21 8 12M22 21 16 12M8 8 12 3 16 8M8 17 12 22 16 17",
        "drone" => {
            "M8 8H16V16H8ZM1 1H7V7H1ZM17 1H23V7H17ZM1 17H7V23H1ZM17 17H23V23H17ZM6 6 9 9M15 9 18 6M6 18 9 15M15 15 18 18"
        }
        "fire" => {
            "M13 1Q13 9 19 7Q27 21 15 23Q1 26 3 14L8 6 8 14Q13 11 13 1ZM11 16 9 20 13 22 16 19 14 15"
        }
        "shock" => "M14 1 4 14H11L9 24 21 10H14Z",
        "star" => "M12 2 15 8 22 9 17 14 18 22 12 18 6 22 7 14 2 9 9 8Z",
        _ => "M2 4 9 1 16 4 23 1V21L16 24 9 21 2 24ZM9 1V21M16 4V24",
    };
    format!(
        "<g transform=\"translate({x} {y}) scale({})\"><path d=\"{d}\" fill=\"none\" stroke=\"{color}\" stroke-width=\"1.8\" stroke-linecap=\"square\" stroke-linejoin=\"miter\"/></g>",
        size / 24.
    )
}
pub const WEAPONS: &[&str] = &["rifle", "smg", "shotgun", "sniper", "pistol", "knife"];
pub fn weapon(name: &str, x: f32, y: f32, size: f32, color: &str) -> String {
    let d = match name {
        "rifle" => {
            "M3 18H20L27 15H33V12H65V14H84L89 17H111V21H90L86 25H66V27H52L45 25H30L23 23H17L9 32H3ZM37 25H45L41 38H34ZM56 27H65L70 41H61ZM36 12V8H42V12ZM68 14V11H74V14ZM45 26H54V32H44V30H51V28H45Z"
        }
        "smg" => {
            "M4 18H20V22H25V15H64L68 18H86V21H109V24H86V27H64L61 30H31L24 26H20V23H4ZM33 29H42L39 42H31ZM52 30H59V46H52ZM38 15V10H50V15ZM75 27H82V33H75Z"
        }
        "shotgun" => {
            "M2 17H28L35 15H112V19H59L54 22H34L27 23 18 21 8 32H2ZM60 22H94V27H60ZM35 23H43L40 36H33ZM110 14H114V21H110Z"
        }
        "sniper" => {
            "M2 18H24L32 16H76V19H116V22H77L72 26H47L39 24H29L21 22 8 32H2ZM39 25H46L42 37H35ZM57 26H65V35H57ZM42 12H75V16H42ZM45 8H72V13H45ZM91 22 96 37 98 37 94 22ZM98 22 104 37 106 37 101 22Z"
        }
        "pistol" => {
            "M27 9H91L96 13V21H65L60 25H50L47 22H29ZM49 23H62L55 45H41ZM60 24H71V32H58V29H68V26H60ZM31 9V6H35V9ZM86 9V6H90V9Z"
        }
        _ => {
            "M8 37 29 21 35 28 31 33 13 47 7 43ZM32 20 39 14 44 21 95 3 114 4 76 27 47 33 41 40 36 34 40 29Z"
        }
    };
    format!(
        "<g transform=\"translate({x} {y}) scale({})\"><path d=\"{d}\" fill=\"{color}\" stroke=\"{color}\" stroke-width=\"1\" stroke-linejoin=\"miter\"/></g>",
        size / 120.
    )
}
