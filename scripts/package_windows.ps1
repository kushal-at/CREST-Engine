param(
    [ValidateSet("x64", "x86", "arm64")]
    [string]$Arch = "x64",
    [string]$Version = "0.1.0",
    [string]$OutDir = "dist",
    [switch]$SkipRust
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
Push-Location $RepoRoot

function Import-MsvcEnv([string]$BatchName) {
    $candidates = New-Object System.Collections.Generic.List[string]
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $vsPaths = & $vswhere -all -products * -property installationPath 2>$null
        foreach ($vp in $vsPaths) {
            if ($vp) {
                $candidates.Add((Join-Path $vp "VC\Auxiliary\Build\$BatchName"))
            }
        }
    }
    foreach ($root in @("${env:ProgramFiles}\Microsoft Visual Studio", "${env:ProgramFiles(x86)}\Microsoft Visual Studio")) {
        if (Test-Path $root) {
            Get-ChildItem -Path $root -Filter $BatchName -Recurse -Depth 4 -ErrorAction SilentlyContinue |
                ForEach-Object { $candidates.Add($_.FullName) }
        }
    }
    $bat = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $bat) {
        throw "Could not find $BatchName under any Visual Studio installation"
    }
    Write-Host "==> Loading MSVC environment: $bat"
    $dump = cmd /c "`"$bat`" >nul && set"
    foreach ($line in $dump) {
        if ($line -match "^([^=]+)=(.*)$") {
            [Environment]::SetEnvironmentVariable($matches[1], $matches[2], "Process")
        }
    }
}

try {
    if (-not (Get-Command cargo -ErrorAction SilentlyContinue)) {
        $cargoBin = Join-Path $env:USERPROFILE ".cargo\bin"
        if (Test-Path $cargoBin) { $env:PATH = "$cargoBin;$env:PATH" }
    }

    $preset = switch ($Arch) {
        "x64"   { Import-MsvcEnv "vcvars64.bat"; "win-msvc-release" }
        "x86"   { Import-MsvcEnv "vcvarsamd64_x86.bat"; "win-msvc-x86-release" }
        "arm64" { Import-MsvcEnv "vcvarsamd64_arm64.bat"; "win-msvc-arm64-release" }
    }

    $rustTarget = switch ($Arch) {
        "x64"   { "x86_64-pc-windows-msvc" }
        "x86"   { "i686-pc-windows-msvc" }
        "arm64" { "aarch64-pc-windows-msvc" }
    }

    $BuildDir = Join-Path $RepoRoot "build\$preset"
    Write-Host "==> Configuring $preset"
    cmake --preset $preset -DMATRIX_BUILD_TESTS=OFF -DMATRIX_BUILD_BENCHMARKS=OFF
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed for $preset" }

    Write-Host "==> Building $preset"
    cmake --build --preset $preset
    if ($LASTEXITCODE -ne 0) { throw "CMake build failed for $preset" }

    $OutRoot = Join-Path $RepoRoot $OutDir
    $StageDir = Join-Path $OutRoot "staging-windows-$Arch"
    if (Test-Path $StageDir) { Remove-Item $StageDir -Recurse -Force }
    New-Item -ItemType Directory -Force $StageDir | Out-Null

    Write-Host "==> Staging CMake install tree -> $StageDir"
    cmake --install $BuildDir --prefix $StageDir
    if ($LASTEXITCODE -ne 0) { throw "cmake --install failed for $preset" }

    # Copy top-level docs/assets needed by portable package
    Copy-Item (Join-Path $RepoRoot "README.md") (Join-Path $StageDir "README.md") -Force
    Copy-Item (Join-Path $RepoRoot "LICENSE") (Join-Path $StageDir "LICENSE") -Force

    if (-not $SkipRust) {
        $env:MATRIX_CAPI_LIB_DIR = Join-Path $BuildDir "lib"
        $env:MATRIX_CAPI_BIN_DIR = Join-Path $BuildDir "bin"
        if (Get-Command rustup -ErrorAction SilentlyContinue) {
            $installedTargets = (& rustup target list --installed) -join "`n"
            if ($installedTargets -notmatch [regex]::Escape($rustTarget)) {
                rustup target add $rustTarget | Out-Null
            }
        }
        Write-Host "==> Building Rust workspace (--release --target $rustTarget)"
        & cargo build --release --workspace --target $rustTarget --offline
        if ($LASTEXITCODE -ne 0) {
            & cargo build --release --workspace --target $rustTarget
        }
        if ($LASTEXITCODE -ne 0) { throw "Cargo release build failed for $rustTarget" }

        $rustOut = Join-Path $RepoRoot "target\$rustTarget\release"
        foreach ($exe in @("matrix.exe", "matrix_editor.exe", "assetengine.exe")) {
            $src = Join-Path $rustOut $exe
            if (Test-Path $src) {
                Copy-Item $src (Join-Path $StageDir "bin\$exe") -Force
            }
        }
    }

    $tag = if ($Version.StartsWith("v")) { $Version } else { "v$Version" }
    $portableZip = Join-Path $OutRoot "CREST-$tag-windows-$Arch-portable.zip"
    if (Test-Path $portableZip) { Remove-Item $portableZip -Force }
    Compress-Archive -Path "$StageDir\*" -DestinationPath $portableZip -CompressionLevel Optimal
    Write-Host "==> Created portable archive: $portableZip"

    $setupExe = Join-Path $OutRoot "CREST-$tag-windows-$Arch-setup.exe"
    if (Test-Path $setupExe) { Remove-Item $setupExe -Force }

    $makensis = Get-Command makensis -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
    if (-not $makensis -and (Test-Path "C:\Program Files (x86)\NSIS\makensis.exe")) {
        $makensis = "C:\Program Files (x86)\NSIS\makensis.exe"
    }

    if ($makensis) {
        Write-Host "==> Building NSIS Windows Installer: $setupExe"
        $cleanVer = $Version.TrimStart("v")
        & $makensis "/DVERSION=$cleanVer" "/DARCH=$Arch" "/DSTAGING_DIR=$StageDir" "/DOUT_FILE=$setupExe" (Join-Path $RepoRoot "scripts\crest_installer.nsi")
        if ($LASTEXITCODE -ne 0) { throw "makensis failed" }
    } else {
        Write-Host "==> NSIS not found; building Windows SFX installer via IExpress"
        $sfxTmp = Join-Path $OutRoot "sfx-$Arch"
        if (Test-Path $sfxTmp) { Remove-Item $sfxTmp -Recurse -Force }
        New-Item -ItemType Directory -Force $sfxTmp | Out-Null

        $payloadZip = Join-Path $sfxTmp "payload.zip"
        Copy-Item $portableZip $payloadZip -Force
        $installBat = @"
@echo off
setlocal
set "TARGET=%ProgramFiles%\CREST"
if "%1" NEQ "" set "TARGET=%~1"
echo Installing CREST Engine ($Arch) to "%TARGET%"...
powershell -NoProfile -ExecutionPolicy Bypass -Command "Expand-Archive -LiteralPath '%~dp0payload.zip' -DestinationPath '%TARGET%' -Force; `$ws = New-Object -ComObject WScript.Shell; `$sm = [Environment]::GetFolderPath('Programs'); `$dir = Join-Path `$sm 'CREST Engine'; New-Item -ItemType Directory -Force `$dir | Out-Null; if (Test-Path '%TARGET%\bin\crest_horizon_city.exe') { `$s = `$ws.CreateShortcut((Join-Path `$dir 'Horizon City.lnk')); `$s.TargetPath = '%TARGET%\bin\crest_horizon_city.exe'; `$s.WorkingDirectory = '%TARGET%\bin'; `$s.Save() }"
echo Done! Installed CREST Engine to "%TARGET%".
pause
"@
        Set-Content -Path (Join-Path $sfxTmp "install.cmd") -Value $installBat -Encoding Ascii
        $sed = @"
[Version]
Class=IEXPRESS
SEDVersion=3
[Options]
PackagePurpose=InstallApp
ShowInstallProgramWindow=1
HideExtractAnimation=0
UseLongFileName=1
InsideCompressed=0
CAB_FixedSize=0
CAB_ResvCodeSigning=0
RebootMode=N
InstallPrompt=Install CREST Engine $tag ($Arch) to Program Files\CREST?
DisplayLicense=
FinishMessage=CREST Engine $tag ($Arch) installation complete.
TargetName=$setupExe
FriendlyName=CREST Engine $tag ($Arch) Installer
AppLaunched=cmd /c install.cmd
PostInstallCmd=<None>
AdminQuietInstCmd=cmd /c install.cmd
UserQuietInstCmd=cmd /c install.cmd
SourceFiles=SourceFiles
[SourceFiles]
SourceFiles0=$sfxTmp\
[SourceFiles0]
%FILE0%=
%FILE1%=
[Strings]
FILE0=install.cmd
FILE1=payload.zip
"@
        $sedPath = Join-Path $sfxTmp "installer.sed"
        Set-Content -Path $sedPath -Value $sed -Encoding Ascii
        $proc = Start-Process -FilePath "iexpress.exe" -ArgumentList "/N", "/Q", $sedPath -Wait -PassThru
        if ($proc.ExitCode -ne 0 -or -not (Test-Path $setupExe)) {
            throw "IExpress failed to produce $setupExe"
        }
        Remove-Item $sfxTmp -Recurse -Force
    }
    Write-Host "==> Created installer: $setupExe"
} finally {
    Pop-Location
}
