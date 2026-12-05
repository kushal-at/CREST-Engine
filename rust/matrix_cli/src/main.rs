#![forbid(unsafe_code)]

use matrix_assetengine::{
    CombatAtlasRequest, CrestAssetStudio, GeneratorSceneSpec, SceneBiome, SceneDaytime,
    SceneProjection, UiSpec, UiState, list_ui_catalog, pack_workspace_with_svgs, parse_archetype,
    parse_biome, parse_daytime, parse_projection,
};
use matrix_build::{
    AndroidExportOptions, create_project_skeleton, export_android_project, run_headless_smoke_test,
    run_player,
};
use matrix_ffi::{
    abi_ping, abi_version, is_abi_compatible, sound_export_preset_wav, sound_export_recipe_wav,
    sound_preset_names,
};
use std::env;
use std::path::{Path, PathBuf};
use std::process::ExitCode;

fn print_usage() {
    println!("CREST Engine CLI v0.1.0 (Matrix Core & 2D/3D Runtime)");
    println!("Usage:");
    println!("  matrix version                          Print Matrix C ABI and CREST CLI version");
    println!("  matrix smoke [frames]                   Run headless C++/Rust ABI smoke test (default 60 frames)");
    println!("  matrix new <dir> <name>                 Create a new .matrixproject workspace");
    println!("  matrix pack <dir> [out.matrixpack] [--rasterize-svgs]  Pack assets/scenes/shaders into .matrixpack");
    println!("  matrix play <target> [--headless] [--frames N]  Launch standalone CREST Player");
    println!("  matrix export android <dir> [out_dir] [--package id] [--name title] [--engine-root DIR]");
    println!("  matrix asset svg <in.svg> <out_rel.png> [--root DIR]    Validate & rasterize static SVG to PNG");
    println!("  matrix asset sprite <archetype> [--size 64|128|256] [--name N] [--root DIR]");
    println!("  matrix asset scene <name> [--projection top_down|side_view] [--biome forest|desert|snow|volcanic] [--seed N] [--root DIR]");
    println!("  matrix asset combat <effects|weapons|motions> [--archetype A] [--root DIR]");
    println!("  matrix asset ui <list|component> [--state S] [--no-text] [--preview] [--root DIR]");
    println!("  matrix sfx list                         List all built-in procedural SFX presets");
    println!("  matrix sfx gen <preset> <out.wav> [--seed N] [--var F] [--pitch F] [--reverb F] [--delay F]");
    println!("  matrix sfx recipe <in.crestsfx> <out.wav> [--seed N] [--var F] [--pitch F]");
}

