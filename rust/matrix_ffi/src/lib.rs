//! Safe Rust interface to the Matrix Engine C ABI (`matrix_capi`).
//!
//! All `unsafe` FFI calls are isolated in this crate. Every callback invoked from C++
//! is guarded with `std::panic::catch_unwind` so Rust panics never unwind across the C ABI.

#![deny(unsafe_op_in_unsafe_fn)]

use std::ffi::{c_void, CStr};
use std::fmt;
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::ptr::NonNull;
use std::slice;
use std::sync::{Arc, Mutex, OnceLock};

pub const EXPECTED_ABI_MAJOR: u32 = 1;
pub const EXPECTED_ABI_MINOR: u32 = 5;

pub mod sys {
    use std::ffi::{c_char, c_void};

    #[repr(C)]
    pub struct MatrixEngineOpaque {
        _private: [u8; 0],
    }

    pub type MatrixEngineHandle = *mut MatrixEngineOpaque;

    #[repr(C)]
    #[derive(Debug, Copy, Clone, PartialEq, Eq)]
    pub enum MatrixStatus {
        Ok = 0,
        InvalidArgument = 1,
        InvalidState = 2,
        PlatformFailure = 3,
        WindowCreationFailed = 4,
        IoFailure = 5,
        NotSupported = 6,
        InternalError = 7,
        AbiMismatch = 8,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, PartialEq, Eq)]
    pub enum MatrixLogLevelC {
        Trace = 0,
        Debug = 1,
        Info = 2,
        Warn = 3,
        Error = 4,
        Fatal = 5,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, PartialEq, Eq)]
    pub enum MatrixPlayModeC {
        Edit = 0,
        Playing = 1,
        Paused = 2,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, PartialEq, Eq)]
    pub struct MatrixAbiVersion {
        pub major: u32,
        pub minor: u32,
        pub patch: u32,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone)]
    pub struct MatrixStringView {
        pub ptr: *const c_char,
        pub len: usize,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone)]
    pub struct MatrixEngineConfigC {
        pub struct_size: u32,
        pub app_name: MatrixStringView,
        pub window_title: MatrixStringView,
        pub window_width: u32,
        pub window_height: u32,
        pub headless: bool,
        pub resizable: bool,
        pub high_dpi: bool,
        pub log_to_console: bool,
        pub log_level: MatrixLogLevelC,
        pub fixed_delta_seconds: f64,
        pub target_fps: u32,
        pub max_frames: u64,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, Default)]
    pub struct MatrixEngineStatsC {
        pub struct_size: u32,
        pub total_frames: u64,
        pub total_fixed_steps: u64,
        pub elapsed_seconds: f64,
        pub last_raw_delta_seconds: f64,
        pub last_fixed_alpha: f64,
        pub average_frame_ms: f64,
        pub window_width: u32,
        pub window_height: u32,
        pub initialized: bool,
        pub headless: bool,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone, Default)]
    pub struct MatrixInputSnapshotC {
        pub struct_size: u32,
        pub mouse_x: f32,
        pub mouse_y: f32,
        pub mouse_delta_x: f32,
        pub mouse_delta_y: f32,
        pub scroll_delta_x: f32,
        pub scroll_delta_y: f32,
        pub total_events_processed: u64,
        pub escape_down: bool,
        pub space_down: bool,
        pub left_mouse_down: bool,
    }

    #[repr(C)]
    #[derive(Debug, Copy, Clone)]
    pub struct MatrixEntityInfoC {
        pub index: u32,
        pub generation: u32,
        pub parent_index: i32,
        pub pos_x: f32,
        pub pos_y: f32,
        pub rotation_radians: f32,
        pub scale_x: f32,
        pub scale_y: f32,
        pub world_pos_x: f32,
        pub world_pos_y: f32,
        pub size_x: f32,
        pub size_y: f32,
        pub color: [f32; 4],
        pub layer: i16,
        pub visible: bool,
        pub has_sprite: bool,
        pub name: [c_char; 64],
        pub texture_path: [c_char; 128],
        pub has_rigidbody: bool,
        pub rb_body_type: u8,
        pub rb_shape_type: u8,
        pub rb_mass: f32,
        pub rb_friction: f32,
        pub rb_restitution: f32,
        pub rb_gravity_scale: f32,
        pub rb_half_x: f32,
        pub rb_half_y: f32,
        pub rb_radius: f32,
        pub rb_fixed_rotation: bool,
        pub rb_is_trigger: bool,
        pub has_camera: bool,
        pub cam_zoom: f32,
        pub cam_primary: bool,
        pub cam_pixel_perfect: bool,
        pub has_tags: bool,
        pub tags: u64,
        pub has_transform3d: bool,
        pub pos3d: [f32; 3],
        pub rot3d: [f32; 4],
        pub scale3d: [f32; 3],
        pub has_mesh3d: bool,
        pub mesh3d_primitive: u8,
        pub mesh3d_albedo: [f32; 4],
        pub mesh3d_metallic: f32,
        pub mesh3d_roughness: f32,
        pub mesh3d_cast_shadows: bool,
        pub mesh3d_visible: bool,
        pub has_light3d: bool,
        pub light3d_type: u8,
        pub light3d_color: [f32; 4],
        pub light3d_intensity: f32,
        pub light3d_range: f32,
        pub light3d_cast_shadows: bool,
        pub has_camera3d: bool,
        pub cam3d_fov: f32,
        pub cam3d_near: f32,
        pub cam3d_far: f32,
        pub cam3d_primary: bool,
        pub has_rigidbody3d: bool,
        pub rb3d_body_type: u8,
        pub rb3d_shape_type: u8,
        pub rb3d_half_x: f32,
        pub rb3d_half_y: f32,
        pub rb3d_half_z: f32,
        pub rb3d_radius: f32,
        pub rb3d_is_trigger: bool,
        pub sprite_uv: [f32; 4],
    }

    impl Default for MatrixEntityInfoC {
        fn default() -> Self {
            // SAFETY: Plain POD zero-initialization.
            unsafe { std::mem::zeroed() }
        }
    }

    pub type MatrixLogCallback = Option<
        extern "C" fn(
            level: MatrixLogLevelC,
            category: MatrixStringView,
            message: MatrixStringView,
            user_data: *mut c_void,
        ),
    >;

    extern "C" {
        pub fn matrix_abi_version() -> MatrixAbiVersion;
        pub fn matrix_abi_is_compatible(expected_major: u32, expected_minor: u32) -> bool;
        pub fn matrix_last_error_message() -> *const c_char;
        pub fn matrix_set_log_callback(
            callback: MatrixLogCallback,
            user_data: *mut c_void,
        ) -> MatrixStatus;
        pub fn matrix_abi_ping(value: u64, out_result: *mut u64) -> MatrixStatus;
        pub fn matrix_memory_live_bytes() -> u64;
        pub fn matrix_engine_config_default() -> MatrixEngineConfigC;
        pub fn matrix_engine_create(
            config: *const MatrixEngineConfigC,
            out_engine: *mut MatrixEngineHandle,
        ) -> MatrixStatus;
        pub fn matrix_engine_destroy(engine: MatrixEngineHandle);
        pub fn matrix_engine_step(
            engine: MatrixEngineHandle,
            out_should_continue: *mut bool,
        ) -> MatrixStatus;
        pub fn matrix_engine_run(engine: MatrixEngineHandle) -> MatrixStatus;
        pub fn matrix_engine_request_shutdown(engine: MatrixEngineHandle) -> MatrixStatus;
        pub fn matrix_engine_get_stats(
            engine: MatrixEngineHandle,
            out_stats: *mut MatrixEngineStatsC,
        ) -> MatrixStatus;
        pub fn matrix_engine_get_input_snapshot(
            engine: MatrixEngineHandle,
            out_snapshot: *mut MatrixInputSnapshotC,
        ) -> MatrixStatus;
        pub fn matrix_engine_push_synthetic_key(
            engine: MatrixEngineHandle,
            key_code: u16,
            is_down: bool,
        ) -> MatrixStatus;

        pub fn matrix_scene_entity_count(
            engine: MatrixEngineHandle,
            out_count: *mut u32,
        ) -> MatrixStatus;
        pub fn matrix_scene_get_entities(
            engine: MatrixEngineHandle,
            out_entities: *mut MatrixEntityInfoC,
            capacity: u32,
            out_written: *mut u32,
        ) -> MatrixStatus;
        pub fn matrix_scene_create_entity(
            engine: MatrixEngineHandle,
            name: MatrixStringView,
            parent_index: i32,
            parent_generation: u32,
            out_index: *mut u32,
            out_generation: *mut u32,
        ) -> MatrixStatus;
        pub fn matrix_scene_destroy_entity(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
        ) -> MatrixStatus;
        pub fn matrix_scene_set_transform(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
            pos_x: f32,
            pos_y: f32,
            rotation_radians: f32,
            scale_x: f32,
            scale_y: f32,
        ) -> MatrixStatus;
        pub fn matrix_scene_set_sprite(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
            size_x: f32,
            size_y: f32,
            r: f32,
            g: f32,
            b: f32,
            a: f32,
            layer: i16,
            visible: bool,
        ) -> MatrixStatus;
        pub fn matrix_scene_set_sprite_texture(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
            texture_path: MatrixStringView,
        ) -> MatrixStatus;
        pub fn matrix_scene_set_sprite_uv(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
            u: f32,
            v: f32,
            w: f32,
            h: f32,
        ) -> MatrixStatus;
        pub fn matrix_scene_set_rigidbody(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
            body_type: u8,
            shape_type: u8,
            mass: f32,
            friction: f32,
            restitution: f32,
            gravity_scale: f32,
            half_x: f32,
            half_y: f32,
            radius: f32,
            fixed_rotation: bool,
            is_trigger: bool,
        ) -> MatrixStatus;
        pub fn matrix_scene_remove_rigidbody(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
        ) -> MatrixStatus;
        pub fn matrix_scene_set_camera(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
            zoom: f32,
            primary: bool,
            pixel_perfect: bool,
        ) -> MatrixStatus;
        pub fn matrix_scene_set_tags(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
            tags: u64,
        ) -> MatrixStatus;
        pub fn matrix_vfs_mount_pack(pack_path: MatrixStringView) -> MatrixStatus;
        pub fn matrix_vfs_clear_mounts();
        pub fn matrix_scene_load_sample_3d(engine: MatrixEngineHandle) -> MatrixStatus;
        pub fn matrix_scene_set_transform3d(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
            pos_x: f32,
            pos_y: f32,
            pos_z: f32,
            rx: f32,
            ry: f32,
            rz: f32,
            rw: f32,
            sx: f32,
            sy: f32,
            sz: f32,
        ) -> MatrixStatus;
        pub fn matrix_scene_set_mesh3d(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
            primitive: u8,
            r: f32,
            g: f32,
            b: f32,
            a: f32,
            metallic: f32,
            roughness: f32,
            cast_shadows: bool,
            visible: bool,
        ) -> MatrixStatus;
        pub fn matrix_scene_set_light3d(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
            light_type: u8,
            r: f32,
            g: f32,
            b: f32,
            a: f32,
            intensity: f32,
            range: f32,
            cast_shadows: bool,
        ) -> MatrixStatus;
        pub fn matrix_scene_set_camera3d(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
            fov_deg: f32,
            near_plane: f32,
            far_plane: f32,
            primary: bool,
        ) -> MatrixStatus;
        pub fn matrix_scene_set_rigidbody3d(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
            body_type: u8,
            shape_type: u8,
            mass: f32,
            friction: f32,
            restitution: f32,
            gravity_scale: f32,
            half_x: f32,
            half_y: f32,
            half_z: f32,
            radius: f32,
            fixed_rotation: bool,
            is_trigger: bool,
        ) -> MatrixStatus;
        pub fn matrix_scene_remove_rigidbody3d(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
        ) -> MatrixStatus;
        pub fn matrix_editor_render_viewport_3d(
            engine: MatrixEngineHandle,
            width: u32,
            height: u32,
            cam_x: f32,
            cam_y: f32,
            cam_z: f32,
            yaw_radians: f32,
            pitch_radians: f32,
            fov_deg: f32,
            show_physics_debug: bool,
            out_rgba: *mut u8,
            capacity_bytes: usize,
            out_width: *mut u32,
            out_height: *mut u32,
        ) -> MatrixStatus;
        pub fn matrix_scene_load_sample(engine: MatrixEngineHandle) -> MatrixStatus;
        pub fn matrix_scene_undo(
            engine: MatrixEngineHandle,
            out_applied: *mut bool,
        ) -> MatrixStatus;
        pub fn matrix_scene_redo(
            engine: MatrixEngineHandle,
            out_applied: *mut bool,
        ) -> MatrixStatus;
        pub fn matrix_scene_save_file(
            engine: MatrixEngineHandle,
            path: MatrixStringView,
        ) -> MatrixStatus;
        pub fn matrix_scene_load_file(
            engine: MatrixEngineHandle,
            path: MatrixStringView,
        ) -> MatrixStatus;
        pub fn matrix_editor_set_play_mode(
            engine: MatrixEngineHandle,
            mode: MatrixPlayModeC,
        ) -> MatrixStatus;
        pub fn matrix_editor_step_simulation(engine: MatrixEngineHandle) -> MatrixStatus;
        pub fn matrix_editor_set_tile(
            engine: MatrixEngineHandle,
            tx: i32,
            ty: i32,
            tile_id: u16,
        ) -> MatrixStatus;
        pub fn matrix_editor_clear_tilemap(engine: MatrixEngineHandle) -> MatrixStatus;
        pub fn matrix_editor_set_tilemap_tileset(
            engine: MatrixEngineHandle,
            texture_path: MatrixStringView,
            cols: u32,
            rows: u32,
        ) -> MatrixStatus;
        pub fn matrix_editor_load_tilemap_file(
            engine: MatrixEngineHandle,
            path: MatrixStringView,
        ) -> MatrixStatus;
        pub fn matrix_editor_save_tilemap_file(
            engine: MatrixEngineHandle,
            path: MatrixStringView,
        ) -> MatrixStatus;
        pub fn matrix_editor_render_viewport(
            engine: MatrixEngineHandle,
            width: u32,
            height: u32,
            cam_x: f32,
            cam_y: f32,
            cam_zoom: f32,
            show_physics_debug: bool,
            out_rgba: *mut u8,
            capacity_bytes: usize,
            out_width: *mut u32,
            out_height: *mut u32,
        ) -> MatrixStatus;
        pub fn matrix_sound_preset_count() -> u32;
        pub fn matrix_sound_preset_name(preset_index: u32) -> *const c_char;
        pub fn matrix_sound_synthesize_preset_preview(
            preset_index: u32,
            seed: u32,
            variation: f32,
            pitch_scale: f32,
            reverb_mix: f32,
            delay_mix: f32,
            out_peaks: *mut f32,
            peak_bucket_count: u32,
            out_duration_sec: *mut f32,
            out_rms: *mut f32,
        ) -> MatrixStatus;
        pub fn matrix_sound_export_preset_wav(
            preset_index: u32,
            seed: u32,
            variation: f32,
            pitch_scale: f32,
            reverb_mix: f32,
            delay_mix: f32,
            out_wav_path: MatrixStringView,
        ) -> MatrixStatus;
        pub fn matrix_sound_export_recipe_wav(
            recipe_path: MatrixStringView,
            seed: u32,
            variation: f32,
            pitch_scale: f32,
            out_wav_path: MatrixStringView,
        ) -> MatrixStatus;
        pub fn matrix_sound_play_preset(
            engine: MatrixEngineHandle,
            preset_index: u32,
            seed: u32,
            variation: f32,
            pitch_scale: f32,
            volume: f32,
            reverb_mix: f32,
        ) -> MatrixStatus;
        pub fn matrix_sound_set_master_volume(
            engine: MatrixEngineHandle,
            volume: f32,
        ) -> MatrixStatus;
        pub fn matrix_scene_set_audio_source3d(
            engine: MatrixEngineHandle,
            entity_index: u32,
            entity_generation: u32,
            clip_uri: MatrixStringView,
            volume: f32,
            pitch: f32,
            max_distance: f32,
            seed: u32,
            variation: f32,
            is_loop: bool,
            spatial: bool,
            play_on_start: bool,
        ) -> MatrixStatus;
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct MatrixError {
    pub status: sys::MatrixStatus,
    pub message: String,
}

impl fmt::Display for MatrixError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{:?}: {}", self.status, self.message)
    }
}

