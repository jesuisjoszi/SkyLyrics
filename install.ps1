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
    $clientDir = $GameDir
    if (-not (Test-Path (Join-Path $clientDir 'HytaleClient.exe'))) { $clientDir = Join-Path $GameDir 'Client' }
    $label = 'custom'   # $Client keeps its ValidateSet, so the name goes here
}
$sdl = Join-Path $clientDir 'SDL3.dll'
$real = Join-Path $clientDir 'SDL3_real.dll'
$receiptPath = Join-Path $clientDir '.skylyrics-install.json'
$shim = Join-Path $clientDir 'version.dll'
$helper = Join-Path $clientDir 'skylyrics-helper.ps1'
$backup = Join-Path $root ("backups\{0}-{1}" -f $label, (Get-Date -Format 'yyyyMMdd-HHmmss'))

if (-not (Test-Path (Join-Path $clientDir 'HytaleClient.exe'))) { throw "No HytaleClient.exe in $clientDir" }
if (Get-Process HytaleClient -ErrorAction SilentlyContinue) { throw 'Close Hytale first.' }

function Get-Sha([string]$path) { (Get-FileHash $path -Algorithm SHA256).Hash }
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
    if (-not (Test-Path $path)) { return $false }
    try { @(Get-Exports $path) -contains 'SkyLyricsShim' } catch { $false }
}
function Save-Aside([string]$path) {
    New-Item -ItemType Directory -Force $backup | Out-Null
    $to = Join-Path $backup (Split-Path $path -Leaf)
    if (Test-Path $to) { $to += '.' + [DateTime]::Now.Ticks }   # two runs in one second
    Move-Item $path $to
}

$receipt = if (Test-Path $receiptPath) { Get-Content $receiptPath -Raw | ConvertFrom-Json } else { $null }
# The old way: our proxy as SDL3.dll, the game's own as SDL3_real.dll.
$oldProxy = (Test-Path $real) -and (Test-Path $sdl) -and (((Test-Ours $sdl)) -or ($receipt -and (Get-Sha $sdl) -eq $receipt.InstalledHash))

function Restore-GameSdl {
    if ($oldProxy) {
        Save-Aside $sdl
        Move-Item $real $sdl
        Write-Host "The game's own SDL3.dll is back (an older SkyLyrics had replaced it, which blocks Hytale updates)."
    } elseif (Test-Path $real) {
        Save-Aside $real   # a game update already put a new SDL3.dll back: only the stale copy is left
    }
}

if ($Uninstall) {
    Restore-GameSdl
    if (Test-Ours $shim) { Save-Aside $shim }
    elseif (Test-Path $shim) { Write-Host 'version.dll there belongs to another mod: left as it is.' }
    if (Test-Path $receiptPath) { Save-Aside $receiptPath }
    if (Test-Path $helper) { Save-Aside $helper }
    Write-Host "Removed. The game files are original; our files moved to $backup"
    return
}

if ((Test-Path $shim) -and -not (Test-Ours $shim)) {
    throw "Another mod already uses version.dll in $clientDir. Remove that mod first; SkyLyrics needs this name."
}
$built = Join-Path $root 'build\version.dll'
if (-not (Test-Path $built)) {
    if (-not (Test-Path (Join-Path $root 'build.ps1'))) { throw 'build\version.dll is missing: get the SkyLyrics zip again.' }
    Write-Host 'Building SkyLyrics first...'
    & (Join-Path $root 'build.ps1') -Client $Client
}
$versionFile = Join-Path $root 'build\version.txt'
$version = if (Test-Path $versionFile) { @(Get-Content $versionFile)[0].Trim() } else { '' }

Restore-GameSdl
if (Test-Path $shim) { Save-Aside $shim }
Copy-Item $built $shim
if (Test-Path $helper) { Save-Aside $helper }
Copy-Item (Join-Path $root 'build\skylyrics-helper.ps1') $helper
Unblock-File $shim, $helper   # drop the downloaded-from-internet mark of a release zip
if (Test-Path $receiptPath) { Save-Aside $receiptPath }
[ordered]@{
    Owner = 'SkyLyrics'
    Version = $version
    Layout = 'version'
    InstalledHash = Get-Sha $shim
    Date = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
} | ConvertTo-Json | Set-Content $receiptPath -Encoding utf8
Write-Host "Installed into $clientDir (as version.dll; the game's files stay original, so Hytale can update)."
Write-Host "Log after start: $clientDir\skylyrics.log"
Write-Host "Settings: $env:LOCALAPPDATA\SkyLyrics\settings.ini (created on first start). Insert in game = menu."
