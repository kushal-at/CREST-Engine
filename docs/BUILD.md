# Matrix Engine — Build & Verification Guide

## Prerequisites (Windows x64)
- **CMake** >= 3.24 (`4.4.4` verified)
- **Ninja** or **Visual Studio 2022** (MSVC 19.x C++20 compiler + Windows 10/11 SDK)
- **Rust** stable toolchain (`x86_64-pc-windows-msvc` target installed via `rustup target add x86_64-pc-windows-msvc`)

## One-Command Build & Test (Windows PowerShell)

```powershell
./scripts/build_and_test.ps1
```

This script:
1. Initializes the MSVC x64 build environment (`vcvars64.bat`) if `cl.exe` is not already in `PATH`.
2. Configures CMake with Ninja (`-DCMAKE_BUILD_TYPE=RelWithDebInfo` or `Debug`).
3. Builds `matrix_core`, `matrix_input`, `matrix_platform`, `matrix_capi`, `matrix_basic_window`, and C++ test executables.
4. Runs `ctest --output-on-failure`.
5. Builds the Rust workspace (`cargo build --workspace --target x86_64-pc-windows-msvc`).
6. Runs all Rust unit and cross-language FFI integration tests (`cargo test --workspace --target x86_64-pc-windows-msvc`).
7. Runs `matrix_basic_window --headless --frames 120` and `matrix_cli smoke` to verify clean runtime execution and shutdown.

## Manual Commands

### 1. C++ Build & Tests
From a **x64 Native Tools Command Prompt for VS 2022**:
```bat
cmake --preset win-msvc-debug
cmake --build --preset win-msvc-debug
ctest --preset win-msvc-debug --output-on-failure
```

### 2. Rust Build & Tests
`rust/matrix_ffi/build.rs` automatically locates `matrix_capi.lib` and `matrix_capi.dll` from `build/win-msvc-debug`, `build/win-msvc-relwithdebinfo`, or `MATRIX_CAPI_LIB_DIR`. Ensure `build\<preset>\bin` is on `PATH` when running Cargo tests/binaries:
```powershell
$env:PATH = "$PWD\build\win-msvc-debug\bin;$env:PATH"
$env:RUSTUP_TOOLCHAIN = "stable-x86_64-pc-windows-msvc"
cargo build --workspace
cargo test --workspace
```

### 3. Running the Sample Application
Interactive native window:
```powershell
.\build\win-msvc-debug\bin\matrix_basic_window.exe
```
Headless timed verification (120 frames):
```powershell
.\build\win-msvc-debug\bin\matrix_basic_window.exe --headless --frames 120
```

### 4. Running the Rust CLI
```powershell
cargo +stable-x86_64-pc-windows-msvc run -p matrix_cli -- smoke
```
