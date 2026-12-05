#ifndef MATRIX_CAPI_H
#define MATRIX_CAPI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32) || defined(__CYGWIN__)
#if defined(MATRIX_CAPI_BUILDING_DLL)
#define MATRIX_CAPI_EXPORT __declspec(dllexport)
#elif defined(MATRIX_CAPI_STATIC)
#define MATRIX_CAPI_EXPORT
#else
#define MATRIX_CAPI_EXPORT __declspec(dllimport)
#endif
#else
#if defined(__GNUC__) || defined(__clang__)
#define MATRIX_CAPI_EXPORT __attribute__((visibility("default")))
#else
#define MATRIX_CAPI_EXPORT
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define MATRIX_ABI_VERSION_MAJOR 1u
#define MATRIX_ABI_VERSION_MINOR 5u
#define MATRIX_ABI_VERSION_PATCH 0u

typedef struct MatrixEngineOpaque* MatrixEngineHandle;

typedef enum MatrixStatus {
    MATRIX_STATUS_OK = 0,
    MATRIX_STATUS_INVALID_ARGUMENT = 1,
    MATRIX_STATUS_INVALID_STATE = 2,
    MATRIX_STATUS_PLATFORM_FAILURE = 3,
    MATRIX_STATUS_WINDOW_CREATION_FAILED = 4,
    MATRIX_STATUS_IO_FAILURE = 5,
    MATRIX_STATUS_NOT_SUPPORTED = 6,
    MATRIX_STATUS_INTERNAL_ERROR = 7,
    MATRIX_STATUS_ABI_MISMATCH = 8
} MatrixStatus;

typedef enum MatrixLogLevelC {
    MATRIX_LOG_TRACE = 0,
    MATRIX_LOG_DEBUG = 1,
    MATRIX_LOG_INFO = 2,
    MATRIX_LOG_WARN = 3,
    MATRIX_LOG_ERROR = 4,
    MATRIX_LOG_FATAL = 5
} MatrixLogLevelC;

typedef enum MatrixPlayModeC {
    MATRIX_PLAY_EDIT = 0,
    MATRIX_PLAY_PLAYING = 1,
    MATRIX_PLAY_PAUSED = 2
} MatrixPlayModeC;

typedef struct MatrixAbiVersion {
    uint32_t major;
    uint32_t minor;
    uint32_t patch;
} MatrixAbiVersion;

/**
 * Borrowed non-owning UTF-8 slice.
 * Lifetime is defined by the producing function (for log callbacks, valid only during callback).
 */
typedef struct MatrixStringView {
    const char* ptr;
    size_t len;
} MatrixStringView;

typedef struct MatrixEngineConfigC {
    uint32_t struct_size;
    MatrixStringView app_name;
    MatrixStringView window_title;
    uint32_t window_width;
    uint32_t window_height;
    bool headless;
    bool resizable;
    bool high_dpi;
    bool log_to_console;
    MatrixLogLevelC log_level;
    double fixed_delta_seconds;
    uint32_t target_fps;
    uint64_t max_frames;
} MatrixEngineConfigC;

typedef struct MatrixEngineStatsC {
    uint32_t struct_size;
    uint64_t total_frames;
    uint64_t total_fixed_steps;
    double elapsed_seconds;
    double last_raw_delta_seconds;
    double last_fixed_alpha;
    double average_frame_ms;
    uint32_t window_width;
    uint32_t window_height;
    bool initialized;
    bool headless;
} MatrixEngineStatsC;

typedef struct MatrixInputSnapshotC {
    uint32_t struct_size;
    float mouse_x;
    float mouse_y;
    float mouse_delta_x;
    float mouse_delta_y;
    float scroll_delta_x;
    float scroll_delta_y;
    uint64_t total_events_processed;
    bool escape_down;
    bool space_down;
    bool left_mouse_down;
} MatrixInputSnapshotC;

