//! Bounded, deterministic 2D combat and native editable animation assets.
mod art;
mod catalog;
mod render;
mod simulation;

pub use art::{
    AtlasFrame, CombatAtlas, MotionKind, generate_effect_atlas, generate_motion_atlas,
    generate_weapon_atlas,
};
pub use catalog::*;
pub use render::{export_combat_bundle, export_combat_preview, render_combat_frame};
pub use simulation::*;

pub const TICK_MS: u32 = 50;
pub const ARENA_WIDTH: i32 = 640;
pub const ARENA_HEIGHT: i32 = 360;