impl std::error::Error for MatrixError {}

pub type MatrixResult<T> = Result<T, MatrixError>;

#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub struct AbiVersion {
    pub major: u32,
    pub minor: u32,
    pub patch: u32,
}

#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum LogLevel {
    Trace,
    Debug,
    Info,
    Warn,
    Error,
    Fatal,
}

#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum PlayMode {
    Edit,
    Playing,
    Paused,
}

impl From<PlayMode> for sys::MatrixPlayModeC {
    fn from(m: PlayMode) -> Self {
        match m {
            PlayMode::Edit => sys::MatrixPlayModeC::Edit,
            PlayMode::Playing => sys::MatrixPlayModeC::Playing,
            PlayMode::Paused => sys::MatrixPlayModeC::Paused,
        }
    }
}

impl From<LogLevel> for sys::MatrixLogLevelC {
    fn from(lvl: LogLevel) -> Self {
        match lvl {
            LogLevel::Trace => sys::MatrixLogLevelC::Trace,
            LogLevel::Debug => sys::MatrixLogLevelC::Debug,
            LogLevel::Info => sys::MatrixLogLevelC::Info,
            LogLevel::Warn => sys::MatrixLogLevelC::Warn,
            LogLevel::Error => sys::MatrixLogLevelC::Error,
            LogLevel::Fatal => sys::MatrixLogLevelC::Fatal,
        }
    }
}

