param(
    [ValidateSet("win-msvc-debug", "win-msvc-relwithdebinfo", "win-msvc-release")]
    [string]$Preset = "win-msvc-debug",
    [switch]$SkipWindowTest
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
Push-Location $RepoRoot

try {
    # Ensure Cargo is on PATH
    if (-not (Get-Command cargo -ErrorAction SilentlyContinue)) {
        $cargoBin = Join-Path $env:USERPROFILE ".cargo\bin"
        if (Test-Path $cargoBin) {
            $env:PATH = "$cargoBin;$env:PATH"
        }
    }

    # Ensure MSVC x64 environment is loaded
    if (-not (Get-Command cl -ErrorAction SilentlyContinue)) {
        $vcvarsCandidates = @(
            "${env:ProgramFiles(x86)}\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
            "${env:ProgramFiles}\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat",
            "${env:ProgramFiles}\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat",
            "${env:ProgramFiles}\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat"
        )
        $vcvars = $vcvarsCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
        if (-not $vcvars) {
            throw "Could not find VS 2022 vcvars64.bat. Run from an x64 Native Tools Command Prompt."
        }
        Write-Host "==> Loading MSVC x64 environment from $vcvars"
        $envDump = cmd /c "`"$vcvars`" >nul && set"
        foreach ($line in $envDump) {
            if ($line -match "^([^=]+)=(.*)$") {
                [Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process")
            }
        }
    }

    Write-Host "==> Configuring CMake preset: $Preset"
    cmake --preset $Preset
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }

    Write-Host "==> Building C++ targets"
    cmake --build --preset $Preset
    if ($LASTEXITCODE -ne 0) { throw "CMake build failed" }

    Write-Host "==> Running C++ tests (CTest)"
    ctest --preset $Preset --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "CTest failed" }

    $BuildDir = Join-Path $RepoRoot "build\$Preset"
    $env:MATRIX_CAPI_LIB_DIR = Join-Path $BuildDir "lib"
    $env:MATRIX_CAPI_BIN_DIR = Join-Path $BuildDir "bin"
    $env:PATH = "$($env:MATRIX_CAPI_BIN_DIR);$($env:PATH)"

    $toolchains = (& rustup toolchain list) -join "`n"
    if ($toolchains -match "stable-x86_64-pc-windows-msvc") {
        $env:RUSTUP_TOOLCHAIN = "stable-x86_64-pc-windows-msvc"
        $CargoTargetArgs = @()
    } else {
        $CargoTargetArgs = @("--target", "x86_64-pc-windows-msvc")
    }

    Write-Host "==> Building Rust workspace (MSVC)"
    & cargo build --workspace @CargoTargetArgs
    if ($LASTEXITCODE -ne 0) { throw "Cargo build failed" }

    Write-Host "==> Running Rust unit & cross-language FFI tests"
    & cargo test --workspace @CargoTargetArgs
    if ($LASTEXITCODE -ne 0) { throw "Cargo test failed" }

    Write-Host "==> Running C++ sample in headless mode (60 frames)"
    $SampleExe = Join-Path $BuildDir "bin\matrix_basic_window.exe"
    & $SampleExe --headless --frames 60
    if ($LASTEXITCODE -ne 0) { throw "Headless sample failed" }

    if (-not $SkipWindowTest) {
        Write-Host "==> Running C++ sample with native Win32 window (10 frames)"
        & $SampleExe --frames 10
        if ($LASTEXITCODE -ne 0) { throw "Native window sample failed" }
    }

    Write-Host "==> Running Rust CLI smoke check"
    & cargo run -p matrix_cli @CargoTargetArgs -- smoke 60
    if ($LASTEXITCODE -ne 0) { throw "matrix_cli smoke failed" }

    Write-Host "`nALL PHASE 1 CHECKS PASSED" -ForegroundColor Green
} finally {
    Pop-Location
}
