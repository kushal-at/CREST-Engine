param([string]$Destination = 'C:\games\MORTAL2D')
$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$vc = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat'
$dump = cmd /c "`"$vc`" >nul && set"
foreach ($entry in $dump) {
    if ($entry -match '^([^=]+)=(.*)$') {
        [Environment]::SetEnvironmentVariable($matches[1], $matches[2], 'Process')
    }
}
Push-Location $repo
try {
    cmake --preset win-msvc-release
    if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed' }
    cmake --build --preset win-msvc-release --target mortal2d
    if ($LASTEXITCODE -ne 0) { throw 'Game build failed' }
    $binary = Join-Path $repo 'build\win-msvc-release\bin\mortal2d.exe'
    $test = Start-Process -FilePath $binary -ArgumentList '--self-test' -WindowStyle Hidden -Wait -PassThru
    if ($test.ExitCode -ne 0) { throw 'Combat tests failed' }
    $test = Start-Process -FilePath $binary -ArgumentList '--input-test' -WindowStyle Hidden -Wait -PassThru
    if ($test.ExitCode -ne 0) { throw 'Keyboard/menu integration failed' }
    New-Item -ItemType Directory -Path $Destination -Force | Out-Null
    $assets = Join-Path $Destination 'assets'
    New-Item -ItemType Directory -Path $assets -Force | Out-Null
    Copy-Item -LiteralPath $binary -Destination (Join-Path $Destination 'MORTAL2D.exe')
    Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'assets') -File | Where-Object { $_.Extension -eq '.tga' -or $_.Name -in @('manifest.json','mortal2d.ico') } | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination $assets
    }
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'README.txt') -Destination (Join-Path $Destination 'README.txt')
    $redistRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Redist\MSVC'
    $crt = Get-ChildItem -LiteralPath $redistRoot -Directory | Sort-Object Name -Descending | ForEach-Object { Join-Path $_.FullName 'x64\Microsoft.VC143.CRT' } | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if (-not $crt) { throw 'MSVC runtime DLLs not found for app-local packaging' }
    Get-ChildItem -LiteralPath $crt -Filter '*.dll' | ForEach-Object { Copy-Item -LiteralPath $_.FullName -Destination $Destination }
    $shell = New-Object -ComObject WScript.Shell
    $shortcuts = @((Join-Path $Destination 'Play MORTAL2D.lnk'), (Join-Path ([Environment]::GetFolderPath('Desktop')) 'MORTAL2D.lnk'))
    foreach ($path in $shortcuts) {
        $shortcut = $shell.CreateShortcut($path)
        $shortcut.TargetPath = Join-Path $Destination 'MORTAL2D.exe'
        $shortcut.WorkingDirectory = $Destination
        $shortcut.Description = 'Play MORTAL2D - Matrix Engine fighting game'
        $shortcut.IconLocation = (Join-Path $assets 'mortal2d.ico') + ',0'
        $shortcut.Save()
    }
    $exe = Join-Path $Destination 'MORTAL2D.exe'
    $test = Start-Process -FilePath $exe -ArgumentList '--headless --demo --frames 1200' -WindowStyle Hidden -Wait -PassThru
    if ($test.ExitCode -ne 0) { throw 'Packaged runtime smoke failed' }
    Get-FileHash -LiteralPath $exe -Algorithm SHA256
    Write-Host "Packaged game and shortcuts in $Destination"
} finally { Pop-Location }