impl From<sys::MatrixLogLevelC> for LogLevel {
    fn from(lvl: sys::MatrixLogLevelC) -> Self {
        match lvl {
            sys::MatrixLogLevelC::Trace => LogLevel::Trace,
            sys::MatrixLogLevelC::Debug => LogLevel::Debug,
            sys::MatrixLogLevelC::Info => LogLevel::Info,
            sys::MatrixLogLevelC::Warn => LogLevel::Warn,
            sys::MatrixLogLevelC::Error => LogLevel::Error,
            sys::MatrixLogLevelC::Fatal => LogLevel::Fatal,
        }
    }
}

#[derive(Debug, Clone)]
pub struct EngineConfig {
    pub app_name: String,
    pub window_title: String,
    pub window_width: u32,
    pub window_height: u32,
    pub headless: bool,
    pub resizable: bool,
    pub high_dpi: bool,
    pub log_to_console: bool,
    pub log_level: LogLevel,
    pub fixed_delta_seconds: f64,
    pub target_fps: u32,
    pub max_frames: u64,
}

impl Default for EngineConfig {
    fn default() -> Self {
        Self {
            app_name: "Matrix Application".to_string(),
            window_title: "Matrix Engine".to_string(),
            window_width: 1280,
            window_height: 720,
            headless: false,
            resizable: true,
            high_dpi: true,
            log_to_console: true,
            log_level: LogLevel::Info,
            fixed_delta_seconds: 1.0 / 60.0,
            target_fps: 60,
            max_frames: 0,
        }
    }
}

#[derive(Debug, Copy, Clone, Default)]
pub struct EngineStats {
    pub total_frames: u64,
    pub total_fixed_steps: u64,
    pub elapsed_seconds: f64,
    pub last_raw_delta_seconds: f64,
    pub last_fixed_alpha: f64,
    pub average_frame_ms: f64,
    pub window_width: u32,
    pub window_height: u32,
    pub initialized: bool,
    pub headless: bool,
}

#[derive(Debug, Copy, Clone, Default)]
pub struct InputSnapshot {
    pub mouse_x: f32,
    pub mouse_y: f32,
    pub mouse_delta_x: f32,
    pub mouse_delta_y: f32,
    pub scroll_delta_x: f32,
    pub scroll_delta_y: f32,
    pub total_events_processed: u64,
    pub escape_down: bool,
    pub space_down: bool,
    pub left_mouse_down: bool,
}

#[derive(Debug, Copy, Clone, PartialEq, Eq, Hash)]
pub struct EntityRef {
    pub index: u32,
    pub generation: u32,
}

#[derive(Debug, Clone)]
pub struct RenderedFrame {
    pub width: u32,
    pub height: u32,
    pub rgba: Vec<u8>,
}

#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum BodyType {
    Static = 0,
    Dynamic = 1,
    Kinematic = 2,
}

impl BodyType {
    pub fn from_u8(v: u8) -> Self {
        match v {
            0 => Self::Static,
            2 => Self::Kinematic,
            _ => Self::Dynamic,
        }
    }
}

#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum ColliderShape {
    Box = 0,
    Circle = 1,
    Capsule = 2,
    Polygon = 3,
}

impl ColliderShape {
    pub fn from_u8(v: u8) -> Self {
        match v {
            1 => Self::Circle,
            2 => Self::Capsule,
            3 => Self::Polygon,
            _ => Self::Box,
        }
    }
}

#[derive(Debug, Copy, Clone)]
pub struct RigidBody2DInfo {
    pub body_type: BodyType,
    pub shape: ColliderShape,
    pub mass: f32,
    pub friction: f32,
    pub restitution: f32,
    pub gravity_scale: f32,
    pub half_x: f32,
    pub half_y: f32,
    pub radius: f32,
    pub fixed_rotation: bool,
    pub is_trigger: bool,
}

impl Default for RigidBody2DInfo {
    fn default() -> Self {
        Self {
            body_type: BodyType::Dynamic,
            shape: ColliderShape::Box,
            mass: 1.0,
            friction: 0.4,
            restitution: 0.2,
            gravity_scale: 1.0,
            half_x: 16.0,
            half_y: 16.0,
            radius: 16.0,
            fixed_rotation: false,
            is_trigger: false,
        }
    }
}

#[derive(Debug, Copy, Clone)]
pub struct Camera2DInfo {
    pub zoom: f32,
    pub primary: bool,
    pub pixel_perfect: bool,
}

