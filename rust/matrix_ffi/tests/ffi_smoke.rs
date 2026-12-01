use matrix_ffi::{
    abi_ping, abi_version, clear_log_callback, is_abi_compatible, keys, set_log_callback,
    sys::MatrixStatus, Engine, EngineConfig, LogLevel,
};
use std::sync::{Arc, Mutex};

static GLOBAL_LOG_CALLBACK_LOCK: Mutex<()> = Mutex::new(());

#[test]
fn ffi_abi_version_and_ping_roundtrip() {
    let v = abi_version();
    assert_eq!(v.major, matrix_ffi::EXPECTED_ABI_MAJOR);
    assert_eq!(v.minor, matrix_ffi::EXPECTED_ABI_MINOR);
    assert!(is_abi_compatible());
    assert_eq!(abi_ping(10).expect("ping"), 21);
}

#[test]
fn ffi_headless_engine_steps_and_reads_synthetic_input() {
    let _guard = GLOBAL_LOG_CALLBACK_LOCK
        .lock()
        .unwrap_or_else(|e| e.into_inner());

    let logs: Arc<Mutex<Vec<String>>> = Arc::new(Mutex::new(Vec::new()));
    let logs_clone = Arc::clone(&logs);

    set_log_callback(move |level, category, msg| {
        if matches!(level, LogLevel::Info | LogLevel::Warn | LogLevel::Error) {
            if let Ok(mut guard) = logs_clone.lock() {
                guard.push(format!("[{category}] {msg}"));
            }
        }
    })
    .expect("set log callback");

    let cfg = EngineConfig {
        app_name: "RustFfiSmokeTest".to_string(),
        headless: true,
        log_to_console: false,
        max_frames: 10,
        target_fps: 0,
        ..Default::default()
    };

    let mut engine = Engine::create(&cfg).expect("create headless engine");
    engine
        .push_synthetic_key(keys::SPACE, true)
        .expect("push Space key down");

    assert!(engine.step().expect("step 1"));
    let snap = engine.input_snapshot().expect("snapshot");
    assert!(snap.space_down);
    assert!(!snap.escape_down);
    assert!(snap.total_events_processed >= 1);

    engine
        .push_synthetic_key(keys::SPACE, false)
        .expect("push Space key up");
    engine.run().expect("run remaining frames");

    let stats = engine.stats().expect("stats");
    assert_eq!(stats.total_frames, 10);
    assert!(stats.headless);

    drop(engine);
    clear_log_callback().expect("clear log callback");

    let captured = logs.lock().unwrap();
    assert!(
        !captured.is_empty(),
        "Expected C++ engine logs to cross C ABI into Rust callback"
    );
}

#[test]
fn ffi_panic_inside_log_callback_is_isolated() {
    let _guard = GLOBAL_LOG_CALLBACK_LOCK
        .lock()
        .unwrap_or_else(|e| e.into_inner());

    set_log_callback(|_lvl, _cat, _msg| {
        panic!("intentional panic inside Rust FFI log callback");
    })
    .expect("set panicking callback");

    let cfg = EngineConfig {
        app_name: "PanicFenceTest".to_string(),
        headless: true,
        log_to_console: false,
        max_frames: 1,
        target_fps: 0,
        ..Default::default()
    };

    let mut engine = Engine::create(&cfg).expect("engine must survive panicking callback");
    let _ = engine.step().expect("step must not abort");
    clear_log_callback().expect("clear callback");
}

#[test]
fn ffi_reports_invalid_config_cleanly() {
    let cfg = EngineConfig {
        headless: true,
        log_to_console: false,
        fixed_delta_seconds: 1.0 / 60.0,
        ..Default::default()
    };
    let engine = Engine::create(&cfg).expect("valid config");
    drop(engine);

    let err = unsafe { matrix_ffi::sys::matrix_abi_ping(1, std::ptr::null_mut()) };
    assert_eq!(err, MatrixStatus::InvalidArgument);
}

