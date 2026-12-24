# SkyLyrics setup: a menu to install, update or remove SkyLyrics in Hytale (release / pre-release).
# Started by SkyLyrics.cmd (double click). The work itself is install.ps1; this is the face.
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$Repo = 'jesuisjoszi/SkyLyrics'   # GitHub "owner/name" whose releases "Update from GitHub" uses
$root = $PSScriptRoot

$E = [char]27
$vt = $Host.UI.SupportsVirtualTerminal
function C([int]$n) { if ($vt) { "$E[38;5;${n}m" } else { '' } }
$RST = if ($vt) { "$E[0m" } else { '' }
$HiLite = if ($vt) { "$E[44m$E[97m" } else { '' }   # 16-colour background: every console has it

$BuiltIn = @(
    @{ Id = 'release'; Name = 'Release'; Dir = Join-Path $env:APPDATA 'Hytale\install\release\package\game\latest\Client' },
    @{ Id = 'prerelease'; Name = 'Pre-release'; Dir = Join-Path $env:APPDATA 'Hytale\install\pre-release\package\game\latest\Client' }
)
# Games installed somewhere else: one Client folder per line, added with "Add game folder".
$FoldersFile = Join-Path $env:LOCALAPPDATA 'SkyLyrics\game-folders.txt'
function Load-Clients {
    $list = @($BuiltIn)
    $n = 0
    if (Test-Path $FoldersFile) {
        foreach ($d in Get-Content $FoldersFile) {
            $d = $d.Trim()
            if (-not $d -or @($list | Where-Object { $_.Dir -eq $d }).Count) { continue }
            $n++; $list += @{ Id = 'custom'; Name = "Own folder $n"; Dir = $d; Custom = $true }
        }
    }
    $list
}
$Clients = Load-Clients
# The Client folder(s) under what the player points at: the Client folder itself, the game folder,
# or a whole Hytale folder with release and pre-release inside.
function Find-GameFolders([string]$p) {
    $p = $p.Trim().Trim('"')
    if (-not $p -or -not (Test-Path -LiteralPath $p -PathType Container)) { return @() }
    $p = (Resolve-Path -LiteralPath $p).ProviderPath.TrimEnd('\')
    $tails = @('', 'Client', 'latest\Client', 'game\latest\Client', 'package\game\latest\Client',
        'install\release\package\game\latest\Client', 'install\pre-release\package\game\latest\Client',
        'release\package\game\latest\Client', 'pre-release\package\game\latest\Client')
    @($tails | ForEach-Object { if ($_) { Join-Path $p $_ } else { $p } } |
        Where-Object { Test-Path -LiteralPath (Join-Path $_ 'HytaleClient.exe') } | Select-Object -Unique)
}

# ---------- state ----------
function Local-Version {
    $f = Join-Path $root 'build\version.txt'
    if (Test-Path -LiteralPath $f) { @(Get-Content -LiteralPath $f)[0].Trim() } else { '?' }
}
# What the installer wrote into the game folder; nothing when it is missing or damaged.
function Read-Receipt($c) {
    $f = [IO.Path]::Combine($c.Dir, '.skylyrics-install.json')
    if ([IO.File]::Exists($f)) { try { Get-Content -LiteralPath $f -Raw | ConvertFrom-Json } catch { } }
}
# The version in the game folder ('' = none). It is newer than this setup after an update by itself.
function Game-Version($c) { "$((Read-Receipt $c).Version)" }
function Client-State($c) {
    # [IO.Path]: Join-Path stops the setup when the folder's drive is gone.
    $s = @{ Present = [IO.File]::Exists([IO.Path]::Combine($c.Dir, 'HytaleClient.exe')); Text = ''; Color = 244 }
    if (-not $s.Present) { $s.Text = 'not found'; $s.Color = 240; return $s }
    $rec = Join-Path $c.Dir '.skylyrics-install.json'; $sdl = Join-Path $c.Dir 'SDL3.dll'; $shim = Join-Path $c.Dir 'version.dll'
    if (-not (Test-Path -LiteralPath $rec)) { $s.Text = 'not installed'; return $s }
    $r = Read-Receipt $c
    $v = if ($r.Version) { "v$($r.Version)" } else { '' }
    if ($r.Layout -eq 'version') {
        if ((Test-Path -LiteralPath $shim) -and (-not $r.InstalledHash -or (Get-FileHash -LiteralPath $shim -Algorithm SHA256).Hash -eq $r.InstalledHash)) {
            $s.Text = "installed $v"; $s.Color = 114
        } else { $s.Text = 'files missing - choose Install / repair'; $s.Color = 215 }
    } elseif ((Test-Path -LiteralPath $sdl) -and (Get-FileHash -LiteralPath $sdl -Algorithm SHA256).Hash -eq $r.InstalledHash) {
        # the old way replaced the game's SDL3.dll: the launcher then says the installation is corrupted
        $s.Text = "$v blocks Hytale updates - choose Install / repair"; $s.Color = 215
    } else {
        $s.Text = 'removed by a game update - choose Install / repair'; $s.Color = 215
    }
    $s
}
function Newer([string]$a, [string]$b) {   # is version a newer than b
    $x = $null; $y = $null
    if ([version]::TryParse($a, [ref]$x) -and [version]::TryParse($b, [ref]$y)) { return $x -gt $y }
    $a -ne $b
}
# Auto update (the same AutoUpdate setting as the game menu, General > Updates).
$IniPath = Join-Path $env:LOCALAPPDATA 'SkyLyrics\settings.ini'
$UpdNames = @('Off', 'Only tell me', 'Install by itself')
function Get-AutoUpdate {
    if (-not (Test-Path $IniPath)) { return 2 }   # the game's default: install by itself
    $m = Select-String -Path $IniPath -Pattern '^\s*AutoUpdate\s*=\s*(\d+)' | Select-Object -First 1
    if ($m) { [Math]::Min(2, [int]$m.Matches[0].Groups[1].Value) } else { 2 }
}
function Upd-Text { 'Auto update: ' + $UpdNames[(Get-AutoUpdate)] }
function Hytale-Running { [bool](Get-Process HytaleClient -ErrorAction SilentlyContinue) }

# GitHub "latest release" check in the background, so the menu opens at once.
$gh = [powershell]::Create().AddScript({
    param($repo)
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    try {
        $r = Invoke-RestMethod "https://api.github.com/repos/$repo/releases/latest" -TimeoutSec 8 -UserAgent 'SkyLyrics-Setup'
        $a = @($r.assets | Where-Object { $_.name -like '*.zip' })[0]
        [pscustomobject]@{ Ok = [bool]$a; Tag = "$($r.tag_name)".TrimStart('v'); Url = $a.browser_download_url; Size = $a.size; Digest = $a.digest; Err = 'no zip in the release' }
    } catch { [pscustomobject]@{ Ok = $false; Err = $_.Exception.Message } }
}).AddArgument($Repo)
$ghWait = $gh.BeginInvoke()
$ghRes = $null
function Poll-GitHub {
    if (-not $script:ghRes -and $script:ghWait.IsCompleted) { $script:ghRes = @($script:gh.EndInvoke($script:ghWait))[0] }
}

# ---------- the eye (own procedural ASCII art) ----------
function Hash01([int]$i, [int]$j) { $h = ($i * 73856093) -bxor ($j * 19349663); (($h -band 0x7fffffff) % 1000) / 1000.0 }
$Cc = @(0..255 | ForEach-Object { C $_ })   # colour codes, looked up per cell
$EyeGeo = @{}
# Per size, once: column shape of the lids and the per-cell noise (PowerShell calls are slow).
function Eye-Geo([int]$W, [int]$H) {
    $key = "$W,$H"
    if (-not $EyeGeo.ContainsKey($key)) {
        $hx = ($W - 1) / 2.0; $g = @{ X = New-Object double[] $W; T = New-Object double[] $W; B = New-Object double[] $W; N = New-Object 'double[,]' $W, $H }
        for ($i = 0; $i -lt $W; $i++) {
            $x = ($i - $hx) / $hx; $q = [Math]::Max(0.0, 1 - $x * $x); $g.X[$i] = $x
            $g.T[$i] = [Math]::Pow($q, 0.8) * 0.9; $g.B[$i] = [Math]::Pow($q, 1.2) * 0.75
            for ($j = 0; $j -lt $H; $j++) { $g.N[$i, $j] = Hash01 $i $j }
        }
        $EyeGeo[$key] = $g
    }
    $EyeGeo[$key]
}
# H strings of W cells: almond lids, lashes, sky-blue iris with fibres, pupil, catchlight.
function Eye-Lines([int]$W, [int]$H, [double]$open, [double]$gx, [double]$gy, [double]$t) {
    $hx = ($W - 1) / 2.0; $hy = ($H - 1) / 2.0; $cell = 1.0 / $hy; $asp = $hx * 0.5 / $hy
    $geo = Eye-Geo $W $H; $aX = $geo.X; $aT = $geo.T; $aB = $geo.B; $aN = $geo.N
    $out = New-Object string[] $H
    for ($j = 0; $j -lt $H; $j++) {
        $sb = New-Object Text.StringBuilder; $last = -1
        $y = ($hy - $j) / $hy
        for ($i = 0; $i -lt $W; $i++) {
            $x = $aX[$i]; $n = $aN[$i, $j]
            $ch = ' '; $col = 236
            if ($n -lt 0.05) { $ch = '.'; $col = 238 }
            if ($aT[$i] -gt 0.0) {
                $top = $open * $aT[$i]
                $bot = -$open * $aB[$i]
                if ($y -le $top -and $y -ge $bot -and ($top - $bot) -gt $cell * 0.9) {
                    $dx = ($x - $gx) * $asp; $dy = $y - $gy; $r = [Math]::Sqrt($dx * $dx + $dy * $dy)
                    $cx = $dx + 0.16; $cy = $dy - 0.2
                    if ($cx * $cx + $cy * $cy -lt 0.012) { $ch = '@'; $col = 231 }
                    elseif ($r -lt 0.22) { $ch = ' '; $col = 16 }
                    elseif ($r -lt 0.28) { $ch = '#'; $col = 24 }
                    elseif ($r -lt 0.66) {
                        $f = [Math]::Sin([Math]::Atan2($dy, $dx) * 11 + $r * 14 + $t * 0.7)
                        $ch = '+*#%'[[int](($f + 1) * 1.99)]
                        $col = if ($r -gt 0.6) { 25 } elseif ($r -gt 0.5) { 32 } elseif ($r -gt 0.38) { 39 } else { 45 }
                    } elseif ($top - $y -lt $cell) { $ch = '-'; $col = 245 }
                    elseif ([Math]::Abs($x) -gt 0.72 -and $n -gt 0.8) { $ch = '~'; $col = 174 }
                    else { $ch = if ($n -lt 0.45) { '=' } else { ':' }; $col = if ([Math]::Abs($x) -gt 0.6) { 248 } else { 253 } }
                } elseif ($y -gt $top -and $y - $cell -le $top) { $ch = '~'; $col = 180 }
                elseif ($y -lt $bot -and $y + $cell -ge $bot) { $ch = '-'; $col = 137 }
                elseif ($y - $cell -gt $top -and $y - 2 * $cell -le $top -and $i % 3 -eq 0 -and [Math]::Abs($x) -lt 0.8) {
                    $ch = if ($x -lt -0.2) { '\' } elseif ($x -gt 0.2) { '/' } else { '|' }; $col = 240
                }
            }
            if ($col -ne $last) { [void]$sb.Append($Cc[$col]); $last = $col }
            [void]$sb.Append($ch)
        }
        [void]$sb.Append($RST); $out[$j] = $sb.ToString()
    }
    $out
}
# The drawn eye (assets\eye\eye-WxH.txt, made from an animated picture): "W H FRAMES", then per
# frame "--- <ms>" and H rows of W characters from the ramp " .:-=+*#%@". Coloured once at load.
$RampCol = @{ ' ' = 16; '.' = 236; ':' = 239; '-' = 242; '=' = 245; '+' = 248; '*' = 250; '#' = 252; '%' = 254; '@' = 231 }
function Load-Eye([string]$name) {
    $f = Join-Path $root "assets\eye\$name"
    if (-not (Test-Path $f)) { return $null }
    try {
        $all = @(Get-Content $f)
        $hd = $all[0].Split(' '); $W = [int]$hd[0]; $H = [int]$hd[1]
        $frames = New-Object Collections.ArrayList; $k = 1
        while ($k -lt $all.Count -and $all[$k].StartsWith('---')) {
            $ms = [int]($all[$k].Substring(3).Trim()); $rows = New-Object string[] $H
            for ($j = 0; $j -lt $H; $j++) {
                $line = "$($all[$k + 1 + $j])".PadRight($W).Substring(0, $W)
                $sb = New-Object Text.StringBuilder; $last = -1
                foreach ($ch in $line.ToCharArray()) {
                    $col = $RampCol["$ch"]; if ($null -eq $col) { $col = 245 }
                    if ($col -ne $last) { [void]$sb.Append($Cc[$col]); $last = $col }
                    [void]$sb.Append($ch)
                }
                [void]$sb.Append($RST); $rows[$j] = $sb.ToString()
            }
            [void]$frames.Add(@{ Ms = [Math]::Max(30, $ms); Rows = $rows }); $k += 1 + $H
        }
        $total = 0; foreach ($fr in $frames) { $total += $fr.Ms }
        if ($frames.Count) { @{ W = $W; H = $H; Frames = $frames; Total = $total } } else { $null }
    } catch { $null }   # a broken file: the drawn-in-code eye instead
}
# Frame at time t (seconds); loop or hold the last one.
function Eye-Frame($eye, [double]$t, [bool]$loop) {
    $ms = $t * 1000
    if ($loop) { $ms = $ms % $eye.Total } elseif ($ms -ge $eye.Total) { return $eye.Frames[$eye.Frames.Count - 1].Rows }
    foreach ($fr in $eye.Frames) { if ($ms -lt $fr.Ms) { return $fr.Rows }; $ms -= $fr.Ms }
    $eye.Frames[$eye.Frames.Count - 1].Rows
}
$BigEye = Load-Eye 'eye-58x17.txt'
$SmallEye = Load-Eye 'eye-26x9.txt'
function Put-Lines([int]$x, [int]$y, $lines) {
    for ($k = 0; $k -lt $lines.Count; $k++) { [Console]::SetCursorPosition($x, $y + $k); [Console]::Write($lines[$k]) }
}
function Ease([double]$v) { if ($v -le 0) { 0.0 } elseif ($v -ge 1) { 1.0 } else { 1 - [Math]::Pow(1 - $v, 3) } }

$Title = @(
    '  ____  _          _               _          ',
    ' / ___|| | ___   _| |   _   _ _ __(_) ___ ___ ',
    ' \___ \| |/ / | | | |  | | | | ''__| |/ __/ __|',
    '  ___) |   <| |_| | |__| |_| | |  | | (__\__ \',
    ' |____/|_|\_\\__, |_____\__, |_|  |_|\___|___/',
    '             |___/      |___/                 '
)
$TitleCols = @(159, 123, 117, 81, 75, 39)

# Opening: the eye opens, looks around, blinks; any key skips.
function Intro {
    if ([Console]::WindowHeight -lt 26) { return }   # no room for it
    $W = 58; $H = 17; $x0 = [Math]::Max(0, [int](([Console]::WindowWidth - $W) / 2)); $y0 = 2
    [Console]::Clear()
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $len = if ($BigEye) { [Math]::Min(4500, $BigEye.Total + 400) } else { 2600 }
    while ($sw.ElapsedMilliseconds -lt $len) {
        if ([Console]::KeyAvailable) { [void][Console]::ReadKey($true); break }
        $t = $sw.ElapsedMilliseconds / 1000.0
        $open = Ease ($t / 0.7); $gx = 0.0; $gy = 0.0
        if ($t -gt 0.8) { $gx = -0.3 * (Ease (($t - 0.8) / 0.35)) }
        if ($t -gt 1.3) { $gx = -0.3 + 0.6 * (Ease (($t - 1.3) / 0.4)) }
        if ($t -gt 1.9) { $gx = 0.3 - 0.3 * (Ease (($t - 1.9) / 0.3)) }
        if ($t -gt 2.0 -and $t -lt 2.3) { $open = [Math]::Abs(($t - 2.15) / 0.15) }
        if ($BigEye) { Put-Lines $x0 $y0 (Eye-Frame $BigEye $t $false) } else { Put-Lines $x0 $y0 (Eye-Lines $W $H $open $gx $gy $t) }
        $n = [int][Math]::Min($Title.Count, [Math]::Max(0, ($t - 0.9) * 6))
        for ($k = 0; $k -lt $n; $k++) {
            [Console]::SetCursorPosition([Math]::Max(0, [int](([Console]::WindowWidth - 46) / 2)), $y0 + $H + 1 + $k)
            [Console]::Write((C $TitleCols[$k]) + $Title[$k] + $RST)
        }
    }
}

# ---------- menu ----------
$Items = @(
    @{ Key = 'install'; Text = 'Install / repair' },
    @{ Key = 'update'; Text = 'Update from GitHub' },
    @{ Key = 'autoupd'; Text = (Upd-Text) },
    @{ Key = 'uninstall'; Text = 'Uninstall' },
    @{ Key = 'folder'; Text = 'Add game folder...' },
    @{ Key = 'settings'; Text = 'Open settings file' },
    @{ Key = 'log'; Text = 'Open log' },
    @{ Key = 'quit'; Text = 'Quit' }
)
$sel = 0
$states = $null
$present = @()
$ci = -1
$msg = ''; $msgCol = 244
$EyeX = 2; $EyeY = 1; $EyeW = 26; $EyeH = 9
$GhRow = 0; $ItemRow = 0

function Refresh-State {
    $script:Clients = Load-Clients
    $script:states = @($script:Clients | ForEach-Object { Client-State $_ })
    $script:present = @(0..($script:Clients.Count - 1) | Where-Object { $script:states[$_].Present })
    if ($script:ci -ge $script:Clients.Count) { $script:ci = -1 }
    $keep = $script:ci -ge 0 -and ($script:states[$script:ci].Present -or $script:Clients[$script:ci].Custom)
    if (-not $keep) {
        # default: pre-release when it is there, like the mod; else an own folder (a gone one can still be forgotten)
        $script:ci = if ($script:present -contains 1) { 1 } elseif ($script:present.Count) { $script:present[0] }
            elseif ($script:Clients.Count -gt 2) { 2 } else { -1 }
    }
    $script:localVer = Local-Version
}
$EL = if ($vt) { "$E[K" } else { '' }   # clear the rest of the line
function Line([string]$s) { [Console]::Write($s + "$EL`n") }
function Gh-Text {
    if (-not $script:ghRes) { return @(('checking...'), 244) }
    if (-not $script:ghRes.Ok) { return @(('no connection / no release yet'), 240) }
    if (Newer $script:ghRes.Tag $script:localVer) { return @((('v{0} available - choose Update') -f $script:ghRes.Tag), 221) }
    @((('v{0} - you have the newest') -f $script:ghRes.Tag), 114)
}
# Games Left / Right can pick: the ones found, plus own folders (a missing one can still be forgotten).
function Pickable { [Collections.ArrayList]@(0..($Clients.Count - 1) | Where-Object { $states[$_].Present -or $Clients[$_].Custom }) }
function Short-Path([string]$d, [int]$max) { if ($d.Length -le $max) { $d } else { '...' + $d.Substring($d.Length - $max + 3) } }
function Draw-Menu {
    [Console]::Clear()
    $sep = (C 238) + ('-' * 74) + $RST
    $sub = (C 245) + "v$localVer  " + ('lyrics of the music you play, live in Hytale') + $RST
    $rows = New-Object string[] 10
    for ($k = 0; $k -lt 10; $k++) { $rows[$k] = '' }
    for ($k = 0; $k -lt $Title.Count; $k++) { $rows[$k + 2] = (C $TitleCols[$k]) + $Title[$k] + $RST }
    $rows[8] = ' ' + $sub
    # A low window (many own folders, a small terminal) has no room for the eye and the title.
    $script:Small = [Console]::WindowHeight -lt 27 + $Clients.Count
    if ($Small) { Line ('  SkyLyrics  ' + $sub) } else { foreach ($r in $rows) { Line ((' ' * 30) + $r) } }
    Line $sep
    for ($k = 0; $k -lt $Clients.Count; $k++) {
        $path = if ($Clients[$k].Custom) { (C 240) + '  ' + (Short-Path $Clients[$k].Dir 40) } else { '' }
        Line ('  ' + (C 250) + $Clients[$k].Name.PadRight(14) + (C $states[$k].Color) + $states[$k].Text + $path + $RST)
    }
    $script:GhRow = [Console]::CursorTop
    $g = Gh-Text
    Line ('  ' + (C 250) + 'GitHub'.PadRight(14) + (C $g[1]) + $g[0] + $RST)
    Line $sep
    if ($ci -ge 0) {
        $hint = if ($Clients[$ci].Custom) { '(Left / Right, Del forgets this folder)' } else { '(Left / Right)' }
        Line ('  ' + (C 250) + ('Game:').PadRight(14) + (C 117) + '< ' + $Clients[$ci].Name + ' >' + (C 240) + '   ' + $hint + $RST)
    } else {
        Line ('  ' + (C 203) + ('Hytale was not found here. Choose "Add game folder" and pick the folder with HytaleClient.exe.') + $RST)
    }
    Line ''
    $script:ItemRow = [Console]::CursorTop
    for ($k = 0; $k -lt $Items.Count; $k++) { Draw-Item $k }
    [Console]::SetCursorPosition(0, $ItemRow + $Items.Count)
    Line $sep
    Line ('  ' + (C 242) + ('Up / Down choose   Enter run   1-{0} shortcut   Q quit' -f $Items.Count) + $RST)
    Line ('  ' + (C $msgCol) + $msg + $RST)
    Draw-Eye 0
}
function Draw-Item([int]$k) {
    [Console]::SetCursorPosition(0, $ItemRow + $k)
    $label = " $($k + 1)  $($Items[$k].Text)".PadRight(36)
    if ($k -eq $sel) { Line ('  ' + (C 117) + '> ' + $HiLite + $label + $RST) }
    else { Line ('    ' + (C 252) + $label + $RST) }
}
$eyeClock = [Diagnostics.Stopwatch]::StartNew()
function Draw-Eye([double]$dummy) {
    if ($Small) { return }
    $t = $eyeClock.ElapsedMilliseconds / 1000.0
    $open = 1.0; $b = $t % 4.7
    if ($b -lt 0.24) { $open = [Math]::Abs(($b - 0.12) / 0.12) }   # blink every few seconds
    $gx = [Math]::Sin($t * 0.6) * 0.25; $gy = [Math]::Sin($t * 0.37) * 0.08
    if ($SmallEye) { Put-Lines $EyeX $EyeY (Eye-Frame $SmallEye $t $true) } else { Put-Lines $EyeX $EyeY (Eye-Lines $EyeW $EyeH $open $gx $gy $t) }
    [Console]::SetCursorPosition(0, $ItemRow + $Items.Count + 3)
}

function Wait-Key {
    Write-Host ''
    Write-Host ('  ' + ('Press any key to go back.')) -ForegroundColor DarkGray
    [void][Console]::ReadKey($true)
}
function Header([string]$s) {
    [Console]::Clear(); [Console]::CursorVisible = $true
    Write-Host ''
    Write-Host "  SkyLyrics  $s" -ForegroundColor Cyan
    Write-Host ('  ' + ('-' * 60)) -ForegroundColor DarkGray
}
function Need-Closed {
    if (Hytale-Running) { $script:msg = 'Close Hytale first, then try again.'; $script:msgCol = 215; return $false }
    $true
}
function Run-Install([string]$from, [switch]$Uninstall) {
    $c = $Clients[$ci]
    if ($c.Custom) { & (Join-Path $from 'install.ps1') -GameDir $c.Dir -Uninstall:$Uninstall }
    else { & (Join-Path $from 'install.ps1') -Client $c.Id -Uninstall:$Uninstall }
}
function Remember-Folder([string]$d) {
    New-Item -ItemType Directory -Force (Split-Path $FoldersFile) | Out-Null
    $old = if (Test-Path $FoldersFile) { @(Get-Content $FoldersFile) } else { @() }
    if ($old -notcontains $d) { Set-Content $FoldersFile (@($old) + $d) -Encoding utf8 }
}
function Forget-Folder([string]$d) {
    if (Test-Path $FoldersFile) { Set-Content $FoldersFile @(Get-Content $FoldersFile | Where-Object { $_.Trim() -ne $d }) -Encoding utf8 }
}

function Do-Action([string]$key) {
    $c = if ($ci -ge 0) { $Clients[$ci] } else { $null }
    switch ($key) {
        'install' {
            if (-not $present.Count -or -not (Need-Closed)) { return }
            $inGame = Game-Version $c
            if ($inGame -and (Newer $inGame (Local-Version))) { Do-Action 'update'; return }   # never put an older one back
            Header (('Installing into {0}') -f $c.Name)
            try {
                Run-Install $root
                $script:msg = ('Done: v{0} in {1}. Start Hytale, press Insert in game for the menu.') -f (Local-Version), $c.Name; $script:msgCol = 114
            } catch { $script:msg = ('Failed: ') + $_.Exception.Message; $script:msgCol = 203 }
            Wait-Key
        }
        'update' {
            if (-not $present.Count -or -not (Need-Closed)) { return }
            Header ('Update from GitHub')
            $sw = [Diagnostics.Stopwatch]::StartNew()
            while (-not $script:ghRes -and $sw.ElapsedMilliseconds -lt 9000) { Poll-GitHub; Start-Sleep -Milliseconds 100 }
            try {
                if (-not $script:ghRes -or -not $script:ghRes.Ok) { throw (('cannot reach GitHub ({0})') -f $(if ($script:ghRes) { $script:ghRes.Err } else { 'timeout' })) }
                $g = $script:ghRes
                if (-not (Newer $g.Tag (Local-Version))) {   # this folder is the newest: the game gets it, unless it has that or a newer one
                    if ((Client-State $c).Text -notlike 'installed*' -or (Newer (Local-Version) (Game-Version $c))) { Run-Install $root }
                    $script:msg = ('You have the newest version (v{0}) in {1}.') -f (Game-Version $c), $c.Name; $script:msgCol = 114
                    Write-Host ('  ' + $script:msg); Wait-Key; return
                }
                Write-Host ('  ' + (('Downloading v{0} ({1:N1} MB)...') -f $g.Tag, ($g.Size / 1MB)))
                $tmp = Join-Path ([IO.Path]::GetTempPath()) ("SkyLyrics-$($g.Tag)-" + [guid]::NewGuid().ToString('N').Substring(0, 6))
                New-Item -ItemType Directory $tmp | Out-Null
                $zip = Join-Path $tmp 'package.zip'
                [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
                Invoke-WebRequest $g.Url -OutFile $zip -UseBasicParsing -UserAgent 'SkyLyrics-Setup'
                if ($g.Digest -like 'sha256:*') {   # GitHub publishes the asset's SHA-256
                    if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $g.Digest.Substring(7)) { throw ('the download is damaged (checksum)') }
                }
                $pkg = Join-Path $tmp 'pkg'
                Expand-Archive $zip $pkg
                if (-not (Test-Path (Join-Path $pkg 'install.ps1')) -or -not (Test-Path (Join-Path $pkg 'build\version.dll'))) { throw ('the download is not a SkyLyrics package') }
                Get-ChildItem $pkg -Recurse -File | Unblock-File
                $from = $pkg
                if (-not (Test-Path -LiteralPath (Join-Path $root 'build.ps1'))) {   # a release folder: replace it with the new one
                    robocopy $pkg $root /E /XF version.txt /R:2 /W:1 /NFL /NDL /NJH /NJS /NP | Out-Null
                    if ($LASTEXITCODE -lt 8) { robocopy "$pkg\build" "$root\build" version.txt /R:2 /W:1 /NFL /NDL /NJH /NJS /NP | Out-Null }   # last: only now this folder is the new version
                    if ($LASTEXITCODE -lt 8) { $from = $root }   # else a file here is locked: install from the download
                }
                Run-Install $from
                $script:msg = ('Updated to v{0} in {1}.') -f $g.Tag, $c.Name; $script:msgCol = 114
            } catch { $script:msg = ('Update failed: ') + $_.Exception.Message; $script:msgCol = 203 }
            Write-Host ('  ' + $script:msg)
            Wait-Key
        }
        'autoupd' {
            if (-not (Need-Closed)) { return }   # the running game would write its own value back
            if (-not ('SkyLyrics.Ini' -as [type])) {
                Add-Type -Namespace SkyLyrics -Name Ini -MemberDefinition '[DllImport("kernel32.dll", CharSet = CharSet.Unicode)] public static extern bool WritePrivateProfileString(string s, string k, string v, string f);'
            }
            New-Item -ItemType Directory -Force (Split-Path $IniPath) | Out-Null
            $v = ((Get-AutoUpdate) + 1) % 3
            # The game sets this choice anew in a file older than version 3 (SETTINGS_VERSION in proxy.c).
            if (-not (Test-Path $IniPath) -or (Select-String -Path $IniPath -Pattern '^\s*Version\s*=\s*2\s*$' -Quiet)) {
                [void][SkyLyrics.Ini]::WritePrivateProfileString('SkyLyrics', 'Version', '3', $IniPath)
            }
            [void][SkyLyrics.Ini]::WritePrivateProfileString('SkyLyrics', 'AutoUpdate', "$v", $IniPath)
            ($Items | Where-Object { $_.Key -eq 'autoupd' }).Text = Upd-Text
            $script:msg = @('Off: SkyLyrics never asks GitHub by itself.',
                'Only tell me: the game shows a note when a new SkyLyrics is out.',
                'Install by itself: a new SkyLyrics is checked and installed, it runs from the next start.')[$v]
            $script:msgCol = 114
        }
        'uninstall' {
            if (-not $present.Count -or -not (Need-Closed)) { return }
            Header (('Uninstall from {0}') -f $c.Name)
            Write-Host ('  ' + ('Remove SkyLyrics from this game? [Y/N]'))
            $k = [Console]::ReadKey($true).Key
            if ($k -eq 'Y' -or $k -eq 'T') {
                try {
                    Run-Install $root -Uninstall
                    $script:msg = ('SkyLyrics removed from {0}.') -f $c.Name; $script:msgCol = 114
                } catch { $script:msg = ('Failed: ') + $_.Exception.Message; $script:msgCol = 203 }
                Wait-Key
            }
        }
        'settings' {
            $ini = Join-Path $env:LOCALAPPDATA 'SkyLyrics\settings.ini'
            if (Test-Path $ini) { Start-Process notepad.exe "`"$ini`""; $script:msg = 'Settings opened. Most of them are also in the game menu (Insert).'; $script:msgCol = 244 }
            else { $script:msg = 'No settings yet: they are made on the first start of the game.'; $script:msgCol = 215 }
        }
        'folder' {
            Header ('Add game folder')
            Write-Host '  Point to the folder with HytaleClient.exe, the game folder above it,'
            Write-Host '  or a whole Hytale folder (release and pre-release are both found).'
            Write-Host ''
            Write-Host '  Type or paste the path and press Enter. Just Enter opens a folder picker.' -ForegroundColor DarkGray
            $p = Read-Host '  Folder'
            if (-not $p.Trim()) {
                Add-Type -AssemblyName System.Windows.Forms
                $dlg = New-Object Windows.Forms.FolderBrowserDialog
                $dlg.Description = 'Pick the Hytale folder (the one with HytaleClient.exe, or above it)'
                if ($dlg.ShowDialog() -eq [Windows.Forms.DialogResult]::OK) { $p = $dlg.SelectedPath }
            }
            if (-not $p.Trim()) { $script:msg = ''; return }
            $found = @(Find-GameFolders $p)
            if (-not $found.Count) { $script:msg = ('No HytaleClient.exe in or under {0}.' -f $p.Trim().Trim('"')); $script:msgCol = 203; return }
            $known = @($Clients | ForEach-Object { $_.Dir })
            $new = @($found | Where-Object { $known -notcontains $_ })
            foreach ($d in $new) { Remember-Folder $d }
            $script:Clients = Load-Clients
            $script:ci = @(0..($script:Clients.Count - 1) | Where-Object { $script:Clients[$_].Dir -eq $found[0] })[0]
            $script:msg = if ($new.Count) { ('Added {0} game folder(s). Choose Install / repair.' -f $new.Count) } else { 'That game is already in the list: selected it.' }
            $script:msgCol = 114
        }
        'log' {
            if (-not $c) { return }
            $log = [IO.Path]::Combine($c.Dir, 'skylyrics.log')
            if (Test-Path -LiteralPath $log) { Start-Process notepad.exe "`"$log`""; $script:msg = ''; }
            else { $script:msg = 'No log yet: start the game with SkyLyrics installed.'; $script:msgCol = 215 }
        }
    }
}

# ---------- main ----------
$oldTitle = $Host.UI.RawUI.WindowTitle
$Host.UI.RawUI.WindowTitle = 'SkyLyrics'
try {
    try { if ([Console]::WindowHeight -lt 30) { [Console]::WindowHeight = 30 } } catch { }
    [Console]::CursorVisible = $false
    Refresh-State
    Intro
    Draw-Menu
    $shownGh = $false
    $nextEye = 0
    while ($true) {
        if ([Console]::KeyAvailable) {
            $k = [Console]::ReadKey($true)
            $run = $null
            switch ($k.Key) {
                'UpArrow' { $old = $sel; $sel = ($sel + $Items.Count - 1) % $Items.Count; Draw-Item $old; Draw-Item $sel }
                'DownArrow' { $old = $sel; $sel = ($sel + 1) % $Items.Count; Draw-Item $old; Draw-Item $sel }
                'LeftArrow' { $pick = Pickable; if ($pick.Count -gt 1) { $ci = $pick[($pick.IndexOf($ci) + $pick.Count - 1) % $pick.Count]; Draw-Menu } }
                'RightArrow' { $pick = Pickable; if ($pick.Count -gt 1) { $ci = $pick[($pick.IndexOf($ci) + 1) % $pick.Count]; Draw-Menu } }
                'Enter' { $run = $Items[$sel].Key }
                'Delete' {
                    if ($ci -ge 0 -and $Clients[$ci].Custom) {
                        $gone = $Clients[$ci]
                        if ((Client-State $gone).Text -like 'installed*') { $msg = 'Uninstall SkyLyrics from this folder first.'; $msgCol = 215 }
                        else { Forget-Folder $gone.Dir; $ci = -1; $msg = ('Forgot {0}.' -f $gone.Dir); $msgCol = 244 }
                        Refresh-State; Draw-Menu
                    }
                }
                'Escape' { $run = 'quit' }
                'Q' { $run = 'quit' }
                default { $d = [int]$k.KeyChar - 48; if ($d -ge 1 -and $d -le $Items.Count) { $sel = $d - 1; $run = $Items[$sel].Key } }
            }
            if ($run -eq 'quit') { break }
            if ($run) {
                $msg = ''
                Do-Action $run
                [Console]::CursorVisible = $false
                Refresh-State
                Draw-Menu
            }
            continue
        }
        Poll-GitHub
        if ($ghRes -and -not $shownGh) {
            $shownGh = $true; $g = Gh-Text
            [Console]::SetCursorPosition(0, $GhRow)
            Line ('  ' + (C 250) + 'GitHub'.PadRight(14) + (C $g[1]) + $g[0] + $RST)
        }
        if ($eyeClock.ElapsedMilliseconds -ge $nextEye) { Draw-Eye 0; $nextEye = $eyeClock.ElapsedMilliseconds + 110 }
        Start-Sleep -Milliseconds 40
    }
} finally {
    [Console]::CursorVisible = $true
    [Console]::Write($RST)
    [Console]::Clear()
    $Host.UI.RawUI.WindowTitle = $oldTitle
}
