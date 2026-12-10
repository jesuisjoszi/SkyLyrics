# Installs / removes the SkyLyrics SDL3 proxy in a Hytale client folder.
#   .\install.ps1                        install into the pre-release client (default)
#   .\install.ps1 -Client release
#   .\install.ps1 -Uninstall [-Client ...]
#   .\install.ps1 -GameDir 'D:\Games\Hytale\Client'   a game installed somewhere else
# Install: game SDL3.dll -> SDL3_real.dll, build\SDL3.dll -> SDL3.dll.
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
# The proxy fits a game SDL3.dll when it forwards every name that DLL exports.
function Test-Fits([string]$proxy, [string]$game) {
    $have = New-Object 'Collections.Generic.HashSet[string]'
    foreach ($x in Get-Exports $proxy) { [void]$have.Add($x) }
    foreach ($x in Get-Exports $game) { if (-not $have.Contains($x)) { return $false } }
    $true
}
function Save-Aside([string]$path) {
    New-Item -ItemType Directory -Force $backup | Out-Null
    Move-Item $path (Join-Path $backup (Split-Path $path -Leaf))
}

$receipt = if (Test-Path $receiptPath) { Get-Content $receiptPath -Raw | ConvertFrom-Json } else { $null }
$oursInstalled = $receipt -and (Test-Path $sdl) -and ((Get-Sha $sdl) -eq $receipt.InstalledHash)

if ($Uninstall) {
    if ($oursInstalled) {
        if (-not (Test-Path $real)) { throw "SDL3_real.dll is missing; verify the game files in the launcher." }
        Save-Aside $sdl
        Move-Item $real $sdl
        Write-Host "Removed. Original SDL3.dll restored; proxy moved to $backup"
    } else {
        # A game update already put a new SDL3.dll back: only the stale copy is left over.
        if (Test-Path $real) { Save-Aside $real }
        Write-Host 'Proxy was not active (game files already original).'
    }
    if (Test-Path $receiptPath) { Save-Aside $receiptPath }
    if (Test-Path $helper) { Save-Aside $helper }
    return
}

$built = Join-Path $root 'build\SDL3.dll'
$canBuild = Test-Path (Join-Path $root 'build.ps1')   # source checkout; a release package has no compiler
if (-not $oursInstalled -and (Test-Path $real)) { Save-Aside $real }  # stale copy from before a game update
$gameSdl = if ($oursInstalled) { $real } else { $sdl }

# One build serves every game whose SDL3.dll exports nothing the build lacks.
if (-not (Test-Path $built) -or -not (Test-Fits $built $gameSdl)) {
    if (-not $canBuild -or $GameDir) { throw "This SkyLyrics build does not fit this game version ($label). Get the newest SkyLyrics." }
    Write-Host "Building for the $Client client first..."
    & (Join-Path $root 'build.ps1') -Client $Client
    if (-not (Test-Fits $built $gameSdl)) { throw "Build does not match the game's SDL3.dll ($Client)." }
}
$versionFile = Join-Path $root 'build\version.txt'
$version = if (Test-Path $versionFile) { @(Get-Content $versionFile)[0].Trim() } else { '' }

if ($oursInstalled) { Save-Aside $sdl } else { Move-Item $sdl $real }
Copy-Item $built $sdl
if (Test-Path $helper) { Save-Aside $helper }
Copy-Item (Join-Path $root 'build\skylyrics-helper.ps1') $helper
Unblock-File $sdl, $helper   # drop the downloaded-from-internet mark of a release zip
[ordered]@{
    Owner = 'SkyLyrics'
    Version = $version
    InstalledHash = Get-Sha $sdl
    RealHash = Get-Sha $real
    Date = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
} | ConvertTo-Json | Set-Content $receiptPath -Encoding utf8
Write-Host "Installed into $clientDir. Log after start: $clientDir\skylyrics.log"
Write-Host "Settings: $env:LOCALAPPDATA\SkyLyrics\settings.ini (created on first start). Insert in game = menu."