#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum MeshPrimitive3D {
    Cube = 0,
    Sphere = 1,
    Plane = 2,
    Capsule = 3,
    Cylinder = 4,
    ObjAsset = 5,
    SkinnedGlb = 6,
}

impl MeshPrimitive3D {
    pub fn from_u8(v: u8) -> Self {
        match v {
            1 => Self::Sphere,
            2 => Self::Plane,
            3 => Self::Capsule,
            4 => Self::Cylinder,
            5 => Self::ObjAsset,
            6 => Self::SkinnedGlb,
            _ => Self::Cube,
        }
    }
}

#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum LightType3D {
    Directional = 0,
    Point = 1,
    Spot = 2,
}

impl LightType3D {
    pub fn from_u8(v: u8) -> Self {
        match v {
            1 => Self::Point,
            2 => Self::Spot,
            _ => Self::Directional,
        }
    }
}

#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum BodyType3D {
    Static = 0,
    Dynamic = 1,
    Kinematic = 2,
}

impl BodyType3D {
    pub fn from_u8(v: u8) -> Self {
        match v {
            0 => Self::Static,
            2 => Self::Kinematic,
            _ => Self::Dynamic,
        }
    }
}

#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum ColliderShape3D {
    Box = 0,
    Sphere = 1,
    Capsule = 2,
}

impl ColliderShape3D {
    pub fn from_u8(v: u8) -> Self {
        match v {
            1 => Self::Sphere,
            2 => Self::Capsule,
            _ => Self::Box,
        }
    }
}

#[derive(Debug, Copy, Clone)]
pub struct Transform3DInfo {
    pub position: [f32; 3],
    pub rotation_quat: [f32; 4],
    pub scale: [f32; 3],
}

impl Default for Transform3DInfo {
    fn default() -> Self {
        Self {
            position: [0.0, 0.0, 0.0],
            rotation_quat: [0.0, 0.0, 0.0, 1.0],
            scale: [1.0, 1.0, 1.0],
        }
    }
}

#[derive(Debug, Copy, Clone)]
pub struct MeshRenderer3DInfo {
    pub primitive: MeshPrimitive3D,
    pub albedo: [f32; 4],
    pub metallic: f32,
    pub roughness: f32,
    pub cast_shadows: bool,
    pub visible: bool,
}

impl Default for MeshRenderer3DInfo {
    fn default() -> Self {
        Self {
            primitive: MeshPrimitive3D::Cube,
            albedo: [0.85, 0.85, 0.85, 1.0],
            metallic: 0.1,
            roughness: 0.5,
            cast_shadows: true,
            visible: true,
        }
    }
}

#[derive(Debug, Copy, Clone)]
pub struct Light3DInfo {
    pub light_type: LightType3D,
    pub color: [f32; 4],
    pub intensity: f32,
    pub range: f32,
    pub cast_shadows: bool,
}

impl Default for Light3DInfo {
    fn default() -> Self {
        Self {
            light_type: LightType3D::Directional,
            color: [1.0, 0.96, 0.9, 1.0],
            intensity: 2.5,
            range: 12.0,
            cast_shadows: true,
        }
    }
}

#[derive(Debug, Copy, Clone)]
pub struct Camera3DInfo {
    pub fov_deg: f32,
    pub near_plane: f32,
    pub far_plane: f32,
    pub primary: bool,
}

impl Default for Camera3DInfo {
    fn default() -> Self {
        Self {
            fov_deg: 60.0,
            near_plane: 0.1,
            far_plane: 200.0,
            primary: false,
        }
    }
}

#[derive(Debug, Copy, Clone)]
pub struct RigidBody3DInfo {
    pub body_type: BodyType3D,
    pub shape: ColliderShape3D,
    pub mass: f32,
    pub friction: f32,
    pub restitution: f32,
    pub gravity_scale: f32,
    pub half_x: f32,
    pub half_y: f32,
    pub half_z: f32,
    pub radius: f32,
    pub fixed_rotation: bool,
    pub is_trigger: bool,
}

impl Default for RigidBody3DInfo {
    fn default() -> Self {
        Self {
            body_type: BodyType3D::Dynamic,
            shape: ColliderShape3D::Box,
            mass: 1.0,
            friction: 0.5,
            restitution: 0.1,
            gravity_scale: 1.0,
            half_x: 0.5,
            half_y: 0.5,
            half_z: 0.5,
            radius: 0.5,
            fixed_rotation: false,
            is_trigger: false,
        }
    }
}

#[derive(Debug, Clone)]
pub struct EntitySnapshot {
    pub index: u32,
    pub generation: u32,
    pub parent_index: i32,
    pub name: String,
    pub pos_x: f32,
    pub pos_y: f32,
    pub rotation_radians: f32,
    pub scale_x: f32,
    pub scale_y: f32,
    pub world_pos_x: f32,
    pub world_pos_y: f32,
    pub size_x: f32,
    pub size_y: f32,
    pub color: [f32; 4],
    pub layer: i16,
    pub visible: bool,
    pub has_sprite: bool,
    pub texture_path: String,
    pub sprite_uv: [f32; 4],
    pub rigidbody: Option<RigidBody2DInfo>,
    pub camera: Option<Camera2DInfo>,
    pub tags: Option<u64>,
    pub transform3d: Option<Transform3DInfo>,
    pub mesh3d: Option<MeshRenderer3DInfo>,
    pub light3d: Option<Light3DInfo>,
    pub camera3d: Option<Camera3DInfo>,
    pub rigidbody3d: Option<RigidBody3DInfo>,
}

impl EntitySnapshot {
    pub fn entity_ref(&self) -> EntityRef {
        EntityRef {
            index: self.index,
            generation: self.generation,
        }
    }
}

pub mod keys {
    pub const ESCAPE: u16 = 49;
    pub const SPACE: u16 = 53;
}

fn read_last_error(status: sys::MatrixStatus) -> MatrixError {
    // SAFETY: `matrix_last_error_message` returns a valid null-terminated thread-local C string.
    let msg = unsafe {
        let ptr = sys::matrix_last_error_message();
        if ptr.is_null() {
            "unknown error".to_string()
        } else {
            CStr::from_ptr(ptr).to_string_lossy().into_owned()
        }
    };
    MatrixError {
        status,
        message: msg,
    }
}

fn check_status(status: sys::MatrixStatus) -> MatrixResult<()> {
    if status == sys::MatrixStatus::Ok {
        Ok(())
    } else {
        Err(read_last_error(status))
    }
}

pub fn abi_version() -> AbiVersion {
    // SAFETY: Pure value-returning C ABI query.
    let v = unsafe { sys::matrix_abi_version() };
    AbiVersion {
        major: v.major,
        minor: v.minor,
        patch: v.patch,
    }
}

pub fn is_abi_compatible() -> bool {
    // SAFETY: Pure value-returning C ABI compatibility check.
    unsafe { sys::matrix_abi_is_compatible(EXPECTED_ABI_MAJOR, EXPECTED_ABI_MINOR) }
}

pub fn abi_ping(value: u64) -> MatrixResult<u64> {
    let mut out = 0u64;
    // SAFETY: `out` is a valid stack pointer for the duration of the call.
    let status = unsafe { sys::matrix_abi_ping(value, &mut out) };
    check_status(status)?;
    Ok(out)
}

pub fn live_memory_bytes() -> u64 {
    // SAFETY: Thread-safe atomic counter read.
    unsafe { sys::matrix_memory_live_bytes() }
}

type LogHandler = Arc<dyn Fn(LogLevel, &str, &str) + Send + Sync>;

