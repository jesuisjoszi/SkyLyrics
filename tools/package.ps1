# Makes the player download for a GitHub release: dist\SkyLyrics-<version>.zip
#   SkyLyrics.cmd, setup.ps1, install.ps1, README.md, build\SDL3.dll, build\skylyrics-helper.ps1, build\version.txt
# Run .\build.ps1 first. Upload the zip as a release asset with the tag v<version>:
# setup.ps1 "Update from GitHub" takes the first .zip of the latest release.
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$ver = @(Get-Content (Join-Path $root 'build\version.txt'))[0].Trim()
$stage = Join-Path ([IO.Path]::GetTempPath()) ("SkyLyrics-$ver-" + [guid]::NewGuid().ToString('N').Substring(0, 6))
New-Item -ItemType Directory (Join-Path $stage 'build') | Out-Null
foreach ($f in 'SkyLyrics.cmd', 'setup.ps1', 'install.ps1', 'README.md') { Copy-Item (Join-Path $root $f) $stage }
foreach ($f in 'SDL3.dll', 'skylyrics-helper.ps1', 'version.txt') { Copy-Item (Join-Path $root "build\$f") (Join-Path $stage 'build') }
$dist = Join-Path $root 'dist'
New-Item -ItemType Directory -Force $dist | Out-Null
$zip = Join-Path $dist "SkyLyrics-$ver.zip"
if (Test-Path $zip) { throw "$zip exists already: move it away first" }
Push-Location $stage
& (Join-Path $env:SystemRoot 'System32\tar.exe') -a -c --format zip -f $zip *
Pop-Location
if ($LASTEXITCODE -ne 0) { throw "tar failed ($LASTEXITCODE)" }
Write-Host "Made $zip"
Write-Host "SHA-256 $((Get-FileHash $zip -Algorithm SHA256).Hash)"
