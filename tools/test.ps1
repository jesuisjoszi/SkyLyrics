# Windows regression suite. No game or network connection required.
#   tools\test.ps1                    everything, one after the other (about a minute)
#   tools\test.ps1 -Only menu,gl      only these; separate runs may go side by side
param([string[]]$Only = 'break,hex,input,settings,menu,gl,workers')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$work = Join-Path $root ('build\tests\' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Force $work | Out-Null
$zig = Join-Path $root 'tools\zig\zig.exe'
$env:ZIG_GLOBAL_CACHE_DIR = Join-Path $root 'build\zig-cache\global'
$env:ZIG_LOCAL_CACHE_DIR = Join-Path $root 'build\zig-cache\local'
$client = 'package\game\latest\Client\Data\Shared\UI\Fonts'   # the Hytale fonts, read where they are
$env:SL_TEST_FONTS = @('release', 'pre-release' | ForEach-Object { Join-Path $env:APPDATA "Hytale\install\$_\$client" } | Where-Object { Test-Path $_ })[0]
# What each test links next to its own file.
$nowplaying = "$root\src\nowplaying.c"; $input_ = "$root\src\input.c"; $shim = "$root\src\vershim.c"
$all = @($nowplaying, $input_, $shim, '-lgdi32')
$links = [ordered]@{
    break = @(); hex = $all; input = @(); settings = $all; menu = @('-O2') + $all   # draws thousands of pictures
    gl = @('-O2', $input_, $shim, '-lgdi32', '-lopengl32')   # draws on a hidden window; skipped without OpenGL 3.3
}
Push-Location $work
try {
    foreach ($test in ($Only -join ',').Split(',')) {
        if ($test -eq 'workers') {
            & "$PSScriptRoot\worker_test.ps1"
            python "$PSScriptRoot\worker_test.py"
            if ($LASTEXITCODE) { throw 'Linux helper test failed' }
            continue
        }
        if (-not $links.Contains($test)) { throw "No test called $test" }
        & $zig cc -target x86_64-windows-gnu -Wall -I "$root\src" "$root\tools\$($test)_test.c" @($links[$test]) -lole32 -luser32 -o "$test.exe"
        if ($LASTEXITCODE) { throw "Cannot compile $test" }
        & ".\$test.exe"
        if ($LASTEXITCODE) { throw "$test failed" }
    }
} finally { Pop-Location }