fn log_handler_slot() -> &'static Mutex<Option<LogHandler>> {
    static SLOT: OnceLock<Mutex<Option<LogHandler>>> = OnceLock::new();
    SLOT.get_or_init(|| Mutex::new(None))
}

unsafe fn slice_from_view<'a>(view: sys::MatrixStringView) -> &'a str {
    if view.ptr.is_null() || view.len == 0 {
        return "";
    }
    // SAFETY: C++ guarantees `view.ptr` points to `view.len` UTF-8 bytes for the callback's duration.
    let bytes = unsafe { slice::from_raw_parts(view.ptr as *const u8, view.len) };
    std::str::from_utf8(bytes).unwrap_or("<invalid-utf8>")
}

extern "C" fn log_trampoline(
    level: sys::MatrixLogLevelC,
    category: sys::MatrixStringView,
    message: sys::MatrixStringView,
    _user_data: *mut c_void,
) {
    // Never allow a Rust panic to unwind across the C ABI.
    let _ = catch_unwind(AssertUnwindSafe(|| {
        // SAFETY: `category` and `message` are borrowed for the duration of this call.
        let cat = unsafe { slice_from_view(category) };
        let msg = unsafe { slice_from_view(message) };
        let handler = {
            let guard = log_handler_slot()
                .lock()
                .unwrap_or_else(|e| e.into_inner());
            guard.as_ref().map(Arc::clone)
        };
        if let Some(handler) = handler {
            handler(level.into(), cat, msg);
        }
    }));
}

pub fn set_log_callback<F>(handler: F) -> MatrixResult<()>
where
    F: Fn(LogLevel, &str, &str) + Send + Sync + 'static,
{
    if !is_abi_compatible() {
        return Err(MatrixError {
            status: sys::MatrixStatus::AbiMismatch,
            message: "Matrix C ABI version mismatch".to_string(),
        });
    }
    {
        let mut guard = log_handler_slot()
            .lock()
            .unwrap_or_else(|e| e.into_inner());
        *guard = Some(Arc::new(handler));
    }
    // SAFETY: `log_trampoline` has C linkage and catches all panics.
    let status = unsafe { sys::matrix_set_log_callback(Some(log_trampoline), std::ptr::null_mut()) };
    check_status(status)
}

pub fn clear_log_callback() -> MatrixResult<()> {
    // SAFETY: Passing null clears the global callback in C++.
    let status = unsafe { sys::matrix_set_log_callback(None, std::ptr::null_mut()) };
    check_status(status)?;
    if let Ok(mut guard) = log_handler_slot().lock() {
        *guard = None;
    }
    Ok(())
}

fn to_string_view(s: &str) -> sys::MatrixStringView {
    sys::MatrixStringView {
        ptr: s.as_ptr().cast::<std::ffi::c_char>(),
        len: s.len(),
    }
}

pub struct Engine {
    handle: NonNull<sys::MatrixEngineOpaque>,
}

impl Engine {
    pub fn create(config: &EngineConfig) -> MatrixResult<Self> {
        if !is_abi_compatible() {
            return Err(MatrixError {
                status: sys::MatrixStatus::AbiMismatch,
                message: format!(
                    "Incompatible matrix_capi ABI version: got {:?}, expected {}.{}",
                    abi_version(),
                    EXPECTED_ABI_MAJOR,
                    EXPECTED_ABI_MINOR
                ),
            });
        }

        let cfg_c = sys::MatrixEngineConfigC {
            struct_size: std::mem::size_of::<sys::MatrixEngineConfigC>() as u32,
            app_name: to_string_view(&config.app_name),
            window_title: to_string_view(&config.window_title),
            window_width: config.window_width,
            window_height: config.window_height,
            headless: config.headless,
            resizable: config.resizable,
            high_dpi: config.high_dpi,
            log_to_console: config.log_to_console,
            log_level: config.log_level.into(),
            fixed_delta_seconds: config.fixed_delta_seconds,
            target_fps: config.target_fps,
            max_frames: config.max_frames,
        };

        let mut raw_handle: sys::MatrixEngineHandle = std::ptr::null_mut();
        // SAFETY: `cfg_c` and `raw_handle` are valid for the duration of `matrix_engine_create`.
        let status = unsafe { sys::matrix_engine_create(&cfg_c, &mut raw_handle) };
        check_status(status)?;

        let handle = NonNull::new(raw_handle).ok_or_else(|| MatrixError {
            status: sys::MatrixStatus::InternalError,
            message: "matrix_engine_create succeeded but returned a null handle".to_string(),
        })?;
        Ok(Self { handle })
    }

    pub fn step(&mut self) -> MatrixResult<bool> {
        let mut should_continue = false;
        // SAFETY: `self.handle` is owned and valid.
        let status = unsafe { sys::matrix_engine_step(self.handle.as_ptr(), &mut should_continue) };
        check_status(status)?;
        Ok(should_continue)
    }

    pub fn run(&mut self) -> MatrixResult<()> {
        // SAFETY: `self.handle` is owned and valid.
        let status = unsafe { sys::matrix_engine_run(self.handle.as_ptr()) };
        check_status(status)
    }

    pub fn request_shutdown(&self) -> MatrixResult<()> {
        // SAFETY: Thread-safe shutdown signal.
        let status = unsafe { sys::matrix_engine_request_shutdown(self.handle.as_ptr()) };
        check_status(status)
    }

    pub fn stats(&self) -> MatrixResult<EngineStats> {
        let mut out = sys::MatrixEngineStatsC {
            struct_size: std::mem::size_of::<sys::MatrixEngineStatsC>() as u32,
            ..Default::default()
        };
        // SAFETY: `self.handle` is valid.
        let status = unsafe { sys::matrix_engine_get_stats(self.handle.as_ptr(), &mut out) };
        check_status(status)?;
        Ok(EngineStats {
            total_frames: out.total_frames,
            total_fixed_steps: out.total_fixed_steps,
            elapsed_seconds: out.elapsed_seconds,
            last_raw_delta_seconds: out.last_raw_delta_seconds,
            last_fixed_alpha: out.last_fixed_alpha,
            average_frame_ms: out.average_frame_ms,
            window_width: out.window_width,
            window_height: out.window_height,
            initialized: out.initialized,
            headless: out.headless,
        })
    }

    pub fn input_snapshot(&self) -> MatrixResult<InputSnapshot> {
        let mut out = sys::MatrixInputSnapshotC {
            struct_size: std::mem::size_of::<sys::MatrixInputSnapshotC>() as u32,
            ..Default::default()
        };
        // SAFETY: `self.handle` is valid.
        let status =
            unsafe { sys::matrix_engine_get_input_snapshot(self.handle.as_ptr(), &mut out) };
        check_status(status)?;
        Ok(InputSnapshot {
            mouse_x: out.mouse_x,
            mouse_y: out.mouse_y,
            mouse_delta_x: out.mouse_delta_x,
            mouse_delta_y: out.mouse_delta_y,
            scroll_delta_x: out.scroll_delta_x,
            scroll_delta_y: out.scroll_delta_y,
            total_events_processed: out.total_events_processed,
            escape_down: out.escape_down,
            space_down: out.space_down,
            left_mouse_down: out.left_mouse_down,
        })
    }

    pub fn push_synthetic_key(&mut self, key_code: u16, is_down: bool) -> MatrixResult<()> {
        // SAFETY: `self.handle` is owned and valid.
        let status = unsafe {
            sys::matrix_engine_push_synthetic_key(self.handle.as_ptr(), key_code, is_down)
        };
        check_status(status)
    }