#[test]
fn ffi_scene_crud_undo_redo_and_play_mode() {
    let cfg = EngineConfig {
        headless: true,
        log_to_console: false,
        max_frames: 5,
        target_fps: 0,
        ..Default::default()
    };
    let mut engine = Engine::create(&cfg).expect("create engine");
    let empty_initial = engine.get_entities().expect("get empty initial entities");
    assert!(empty_initial.is_empty(), "Engine scene should start clean by default");

    engine.load_sample_scene().expect("load sample scene");
    let initial = engine.get_entities().expect("get sample entities");
    assert!(initial.len() >= 3);

    let ent = engine.create_entity("Crate", None).expect("create entity");
    engine
        .set_sprite(ent, 32.0, 32.0, [1.0, 0.5, 0.2, 1.0], 2, true)
        .expect("set sprite");
    engine
        .set_transform(ent, 120.0, 80.0, 0.5, 1.0, 1.0)
        .expect("set transform");

    let after_edit = engine.get_entities().expect("get entities");
    let crate_ent = after_edit
        .iter()
        .find(|e| e.entity_ref() == ent)
        .expect("crate exists");
    assert!((crate_ent.pos_x - 120.0).abs() < 1e-4);

    engine
        .set_sprite_texture(ent, "assets/crate.png")
        .expect("set texture");
    engine
        .set_rigidbody(
            ent,
            &matrix_ffi::RigidBody2DInfo {
                body_type: matrix_ffi::BodyType::Dynamic,
                shape: matrix_ffi::ColliderShape::Circle,
                radius: 20.0,
                fixed_rotation: true,
                ..Default::default()
            },
        )
        .expect("set rigidbody");
    engine
        .set_tags(ent, 0xCAFEu64)
        .expect("set tags");

    assert!(engine.undo().expect("undo"));
    let after_undo = engine.get_entities().expect("after undo");
    let crate_undo = after_undo.iter().find(|e| e.entity_ref() == ent).unwrap();
    assert!(crate_undo.pos_x.abs() < 1e-4);

    assert!(engine.redo().expect("redo"));
    engine
        .set_play_mode(matrix_ffi::PlayMode::Playing)
        .expect("enter play mode");
    let _ = engine.step().expect("step in play mode");
    engine
        .set_play_mode(matrix_ffi::PlayMode::Edit)
        .expect("restore edit mode");

    // Pre-restore handle is invalidated once Edit state is deserialized cleanly;
    // re-fetch the live EntityRef from the restored scene and check all components survived.
    assert!(
        engine.destroy_entity(ent).is_err(),
        "Pre-restore handle should be stale after binary restore"
    );
    let restored_entities = engine.get_entities().expect("get restored entities");
    let restored_crate = restored_entities
        .iter()
        .find(|e| e.name == "Crate")
        .expect("Crate restored cleanly");
    assert_eq!(restored_crate.texture_path, "assets/crate.png");
    assert_eq!(restored_crate.tags, Some(0xCAFEu64));
    let rb_restored = restored_crate
        .rigidbody
        .expect("RigidBody2DInfo preserved across binary Play->Edit");
    assert_eq!(rb_restored.shape, matrix_ffi::ColliderShape::Circle);
    assert!(rb_restored.fixed_rotation);
    let refreshed_ent = restored_crate.entity_ref();

    // Stale generation check after explicit destroy + recreate
    engine.destroy_entity(refreshed_ent).expect("destroy entity");
    let reused = engine.create_entity("NewCrate", None).expect("recreate");
    if reused.index == refreshed_ent.index {
        assert_ne!(reused.generation, refreshed_ent.generation);
        let stale_res = engine.set_transform(refreshed_ent, 1.0, 2.0, 0.0, 1.0, 1.0);
        assert!(stale_res.is_err(), "Stale EntityRef must be rejected across C ABI");
    }

    // Exercise offscreen GPU viewport render (or cleanly allow NotSupported if no GPU)
    engine.set_tile(0, 0, 1).expect("set tile");
    match engine.render_viewport(128, 128, 0.0, 0.0, 1.0, true) {
        Ok(frame) => {
            assert_eq!(frame.width, 128);
            assert_eq!(frame.height, 128);
            assert_eq!(frame.rgba.len(), 128 * 128 * 4);
            let non_zero = frame.rgba.iter().any(|&b| b != 0);
            assert!(non_zero, "Expected non-empty GPU-rendered viewport framebuffer");
        }
        Err(err) => {
            assert_eq!(err.status, MatrixStatus::NotSupported);
        }
    }
}

