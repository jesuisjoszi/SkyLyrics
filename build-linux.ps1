# Builds build\linux\libSDL3.so (SkyLyrics for the Linux Hytale client) on Windows with Zig.
# Run .\build.ps1 once first (it downloads Zig into tools\zig).
#   libSDL3.so    our proxy: exports the hooked SDL functions (linux\exports.map) and needs
#                 libSDL3.skylyrics-original.so (the game's own libSDL3.so, renamed by install.sh)
#                 from its own folder ($ORIGIN) for everything else.
# glibc 2.28 or newer; Cairo, Python 3 and gdbus are found at run time, not linked.
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$zig = Join-Path $root 'tools\zig\zig.exe'
if (-not (Test-Path $zig)) { throw "No Zig in tools\zig: run .\build.ps1 once first" }
$out = Join-Path $root 'build\linux'
$stub = Join-Path $out 'stub'
New-Item -ItemType Directory -Force $stub | Out-Null
$env:ZIG_GLOBAL_CACHE_DIR = Join-Path $root 'build\zig-cache\global'
$env:ZIG_LOCAL_CACHE_DIR = Join-Path $root 'build\zig-cache\local'
$target = 'x86_64-linux-gnu.2.28'
# No local paths in the shipped .so: strip debug info, map source paths to '.'.
$clean = '-s', "-ffile-prefix-map=$root=.", "-ffile-prefix-map=$($root.Replace('\', '/'))=."

& $zig cc -target $target -O2 -shared -fPIC @clean -o (Join-Path $stub 'libSDL3.skylyrics-original.so') `
    (Join-Path $root 'linux\stub.c') '-Wl,-soname,libSDL3.skylyrics-original.so'
if ($LASTEXITCODE -ne 0) { throw "zig cc (stub) failed ($LASTEXITCODE)" }

$src = 'proxy.c', 'nowplaying.c', 'input.c', 'linux_compat.c' | ForEach-Object { Join-Path $root "src\$_" }
& $zig cc -target $target -O2 -shared -fPIC @clean -Wall -o (Join-Path $out 'libSDL3.so') @src `
    '-Wl,--no-as-needed' (Join-Path $stub 'libSDL3.skylyrics-original.so') `
    "-Wl,--version-script=$(Join-Path $root 'linux\exports.map')" '-Wl,-soname,libSDL3.so' '-Wl,-rpath,$ORIGIN' `
    -lm -lpthread -ldl
if ($LASTEXITCODE -ne 0) { throw "zig cc failed ($LASTEXITCODE)" }

Copy-Item (Join-Path $root 'src\helper.py') (Join-Path $out 'skylyrics-helper.py') -Force
if (Test-Path (Join-Path $root 'linux\install.sh')) { Copy-Item (Join-Path $root 'linux\install.sh') (Join-Path $out 'install.sh') -Force }
$ver = [regex]::Match((Get-Content (Join-Path $root 'src\proxy.c') -Raw), '#define SL_VERSION "([^"]+)"').Groups[1].Value
Set-Content (Join-Path $out 'version.txt') $ver -Encoding ascii
Write-Host "Built $out\libSDL3.so ($ver)"
