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

#[derive(Debug, Clone)]
pub struct AndroidExportOptions {
    pub package_id: String,
    pub app_name: Option<String>,
    pub engine_root: Option<PathBuf>,
    pub min_sdk: u32,
    pub target_sdk: u32,
}

impl Default for AndroidExportOptions {
    fn default() -> Self {
        Self {
            package_id: "com.crest.game".to_string(),
            app_name: None,
            engine_root: None,
            min_sdk: 26,
            target_sdk: 35,
        }
    }
}

#[derive(Debug, Clone)]
pub struct AndroidExportReport {
    pub out_dir: PathBuf,
    pub package_id: String,
    pub app_name: String,
    pub pack_path: PathBuf,
    pub packed_entries: usize,
    pub pack_bytes: usize,
}

fn validate_android_package_id(pkg: &str) -> Result<(), ProjectError> {
    let parts: Vec<&str> = pkg.split('.').collect();
    if parts.len() < 2 {
        return Err(ProjectError::Validation(format!(
            "Invalid Android package id '{pkg}': must have at least two dot-separated segments"
        )));
    }
    for seg in parts {
        let mut chars = seg.chars();
        let Some(first) = chars.next() else {
            return Err(ProjectError::Validation(format!(
                "Invalid Android package id '{pkg}': empty segment"
            )));
        };
        if !first.is_ascii_alphabetic() {
            return Err(ProjectError::Validation(format!(
                "Invalid Android package id '{pkg}': segment '{seg}' must start with a letter"
            )));
        }
        if !chars.all(|c| c.is_ascii_alphanumeric() || c == '_') {
            return Err(ProjectError::Validation(format!(
                "Invalid Android package id '{pkg}': invalid character in '{seg}'"
            )));
        }
    }
    Ok(())
}

fn find_manifest_name(project_dir: &Path) -> Option<String> {
    let entries = fs::read_dir(project_dir).ok()?;
    for entry in entries.flatten() {
        let p = entry.path();
        if p.extension().and_then(|s| s.to_str()) == Some("matrixproject") {
            if let Ok(manifest) = ProjectManifest::load_from_file(&p) {
                return Some(manifest.name);
            }
        }
    }
    None
}

fn xml_escape(input: &str) -> String {
    input
        .replace('&', "&amp;")
        .replace('<', "&lt;")
        .replace('>', "&gt;")
        .replace('"', "&quot;")
        .replace('\'', "&apos;")
}