fn main() -> ExitCode {
    let args: Vec<String> = env::args().collect();
    let cmd = args.get(1).map(String::as_str).unwrap_or("help");

    match cmd {
        "version" => {
            let v = abi_version();
            println!(
                "CREST CLI v0.1.0 | Matrix Core/2D/3D ABI v{}.{}.{} (compatible={})",
                v.major,
                v.minor,
                v.patch,
                is_abi_compatible()
            );
            match abi_ping(100) {
                Ok(out) => println!("ABI ping(100) -> {out}"),
                Err(err) => {
                    eprintln!("ABI ping failed: {err}");
                    return ExitCode::FAILURE;
                }
            }
            ExitCode::SUCCESS
        }
        "smoke" => {
            let frames = args
                .get(2)
                .and_then(|s| s.parse::<u64>().ok())
                .unwrap_or(60);
            match run_headless_smoke_test(frames) {
                Ok(report) => {
                    println!(
                        "SMOKE OK | ABI v{}.{}.{} | ping(21)={} | frames={} | fixed_steps={} | elapsed={:.4}s",
                        report.abi_major,
                        report.abi_minor,
                        report.abi_patch,
                        report.ping_output,
                        report.frames_executed,
                        report.fixed_steps_executed,
                        report.elapsed_seconds
                    );
                    ExitCode::SUCCESS
                }
                Err(err) => {
                    eprintln!("SMOKE FAILED: {err}");
                    ExitCode::FAILURE
                }
            }
        }
        "new" => {
            let Some(dir) = args.get(2) else {
                eprintln!("Missing <dir>");
                print_usage();
                return ExitCode::FAILURE;
            };
            let Some(name) = args.get(3) else {
                eprintln!("Missing <name>");
                print_usage();
                return ExitCode::FAILURE;
            };
            match create_project_skeleton(Path::new(dir), name) {
                Ok(manifest) => {
                    println!("Created Matrix project '{}' at {}", manifest.name, dir);
                    ExitCode::SUCCESS
                }
                Err(err) => {
                    eprintln!("Failed to create project: {err}");
                    ExitCode::FAILURE
                }
            }
        }
        "pack" => {
            let Some(dir) = args.get(2) else {
                eprintln!("Missing <dir>");
                print_usage();
                return ExitCode::FAILURE;
            };
            let root = Path::new(dir);
            let rasterize_svgs = args.iter().any(|a| a == "--rasterize-svgs");
            let out_pack = args
                .get(3)
                .filter(|a| !a.starts_with("--"))
                .map(PathBuf::from)
                .unwrap_or_else(|| root.join("game.matrixpack"));
            match pack_workspace_with_svgs(root, &out_pack, rasterize_svgs) {
                Ok(report) => {
                    println!(
                        "Packed {} entries ({} SVGs auto-rasterized, {} bytes) -> {}",
                        report.total_entries,
                        report.rasterized_svgs,
                        report.pack_bytes,
                        report.pack_path.display()
                    );
                    ExitCode::SUCCESS
                }
                Err(err) => {
                    eprintln!("Pack failed: {err}");
                    ExitCode::FAILURE
                }
            }
        }
        "play" => {
            let Some(target) = args.get(2) else {
                eprintln!("Missing <target>");
                print_usage();
                return ExitCode::FAILURE;
            };
            let headless = args.iter().any(|a| a == "--headless");
            let frames = args
                .windows(2)
                .find(|w| w[0] == "--frames")
                .and_then(|w| w[1].parse::<u64>().ok());
            match run_player(Path::new(target), headless, frames) {
                Ok(()) => ExitCode::SUCCESS,
                Err(err) => {
                    eprintln!("Play failed: {err}");
                    ExitCode::FAILURE
                }
            }
        }
        "export" => {
            let target_os = args.get(2).map(String::as_str).unwrap_or("");
            if target_os != "android" {
                eprintln!("Unsupported export target '{target_os}'. Use: matrix export android <dir> [out_dir]");
                return ExitCode::FAILURE;
            }
            let Some(project_dir) = args.get(3) else {
                eprintln!("Missing <dir>");
                print_usage();
                return ExitCode::FAILURE;
            };
            let flag_val = |name: &str| -> Option<&str> {
                args.windows(2).find(|w| w[0] == name).map(|w| w[1].as_str())
            };
            let out_dir = args
                .get(4)
                .filter(|a| !a.starts_with("--"))
                .map(PathBuf::from)
                .unwrap_or_else(|| Path::new(project_dir).join("android_build"));
            let mut opts = AndroidExportOptions::default();
            if let Some(pkg) = flag_val("--package") {
                opts.package_id = pkg.to_string();
            }
            if let Some(name) = flag_val("--name") {
                opts.app_name = Some(name.to_string());
            }
            if let Some(root) = flag_val("--engine-root") {
                opts.engine_root = Some(PathBuf::from(root));
            }
            match export_android_project(Path::new(project_dir), &out_dir, &opts) {
                Ok(report) => {
                    println!(
                        "Exported Android Gradle project '{}' ({}) -> {} ({} packed entries, {} bytes)",
                        report.app_name,
                        report.package_id,
                        report.out_dir.display(),
                        report.packed_entries,
                        report.pack_bytes
                    );
                    ExitCode::SUCCESS
                }
                Err(err) => {
                    eprintln!("Android export failed: {err}");
                    ExitCode::FAILURE
                }
            }
        }
        "asset" => run_asset_cmd(&args),
        "sfx" => {
            let sub = args.get(2).map(String::as_str).unwrap_or("list");
            let flag_val = |name: &str| -> Option<&str> {
                args.windows(2).find(|w| w[0] == name).map(|w| w[1].as_str())
            };
            let seed = flag_val("--seed")
                .and_then(|s| s.parse::<u32>().ok())
                .unwrap_or(1337);
            let var = flag_val("--var")
                .and_then(|s| s.parse::<f32>().ok())
                .unwrap_or(0.0);
            let pitch = flag_val("--pitch")
                .and_then(|s| s.parse::<f32>().ok())
                .unwrap_or(1.0);
            let reverb = flag_val("--reverb")
                .and_then(|s| s.parse::<f32>().ok())
                .unwrap_or(-1.0);
            let delay = flag_val("--delay")
                .and_then(|s| s.parse::<f32>().ok())
                .unwrap_or(-1.0);
            match sub {
                "list" => {
                    let names = sound_preset_names();
                    println!("CREST Sound Engine Presets ({}):", names.len());
                    for (idx, name) in names.iter().enumerate() {
                        println!("  [{idx:02}] {name}");
                    }
                    ExitCode::SUCCESS
                }
                "gen" => {
                    let Some(preset_arg) = args.get(3) else {
                        eprintln!("Missing <preset> for 'sfx gen'");
                        return ExitCode::FAILURE;
                    };
                    let Some(out_wav) = args.get(4) else {
                        eprintln!("Missing <out.wav> for 'sfx gen'");
                        return ExitCode::FAILURE;
                    };
                    let names = sound_preset_names();
                    let found_idx = preset_arg.parse::<u32>().ok().or_else(|| {
                        names
                            .iter()
                            .position(|n| n.eq_ignore_ascii_case(preset_arg))
                            .map(|i| i as u32)
                    });
                    let Some(preset_idx) = found_idx else {
                        eprintln!("Unknown sound preset '{preset_arg}'. Run 'matrix sfx list'.");
                        return ExitCode::FAILURE;
                    };
                    match sound_export_preset_wav(
                        preset_idx, seed, var, pitch, reverb, delay, out_wav,
                    ) {
                        Ok(()) => {
                            println!(
                                "Generated SFX [{}] -> {} (seed={seed}, var={var:.2}, pitch={pitch:.2})",
                                names.get(preset_idx as usize).map(String::as_str).unwrap_or("Preset"),
                                out_wav
                            );
                            ExitCode::SUCCESS
                        }
                        Err(err) => {
                            eprintln!("SFX generation failed: {err}");
                            ExitCode::FAILURE
                        }
                    }
                }
                "recipe" => {
                    let Some(in_recipe) = args.get(3) else {
                        eprintln!("Missing <in.crestsfx> for 'sfx recipe'");
                        return ExitCode::FAILURE;
                    };
                    let Some(out_wav) = args.get(4) else {
                        eprintln!("Missing <out.wav> for 'sfx recipe'");
                        return ExitCode::FAILURE;
                    };
                    match sound_export_recipe_wav(in_recipe, seed, var, pitch, out_wav) {
                        Ok(()) => {
                            println!("Rendered recipe {in_recipe} -> {out_wav}");
                            ExitCode::SUCCESS
                        }
                        Err(err) => {
                            eprintln!("Recipe render failed: {err}");
                            ExitCode::FAILURE
                        }
                    }
                }
                other => {
                    eprintln!("Unknown 'sfx' subcommand: {other}");
                    print_usage();
                    ExitCode::FAILURE
                }
            }
        }
        "help" | "--help" | "-h" => {
            print_usage();
            ExitCode::SUCCESS
        }
        other => {
            eprintln!("Unknown command: {other}");
            print_usage();
            ExitCode::FAILURE
        }
    }
}

