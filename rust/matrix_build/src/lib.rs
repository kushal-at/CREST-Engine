#![forbid(unsafe_code)]

use matrix_assets::AssetDatabase;
use matrix_ffi::{abi_ping, abi_version, is_abi_compatible, Engine, EngineConfig, MatrixResult};
use matrix_project::{ProjectError, ProjectManifest};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

#[derive(Debug, Clone)]
pub struct RuntimeSmokeReport {
    pub abi_major: u32,
    pub abi_minor: u32,
    pub abi_patch: u32,
    pub ping_output: u64,
    pub frames_executed: u64,
    pub fixed_steps_executed: u64,
    pub elapsed_seconds: f64,
}

/// Runs a deterministic cross-language ABI and headless runtime smoke test.
pub fn run_headless_smoke_test(frames: u64) -> MatrixResult<RuntimeSmokeReport> {
    let ver = abi_version();
    assert!(is_abi_compatible(), "ABI incompatibility detected");
    let ping_output = abi_ping(21)?;

    let cfg = EngineConfig {
        app_name: "MatrixBuildSmoke".to_string(),
        headless: true,
        log_to_console: false,
        max_frames: frames,
        target_fps: 0, // Run uncapped for fast automated verification
        ..Default::default()
    };

    let mut engine = Engine::create(&cfg)?;
    engine.run()?;
    let stats = engine.stats()?;

    Ok(RuntimeSmokeReport {
        abi_major: ver.major,
        abi_minor: ver.minor,
        abi_patch: ver.patch,
        ping_output,
        frames_executed: stats.total_frames,
        fixed_steps_executed: stats.total_fixed_steps,
        elapsed_seconds: stats.elapsed_seconds,
    })
}

pub fn create_project_skeleton(root: &Path, name: &str) -> Result<ProjectManifest, ProjectError> {
    let manifest = ProjectManifest::new(name);
    manifest.validate()?;
    fs::create_dir_all(root.join(&manifest.assets_dir))
        .map_err(|e| ProjectError::Io(e.to_string()))?;
    fs::create_dir_all(root.join("scenes")).map_err(|e| ProjectError::Io(e.to_string()))?;
    let entry_scene_path = root.join(&manifest.entry_scene);
    if !entry_scene_path.exists() {
        let default_scene = concat!(
            "matrix_scene_version=1\n",
            "scene_name=Main\n",
            "entity_count=3\n",
            "entity 0 name=\"MainCamera\" parent=-1 pos=0,0 rot=0 scale=1,1 camera=1,1,0\n",
            "entity 1 name=\"Player\" parent=-1 pos=0,-80 rot=0 scale=1,1 sprite=48,48,0.2,0.85,1,1,1,1 rb=1,0,1,0.4,0.45,1,24,24,24,0,0\n",
            "entity 2 name=\"Ground\" parent=-1 pos=0,160 rot=0 scale=1,1 sprite=420,36,0.3,0.38,0.52,1,0,1 rb=0,0,1,0.5,0.2,0,210,18,18,1,0\n"
        );
        fs::write(&entry_scene_path, default_scene)
            .map_err(|e| ProjectError::Io(e.to_string()))?;
    }
    manifest.save_to_file(&root.join(format!("{name}.matrixproject")))?;
    Ok(manifest)
}

fn collect_relative_dir(
    root: &Path,
    dir: &Path,
    db: &mut AssetDatabase,
    count: &mut usize,
) -> Result<(), ProjectError> {
    if !dir.exists() {
        return Ok(());
    }
    let entries = fs::read_dir(dir).map_err(|e| ProjectError::Io(e.to_string()))?;
    for entry in entries {
        let entry = entry.map_err(|e| ProjectError::Io(e.to_string()))?;
        let path = entry.path();
        if path.is_dir() {
            collect_relative_dir(root, &path, db, count)?;
        } else if path.is_file() {
            let rel = path
                .strip_prefix(root)
                .map_err(|e| ProjectError::Io(e.to_string()))?;
            let rel_str = rel.to_string_lossy().replace('\\', "/");
            let bytes = fs::read(&path).map_err(|e| ProjectError::Io(e.to_string()))?;
            db.register_bytes(&rel_str, &bytes)?;
            *count += 1;
        }
    }
    Ok(())
}