typedef struct MatrixEntityInfoC {
    uint32_t index;
    uint32_t generation;
    int32_t parent_index;
    float pos_x;
    float pos_y;
    float rotation_radians;
    float scale_x;
    float scale_y;
    float world_pos_x;
    float world_pos_y;
    float size_x;
    float size_y;
    float color[4];
    int16_t layer;
    bool visible;
    bool has_sprite;
    char name[64];
    char texture_path[128];
    bool has_rigidbody;
    uint8_t rb_body_type;
    uint8_t rb_shape_type;
    float rb_mass;
    float rb_friction;
    float rb_restitution;
    float rb_gravity_scale;
    float rb_half_x;
    float rb_half_y;
    float rb_radius;
    bool rb_fixed_rotation;
    bool rb_is_trigger;
    bool has_camera;
    float cam_zoom;
    bool cam_primary;
    bool cam_pixel_perfect;
    bool has_tags;
    uint64_t tags;
    bool has_transform3d;
    float pos3d[3];
    float rot3d[4];
    float scale3d[3];
    bool has_mesh3d;
    uint8_t mesh3d_primitive;
    float mesh3d_albedo[4];
    float mesh3d_metallic;
    float mesh3d_roughness;
    bool mesh3d_cast_shadows;
    bool mesh3d_visible;
    bool has_light3d;
    uint8_t light3d_type;
    float light3d_color[4];
    float light3d_intensity;
    float light3d_range;
    bool light3d_cast_shadows;
    bool has_camera3d;
    float cam3d_fov;
    float cam3d_near;
    float cam3d_far;
    bool cam3d_primary;
    bool has_rigidbody3d;
    uint8_t rb3d_body_type;
    uint8_t rb3d_shape_type;
    float rb3d_half_x;
    float rb3d_half_y;
    float rb3d_half_z;
    float rb3d_radius;
    bool rb3d_is_trigger;
    float sprite_uv[4];
} MatrixEntityInfoC;

typedef void (*MatrixLogCallback)(MatrixLogLevelC level,
                                  MatrixStringView category,
                                  MatrixStringView message,
                                  void* user_data);

/* --- Version & Diagnostics (Thread-safe) --- */

MATRIX_CAPI_EXPORT MatrixAbiVersion matrix_abi_version(void);
MATRIX_CAPI_EXPORT bool matrix_abi_is_compatible(uint32_t expected_major, uint32_t expected_minor);
MATRIX_CAPI_EXPORT const char* matrix_last_error_message(void);
MATRIX_CAPI_EXPORT MatrixStatus matrix_set_log_callback(MatrixLogCallback callback, void* user_data);
MATRIX_CAPI_EXPORT MatrixStatus matrix_abi_ping(uint64_t value, uint64_t* out_result);
MATRIX_CAPI_EXPORT uint64_t matrix_memory_live_bytes(void);

/* --- Engine Lifecycle (Main-thread affine, except request_shutdown) --- */

MATRIX_CAPI_EXPORT MatrixEngineConfigC matrix_engine_config_default(void);
MATRIX_CAPI_EXPORT MatrixStatus matrix_engine_create(const MatrixEngineConfigC* config,
                                                     MatrixEngineHandle* out_engine);
MATRIX_CAPI_EXPORT void matrix_engine_destroy(MatrixEngineHandle engine);
MATRIX_CAPI_EXPORT MatrixStatus matrix_engine_step(MatrixEngineHandle engine,
                                                   bool* out_should_continue);
MATRIX_CAPI_EXPORT MatrixStatus matrix_engine_run(MatrixEngineHandle engine);
MATRIX_CAPI_EXPORT MatrixStatus matrix_engine_request_shutdown(MatrixEngineHandle engine);
MATRIX_CAPI_EXPORT MatrixStatus matrix_engine_get_stats(MatrixEngineHandle engine,
                                                        MatrixEngineStatsC* out_stats);
MATRIX_CAPI_EXPORT MatrixStatus matrix_engine_get_input_snapshot(MatrixEngineHandle engine,
                                                                 MatrixInputSnapshotC* out_snapshot);
MATRIX_CAPI_EXPORT MatrixStatus matrix_engine_push_synthetic_key(MatrixEngineHandle engine,
                                                                 uint16_t key_code,
                                                                 bool is_down);

/* --- Batched Scene & Editor Host API (v1.2) --- */

MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_entity_count(MatrixEngineHandle engine,
                                                          uint32_t* out_count);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_get_entities(MatrixEngineHandle engine,
                                                          MatrixEntityInfoC* out_entities,
                                                          uint32_t capacity,
                                                          uint32_t* out_written);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_create_entity(MatrixEngineHandle engine,
                                                           MatrixStringView name,
                                                           int32_t parent_index,
                                                           uint32_t parent_generation,
                                                           uint32_t* out_index,
                                                           uint32_t* out_generation);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_destroy_entity(MatrixEngineHandle engine,
                                                            uint32_t entity_index,
                                                            uint32_t entity_generation);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_set_transform(MatrixEngineHandle engine,
                                                           uint32_t entity_index,
                                                           uint32_t entity_generation,
                                                           float pos_x,
                                                           float pos_y,
                                                           float rotation_radians,
                                                           float scale_x,
                                                           float scale_y);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_set_sprite(MatrixEngineHandle engine,
                                                        uint32_t entity_index,
                                                        uint32_t entity_generation,
                                                        float size_x,
                                                        float size_y,
                                                        float r,
                                                        float g,
                                                        float b,
                                                        float a,
                                                        int16_t layer,
                                                        bool visible);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_set_sprite_texture(MatrixEngineHandle engine,
                                                                uint32_t entity_index,
                                                                uint32_t entity_generation,
                                                                MatrixStringView texture_path);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_set_sprite_uv(MatrixEngineHandle engine,
                                                           uint32_t entity_index,
                                                           uint32_t entity_generation,
                                                           float u,
                                                           float v,
                                                           float w,
                                                           float h);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_set_rigidbody(MatrixEngineHandle engine,
                                                           uint32_t entity_index,
                                                           uint32_t entity_generation,
                                                           uint8_t body_type,
                                                           uint8_t shape_type,
                                                           float mass,
                                                           float friction,
                                                           float restitution,
                                                           float gravity_scale,
                                                           float half_x,
                                                           float half_y,
                                                           float radius,
                                                           bool fixed_rotation,
                                                           bool is_trigger);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_remove_rigidbody(MatrixEngineHandle engine,
                                                              uint32_t entity_index,
                                                              uint32_t entity_generation);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_set_camera(MatrixEngineHandle engine,
                                                        uint32_t entity_index,
                                                        uint32_t entity_generation,
                                                        float zoom,
                                                        bool primary,
                                                        bool pixel_perfect);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_set_tags(MatrixEngineHandle engine,
                                                      uint32_t entity_index,
                                                      uint32_t entity_generation,
                                                      uint64_t tags);
MATRIX_CAPI_EXPORT MatrixStatus matrix_vfs_mount_pack(MatrixStringView pack_path);
MATRIX_CAPI_EXPORT void matrix_vfs_clear_mounts(void);

/* --- 3D Scene, PBR & Physics API (v1.4) --- */

MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_load_sample_3d(MatrixEngineHandle engine);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_set_transform3d(MatrixEngineHandle engine,
                                                             uint32_t entity_index,
                                                             uint32_t entity_generation,
                                                             float pos_x, float pos_y, float pos_z,
                                                             float rx, float ry, float rz, float rw,
                                                             float sx, float sy, float sz);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_set_mesh3d(MatrixEngineHandle engine,
                                                        uint32_t entity_index,
                                                        uint32_t entity_generation,
                                                        uint8_t primitive,
                                                        float r, float g, float b, float a,
                                                        float metallic,
                                                        float roughness,
                                                        bool cast_shadows,
                                                        bool visible);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_set_light3d(MatrixEngineHandle engine,
                                                         uint32_t entity_index,
                                                         uint32_t entity_generation,
                                                         uint8_t type,
                                                         float r, float g, float b, float a,
                                                         float intensity,
                                                         float range,
                                                         bool cast_shadows);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_set_camera3d(MatrixEngineHandle engine,
                                                          uint32_t entity_index,
                                                          uint32_t entity_generation,
                                                          float fov_deg,
                                                          float near_plane,
                                                          float far_plane,
                                                          bool primary);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_set_rigidbody3d(MatrixEngineHandle engine,
                                                             uint32_t entity_index,
                                                             uint32_t entity_generation,
                                                             uint8_t body_type,
                                                             uint8_t shape_type,
                                                             float mass,
                                                             float friction,
                                                             float restitution,
                                                             float gravity_scale,
                                                             float half_x, float half_y, float half_z,
                                                             float radius,
                                                             bool fixed_rotation,
                                                             bool is_trigger);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_remove_rigidbody3d(MatrixEngineHandle engine,
                                                                uint32_t entity_index,
                                                                uint32_t entity_generation);