fn flag_value<'a>(args: &'a [String], name: &str) -> Option<&'a str> {
    args.windows(2).find(|w| w[0] == name).map(|w| w[1].as_str())
}

fn parse_ui_state(raw: &str) -> UiState {
    match raw.trim().to_ascii_lowercase().as_str() {
        "hover" => UiState::Hover,
        "pressed" => UiState::Pressed,
        "focus" => UiState::Focus,
        "disabled" => UiState::Disabled,
        "active" => UiState::Active,
        "warning" => UiState::Warning,
        "cooldown" => UiState::Cooldown,
        "empty" => UiState::Empty,
        _ => UiState::Normal,
    }
}

fn run_asset_cmd(args: &[String]) -> ExitCode {
    let sub = args.get(2).map(String::as_str).unwrap_or("help");
    let root = PathBuf::from(flag_value(args, "--root").unwrap_or("."));
    let mut studio = match CrestAssetStudio::open(&root) {
        Ok(s) => s,
        Err(err) => {
            eprintln!("Failed opening CREST AssetStudio at {}: {err}", root.display());
            return ExitCode::FAILURE;
        }
    };

    match sub {
        "svg" => {
            let Some(in_svg) = args.get(3) else {
                eprintln!("Usage: matrix asset svg <in.svg> <out_rel.png> [--root DIR]");
                return ExitCode::FAILURE;
            };
            let out_rel = args.get(4).filter(|a| !a.starts_with("--")).map(String::as_str);
            let keep_svg = args.iter().any(|a| a == "--keep-svg");
            match studio.import_svg_file(Path::new(in_svg), out_rel, keep_svg) {
                Ok(out) => {
                    println!(
                        "Imported SVG ({}x{}, {} B) -> {} [asset={} rev={}]",
                        out.width, out.height, out.bytes, out.png_rel_path, out.asset_id, out.revision_id
                    );
                    ExitCode::SUCCESS
                }
                Err(err) => {
                    eprintln!("SVG import failed: {err}");
                    ExitCode::FAILURE
                }
            }
        }
        "sprite" => {
            let Some(arch_str) = args.get(3) else {
                eprintln!("Usage: matrix asset sprite <knight|elf_ranger|fire_mage|dwarf_guardian|orc_rogue> [--size 64|128|256] [--name N]");
                return ExitCode::FAILURE;
            };
            let archetype = match parse_archetype(arch_str) {
                Ok(a) => a,
                Err(err) => {
                    eprintln!("{err}");
                    return ExitCode::FAILURE;
                }
            };
            let frame_size = flag_value(args, "--size")
                .and_then(|s| s.parse::<u32>().ok())
                .unwrap_or(128);
            let name = flag_value(args, "--name");
            let dir = flag_value(args, "--dir").unwrap_or("assets/generated/sprites");
            match studio.generate_sprite_sheet(name, archetype, frame_size, dir) {
                Ok(out) => {
                    println!(
                        "Generated sprite sheet {} ({}x{}, first_uv={:?}) -> {}",
                        out.asset_id, out.sheet_width, out.sheet_height, out.first_frame_uv, out.png_rel_path
                    );
                    ExitCode::SUCCESS
                }
                Err(err) => {
                    eprintln!("Sprite generation failed: {err}");
                    ExitCode::FAILURE
                }
            }
        }
        "scene" => {
            let Some(name) = args.get(3).filter(|a| !a.starts_with("--")) else {
                eprintln!("Usage: matrix asset scene <name> [--projection top_down|side_view] [--biome forest|desert|snow|volcanic] [--seed N]");
                return ExitCode::FAILURE;
            };
            let projection = match flag_value(args, "--projection")
                .map(parse_projection)
                .transpose()
            {
                Ok(v) => v.unwrap_or(SceneProjection::TopDown),
                Err(err) => {
                    eprintln!("{err}");
                    return ExitCode::FAILURE;
                }
            };
            let biome = match flag_value(args, "--biome").map(parse_biome).transpose() {
                Ok(v) => v.unwrap_or(SceneBiome::Forest),
                Err(err) => {
                    eprintln!("{err}");
                    return ExitCode::FAILURE;
                }
            };
            let daytime = match flag_value(args, "--daytime").map(parse_daytime).transpose() {
                Ok(v) => v.unwrap_or(SceneDaytime::Day),
                Err(err) => {
                    eprintln!("{err}");
                    return ExitCode::FAILURE;
                }
            };
            let seed = flag_value(args, "--seed")
                .and_then(|s| s.parse::<u32>().ok())
                .unwrap_or(42);
            let columns = flag_value(args, "--cols")
                .and_then(|s| s.parse::<u32>().ok())
                .unwrap_or(32);
            let rows = flag_value(args, "--rows")
                .and_then(|s| s.parse::<u32>().ok())
                .unwrap_or(20);
            let tile_size = flag_value(args, "--tile-size")
                .and_then(|s| s.parse::<u32>().ok())
                .unwrap_or(32);
            let include_colliders = !args.iter().any(|a| a == "--no-colliders");
            let spec = GeneratorSceneSpec {
                projection,
                biome,
                seed,
                columns,
                rows,
                tile_size,
                density: 64,
                daytime,
                props: Vec::new(),
                actors: Vec::new(),
                overrides: Vec::new(),
            };
            match studio.generate_scene_to_crest(name, spec, include_colliders) {
                Ok(out) => {
                    println!(
                        "Generated CREST scene -> {} & {} (tiles={}, entities={}, tileset={})",
                        out.scene_rel_path, out.tiles_rel_path, out.tile_count, out.entity_count, out.tileset_rel_path
                    );
                    ExitCode::SUCCESS
                }
                Err(err) => {
                    eprintln!("Scene generation failed: {err}");
                    ExitCode::FAILURE
                }
            }
        }
        "combat" => {
            let kind_str = args.get(3).map(String::as_str).unwrap_or("effects");
            let kind = match kind_str.to_ascii_lowercase().as_str() {
                "effects" => CombatAtlasRequest::Effects,
                "weapons" => CombatAtlasRequest::Weapons,
                "motions" => {
                    let arch = flag_value(args, "--archetype").unwrap_or("knight");
                    match parse_archetype(arch) {
                        Ok(a) => CombatAtlasRequest::Motions(a),
                        Err(err) => {
                            eprintln!("{err}");
                            return ExitCode::FAILURE;
                        }
                    }
                }
                other => {
                    eprintln!("Unknown combat atlas kind '{other}' (expected effects, weapons, motions)");
                    return ExitCode::FAILURE;
                }
            };
            let name = flag_value(args, "--name");
            let dir = flag_value(args, "--dir").unwrap_or("assets/generated/combat");
            match studio.generate_combat_atlas(name, kind, dir) {
                Ok(out) => {
                    println!(
                        "Generated combat atlas ({}x{}, {} frames) -> {}",
                        out.dimensions[0], out.dimensions[1], out.frame_count, out.png_rel_path
                    );
                    ExitCode::SUCCESS
                }
                Err(err) => {
                    eprintln!("Combat atlas generation failed: {err}");
                    ExitCode::FAILURE
                }
            }
        }
        "ui" => {
            let comp = args.get(3).map(String::as_str).unwrap_or("list");
            if comp == "list" {
                let items = list_ui_catalog();
                println!("RELAY UI Catalog ({} components):", items.len());
                for item in items {
                    println!("  {:<20} [{}] {}x{}", item.id, item.family, item.dimensions[0], item.dimensions[1]);
                }
                return ExitCode::SUCCESS;
            }
            let state = flag_value(args, "--state")
                .map(parse_ui_state)
                .unwrap_or(UiState::Normal);
            let no_text = args.iter().any(|a| a == "--no-text");
            let preview = args.iter().any(|a| a == "--preview");
            let dir = flag_value(args, "--dir").unwrap_or("assets/generated/ui");
            let spec = UiSpec {
                component: comp.to_string(),
                state,
                preview,
                no_text,
            };
            match studio.generate_ui_component(flag_value(args, "--name"), spec, dir) {
                Ok(out) => {
                    println!(
                        "Generated UI component {} ({}x{}) -> {}",
                        out.definition.id, out.definition.dimensions[0], out.definition.dimensions[1], out.png_rel_path
                    );
                    ExitCode::SUCCESS
                }
                Err(err) => {
                    eprintln!("UI generation failed: {err}");
                    ExitCode::FAILURE
                }
            }
        }
        _ => {
            print_usage();
            ExitCode::FAILURE
        }
    }
}
