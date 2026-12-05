use assetengine_core::{Engine, JobKind, JobState, StructuredKind, scene::*, validate};
use resvg::tiny_skia::Pixmap;

fn spec(projection: Projection, biome: Biome) -> SceneSpec {
    serde_json::from_value(serde_json::json!({"projection":projection,"biome":biome,"seed":72}))
        .unwrap()
}

#[test]
fn all_biomes_and_projections_are_deterministic_renderable_and_bounded() {
    let dir = tempfile::tempdir().unwrap();
    let mut engine = Engine::open(dir.path()).unwrap();
    let project = engine.create_project("Scenes").unwrap();
    for projection in [Projection::TopDown, Projection::SideView] {
        for biome in [Biome::Forest, Biome::Desert, Biome::Snow, Biome::Volcanic] {
            let scene = generate_scene(spec(projection, biome)).unwrap();
            let repeated = generate_scene(spec(projection, biome)).unwrap();
            assert_eq!(
                serde_json::to_value(&scene).unwrap(),
                serde_json::to_value(repeated).unwrap()
            );
            assert_eq!(scene.cells.len(), 640);
            assert!(scene.props.len() > 10);
            let svg = render_scene(&scene, SceneLayer::Composite).unwrap();
            let report = validate(&svg);
            assert_eq!(
                report.status, "PASS",
                "{projection:?}/{biome:?}: {:?}",
                report.diagnostics
            );
            let asset = engine.create_asset(project.id, "Scene", &svg).unwrap();
            let png = engine.render(asset.id, None).unwrap();
            let pixels = Pixmap::load_png(&png.path).unwrap();
            assert_eq!((pixels.width(), pixels.height()), (1024, 640));
            if projection == Projection::TopDown {
                let path = find_path(&scene, scene.spawn, scene.exit).unwrap().unwrap();
                assert_eq!(path.first(), Some(&scene.spawn));
                assert_eq!(path.last(), Some(&scene.exit));
                for cell in path {
                    assert!(!scene.collision[(cell[1] * 32 + cell[0]) as usize]);
                }
            } else {
                assert!(find_path(&scene, scene.spawn, scene.exit).is_err());
                assert_eq!(
                    validate(&render_scene(&scene, SceneLayer::Far).unwrap()).status,
                    "PASS"
                );
            }
        }
    }
}

#[test]
fn overrides_manual_placement_invalid_inputs_and_maximum_budget() {
    let mut s = spec(Projection::TopDown, Biome::Forest);
    s.density = 0;
    s.actors.push(SceneActor {
        archetype: assetengine_core::Archetype::Knight,
        cell: [3, 10],
        facing: 1,
    });
    let scene = generate_scene(s.clone()).unwrap();
    assert_eq!(scene.actors.len(), 1);
    s.overrides.push(TileOverride {
        cell: [3, 10],
        tile: Tile::Water,
    });
    assert!(generate_scene(s).is_err());
    let mut s = spec(Projection::TopDown, Biome::Desert);
    s.columns = 49;
    assert!(generate_scene(s).is_err());
    let mut s = spec(Projection::TopDown, Biome::Snow);
    s.columns = 48;
    s.rows = 32;
    s.tile_size = 48;
    s.density = 128;
    let mut scene = generate_scene(s).unwrap();
    assert_eq!(
        validate(&render_scene(&scene, SceneLayer::Composite).unwrap()).status,
        "PASS"
    );
    scene.collision[0] = !scene.collision[0];
    assert!(validate_scene(&scene).is_err());
}

#[test]
fn atlas_contracts_and_collision_paths() {
    for biome in [Biome::Forest, Biome::Desert, Biome::Snow, Biome::Volcanic] {
        for props in [false, true] {
            let atlas = scene_atlas(biome, Projection::TopDown, props);
            assert_eq!(validate(&atlas.svg).status, "PASS");
            assert_eq!(
                atlas.metadata["frames"].as_array().unwrap().len(),
                if props { 9 } else { 160 }
            );
        }
    }
    let mut s = spec(Projection::TopDown, Biome::Forest);
    for y in 0..s.rows {
        s.overrides.push(TileOverride {
            cell: [8, y],
            tile: Tile::Cliff,
        });
    }
    let scene = generate_scene(s).unwrap();
    assert!(
        find_path(&scene, scene.spawn, scene.exit)
            .unwrap()
            .is_none()
    );
    assert!(find_path(&scene, [999, 0], scene.exit).is_err());
}

#[test]
fn scene_documents_and_native_export_jobs_survive_reopen() {
    let dir = tempfile::tempdir().unwrap();
    let mut engine = Engine::open(dir.path()).unwrap();
    let project = engine.create_project("Scene export").unwrap();
    let scene = generate_scene(spec(Projection::SideView, Biome::Forest)).unwrap();
    let asset = engine
        .create_document(
            project.id,
            "Side scene",
            StructuredKind::Scene,
            serde_json::to_value(scene).unwrap(),
        )
        .unwrap();
    assert!(
        engine
            .submit_job(asset.id, None, JobKind::DraftExport, 60_000)
            .is_err()
    );
    let job = engine
        .submit_job(asset.id, None, JobKind::ScenePreview, 60_000)
        .unwrap();
    drop(engine);
    let mut engine = Engine::open(dir.path()).unwrap();
    let lease = engine.claim_job().unwrap().unwrap();
    let job = engine.execute_job(job.id, lease.token).unwrap();
    assert_eq!(job.state, JobState::Succeeded);
    assert!(job.artifacts.iter().any(|a| a.media_type == "text/csv"));
    assert!(job.artifacts.iter().any(|a| a.path.ends_with("far.png")));
    assert!(job.artifacts.iter().any(|a| a.path.ends_with("tiles.json")));
    let png = job
        .artifacts
        .iter()
        .find(|a| a.path.ends_with("composite.png"))
        .unwrap();
    assert_eq!(Pixmap::load_png(&png.path).unwrap().height(), 640);
}
