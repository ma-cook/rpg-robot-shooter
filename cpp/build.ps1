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
    [switch]$Clean,
    [switch]$NoLto,
    [int]$Jobs = 0
)

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$buildDir = Join-Path $root "build"
$objDir = Join-Path $buildDir "obj"
$exe = Join-Path $buildDir "robot-duel.exe"
$raylibInclude = Join-Path $root "third_party\raylib\include"
$raylibLib = Join-Path $root "third_party\raylib\lib\libraylib.a"
$scriptTime = (Get-Item $PSCommandPath).LastWriteTimeUtc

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

# Track active LTO mode so switching between ThinLTO and -NoLto cleanly rebuilds objects.
$ltoFlagFile = Join-Path $objDir ".lto_mode"
$ltoMode = if ($NoLto) { "none" } else { "thin" }
$prevLtoMode = if (Test-Path $ltoFlagFile) { (Get-Content $ltoFlagFile -Raw).Trim() } else { "" }
if ($prevLtoMode -ne $ltoMode) {
    Get-ChildItem -Path (Join-Path $objDir "*") -Include *.obj,*.d -ErrorAction SilentlyContinue | Remove-Item -Force
    Set-Content -Path $ltoFlagFile -Value $ltoMode -NoNewline
}

# --- Gather sources (recursive, *.cpp) ---------------------------------------
$sources = Get-ChildItem (Join-Path $root "src") -Recurse -Filter *.cpp |
    ForEach-Object { $_.FullName }
if ($sources.Count -eq 0) { Write-Error "no sources under src/" }

$zigArgs = @("c++", "-std=c++20", "-O2", "-I$raylibInclude", "-I$(Join-Path $root 'src')")
if (-not $NoLto) {
    $zigArgs += "-flto=thin"
}

# --- True per-TU header dependency check (.d depfiles) -----------------------
$mtimeCache = @{}
function Get-CachedMtimeUtc([string]$path) {
    if ($mtimeCache.ContainsKey($path)) { return $mtimeCache[$path] }
    if (Test-Path -LiteralPath $path) {
        $t = (Get-Item -LiteralPath $path).LastWriteTimeUtc
        $mtimeCache[$path] = $t
        return $t
    }
    $mtimeCache[$path] = $null
    return $null
}

function Test-TuNeedsBuild([string]$src, [string]$obj, [string]$dep) {
    if (-not (Test-Path -LiteralPath $obj)) { return $true }
    if (-not (Test-Path -LiteralPath $dep)) { return $true }
    $objTime = (Get-Item -LiteralPath $obj).LastWriteTimeUtc
    if ($scriptTime -gt $objTime) { return $true }
    if ((Get-CachedMtimeUtc $src) -gt $objTime) { return $true }

    $raw = Get-Content -LiteralPath $dep -Raw
    if ([string]::IsNullOrWhiteSpace($raw)) { return $true }
    # Join Makefile line continuations and strip the leading "target:" prefix.
    $joined = $raw -replace "\\\r?\n", " "
    $colonIdx = $joined.IndexOf(": ")
    if ($colonIdx -lt 0) { return $true }
    $depsPart = $joined.Substring($colonIdx + 2).Trim()
    # Split on unescaped whitespace (handles Windows paths with escaped spaces).
    $tokens = [regex]::Split($depsPart, '(?<!\\)\s+')
    foreach ($tok in $tokens) {
        if ([string]::IsNullOrWhiteSpace($tok)) { continue }
        $depPath = $tok -replace '\\ ', ' '
        $depTime = Get-CachedMtimeUtc $depPath
        if ($null -eq $depTime -or $depTime -gt $objTime) {
            return $true
        }
    }
    return $false
}

$dirty = $false
$expectedObjs = @{}
$expectedDeps = @{}
$compileQueue = [System.Collections.Generic.List[object]]::new()