    pub fn get_entities(&self) -> MatrixResult<Vec<EntitySnapshot>> {
        let mut count = 0u32;
        // SAFETY: `self.handle` is valid.
        let status = unsafe { sys::matrix_scene_entity_count(self.handle.as_ptr(), &mut count) };
        check_status(status)?;
        if count == 0 {
            return Ok(Vec::new());
        }
        let mut raw = vec![sys::MatrixEntityInfoC::default(); count as usize];
        let mut written = 0u32;
        // SAFETY: `raw` holds `count` elements.
        let status2 = unsafe {
            sys::matrix_scene_get_entities(
                self.handle.as_ptr(),
                raw.as_mut_ptr(),
                count,
                &mut written,
            )
        };
        check_status(status2)?;
        let out = raw[..written as usize]
            .iter()
            .map(|e| {
                let name = unsafe { CStr::from_ptr(e.name.as_ptr()) }
                    .to_string_lossy()
                    .into_owned();
                let texture_path = unsafe { CStr::from_ptr(e.texture_path.as_ptr()) }
                    .to_string_lossy()
                    .into_owned();
                let rigidbody = if e.has_rigidbody {
                    Some(RigidBody2DInfo {
                        body_type: BodyType::from_u8(e.rb_body_type),
                        shape: ColliderShape::from_u8(e.rb_shape_type),
                        mass: e.rb_mass,
                        friction: e.rb_friction,
                        restitution: e.rb_restitution,
                        gravity_scale: e.rb_gravity_scale,
                        half_x: e.rb_half_x,
                        half_y: e.rb_half_y,
                        radius: e.rb_radius,
                        fixed_rotation: e.rb_fixed_rotation,
                        is_trigger: e.rb_is_trigger,
                    })
                } else {
                    None
                };
                let camera = if e.has_camera {
                    Some(Camera2DInfo {
                        zoom: e.cam_zoom,
                        primary: e.cam_primary,
                        pixel_perfect: e.cam_pixel_perfect,
                    })
                } else {
                    None
                };
                let transform3d = if e.has_transform3d {
                    Some(Transform3DInfo {
                        position: e.pos3d,
                        rotation_quat: e.rot3d,
                        scale: e.scale3d,
                    })
                } else {
                    None
                };
                let mesh3d = if e.has_mesh3d {
                    Some(MeshRenderer3DInfo {
                        primitive: MeshPrimitive3D::from_u8(e.mesh3d_primitive),
                        albedo: e.mesh3d_albedo,
                        metallic: e.mesh3d_metallic,
                        roughness: e.mesh3d_roughness,
                        cast_shadows: e.mesh3d_cast_shadows,
                        visible: e.mesh3d_visible,
                    })
                } else {
                    None
                };
                let light3d = if e.has_light3d {
                    Some(Light3DInfo {
                        light_type: LightType3D::from_u8(e.light3d_type),
                        color: e.light3d_color,
                        intensity: e.light3d_intensity,
                        range: e.light3d_range,
                        cast_shadows: e.light3d_cast_shadows,
                    })
                } else {
                    None
                };
                let camera3d = if e.has_camera3d {
                    Some(Camera3DInfo {
                        fov_deg: e.cam3d_fov,
                        near_plane: e.cam3d_near,
                        far_plane: e.cam3d_far,
                        primary: e.cam3d_primary,
                    })
                } else {
                    None
                };
                let rigidbody3d = if e.has_rigidbody3d {
                    Some(RigidBody3DInfo {
                        body_type: BodyType3D::from_u8(e.rb3d_body_type),
                        shape: ColliderShape3D::from_u8(e.rb3d_shape_type),
                        half_x: e.rb3d_half_x,
                        half_y: e.rb3d_half_y,
                        half_z: e.rb3d_half_z,
                        radius: e.rb3d_radius,
                        is_trigger: e.rb3d_is_trigger,
                        ..RigidBody3DInfo::default()
                    })
                } else {
                    None
                };
                EntitySnapshot {
                    index: e.index,
                    generation: e.generation,
                    parent_index: e.parent_index,
                    name,
                    pos_x: e.pos_x,
                    pos_y: e.pos_y,
                    rotation_radians: e.rotation_radians,
                    scale_x: e.scale_x,
                    scale_y: e.scale_y,
                    world_pos_x: e.world_pos_x,
                    world_pos_y: e.world_pos_y,
                    size_x: e.size_x,
                    size_y: e.size_y,
                    color: e.color,
                    layer: e.layer,
                    visible: e.visible,
                    has_sprite: e.has_sprite,
                    texture_path,
                    sprite_uv: e.sprite_uv,
                    rigidbody,
                    camera,
                    tags: if e.has_tags { Some(e.tags) } else { None },
                    transform3d,
                    mesh3d,
                    light3d,
                    camera3d,
                    rigidbody3d,
                }
            })
            .collect();
        Ok(out)
    }

    pub fn create_entity(
        &mut self,
        name: &str,
        parent: Option<EntityRef>,
    ) -> MatrixResult<EntityRef> {
        let mut out_idx = 0u32;
        let mut out_gen = 0u32;
        let (p_idx, p_gen) = match parent {
            Some(p) => (p.index as i32, p.generation),
            None => (-1, 0),
        };
        // SAFETY: `name` slice is borrowed for call duration.
        let status = unsafe {
            sys::matrix_scene_create_entity(
                self.handle.as_ptr(),
                to_string_view(name),
                p_idx,
                p_gen,
                &mut out_idx,
                &mut out_gen,
            )
        };
        check_status(status)?;
        Ok(EntityRef {
            index: out_idx,
            generation: out_gen,
        })
    }

