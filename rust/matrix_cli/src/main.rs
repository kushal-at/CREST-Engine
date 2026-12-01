#![forbid(unsafe_code)]

use matrix_build::{
    create_project_skeleton, pack_project_assets, run_headless_smoke_test, run_player,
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
    println!("  matrix pack <dir> [out.matrixpack]      Pack assets/scenes/shaders into .matrixpack");
    println!("  matrix play <target> [--headless] [--frames N]  Launch standalone CREST Player");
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
            let out_pack = args
                .get(3)
                .map(PathBuf::from)
                .unwrap_or_else(|| root.join("game.matrixpack"));
            match pack_project_assets(root, &out_pack) {
                Ok((count, bytes)) => {
                    println!(
                        "Packed {} assets ({} bytes) -> {}",
                        count,
                        bytes,
                        out_pack.display()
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