/// Exports a `.matrixproject` directory as a standalone Android Studio / Gradle NDK project.
pub fn export_android_project(
    project_root: &Path,
    out_dir: &Path,
    options: &AndroidExportOptions,
) -> Result<AndroidExportReport, ProjectError> {
    validate_android_package_id(&options.package_id)?;
    if !project_root.is_dir() {
        return Err(ProjectError::Validation(format!(
            "Project directory does not exist: {}",
            project_root.display()
        )));
    }

    let app_name = options
        .app_name
        .clone()
        .or_else(|| find_manifest_name(project_root))
        .unwrap_or_else(|| "CREST Game".to_string());

    let app_dir = out_dir.join("app");
    let main_dir = app_dir.join("src/main");
    let assets_dir = main_dir.join("assets");
    let values_dir = main_dir.join("res/values");
    let wrapper_dir = out_dir.join("gradle/wrapper");

    fs::create_dir_all(&assets_dir).map_err(|e| ProjectError::Io(e.to_string()))?;
    fs::create_dir_all(&values_dir).map_err(|e| ProjectError::Io(e.to_string()))?;
    fs::create_dir_all(&wrapper_dir).map_err(|e| ProjectError::Io(e.to_string()))?;

    let pack_path = assets_dir.join("game.matrixpack");
    let (packed_entries, pack_bytes) = pack_project_assets(project_root, &pack_path)?;

    let engine_cmake = if let Some(root) = &options.engine_root {
        root.join("CMakeLists.txt")
            .to_string_lossy()
            .replace('\\', "/")
    } else {
        "../CMakeLists.txt".to_string()
    };

    let settings_gradle = format!(
        "pluginManagement {{\n    repositories {{\n        google()\n        mavenCentral()\n        gradlePluginPortal()\n    }}\n}}\ndependencyResolutionManagement {{\n    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)\n    repositories {{\n        google()\n        mavenCentral()\n    }}\n}}\nrootProject.name = \"{}\"\ninclude(\":app\")\n",
        app_name.replace('"', "")
    );
    fs::write(out_dir.join("settings.gradle.kts"), settings_gradle)
        .map_err(|e| ProjectError::Io(e.to_string()))?;

    fs::write(
        out_dir.join("build.gradle.kts"),
        "plugins {\n    id(\"com.android.application\") version \"8.7.2\" apply false\n}\n",
    )
    .map_err(|e| ProjectError::Io(e.to_string()))?;

    fs::write(
        out_dir.join("gradle.properties"),
        "org.gradle.jvmargs=-Xmx4096m -Dfile.encoding=UTF-8\nandroid.useAndroidX=true\nandroid.nonTransitiveRClass=true\n",
    )
    .map_err(|e| ProjectError::Io(e.to_string()))?;

    fs::write(
        wrapper_dir.join("gradle-wrapper.properties"),
        "distributionBase=GRADLE_USER_HOME\ndistributionPath=wrapper/dists\ndistributionUrl=https\\://services.gradle.org/distributions/gradle-8.9-bin.zip\nnetworkTimeout=10000\nvalidateDistributionUrl=true\n",
    )
    .map_err(|e| ProjectError::Io(e.to_string()))?;

    let app_build_gradle = format!(
        "plugins {{\n    id(\"com.android.application\")\n}}\n\nandroid {{\n    namespace = \"{pkg}\"\n    compileSdk = {tsdk}\n\n    defaultConfig {{\n        applicationId = \"{pkg}\"\n        minSdk = {msdk}\n        targetSdk = {tsdk}\n        versionCode = 1\n        versionName = \"0.1.0\"\n        ndk {{\n            abiFilters += listOf(\"arm64-v8a\", \"x86_64\")\n        }}\n        externalNativeBuild {{\n            cmake {{\n                arguments += listOf(\"-DANDROID_STL=c++_shared\", \"-DMATRIX_BUILD_TESTS=OFF\", \"-DMATRIX_BUILD_BENCHMARKS=OFF\", \"-DMATRIX_WARNINGS_AS_ERRORS=OFF\")\n                targets += listOf(\"matrix_player\")\n            }}\n        }}\n    }}\n\n    compileOptions {{\n        sourceCompatibility = JavaVersion.VERSION_17\n        targetCompatibility = JavaVersion.VERSION_17\n    }}\n\n    externalNativeBuild {{\n        cmake {{\n            path = file(\"{cmake_path}\")\n            version = \"3.24.0+\"\n        }}\n    }}\n}}\n",
        pkg = options.package_id,
        msdk = options.min_sdk,
        tsdk = options.target_sdk,
        cmake_path = engine_cmake
    );
    fs::write(app_dir.join("build.gradle.kts"), app_build_gradle)
        .map_err(|e| ProjectError::Io(e.to_string()))?;

    let manifest_xml = concat!(
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n",
        "<manifest xmlns:android=\"http://schemas.android.com/apk/res/android\">\n",
        "    <uses-feature android:glEsVersion=\"0x00030000\" android:required=\"true\" />\n",
        "    <uses-feature android:name=\"android.hardware.touchscreen\" android:required=\"false\" />\n",
        "    <uses-feature android:name=\"android.hardware.gamepad\" android:required=\"false\" />\n",
        "    <application\n",
        "        android:allowBackup=\"true\"\n",
        "        android:appCategory=\"game\"\n",
        "        android:hasCode=\"false\"\n",
        "        android:isGame=\"true\"\n",
        "        android:label=\"@string/app_name\"\n",
        "        android:theme=\"@style/Theme.CrestGame\">\n",
        "        <activity\n",
        "            android:name=\"android.app.NativeActivity\"\n",
        "            android:configChanges=\"orientation|keyboardHidden|screenSize|screenLayout|smallestScreenSize|uiMode|density\"\n",
        "            android:exported=\"true\"\n",
        "            android:launchMode=\"singleTask\"\n",
        "            android:screenOrientation=\"sensorLandscape\">\n",
        "            <meta-data android:name=\"android.app.lib_name\" android:value=\"matrix_player\" />\n",
        "            <intent-filter>\n",
        "                <action android:name=\"android.intent.action.MAIN\" />\n",
        "                <category android:name=\"android.intent.category.LAUNCHER\" />\n",
        "            </intent-filter>\n",
        "        </activity>\n",
        "    </application>\n",
        "</manifest>\n",
    );
    fs::write(main_dir.join("AndroidManifest.xml"), manifest_xml)
        .map_err(|e| ProjectError::Io(e.to_string()))?;

    let strings_xml = format!(
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<resources>\n    <string name=\"app_name\">{}</string>\n</resources>\n",
        xml_escape(&app_name)
    );
    fs::write(values_dir.join("strings.xml"), strings_xml)
        .map_err(|e| ProjectError::Io(e.to_string()))?;

    let styles_xml = concat!(
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n",
        "<resources xmlns:tools=\"http://schemas.android.com/tools\">\n",
        "    <style name=\"Theme.CrestGame\" parent=\"@android:style/Theme.NoTitleBar.Fullscreen\">\n",
        "        <item name=\"android:windowLayoutInDisplayCutoutMode\" tools:targetApi=\"p\">shortEdges</item>\n",
        "        <item name=\"android:windowBackground\">@android:color/black</item>\n",
        "    </style>\n",
        "</resources>\n",
    );
    fs::write(values_dir.join("styles.xml"), styles_xml)
        .map_err(|e| ProjectError::Io(e.to_string()))?;

    Ok(AndroidExportReport {
        out_dir: out_dir.to_path_buf(),
        package_id: options.package_id.clone(),
        app_name,
        pack_path,
        packed_entries,
        pack_bytes,
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::{SystemTime, UNIX_EPOCH};

    #[test]
    fn android_export_scaffolds_gradle_and_matrixpack() {
        let nonce = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .unwrap()
            .as_nanos();
        let tmp = std::env::temp_dir().join(format!("crest_android_export_test_{nonce}"));
        let proj = tmp.join("my_game");
        let out = tmp.join("android_out");
        create_project_skeleton(&proj, "NeonDrive").unwrap();

        let opts = AndroidExportOptions {
            package_id: "com.crest.neondrive".to_string(),
            engine_root: Some(PathBuf::from("C:/GameDev/CREST")),
            ..Default::default()
        };
        let report = export_android_project(&proj, &out, &opts).unwrap();
        assert_eq!(report.app_name, "NeonDrive");
        assert!(report.packed_entries >= 1);
        assert!(report.pack_path.is_file());
        assert!(out.join("settings.gradle.kts").is_file());
        assert!(out.join("app/build.gradle.kts").is_file());
        let manifest = fs::read_to_string(out.join("app/src/main/AndroidManifest.xml")).unwrap();
        assert!(manifest.contains("glEsVersion=\"0x00030000\""));
        assert!(manifest.contains("matrix_player"));
        let _ = fs::remove_dir_all(&tmp);
    }

    #[test]
    fn android_export_rejects_bad_package_id() {
        let err = validate_android_package_id("invalidpackage").unwrap_err();
        assert!(matches!(err, ProjectError::Validation(_)));
    }
}
