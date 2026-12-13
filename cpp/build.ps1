# Build script for the C++ port (Windows).
#
# Uses the zig toolchain (zig c++ is a clang-based C++ compiler with a bundled
# linker) against raylib's precompiled MinGW-w64 static library, so the build
# needs no compiler installation. Each source file compiles to its own .obj in
# build/obj, then everything links into build/robot-duel.exe.
#
# Usage:
#   ./build.ps1          # build (incremental)
#   ./build.ps1 -Run     # build then launch the game
#   ./build.ps1 -Clean   # wipe build/ and rebuild

param(
    [switch]$Run,
    [switch]$Clean
)

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$buildDir = Join-Path $root "build"
$objDir = Join-Path $buildDir "obj"
$exe = Join-Path $buildDir "robot-duel.exe"
$raylibInclude = Join-Path $root "third_party\raylib\include"
$raylibLib = Join-Path $root "third_party\raylib\lib\libraylib.a"

# --- Fetch raylib if missing -------------------------------------------------
# Pinned to raylib 5.5's prebuilt MinGW-w64 static lib (matches the zig
# windows-gnu target). ~1.6 MB download, unpacked into third_party/raylib.
if (-not (Test-Path $raylibLib)) {
    New-Item -ItemType Directory -Force -Path (Join-Path $root "third_party") | Out-Null
    $url = "https://github.com/raysan5/raylib/releases/download/5.5/raylib-5.5_win64_mingw-w64.zip"
    $zip = Join-Path $root "third_party\raylib.zip"
    Write-Host "Fetching raylib 5.5 (prebuilt win64 mingw-w64)..."
    Invoke-WebRequest $url -OutFile $zip
    Expand-Archive $zip -DestinationPath (Join-Path $root "third_party\raylib") -Force
    Remove-Item $zip
    # Flatten the zip's single top-level folder.
    $inner = Get-ChildItem (Join-Path $root "third_party\raylib") -Directory | Select-Object -First 1
    if ($inner -and (Test-Path (Join-Path $inner.FullName "lib"))) {
        Move-Item (Join-Path $inner.FullName "*") (Join-Path $root "third_party\raylib")
        Remove-Item $inner.FullName
    }
}
if (-not (Test-Path $raylibLib)) {
    Write-Error "raylib static lib missing at $raylibLib after fetch attempt"
}
if (-not (Get-Command zig -ErrorAction SilentlyContinue)) {
    Write-Error "zig not found on PATH (expected at C:\zig)"
}

if ($Clean -and (Test-Path $buildDir)) {
    Remove-Item -Recurse -Force $buildDir
}
New-Item -ItemType Directory -Force -Path $objDir | Out-Null

# --- Gather sources (recursive, *.cpp) ---------------------------------------
$sources = Get-ChildItem (Join-Path $root "src") -Recurse -Filter *.cpp |
    ForEach-Object { $_.FullName }
if ($sources.Count -eq 0) { Write-Error "no sources under src/" }

$zigArgs = @("c++", "-std=c++20", "-O2", "-I$raylibInclude", "-I$(Join-Path $root 'src')")

# --- Compile each changed source (mtime-based incremental) -------------------
# Header dependencies are not parsed: any newer header rebuilds everything.
# Conservative, but it makes layout/signature changes in headers safe.
$headerTimes = Get-ChildItem (Join-Path $root "src") -Recurse -Include *.h,*.hpp |
    ForEach-Object { $_.LastWriteTimeUtc }
$newestHeader = ($headerTimes | Measure-Object -Maximum).Maximum

$dirty = $false
$expectedObjs = @{}
foreach ($src in $sources) {
    $rel = $src.Substring((Join-Path $root "src").Length + 1) -replace "[\\/]", "__"
    $obj = Join-Path $objDir ($rel -replace "\.cpp$", ".obj")
    $expectedObjs[$obj] = $true
    $needsBuild = -not (Test-Path $obj) -or
        (Get-Item $src).LastWriteTimeUtc -gt (Get-Item $obj).LastWriteTimeUtc -or
        ($newestHeader -and (Get-Item $obj).LastWriteTimeUtc -lt $newestHeader)
    if ($needsBuild) {
        Write-Host "CC  $($src.Substring($root.Length + 1))"
        & zig @($zigArgs + @("-c", $src, "-o", $obj))
        if ($LASTEXITCODE -ne 0) { exit 1 }
        $dirty = $true
    }
}

# Drop objects whose source was deleted so they cannot be linked.
Get-ChildItem $objDir -Filter *.obj | Where-Object { -not $expectedObjs.ContainsKey($_.FullName) } |
    ForEach-Object { Write-Host "RM  $($_.Name)"; Remove-Item $_.FullName; $dirty = $true }

if (-not $dirty) { Write-Host "nothing to compile" }

# --- Link -------------------------------------------------------------------
$libs = Get-ChildItem $objDir -Filter *.obj | ForEach-Object { $_.FullName }
if ($libs.Count -eq 0) { Write-Error "no objects to link" }

Write-Host "LINK $exe"
& zig @($zigArgs + $libs + @(
    $raylibLib,
    "-lopengl32", "-lgdi32", "-lwinmm", "-luser32", "-lshell32",
    "-o", $exe
))
if ($LASTEXITCODE -ne 0) { exit 1 }
Write-Host "OK   $exe"

if ($Run) {
    & $exe @args
}