    pub fn destroy_entity(&mut self, entity: EntityRef) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe {
            sys::matrix_scene_destroy_entity(self.handle.as_ptr(), entity.index, entity.generation)
        };
        check_status(status)
    }

    pub fn set_transform(
        &mut self,
        entity: EntityRef,
        pos_x: f32,
        pos_y: f32,
        rotation_radians: f32,
        scale_x: f32,
        scale_y: f32,
    ) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe {
            sys::matrix_scene_set_transform(
                self.handle.as_ptr(),
                entity.index,
                entity.generation,
                pos_x,
                pos_y,
                rotation_radians,
                scale_x,
                scale_y,
            )
        };
        check_status(status)
    }

    #[allow(clippy::too_many_arguments)]
    pub fn set_sprite(
        &mut self,
        entity: EntityRef,
        size_x: f32,
        size_y: f32,
        color: [f32; 4],
        layer: i16,
        visible: bool,
    ) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe {
            sys::matrix_scene_set_sprite(
                self.handle.as_ptr(),
                entity.index,
                entity.generation,
                size_x,
                size_y,
                color[0],
                color[1],
                color[2],
                color[3],
                layer,
                visible,
            )
        };
        check_status(status)
    }

    pub fn set_sprite_texture(
        &mut self,
        entity: EntityRef,
        texture_path: &str,
    ) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid and `texture_path` is borrowed for call duration.
        let status = unsafe {
            sys::matrix_scene_set_sprite_texture(
                self.handle.as_ptr(),
                entity.index,
                entity.generation,
                to_string_view(texture_path),
            )
        };
        check_status(status)
    }

    pub fn set_sprite_uv(
        &mut self,
        entity: EntityRef,
        uv: [f32; 4],
    ) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe {
            sys::matrix_scene_set_sprite_uv(
                self.handle.as_ptr(),
                entity.index,
                entity.generation,
                uv[0],
                uv[1],
                uv[2],
                uv[3],
            )
        };
        check_status(status)
    }

    pub fn set_rigidbody(
        &mut self,
        entity: EntityRef,
        rb: &RigidBody2DInfo,
    ) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe {
            sys::matrix_scene_set_rigidbody(
                self.handle.as_ptr(),
                entity.index,
                entity.generation,
                rb.body_type as u8,
                rb.shape as u8,
                rb.mass,
                rb.friction,
                rb.restitution,
                rb.gravity_scale,
                rb.half_x,
                rb.half_y,
                rb.radius,
                rb.fixed_rotation,
                rb.is_trigger,
            )
        };
        check_status(status)
    }

    pub fn remove_rigidbody(&mut self, entity: EntityRef) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe {
            sys::matrix_scene_remove_rigidbody(
                self.handle.as_ptr(),
                entity.index,
                entity.generation,
            )
        };
        check_status(status)
    }

    pub fn set_camera(&mut self, entity: EntityRef, cam: &Camera2DInfo) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe {
            sys::matrix_scene_set_camera(
                self.handle.as_ptr(),
                entity.index,
                entity.generation,
                cam.zoom,
                cam.primary,
                cam.pixel_perfect,
            )
        };
        check_status(status)
    }

    pub fn set_tags(&mut self, entity: EntityRef, tags: u64) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe {
            sys::matrix_scene_set_tags(self.handle.as_ptr(), entity.index, entity.generation, tags)
        };
        check_status(status)
    }

    pub fn mount_pack(pack_path: &str) -> MatrixResult<()> {
        // SAFETY: `pack_path` is borrowed for call duration.
        let status = unsafe { sys::matrix_vfs_mount_pack(to_string_view(pack_path)) };
        check_status(status)
    }

    pub fn clear_pack_mounts() {
        // SAFETY: Clears global C++ AssetVFS pack mounts.
        unsafe {
            sys::matrix_vfs_clear_mounts();
        }
    }

    pub fn load_sample_scene(&mut self) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe { sys::matrix_scene_load_sample(self.handle.as_ptr()) };
        check_status(status)
    }

    pub fn load_sample_scene_3d(&mut self) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe { sys::matrix_scene_load_sample_3d(self.handle.as_ptr()) };
        check_status(status)
    }

    pub fn set_transform3d(
        &mut self,
        entity: EntityRef,
        tr: &Transform3DInfo,
    ) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe {
            sys::matrix_scene_set_transform3d(
                self.handle.as_ptr(),
                entity.index,
                entity.generation,
                tr.position[0],
                tr.position[1],
                tr.position[2],
                tr.rotation_quat[0],
                tr.rotation_quat[1],
                tr.rotation_quat[2],
                tr.rotation_quat[3],
                tr.scale[0],
                tr.scale[1],
                tr.scale[2],
            )
        };
        check_status(status)
    }

    pub fn set_mesh3d(
        &mut self,
        entity: EntityRef,
        mesh: &MeshRenderer3DInfo,
    ) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe {
            sys::matrix_scene_set_mesh3d(
                self.handle.as_ptr(),
                entity.index,
                entity.generation,
                mesh.primitive as u8,
                mesh.albedo[0],
                mesh.albedo[1],
                mesh.albedo[2],
                mesh.albedo[3],
                mesh.metallic,
                mesh.roughness,
                mesh.cast_shadows,
                mesh.visible,
            )
        };
        check_status(status)
    }

    pub fn set_light3d(&mut self, entity: EntityRef, light: &Light3DInfo) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe {
            sys::matrix_scene_set_light3d(
                self.handle.as_ptr(),
                entity.index,
                entity.generation,
                light.light_type as u8,
                light.color[0],
                light.color[1],
                light.color[2],
                light.color[3],
                light.intensity,
                light.range,
                light.cast_shadows,
            )
        };
        check_status(status)
    }

    pub fn set_camera3d(&mut self, entity: EntityRef, cam: &Camera3DInfo) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe {
            sys::matrix_scene_set_camera3d(
                self.handle.as_ptr(),
                entity.index,
                entity.generation,
                cam.fov_deg,
                cam.near_plane,
                cam.far_plane,
                cam.primary,
            )
        };
        check_status(status)
    }

    pub fn set_rigidbody3d(
        &mut self,
        entity: EntityRef,
        rb: &RigidBody3DInfo,
    ) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe {
            sys::matrix_scene_set_rigidbody3d(
                self.handle.as_ptr(),
                entity.index,
                entity.generation,
                rb.body_type as u8,
                rb.shape as u8,
                rb.mass,
                rb.friction,
                rb.restitution,
                rb.gravity_scale,
                rb.half_x,
                rb.half_y,
                rb.half_z,
                rb.radius,
                rb.fixed_rotation,
                rb.is_trigger,
            )
        };
        check_status(status)
    }

    pub fn remove_rigidbody3d(&mut self, entity: EntityRef) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe {
            sys::matrix_scene_remove_rigidbody3d(
                self.handle.as_ptr(),
                entity.index,
                entity.generation,
            )
        };
        check_status(status)
    }

    #[allow(clippy::too_many_arguments)]
    pub fn render_viewport_3d(
        &mut self,
        width: u32,
        height: u32,
        cam_pos: [f32; 3],
        yaw_radians: f32,
        pitch_radians: f32,
        fov_deg: f32,
        show_physics_debug: bool,
    ) -> MatrixResult<RenderedFrame> {
        let clamped_w = width.clamp(16, 4096);
        let clamped_h = height.clamp(16, 4096);
        let capacity = (clamped_w as usize) * (clamped_h as usize) * 4;
        let mut rgba = vec![0u8; capacity];
        let mut out_w = 0u32;
        let mut out_h = 0u32;
        // SAFETY: `rgba` is sized for `capacity` bytes and pointers remain valid during the call.
        let status = unsafe {
            sys::matrix_editor_render_viewport_3d(
                self.handle.as_ptr(),
                clamped_w,
                clamped_h,
                cam_pos[0],
                cam_pos[1],
                cam_pos[2],
                yaw_radians,
                pitch_radians,
                fov_deg,
                show_physics_debug,
                rgba.as_mut_ptr(),
                rgba.len(),
                &mut out_w,
                &mut out_h,
            )
        };
        check_status(status)?;
        let actual_len = (out_w as usize) * (out_h as usize) * 4;
        rgba.truncate(actual_len.min(rgba.len()));
        Ok(RenderedFrame {
            width: out_w,
            height: out_h,
            rgba,
        })
    }

    pub fn undo(&mut self) -> MatrixResult<bool> {
        let mut applied = false;
        // SAFETY: `self.handle` is valid.
        let status = unsafe { sys::matrix_scene_undo(self.handle.as_ptr(), &mut applied) };
        check_status(status)?;
        Ok(applied)
    }

    pub fn redo(&mut self) -> MatrixResult<bool> {
        let mut applied = false;
        // SAFETY: `self.handle` is valid.
        let status = unsafe { sys::matrix_scene_redo(self.handle.as_ptr(), &mut applied) };
        check_status(status)?;
        Ok(applied)
    }

    pub fn save_scene(&self, path: &str) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status =
            unsafe { sys::matrix_scene_save_file(self.handle.as_ptr(), to_string_view(path)) };
        check_status(status)
    }

    pub fn load_scene(&mut self, path: &str) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status =
            unsafe { sys::matrix_scene_load_file(self.handle.as_ptr(), to_string_view(path)) };
        check_status(status)
    }

    pub fn set_play_mode(&mut self, mode: PlayMode) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status =
            unsafe { sys::matrix_editor_set_play_mode(self.handle.as_ptr(), mode.into()) };
        check_status(status)
    }

    pub fn step_simulation(&mut self) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe { sys::matrix_editor_step_simulation(self.handle.as_ptr()) };
        check_status(status)
    }

    pub fn set_tile(&mut self, tx: i32, ty: i32, tile_id: u16) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe { sys::matrix_editor_set_tile(self.handle.as_ptr(), tx, ty, tile_id) };
        check_status(status)
    }

    pub fn clear_tilemap(&mut self) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe { sys::matrix_editor_clear_tilemap(self.handle.as_ptr()) };
        check_status(status)
    }

    pub fn set_tilemap_tileset(
        &mut self,
        texture_path: &str,
        cols: u32,
        rows: u32,
    ) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid and `texture_path` is borrowed for call duration.
        let status = unsafe {
            sys::matrix_editor_set_tilemap_tileset(
                self.handle.as_ptr(),
                to_string_view(texture_path),
                cols,
                rows,
            )
        };
        check_status(status)
    }

    pub fn load_tilemap_file(&mut self, path: &str) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid and `path` is borrowed for call duration.
        let status = unsafe {
            sys::matrix_editor_load_tilemap_file(self.handle.as_ptr(), to_string_view(path))
        };
        check_status(status)
    }

    pub fn save_tilemap_file(&self, path: &str) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid and `path` is borrowed for call duration.
        let status = unsafe {
            sys::matrix_editor_save_tilemap_file(self.handle.as_ptr(), to_string_view(path))
        };
        check_status(status)
    }

    pub fn render_viewport(
        &mut self,
        width: u32,
        height: u32,
        cam_x: f32,
        cam_y: f32,
        cam_zoom: f32,
        show_physics_debug: bool,
    ) -> MatrixResult<RenderedFrame> {
        let clamped_w = width.clamp(16, 4096);
        let clamped_h = height.clamp(16, 4096);
        let capacity = (clamped_w as usize) * (clamped_h as usize) * 4;
        let mut rgba = vec![0u8; capacity];
        let mut out_w = 0u32;
        let mut out_h = 0u32;
        // SAFETY: `rgba` is sized for `capacity` bytes and all pointers remain valid during the call.
        let status = unsafe {
            sys::matrix_editor_render_viewport(
                self.handle.as_ptr(),
                clamped_w,
                clamped_h,
                cam_x,
                cam_y,
                cam_zoom,
                show_physics_debug,
                rgba.as_mut_ptr(),
                rgba.len(),
                &mut out_w,
                &mut out_h,
            )
        };
        check_status(status)?;
        let actual_len = (out_w as usize) * (out_h as usize) * 4;
        rgba.truncate(actual_len.min(rgba.len()));
        Ok(RenderedFrame {
            width: out_w,
            height: out_h,
            rgba,
        })
    }

    pub fn play_sound_preset(
        &mut self,
        preset_index: u32,
        seed: u32,
        variation: f32,
        pitch_scale: f32,
        volume: f32,
        reverb_mix: f32,
    ) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid for the lifetime of `Engine`.
        let status = unsafe {
            sys::matrix_sound_play_preset(
                self.handle.as_ptr(),
                preset_index,
                seed,
                variation,
                pitch_scale,
                volume,
                reverb_mix,
            )
        };
        check_status(status)
    }

    pub fn set_master_volume(&mut self, volume: f32) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid.
        let status = unsafe { sys::matrix_sound_set_master_volume(self.handle.as_ptr(), volume) };
        check_status(status)
    }

    #[allow(clippy::too_many_arguments)]
    pub fn set_audio_source3d(
        &mut self,
        entity: EntityRef,
        clip_uri: &str,
        volume: f32,
        pitch: f32,
        max_distance: f32,
        seed: u32,
        variation: f32,
        is_loop: bool,
        spatial: bool,
        play_on_start: bool,
    ) -> MatrixResult<()> {
        // SAFETY: `self.handle` is valid and `clip_uri` points to valid UTF-8 for the duration of the call.
        let status = unsafe {
            sys::matrix_scene_set_audio_source3d(
                self.handle.as_ptr(),
                entity.index,
                entity.generation,
                to_string_view(clip_uri),
                volume,
                pitch,
                max_distance,
                seed,
                variation,
                is_loop,
                spatial,
                play_on_start,
            )
        };
        check_status(status)
    }
}

