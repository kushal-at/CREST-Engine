use assetengine_core::{Archetype, Engine, SpriteSpec, generate_sprite_sheet, validate};
use resvg::tiny_skia::Pixmap;
use std::collections::HashSet;

#[test]
fn all_five_sheets_render_with_transparent_gutters_and_animated_frames() {
    let dir = tempfile::tempdir().unwrap();
    let mut engine = Engine::open(dir.path()).unwrap();
    let project = engine.create_project("Sprite generator").unwrap();
    for archetype in [
        Archetype::Knight,
        Archetype::ElfRanger,
        Archetype::FireMage,
        Archetype::DwarfGuardian,
        Archetype::OrcRogue,
    ] {
        let spec = SpriteSpec {
            archetype,
            frame_size: 128,
        };
        let sheet = generate_sprite_sheet(spec.clone()).unwrap();
        assert_eq!(sheet.svg, generate_sprite_sheet(spec).unwrap().svg);
        assert_eq!(validate(&sheet.svg).status, "PASS");
        assert_eq!(sheet.metadata.animations.len(), 4);
        let asset = engine
            .create_asset(project.id, "Character", &sheet.svg)
            .unwrap();
        let png = engine.render(asset.id, None).unwrap();
        let pixels = Pixmap::load_png(&png.path).unwrap();
        assert_eq!((pixels.width(), pixels.height()), (1024, 512));
        for animation in sheet.metadata.animations {
            let mut distinct = HashSet::new();
            for frame in animation.frames {
                assert_eq!(frame.index, animation.row * 8 + frame.x / 128);
                let mut rgba = Vec::new();
                let mut visible = 0;
                for y in 0..128 {
                    for x in 0..128 {
                        let pixel = pixels.pixel(frame.x + x, frame.y + y).unwrap();
                        if pixel.alpha() > 0 {
                            visible += 1;
                        }
                        if x < 2 || y < 2 || x > 125 || y > 125 {
                            assert_eq!(
                                pixel.alpha(),
                                0,
                                "{archetype:?}: row {} frame {} bleeds at {x},{y}",
                                animation.row,
                                frame.index
                            );
                        }
                        rgba.extend_from_slice(&[
                            pixel.red(),
                            pixel.green(),
                            pixel.blue(),
                            pixel.alpha(),
                        ]);
                    }
                }
                assert!(visible > 800, "empty sprite {archetype:?} {}", frame.index);
                distinct.insert(rgba);
            }
            assert!(
                distinct.len() >= 6,
                "not enough unique frames: {archetype:?} row {}",
                animation.row
            );
        }
    }
}

#[test]
fn supported_sizes_and_invalid_size() {
    for size in [64, 128, 256] {
        let sheet = generate_sprite_sheet(SpriteSpec {
            archetype: Archetype::Knight,
            frame_size: size,
        })
        .unwrap();
        let info = validate(&sheet.svg).info.unwrap();
        assert_eq!((info.width, info.height), (size * 8, size * 4));
    }
    assert!(
        generate_sprite_sheet(SpriteSpec {
            archetype: Archetype::Knight,
            frame_size: 512
        })
        .is_err()
    );
}
