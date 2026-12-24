# Installs / removes SkyLyrics in a Hytale client folder.
#   .\install.ps1                        install into the pre-release client (default)
#   .\install.ps1 -Client release
#   .\install.ps1 -Uninstall [-Client ...]
#   .\install.ps1 -GameDir 'D:\Games\Hytale\Client'   a game installed somewhere else
# Install: build\version.dll -> Client\version.dll. Hytale ships no version.dll, so no game file is
# replaced and the launcher can still update the game. An older install (our SDL3.dll in place of
# the game's, the game's own renamed SDL3_real.dll) is undone first: that one blocks game updates.
# Nothing is deleted: replaced files go to backups\<time>\ in this project.
# Aurora's opengl32.dll and shaderpack link are never touched.
param(
    [ValidateSet('release', 'prerelease')][string]$Client = 'prerelease',
    [string]$GameDir = '',   # the folder with HytaleClient.exe (or one above it); overrides -Client
    [switch]$Uninstall
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$label = $Client
$channel = @{ release = 'release'; prerelease = 'pre-release' }[$Client]
$clientDir = Join-Path $env:APPDATA "Hytale\install\$channel\package\game\latest\Client"
if ($GameDir) {
    # A full path: .NET below knows another current folder. -LiteralPath everywhere: a folder may have [ ] in its name.
    if (Test-Path -LiteralPath $GameDir) { $GameDir = (Resolve-Path -LiteralPath $GameDir).ProviderPath }
    $clientDir = $GameDir
    if (-not (Test-Path -LiteralPath (Join-Path $clientDir 'HytaleClient.exe'))) { $clientDir = Join-Path $GameDir 'Client' }
    $label = 'custom'   # $Client keeps its ValidateSet, so the name goes here
}
$sdl = Join-Path $clientDir 'SDL3.dll'
$real = Join-Path $clientDir 'SDL3_real.dll'
$receiptPath = Join-Path $clientDir '.skylyrics-install.json'
$shim = Join-Path $clientDir 'version.dll'
$helper = Join-Path $clientDir 'skylyrics-helper.ps1'
$backup = Join-Path $root ("backups\{0}-{1}" -f $label, (Get-Date -Format 'yyyyMMdd-HHmmss'))

if (-not (Test-Path -LiteralPath (Join-Path $clientDir 'HytaleClient.exe'))) { throw "No HytaleClient.exe in $clientDir" }
if (Get-Process HytaleClient -ErrorAction SilentlyContinue) { throw 'Close Hytale first.' }

function Get-Sha([string]$path) { (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash }
# Exported names of a 64-bit DLL (PE export table), forwarders included.
function Get-Exports([string]$path) {
    $b = [IO.File]::ReadAllBytes($path)
    $pe = [BitConverter]::ToInt32($b, 0x3C); $opt = $pe + 24
    $nsec = [BitConverter]::ToUInt16($b, $pe + 6); $sec = $opt + [BitConverter]::ToUInt16($b, $pe + 20)
    $off = {
        param([uint32]$rva)
        for ($i = 0; $i -lt $nsec; $i++) {
            $s = $sec + 40 * $i; $va = [BitConverter]::ToUInt32($b, $s + 12); $sz = [BitConverter]::ToUInt32($b, $s + 8)
            if ($rva -ge $va -and $rva -lt $va + $sz) { return [int]($rva - $va + [BitConverter]::ToUInt32($b, $s + 20)) }
        }
        throw "Bad DLL: $path"
    }
    $exp = & $off ([BitConverter]::ToUInt32($b, $opt + 112))   # PE32+ data directory 0 = exports
    $n = [BitConverter]::ToUInt32($b, $exp + 24); $names = & $off ([BitConverter]::ToUInt32($b, $exp + 32))
    for ($i = 0; $i -lt $n; $i++) {
        $o = & $off ([BitConverter]::ToUInt32($b, $names + 4 * $i)); $e = $o
        while ($b[$e] -ne 0) { $e++ }
        [Text.Encoding]::ASCII.GetString($b, $o, $e - $o)
    }
}
# Our version.dll (or an older SkyLyrics DLL that has the marker) - never another mod's.
function Test-Ours([string]$path) {
    if (-not (Test-Path -LiteralPath $path)) { return $false }
    try { @(Get-Exports $path) -contains 'SkyLyricsShim' } catch { $false }
}
function Save-Aside([string]$path) {
    New-Item -ItemType Directory -Force $backup | Out-Null
    $to = Join-Path $backup (Split-Path $path -Leaf)
    if (Test-Path -LiteralPath $to) { $to += '.' + [DateTime]::Now.Ticks }   # two runs in one second
    [IO.File]::Move($path, $to)
}

# The old way: our proxy as SDL3.dll, the game's own as SDL3_real.dll. The proxy has that name in it, the game's own never.
$oldProxy = (Test-Path -LiteralPath $real) -and (Test-Path -LiteralPath $sdl) -and
    [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($sdl)).Contains('SDL3_real')

function Restore-GameSdl {
    if ($oldProxy) {
        Save-Aside $sdl
        [IO.File]::Move($real, $sdl)
        Write-Host "The game's own SDL3.dll is back (an older SkyLyrics had replaced it, which blocks Hytale updates)."
    } elseif (Test-Path -LiteralPath $real) {
        if (Test-Path -LiteralPath $sdl) { Save-Aside $real }   # a game update already put a new SDL3.dll back: a stale copy
        else {   # our old SDL3.dll is gone (antivirus?): this is the game's only one
            [IO.File]::Move($real, $sdl)
            Write-Host "The game's own SDL3.dll is back."
        }
    }
}

if ($Uninstall) {
    Restore-GameSdl
    if (Test-Ours $shim) { Save-Aside $shim }
    elseif (Test-Path -LiteralPath $shim) { Write-Host 'version.dll there belongs to another mod: left as it is.' }
    # and what an update by itself or the log (it names your songs) left there
    $rest = @($receiptPath, $helper) + @('skylyrics.log', 'version.skylyrics-old.dll', 'version.skylyrics-new.dll' | ForEach-Object { Join-Path $clientDir $_ })
    foreach ($f in $rest) { if (Test-Path -LiteralPath $f) { Save-Aside $f } }
    $old = Join-Path $clientDir 'skylyrics-old'
    if (Test-Path -LiteralPath $old) {
        Get-ChildItem -LiteralPath $old -File | ForEach-Object { Save-Aside $_.FullName }
        if (-not (Get-ChildItem -LiteralPath $old -Force)) { Remove-Item -LiteralPath $old }   # empty now
    }
    Write-Host "Removed. The game files are original; our files moved to $backup"
    Write-Host "Your settings, presets and saved lyrics stay in $env:LOCALAPPDATA\SkyLyrics (delete that folder if you do not want them)."
    return
}

if ((Test-Path -LiteralPath $shim) -and -not (Test-Ours $shim)) {
    throw "Another mod already uses version.dll in $clientDir. Remove that mod first; SkyLyrics needs this name."
}
$built = Join-Path $root 'build\version.dll'
if (-not (Test-Path -LiteralPath $built)) {
    if (-not (Test-Path -LiteralPath (Join-Path $root 'build.ps1'))) { throw 'build\version.dll is missing: get the SkyLyrics zip again.' }
    Write-Host 'Building SkyLyrics first...'
    & (Join-Path $root 'build.ps1') -Client $Client
}
$versionFile = Join-Path $root 'build\version.txt'
$version = if (Test-Path -LiteralPath $versionFile) { @(Get-Content -LiteralPath $versionFile)[0].Trim() } else { '' }

Restore-GameSdl
if (Test-Path -LiteralPath $shim) { Save-Aside $shim }
[IO.File]::Copy($built, $shim)
if (Test-Path -LiteralPath $helper) { Save-Aside $helper }
[IO.File]::Copy((Join-Path $root 'build\skylyrics-helper.ps1'), $helper)
Unblock-File -LiteralPath $shim, $helper   # drop the downloaded-from-internet mark of a release zip
if (Test-Path -LiteralPath $receiptPath) { Save-Aside $receiptPath }
[ordered]@{
    Owner = 'SkyLyrics'
    Version = $version
    Layout = 'version'
    InstalledHash = Get-Sha $shim
    Date = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
} | ConvertTo-Json | Set-Content -LiteralPath $receiptPath -Encoding utf8
Write-Host "Installed into $clientDir (as version.dll; the game's files stay original, so Hytale can update)."
Write-Host "Log after start: $clientDir\skylyrics.log"
Write-Host "Settings: $env:LOCALAPPDATA\SkyLyrics\settings.ini (created on first start). Insert in game = menu."