foreach ($src in $sources) {
    $rel = $src.Substring((Join-Path $root "src").Length + 1) -replace "[\\/]", "__"
    $obj = Join-Path $objDir ($rel -replace "\.cpp$", ".obj")
    $dep = Join-Path $objDir ($rel -replace "\.cpp$", ".d")
    $expectedObjs[$obj] = $true
    $expectedDeps[$dep] = $true
    if (Test-TuNeedsBuild $src $obj $dep) {
        $compileQueue.Add([PSCustomObject]@{
            Src   = $src
            Label = $src.Substring($root.Length + 1)
            Obj   = $obj
            Dep   = $dep
        })
    }
}

# --- Parallel compilation across CPU cores -----------------------------------
$maxJobs = if ($Jobs -gt 0) { $Jobs } else {
    $cores = [int]$env:NUMBER_OF_PROCESSORS
    if ($cores -lt 1) { 4 } else { $cores }
}
$zigExe = (Get-Command zig).Source

if ($compileQueue.Count -gt 0) {
    $dirty = $true
    $active = [System.Collections.Generic.List[object]]::new()
    $nextIdx = 0
    $failed = $false

    while ((-not $failed -and $nextIdx -lt $compileQueue.Count) -or $active.Count -gt 0) {
        while (-not $failed -and $nextIdx -lt $compileQueue.Count -and $active.Count -lt $maxJobs) {
            $item = $compileQueue[$nextIdx++]
            Write-Host "CC  $($item.Label)"
            $psi = [System.Diagnostics.ProcessStartInfo]::new()
            $psi.FileName = $zigExe
            $psi.UseShellExecute = $false
            $psi.RedirectStandardOutput = $true
            $psi.RedirectStandardError = $true
            $allArgs = $zigArgs + @("-MMD", "-MF", $item.Dep, "-c", $item.Src, "-o", $item.Obj)
            $psi.Arguments = ($allArgs | ForEach-Object {
                if ($_ -match '\s') { '"' + $_ + '"' } else { $_ }
            }) -join ' '
            $proc = [System.Diagnostics.Process]::Start($psi)
            $stdoutTask = $proc.StandardOutput.ReadToEndAsync()
            $stderrTask = $proc.StandardError.ReadToEndAsync()
            $active.Add([PSCustomObject]@{
                Item   = $item
                Proc   = $proc
                Stdout = $stdoutTask
                Stderr = $stderrTask
            })
        }

        Start-Sleep -Milliseconds 25
        for ($i = $active.Count - 1; $i -ge 0; $i--) {
            $slot = $active[$i]
            if ($slot.Proc.HasExited) {
                $outText = $slot.Stdout.GetAwaiter().GetResult()
                $errText = $slot.Stderr.GetAwaiter().GetResult()
                if (-not [string]::IsNullOrWhiteSpace($outText)) { Write-Host $outText.TrimEnd() }
                if (-not [string]::IsNullOrWhiteSpace($errText)) { Write-Host $errText.TrimEnd() }
                if ($slot.Proc.ExitCode -ne 0) {
                    $failed = $true
                }
                $slot.Proc.Dispose()
                $active.RemoveAt($i)
            }
        }
    }
    if ($failed) { exit 1 }
}

# Drop objects/depfiles whose source was deleted so they cannot be linked.
Get-ChildItem $objDir -Filter *.obj | Where-Object { -not $expectedObjs.ContainsKey($_.FullName) } |
    ForEach-Object { Write-Host "RM  $($_.Name)"; Remove-Item $_.FullName; $dirty = $true }
Get-ChildItem $objDir -Filter *.d | Where-Object { -not $expectedDeps.ContainsKey($_.FullName) } |
    ForEach-Object { Remove-Item $_.FullName }

if (-not $dirty -and (Test-Path -LiteralPath $exe)) {
    Write-Host "nothing to compile"
    if ($Run) { & $exe @args }
    exit 0
}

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