MATRIX_CAPI_EXPORT MatrixStatus matrix_editor_render_viewport_3d(MatrixEngineHandle engine,
                                                                  uint32_t width,
                                                                  uint32_t height,
                                                                  float cam_x, float cam_y, float cam_z,
                                                                  float yaw_radians,
                                                                  float pitch_radians,
                                                                  float fov_deg,
                                                                  bool show_physics_debug,
                                                                  uint8_t* out_rgba,
                                                                  size_t capacity_bytes,
                                                                  uint32_t* out_width,
                                                                  uint32_t* out_height);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_load_sample(MatrixEngineHandle engine);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_undo(MatrixEngineHandle engine, bool* out_applied);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_redo(MatrixEngineHandle engine, bool* out_applied);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_save_file(MatrixEngineHandle engine, MatrixStringView path);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_load_file(MatrixEngineHandle engine, MatrixStringView path);
MATRIX_CAPI_EXPORT MatrixStatus matrix_editor_set_play_mode(MatrixEngineHandle engine,
                                                            MatrixPlayModeC mode);
MATRIX_CAPI_EXPORT MatrixStatus matrix_editor_step_simulation(MatrixEngineHandle engine);
MATRIX_CAPI_EXPORT MatrixStatus matrix_editor_set_tile(MatrixEngineHandle engine,
                                                       int32_t tx,
                                                       int32_t ty,
                                                       uint16_t tile_id);
MATRIX_CAPI_EXPORT MatrixStatus matrix_editor_clear_tilemap(MatrixEngineHandle engine);
MATRIX_CAPI_EXPORT MatrixStatus matrix_editor_set_tilemap_tileset(MatrixEngineHandle engine,
                                                                  MatrixStringView texture_path,
                                                                  uint32_t cols,
                                                                  uint32_t rows);
MATRIX_CAPI_EXPORT MatrixStatus matrix_editor_load_tilemap_file(MatrixEngineHandle engine,
                                                                MatrixStringView path);
MATRIX_CAPI_EXPORT MatrixStatus matrix_editor_save_tilemap_file(MatrixEngineHandle engine,
                                                                MatrixStringView path);
MATRIX_CAPI_EXPORT MatrixStatus matrix_editor_render_viewport(MatrixEngineHandle engine,
                                                              uint32_t width,
                                                              uint32_t height,
                                                              float cam_x,
                                                              float cam_y,
                                                              float cam_zoom,
                                                              bool show_physics_debug,
                                                              uint8_t* out_rgba,
                                                              size_t capacity_bytes,
                                                              uint32_t* out_width,
                                                              uint32_t* out_height);

/* --- CREST Sound Engine Procedural SFX & Studio API --- */

MATRIX_CAPI_EXPORT uint32_t matrix_sound_preset_count(void);
MATRIX_CAPI_EXPORT const char* matrix_sound_preset_name(uint32_t preset_index);
MATRIX_CAPI_EXPORT MatrixStatus matrix_sound_synthesize_preset_preview(
    uint32_t preset_index,
    uint32_t seed,
    float variation,
    float pitch_scale,
    float reverb_mix,
    float delay_mix,
    float* out_peaks,
    uint32_t peak_bucket_count,
    float* out_duration_sec,
    float* out_rms);
MATRIX_CAPI_EXPORT MatrixStatus matrix_sound_export_preset_wav(
    uint32_t preset_index,
    uint32_t seed,
    float variation,
    float pitch_scale,
    float reverb_mix,
    float delay_mix,
    MatrixStringView out_wav_path);
MATRIX_CAPI_EXPORT MatrixStatus matrix_sound_export_recipe_wav(
    MatrixStringView recipe_path,
    uint32_t seed,
    float variation,
    float pitch_scale,
    MatrixStringView out_wav_path);
MATRIX_CAPI_EXPORT MatrixStatus matrix_sound_play_preset(
    MatrixEngineHandle engine,
    uint32_t preset_index,
    uint32_t seed,
    float variation,
    float pitch_scale,
    float volume,
    float reverb_mix);
MATRIX_CAPI_EXPORT MatrixStatus matrix_sound_set_master_volume(
    MatrixEngineHandle engine,
    float volume);
MATRIX_CAPI_EXPORT MatrixStatus matrix_scene_set_audio_source3d(
    MatrixEngineHandle engine,
    uint32_t entity_index,
    uint32_t entity_generation,
    MatrixStringView clip_uri,
    float volume,
    float pitch,
    float max_distance,
    uint32_t seed,
    float variation,
    bool loop,
    bool spatial,
    bool play_on_start);

#ifdef __cplusplus
}
#endif

#endif /* MATRIX_CAPI_H */
