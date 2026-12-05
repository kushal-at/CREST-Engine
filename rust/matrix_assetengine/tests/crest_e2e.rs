#![forbid(unsafe_code)]

use matrix_assetengine::{
    CrestAssetStudio, GeneratorSceneSpec, SceneActor, SceneBiome, SceneDaytime, SceneProjection,
    SpriteArchetype,
};
use matrix_ffi::{Engine, EngineConfig, LogLevel};

struct RestoreDir(std::path::PathBuf);

impl Drop for RestoreDir {
    fn drop(&mut self) {
        let _ = std::env::set_current_dir(&self.0);
    }
}

#[test]
fn assetengine_scene_and_sprite_render_end_to_end_in_crest() {
    let tmp = tempfile::tempdir().unwrap();
    let _restore = RestoreDir(std::env::current_dir().unwrap());
    std::env::set_current_dir(tmp.path()).unwrap();

    let mut studio = CrestAssetStudio::open(tmp.path()).unwrap();
    let spec = GeneratorSceneSpec {
        projection: SceneProjection::TopDown,
        biome: SceneBiome::Forest,
        seed: 77,
        columns: 20,
        rows: 14,
        tile_size: 32,
        density: 64,
        daytime: SceneDaytime::Day,
        props: Vec::new(),
        actors: vec![SceneActor {
            archetype: SpriteArchetype::Knight,
            cell: [8, 7],
            facing: 1,
        }],
        overrides: Vec::new(),
    };
    let scene_out = studio.generate_scene_to_crest("E2E Forest", spec, true).unwrap();

    let cfg = EngineConfig {
        app_name: "AssetEngineE2E".to_string(),
        headless: true,
        log_to_console: false,
        log_level: LogLevel::Warn,
        target_fps: 0,
        max_frames: 1,
        ..Default::default()
    };
    let mut engine = Engine::create(&cfg).unwrap();
    engine.load_scene(&scene_out.scene_rel_path).unwrap();
    engine.load_tilemap_file(&scene_out.tiles_rel_path).unwrap();

    let entities = engine.get_entities().unwrap();
    let knight = entities
        .iter()
        .find(|e| e.name.contains("knight"))
        .expect("Knight actor loaded in C++ ECS");
    assert_eq!(knight.sprite_uv, [0.0, 0.0, 0.125, 0.25]);
    assert!(knight.texture_path.ends_with(".png"));

    let frame = engine
        .render_viewport(320, 240, 0.0, 0.0, 1.0, false)
        .expect("offscreen viewport render succeeds");
    assert_eq!(frame.width, 320);
    assert_eq!(frame.height, 240);

    let min_b = *frame.rgba.iter().min().unwrap_or(&0);
    let max_b = *frame.rgba.iter().max().unwrap_or(&0);
    if cfg!(windows) {
        assert_ne!(
            min_b, max_b,
            "D3D12 offscreen viewport must render varied AssetEngine tile/sprite pixels"
        );
    }
}
