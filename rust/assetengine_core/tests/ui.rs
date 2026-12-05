use assetengine_core::{Engine, ui::*, validate};
use resvg::tiny_skia::Pixmap;

#[test]
fn every_catalog_component_is_a_valid_nonempty_portable_svg() {
    let entries = ui_catalog();
    assert!(entries.len() > 90);
    for entry in entries {
        let asset = generate_ui(UiSpec {
            component: entry.id.clone(),
            state: UiState::Normal,
            preview: false,
            no_text: false,
        })
        .unwrap();
        let report = validate(&asset.svg);
        assert_eq!(
            report.status, "PASS",
            "{} {:?}",
            entry.id, report.diagnostics
        );
        assert!(!asset.svg.contains("<text"));
        assert!(
            asset.svg.contains("<path")
                || asset.svg.contains("<circle")
                || asset.svg.contains("<rect"),
            "{}",
            entry.id
        );
    }
    assert!(
        generate_ui(UiSpec {
            component: "missing".into(),
            state: UiState::Normal,
            preview: false,
            no_text: false
        })
        .is_err()
    );
}

#[test]
fn interactive_states_and_label_free_geometry_are_explicit() {
    let mut variants = std::collections::HashSet::new();
    for state in [
        UiState::Normal,
        UiState::Hover,
        UiState::Pressed,
        UiState::Focus,
        UiState::Disabled,
    ] {
        let a = generate_ui(UiSpec {
            component: "button_primary".into(),
            state,
            preview: false,
            no_text: false,
        })
        .unwrap();
        variants.insert(a.svg);
    }
    assert_eq!(variants.len(), 5);
    let skin = generate_ui(UiSpec {
        component: "health".into(),
        state: UiState::Normal,
        preview: false,
        no_text: true,
    })
    .unwrap();
    assert!(!skin.svg.contains("<path transform=\"translate("));
    assert!(!skin.definition.text_slots.as_array().unwrap().is_empty());
    assert_eq!(validate(&skin.svg).status, "PASS");
}
#[test]
fn native_hud_and_design_board_render_with_real_type_outlines() {
    let dir = tempfile::tempdir().unwrap();
    let mut e = Engine::open(dir.path()).unwrap();
    let p = e.create_project("UI proof").unwrap();
    for name in ["style_board", "hud_tactical", "armory", "icon_atlas"] {
        let a = generate_ui(UiSpec {
            component: name.into(),
            state: UiState::Normal,
            preview: true,
            no_text: false,
        })
        .unwrap();
        let asset = e.create_asset(p.id, name, &a.svg).unwrap();
        let png = e.render(asset.id, None).unwrap();
        let image = Pixmap::load_png(&png.path).unwrap();
        assert_eq!((image.width(), image.height()), (1920, 1080));
        assert!(png.bytes > 15000);
    }
}
