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
        $vcvarsCandidates = New-Object System.Collections.Generic.List[string]
        $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
        if (Test-Path $vswhere) {
            $vsPaths = & $vswhere -all -products * -property installationPath 2>$null
            foreach ($vp in $vsPaths) {
                if ($vp) { $vcvarsCandidates.Add((Join-Path $vp "VC\Auxiliary\Build\vcvars64.bat")) }
            }
        }
        foreach ($root in @("${env:ProgramFiles}\Microsoft Visual Studio", "${env:ProgramFiles(x86)}\Microsoft Visual Studio")) {
            if (Test-Path $root) {
                Get-ChildItem -Path $root -Filter "vcvars64.bat" -Recurse -Depth 4 -ErrorAction SilentlyContinue |
                    ForEach-Object { $vcvarsCandidates.Add($_.FullName) }
            }
        }
        $vcvars = $vcvarsCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
        if (-not $vcvars) {
            throw "Could not find vcvars64.bat under any Visual Studio installation."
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
