# Windows regression suite. No game or network connection required.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$work = Join-Path $root ('build\tests\' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force $work | Out-Null
$zig = Join-Path $root 'tools\zig\zig.exe'
$env:ZIG_GLOBAL_CACHE_DIR = Join-Path $root 'build\zig-cache\global'
$env:ZIG_LOCAL_CACHE_DIR = Join-Path $root 'build\zig-cache\local'
Push-Location $work
try {
    foreach ($test in 'break','hex','settings','menu') {
        $extra = @()
        if ($test -ne 'break') {
            $extra = @("$root\src\nowplaying.c","$root\src\input.c","$root\src\vershim.c",'-lgdi32')
        }
        & $zig cc -target x86_64-windows-gnu -Wall -I "$root\src" "$root\tools\$($test)_test.c" @extra -lole32 -luser32 -o "$test.exe"
        if ($LASTEXITCODE) { throw "Cannot compile $test" }
        & ".\$test.exe"
        if ($LASTEXITCODE) { throw "$test failed" }
    }
    & "$PSScriptRoot\worker_test.ps1"
    python "$PSScriptRoot\worker_test.py"
    if ($LASTEXITCODE) { throw 'Linux helper test failed' }
} finally { Pop-Location }

