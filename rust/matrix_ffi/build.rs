use std::env;
use std::fs;
use std::path::{Path, PathBuf};

fn find_capi_dirs(workspace_root: &Path) -> Option<(PathBuf, PathBuf)> {
    if let Ok(lib_dir) = env::var("MATRIX_CAPI_LIB_DIR") {
        let lib_path = PathBuf::from(lib_dir);
        let bin_path = env::var("MATRIX_CAPI_BIN_DIR")
            .map(PathBuf::from)
            .unwrap_or_else(|_| {
                lib_path
                    .parent()
                    .map(|p| p.join("bin"))
                    .unwrap_or_else(|| lib_path.clone())
            });
        if lib_path.exists() {
            return Some((lib_path, bin_path));
        }
    }

    let profile = env::var("PROFILE").unwrap_or_else(|_| "debug".to_string());
    let mut candidates = Vec::new();
    if profile == "release" {
        candidates.push("build/win-msvc-release");
        candidates.push("build/win-msvc-relwithdebinfo");
        candidates.push("build/win-msvc-debug");
    } else {
        candidates.push("build/win-msvc-debug");
        candidates.push("build/win-msvc-relwithdebinfo");
        candidates.push("build/win-msvc-release");
    }
    candidates.push("build");

    for rel in candidates {
        let base = workspace_root.join(rel);
        let lib_dir = base.join("lib");
        let bin_dir = base.join("bin");
        let has_lib = lib_dir.join("matrix_capi.lib").exists()
            || lib_dir.join("libmatrix_capi.so").exists()
            || lib_dir.join("libmatrix_capi.dylib").exists();
        if has_lib {
            return Some((lib_dir, bin_dir));
        }
    }
    None
}

fn copy_runtime_dll(bin_dir: &Path) {
    let dll_name = if cfg!(target_os = "windows") {
        "matrix_capi.dll"
    } else if cfg!(target_os = "macos") {
        "libmatrix_capi.dylib"
    } else {
        "libmatrix_capi.so"
    };

    let src = bin_dir.join(dll_name);
    if !src.exists() {
        return;
    }

    let copy_checked = |dst: PathBuf| {
        if let Err(err) = fs::copy(&src, &dst) {
            println!(
                "cargo:warning=Failed to copy {} to {}: {}",
                src.display(),
                dst.display(),
                err
            );
        }
    };

    if let Ok(out_dir) = env::var("OUT_DIR") {
        let out_path = PathBuf::from(&out_dir);
        copy_checked(out_path.join(dll_name));
        // OUT_DIR is <target>/<triple?>/<profile>/build/<pkg-hash>/out
        if let Some(profile_dir) = out_path.ancestors().nth(3) {
            copy_checked(profile_dir.join(dll_name));
            let deps_dir = profile_dir.join("deps");
            if deps_dir.exists() {
                copy_checked(deps_dir.join(dll_name));
            }
        }
    }
}

fn main() {
    println!("cargo:rerun-if-env-changed=MATRIX_CAPI_LIB_DIR");
    println!("cargo:rerun-if-env-changed=MATRIX_CAPI_BIN_DIR");

    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").expect("CARGO_MANIFEST_DIR"));
    let workspace_root = manifest_dir
        .ancestors()
        .nth(2)
        .expect("workspace root")
        .to_path_buf();

    println!(
        "cargo:rerun-if-changed={}",
        workspace_root.join("include/matrix/capi/matrix_capi.h").display()
    );

    if let Some((lib_dir, bin_dir)) = find_capi_dirs(&workspace_root) {
        println!("cargo:rustc-link-search=native={}", lib_dir.display());
        println!("cargo:rustc-link-lib=dylib=matrix_capi");
        if !cfg!(target_os = "windows") {
            println!("cargo:rustc-link-arg=-Wl,-rpath,{}", bin_dir.display());
        }
        copy_runtime_dll(&bin_dir);
    } else {
        panic!(
            "Could not locate built matrix_capi library. Build the C++ runtime with CMake first \
             (e.g. `cmake --preset win-msvc-debug && cmake --build --preset win-msvc-debug`) \
             or set MATRIX_CAPI_LIB_DIR."
        );
    }
}
