# Builds build\SDL3.dll (SkyLyrics proxy) for one Hytale client.
#   .\build.ps1                 -> pre-release client (default)
#   .\build.ps1 -Client release
# The export list is regenerated from that client's real SDL3.dll (or SDL3_real.dll when the
# proxy is already installed). Compiler: Zig, downloaded once into tools\zig from ziglang.org
# and checked against the SHA-256 ziglang.org publishes.
param([ValidateSet('release', 'prerelease')][string]$Client = 'prerelease')
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$root = $PSScriptRoot
$channel = @{ release = 'release'; prerelease = 'pre-release' }[$Client]
$clientDir = Join-Path $env:APPDATA "Hytale\install\$channel\package\game\latest\Client"

$sdl = Join-Path $clientDir 'SDL3_real.dll'
if (-not (Test-Path $sdl)) { $sdl = Join-Path $clientDir 'SDL3.dll' }
if (-not (Test-Path $sdl)) { throw "No SDL3.dll in $clientDir" }

$zigVersion = '0.15.2'
$zigDir = Join-Path $root 'tools\zig'
$zig = Join-Path $zigDir 'zig.exe'
if (-not (Test-Path $zig)) {
    Write-Host "Downloading Zig $zigVersion from ziglang.org (about 90 MB, one time)..."
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    $entry = (Invoke-RestMethod 'https://ziglang.org/download/index.json').$zigVersion.'x86_64-windows'
    if (-not $entry) { throw "ziglang.org lists no Windows build of Zig $zigVersion" }
    $tmp = Join-Path ([IO.Path]::GetTempPath()) "skylyrics-zig-$zigVersion"
    New-Item -ItemType Directory -Force $tmp | Out-Null
    $zip = Join-Path $tmp 'zig.zip'
    Invoke-WebRequest $entry.tarball -OutFile $zip -UseBasicParsing
    $hash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
    if ($hash -ne $entry.shasum) { throw "Zig download failed its checksum ($hash != $($entry.shasum))" }
    & (Join-Path $env:SystemRoot 'System32\tar.exe') -xf $zip -C $tmp
    $inner = Get-ChildItem $tmp -Directory | Select-Object -First 1
    New-Item -ItemType Directory -Force (Split-Path $zigDir) | Out-Null
    Move-Item $inner.FullName $zigDir
}

& python -I (Join-Path $root 'tools\gen_exports.py') $sdl (Join-Path $root 'src')
if ($LASTEXITCODE -ne 0) { throw "gen_exports.py failed ($LASTEXITCODE)" }

$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force $out | Out-Null
$env:ZIG_GLOBAL_CACHE_DIR = Join-Path $out 'zig-cache\global'
$env:ZIG_LOCAL_CACHE_DIR = Join-Path $out 'zig-cache\local'
& $zig cc -target x86_64-windows-gnu -O2 -shared -Wall -o (Join-Path $out 'SDL3.dll') `
    (Join-Path $root 'src\proxy.c') (Join-Path $root 'src\nowplaying.c') (Join-Path $root 'src\input.c') (Join-Path $root 'src\vershim.c') (Join-Path $root 'src\SDL3.def') `
    -lgdi32 -luser32 -lole32
if ($LASTEXITCODE -ne 0) { throw "zig cc failed ($LASTEXITCODE)" }
# One DLL, two names: version.dll is what install.ps1 puts in the game folder; SDL3.dll is for the
# self-update of older SkyLyrics, which swap SDL3.dll (the new code then moves itself to version.dll).
Copy-Item (Join-Path $out 'SDL3.dll') (Join-Path $out 'version.dll') -Force
Copy-Item (Join-Path $root 'src\sdl3_source.txt') (Join-Path $out 'sdl3_source.txt') -Force
Copy-Item (Join-Path $root 'src\helper.ps1') (Join-Path $out 'skylyrics-helper.ps1') -Force
$ver = [regex]::Match((Get-Content (Join-Path $root 'src\proxy.c') -Raw), '#define SL_VERSION "([^"]+)"').Groups[1].Value
Set-Content (Join-Path $out 'version.txt') $ver -Encoding ascii
Write-Host "Built $out\SDL3.dll for the $Client client"