#[derive(Debug, Clone)]
pub struct SoundPreview {
    pub peaks: Vec<f32>,
    pub duration_seconds: f32,
    pub rms: f32,
}

pub fn sound_preset_count() -> u32 {
    // SAFETY: Static constant preset count query.
    unsafe { sys::matrix_sound_preset_count() }
}

pub fn sound_preset_names() -> Vec<String> {
    let count = sound_preset_count();
    let mut out = Vec::with_capacity(count as usize);
    for idx in 0..count {
        // SAFETY: `matrix_sound_preset_name` returns a static null-terminated ASCII string.
        let ptr = unsafe { sys::matrix_sound_preset_name(idx) };
        if !ptr.is_null() {
            // SAFETY: Returned static literal is valid null-terminated UTF-8.
            let name = unsafe { CStr::from_ptr(ptr) }.to_string_lossy().into_owned();
            out.push(name);
        }
    }
    out
}

pub fn sound_preview_preset(
    preset_index: u32,
    seed: u32,
    variation: f32,
    pitch_scale: f32,
    reverb_mix: f32,
    delay_mix: f32,
    buckets: u32,
) -> MatrixResult<SoundPreview> {
    let count = buckets.clamp(8, 256);
    let mut peaks = vec![0.0f32; count as usize];
    let mut duration_seconds = 0.0f32;
    let mut rms = 0.0f32;
    // SAFETY: `peaks` buffer matches `count`, output pointers remain valid during call.
    let status = unsafe {
        sys::matrix_sound_synthesize_preset_preview(
            preset_index,
            seed,
            variation,
            pitch_scale,
            reverb_mix,
            delay_mix,
            peaks.as_mut_ptr(),
            count,
            &mut duration_seconds,
            &mut rms,
        )
    };
    check_status(status)?;
    Ok(SoundPreview {
        peaks,
        duration_seconds,
        rms,
    })
}

pub fn sound_export_preset_wav(
    preset_index: u32,
    seed: u32,
    variation: f32,
    pitch_scale: f32,
    reverb_mix: f32,
    delay_mix: f32,
    out_wav_path: &str,
) -> MatrixResult<()> {
    // SAFETY: `out_wav_path` slice lives for the duration of the FFI call.
    let status = unsafe {
        sys::matrix_sound_export_preset_wav(
            preset_index,
            seed,
            variation,
            pitch_scale,
            reverb_mix,
            delay_mix,
            to_string_view(out_wav_path),
        )
    };
    check_status(status)
}

pub fn sound_export_recipe_wav(
    recipe_path: &str,
    seed: u32,
    variation: f32,
    pitch_scale: f32,
    out_wav_path: &str,
) -> MatrixResult<()> {
    // SAFETY: String slices live for the duration of the FFI call.
    let status = unsafe {
        sys::matrix_sound_export_recipe_wav(
            to_string_view(recipe_path),
            seed,
            variation,
            pitch_scale,
            to_string_view(out_wav_path),
        )
    };
    check_status(status)
}

impl Drop for Engine {
    fn drop(&mut self) {
        // SAFETY: `self.handle` was created by `matrix_engine_create` and is destroyed once here.
        unsafe {
            sys::matrix_engine_destroy(self.handle.as_ptr());
        }
    }
}
