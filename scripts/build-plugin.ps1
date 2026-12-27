param(
    [string]$OutputRoot = "dist"
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.IO.Compression.FileSystem

$repoRoot = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $repoRoot "build-release"
$distDir  = Join-Path $repoRoot $OutputRoot
$stageDir = Join-Path $buildDir "stage"

$vcvars = "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
$cmake  = "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
$ninja  = "C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"

Write-Host "==> Building YouTube Music Plugin for Overgrid (clean Release)..." -ForegroundColor Cyan
if (Test-Path $buildDir) { Remove-Item $buildDir -Recurse -Force }
cmd.exe /c "set VSLANG=1033 && `"$vcvars`" && `"$cmake`" -S `"$repoRoot`" -B `"$buildDir`" -G Ninja -DCMAKE_MAKE_PROGRAM=`"$ninja`" -DCMAKE_BUILD_TYPE=Release && `"$cmake`" --build `"$buildDir`" --parallel"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

Write-Host "==> Packaging ytmusic-player.goplugin..." -ForegroundColor Cyan
if (Test-Path $stageDir) { Remove-Item $stageDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $stageDir, $distDir | Out-Null

Copy-Item (Join-Path $repoRoot "plugin.json") $stageDir -Force
Copy-Item (Join-Path $buildDir "ytmusic_plugin.dll") $stageDir -Force

$gopluginPath = Join-Path $distDir "ytmusic-player.goplugin"
if (Test-Path $gopluginPath) { Remove-Item $gopluginPath -Force }
[System.IO.Compression.ZipFile]::CreateFromDirectory($stageDir, $gopluginPath)

$sizeKB = [math]::Round((Get-Item $gopluginPath).Length / 1KB, 1)
Write-Host "Done! Plugin package created: $gopluginPath ($sizeKB KB)" -ForegroundColor Green