#[test]
fn ffi_3d_scene_physics_and_viewport_roundtrip() {
    let cfg = EngineConfig {
        headless: true,
        log_to_console: false,
        max_frames: 10,
        target_fps: 0,
        ..Default::default()
    };
    let mut engine = Engine::create(&cfg).expect("create engine");
    engine.load_sample_scene_3d().expect("load sample 3D scene");

    let initial = engine.get_entities().expect("get sample 3D entities");
    assert!(initial.iter().any(|e| e.mesh3d.is_some()));
    assert!(initial.iter().any(|e| e.light3d.is_some()));
    assert!(initial.iter().any(|e| e.rigidbody3d.is_some()));

    let cube = engine.create_entity("RustCube3D", None).expect("create 3D entity");
    engine
        .set_transform3d(
            cube,
            &matrix_ffi::Transform3DInfo {
                position: [1.5, 3.0, -2.0],
                rotation_quat: [0.0, 0.0, 0.0, 1.0],
                scale: [1.2, 1.2, 1.2],
            },
        )
        .expect("set transform3d");
    engine
        .set_mesh3d(
            cube,
            &matrix_ffi::MeshRenderer3DInfo {
                primitive: matrix_ffi::MeshPrimitive3D::Sphere,
                albedo: [0.2, 0.8, 0.9, 1.0],
                metallic: 0.6,
                roughness: 0.25,
                cast_shadows: true,
                visible: true,
            },
        )
        .expect("set mesh3d");
    engine
        .set_rigidbody3d(cube, &matrix_ffi::RigidBody3DInfo::default())
        .expect("set rigidbody3d");

    // Verify Play -> Step -> Edit binary v3 snapshot restores 3D entity intact
    engine
        .set_play_mode(matrix_ffi::PlayMode::Playing)
        .expect("enter play mode");
    let _ = engine.step().expect("step 3D physics");
    engine
        .set_play_mode(matrix_ffi::PlayMode::Edit)
        .expect("restore edit mode");

    let restored = engine.get_entities().expect("get restored 3D entities");
    let rust_cube = restored
        .iter()
        .find(|e| e.name == "RustCube3D")
        .expect("RustCube3D restored across binary v3 Play->Edit");
    let tr3 = rust_cube.transform3d.expect("Transform3D preserved");
    assert!((tr3.position[0] - 1.5).abs() < 1e-4);
    assert!((tr3.position[1] - 3.0).abs() < 1e-4);
    assert_eq!(
        rust_cube.mesh3d.expect("Mesh3D preserved").primitive,
        matrix_ffi::MeshPrimitive3D::Sphere
    );

    match engine.render_viewport_3d(128, 128, [0.0, 4.0, 10.0], 0.0, -0.3, 60.0, true) {
        Ok(frame) => {
            assert_eq!(frame.width, 128);
            assert_eq!(frame.height, 128);
            assert_eq!(frame.rgba.len(), 128 * 128 * 4);
            assert!(frame.rgba.iter().any(|&b| b != 0));
        }
        Err(err) => {
            assert_eq!(err.status, MatrixStatus::NotSupported);
        }
    }
}

#[test]
fn ffi_sound_engine_presets_preview_and_audio_source3d() {
    let names = matrix_ffi::sound_preset_names();
    assert!(names.len() >= 30);
    assert_eq!(names.len() as u32, matrix_ffi::sound_preset_count());

    let prev = matrix_ffi::sound_preview_preset(9, 777, 0.12, 1.0, 0.25, 0.1, 32)
        .expect("preview preset");
    assert_eq!(prev.peaks.len(), 32);
    assert!(prev.duration_seconds > 0.05);
    assert!(prev.rms > 0.001);

    let out_wav = std::env::temp_dir().join("crest_ffi_sound_test.wav");
    let out_str = out_wav.to_string_lossy().to_string();
    matrix_ffi::sound_export_preset_wav(4, 1337, 0.05, 1.0, 0.15, 0.0, &out_str)
        .expect("export wav via FFI");
    let meta = std::fs::metadata(&out_wav).expect("wav exists");
    assert!(meta.len() > 44);
    let _ = std::fs::remove_file(&out_wav);

    let cfg = EngineConfig {
        headless: true,
        log_to_console: false,
        fixed_delta_seconds: 1.0 / 60.0,
        target_fps: 0,
        ..Default::default()
    };
    let mut engine = Engine::create(&cfg).expect("create engine");
    let emitter = engine.create_entity("SfxEmitter", None).expect("emitter");
    engine
        .set_audio_source3d(
            emitter,
            "sfx:Explosion",
            0.9,
            1.0,
            40.0,
            42,
            0.1,
            false,
            true,
            true,
        )
        .expect("set audio source 3d");
    engine
        .play_sound_preset(0, 101, 0.0, 1.0, 0.8, 0.1)
        .expect("play preset");
    engine.set_master_volume(0.85).expect("set volume");

    engine
        .set_play_mode(matrix_ffi::PlayMode::Playing)
        .expect("play mode");
    let _ = engine.step().expect("step audio");
    engine
        .set_play_mode(matrix_ffi::PlayMode::Edit)
        .expect("edit mode");
}