/// Scans `assets/`, `scenes/`, and `shaders/` inside `project_root` into a checksummed `.matrixpack`.
pub fn pack_project_assets(
    project_root: &Path,
    out_pack: &Path,
) -> Result<(usize, usize), ProjectError> {
    let mut db = AssetDatabase::new();
    let mut count = 0usize;
    for sub in ["assets", "scenes", "shaders"] {
        collect_relative_dir(project_root, &project_root.join(sub), &mut db, &mut count)?;
    }
    let bytes = db.pack_to_bytes();
    if let Some(parent) = out_pack.parent() {
        if !parent.as_os_str().is_empty() {
            fs::create_dir_all(parent).map_err(|e| ProjectError::Io(e.to_string()))?;
        }
    }
    fs::write(out_pack, &bytes).map_err(|e| ProjectError::Io(e.to_string()))?;
    Ok((count, bytes.len()))
}

pub fn find_player_executable() -> Option<PathBuf> {
    let exe_name = if cfg!(windows) {
        "matrix_player.exe"
    } else {
        "matrix_player"
    };
    if let Ok(bin_dir) = std::env::var("MATRIX_CAPI_BIN_DIR") {
        let candidate = Path::new(&bin_dir).join(exe_name);
        if candidate.is_file() {
            return Some(candidate);
        }
    }
    if let Ok(cur) = std::env::current_exe() {
        if let Some(dir) = cur.parent() {
            let candidate = dir.join(exe_name);
            if candidate.is_file() {
                return Some(candidate);
            }
        }
    }
    for rel in [
        "build/win-msvc-relwithdebinfo/bin",
        "build/win-msvc-debug/bin",
        "build/win-msvc-release/bin",
        "build/bin",
    ] {
        let candidate = Path::new(rel).join(exe_name);
        if candidate.is_file() {
            return Some(candidate);
        }
    }
    None
}

pub fn run_player(
    target_path: &Path,
    headless: bool,
    frames: Option<u64>,
) -> Result<(), ProjectError> {
    let player = find_player_executable().ok_or_else(|| {
        ProjectError::Io("Could not locate matrix_player executable in build bin directories".to_string())
    })?;
    let mut cmd = Command::new(&player);
    let ext = target_path
        .extension()
        .and_then(|s| s.to_str())
        .unwrap_or_default();
    if ext == "matrixproject" {
        cmd.arg("--project").arg(target_path);
    } else if ext == "matrixpack" {
        cmd.arg("--pack").arg(target_path).arg("--scene").arg("scenes/main.matrixscene");
    } else if target_path.is_dir() {
        let project_file = fs::read_dir(target_path)
            .ok()
            .and_then(|rd| {
                rd.filter_map(Result::ok)
                    .map(|e| e.path())
                    .find(|p| p.extension().and_then(|s| s.to_str()) == Some("matrixproject"))
            });
        if let Some(pf) = project_file {
            cmd.arg("--project").arg(pf);
        } else {
            return Err(ProjectError::Validation(format!(
                "No .matrixproject file found in {}",
                target_path.display()
            )));
        }
    } else {
        cmd.arg("--scene").arg(target_path);
    }

    if headless {
        cmd.arg("--headless");
    }
    if let Some(f) = frames {
        cmd.arg("--frames").arg(f.to_string());
    }
    let status = cmd
        .status()
        .map_err(|e| ProjectError::Io(format!("Failed spawning matrix_player: {e}")))?;
    if !status.success() {
        return Err(ProjectError::Io(format!(
            "matrix_player exited with status {status}"
        )));
    }
    Ok(())
}
