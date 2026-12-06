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

$Clients = @(
    @{ Id = 'release'; Name = 'Release'; Dir = Join-Path $env:APPDATA 'Hytale\install\release\package\game\latest\Client' },
    @{ Id = 'prerelease'; Name = 'Pre-release'; Dir = Join-Path $env:APPDATA 'Hytale\install\pre-release\package\game\latest\Client' }
)

# ---------- state ----------
function Local-Version {
    $f = Join-Path $root 'build\version.txt'
    if (Test-Path $f) { @(Get-Content $f)[0].Trim() } else { '?' }
}
function Client-State($c) {
    $s = @{ Present = Test-Path (Join-Path $c.Dir 'HytaleClient.exe'); Text = ''; Color = 244 }
    if (-not $s.Present) { $s.Text = 'not found'; $s.Color = 240; return $s }
    $rec = Join-Path $c.Dir '.skylyrics-install.json'; $sdl = Join-Path $c.Dir 'SDL3.dll'
    if (-not (Test-Path $rec)) { $s.Text = 'not installed'; return $s }
    $r = Get-Content $rec -Raw | ConvertFrom-Json
    if ((Test-Path $sdl) -and (Get-FileHash $sdl -Algorithm SHA256).Hash -eq $r.InstalledHash) {
        $v = if ($r.Version) { "v$($r.Version)" } else { '' }
        $s.Text = ('installed') + " $v"; $s.Color = 114
    } else {
        $s.Text = 'removed by a game update - reinstall'; $s.Color = 215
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
    if (-not (Test-Path $IniPath)) { return 0 }
    $m = Select-String -Path $IniPath -Pattern '^\s*AutoUpdate\s*=\s*(\d+)' | Select-Object -First 1
    if ($m) { [Math]::Min(2, [int]$m.Matches[0].Groups[1].Value) } else { 0 }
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
    $W = 58; $H = 17; $x0 = [Math]::Max(0, [int](([Console]::WindowWidth - $W) / 2)); $y0 = 2
    [Console]::Clear()
    $sw = [Diagnostics.Stopwatch]::StartNew()
    while ($sw.ElapsedMilliseconds -lt 2600) {
        if ([Console]::KeyAvailable) { [void][Console]::ReadKey($true); break }
        $t = $sw.ElapsedMilliseconds / 1000.0
        $open = Ease ($t / 0.7); $gx = 0.0; $gy = 0.0
        if ($t -gt 0.8) { $gx = -0.3 * (Ease (($t - 0.8) / 0.35)) }
        if ($t -gt 1.3) { $gx = -0.3 + 0.6 * (Ease (($t - 1.3) / 0.4)) }
        if ($t -gt 1.9) { $gx = 0.3 - 0.3 * (Ease (($t - 1.9) / 0.3)) }
        if ($t -gt 2.0 -and $t -lt 2.3) { $open = [Math]::Abs(($t - 2.15) / 0.15) }
        Put-Lines $x0 $y0 (Eye-Lines $W $H $open $gx $gy $t)
        $n = [int][Math]::Min($Title.Count, [Math]::Max(0, ($t - 0.9) * 6))
        for ($k = 0; $k -lt $n; $k++) {
            [Console]::SetCursorPosition([Math]::Max(0, [int](([Console]::WindowWidth - 46) / 2)), $y0 + $H + 1 + $k)
            [Console]::Write((C $TitleCols[$k]) + $Title[$k] + $RST)
        }
    }
}

# ---------- menu ----------
$Items = @(
    @{ Key = 'install'; Text = 'Install / reinstall' },
    @{ Key = 'update'; Text = 'Update from GitHub' },
    @{ Key = 'autoupd'; Text = (Upd-Text) },
    @{ Key = 'uninstall'; Text = 'Uninstall' },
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
    $script:states = @($Clients | ForEach-Object { Client-State $_ })
    $script:present = @(0..($Clients.Count - 1) | Where-Object { $script:states[$_].Present })
    if ($script:present.Count -and $script:present -notcontains $script:ci) {
        # default: pre-release when it is there, like the mod
        $script:ci = if ($script:present -contains 1) { 1 } else { $script:present[0] }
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
function Draw-Menu {
    [Console]::Clear()
    $sep = (C 238) + ('-' * 74) + $RST
    $sub = (C 245) + "v$localVer  " + ('lyrics of the music you play, live in Hytale') + $RST
    $rows = New-Object string[] 10
    for ($k = 0; $k -lt 10; $k++) { $rows[$k] = '' }
    for ($k = 0; $k -lt $Title.Count; $k++) { $rows[$k + 2] = (C $TitleCols[$k]) + $Title[$k] + $RST }
    $rows[8] = ' ' + $sub
    foreach ($r in $rows) { Line ((' ' * 30) + $r) }
    Line $sep
    for ($k = 0; $k -lt $Clients.Count; $k++) {
        Line ('  ' + (C 250) + $Clients[$k].Name.PadRight(14) + (C $states[$k].Color) + $states[$k].Text + $RST)
    }
    $script:GhRow = [Console]::CursorTop
    $g = Gh-Text
    Line ('  ' + (C 250) + 'GitHub'.PadRight(14) + (C $g[1]) + $g[0] + $RST)
    Line $sep
    if ($present.Count) {
        Line ('  ' + (C 250) + ('Game:').PadRight(14) + (C 117) + '< ' + $Clients[$ci].Name + ' >' + (C 240) + '   ' + ('(Left / Right)') + $RST)
    } else {
        Line ('  ' + (C 203) + ('Hytale was not found on this PC.') + $RST)
    }
    Line ''
    $script:ItemRow = [Console]::CursorTop
    for ($k = 0; $k -lt $Items.Count; $k++) { Draw-Item $k }
    [Console]::SetCursorPosition(0, $ItemRow + $Items.Count)
    Line $sep
    Line ('  ' + (C 242) + ('Up / Down choose   Enter run   1-7 shortcut   Q quit') + $RST)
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
    $t = $eyeClock.ElapsedMilliseconds / 1000.0
    $open = 1.0; $b = $t % 4.7
    if ($b -lt 0.24) { $open = [Math]::Abs(($b - 0.12) / 0.12) }   # blink every few seconds
    $gx = [Math]::Sin($t * 0.6) * 0.25; $gy = [Math]::Sin($t * 0.37) * 0.08
    Put-Lines $EyeX $EyeY (Eye-Lines $EyeW $EyeH $open $gx $gy $t)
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
function Run-Install([string]$from) {
    $c = $Clients[$ci]
    & (Join-Path $from 'install.ps1') -Client $c.Id
}

function Do-Action([string]$key) {
    $c = $Clients[$ci]
    switch ($key) {
        'install' {
            if (-not $present.Count -or -not (Need-Closed)) { return }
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
                if (-not (Newer $g.Tag (Local-Version))) {
                    $script:msg = ('You already have the newest version (v{0}).') -f $g.Tag; $script:msgCol = 114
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
                if (-not (Test-Path (Join-Path $pkg 'install.ps1')) -or -not (Test-Path (Join-Path $pkg 'build\SDL3.dll'))) { throw ('the download is not a SkyLyrics package') }
                Get-ChildItem $pkg -Recurse -File | Unblock-File
                $from = $pkg
                if (-not (Test-Path (Join-Path $root 'build.ps1'))) {   # a release folder: replace it with the new one
                    robocopy $pkg $root /E /NFL /NDL /NJH /NJS /NP | Out-Null
                    if ($LASTEXITCODE -ge 8) { throw "robocopy $LASTEXITCODE" }
                    $from = $root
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
            Write-Host ('  ' + ('Remove SkyLyrics and restore the original game file? [Y/N]'))
            $k = [Console]::ReadKey($true).Key
            if ($k -eq 'Y' -or $k -eq 'T') {
                try {
                    & (Join-Path $root 'install.ps1') -Client $c.Id -Uninstall
                    $script:msg = ('SkyLyrics removed from {0}.') -f $c.Name; $script:msgCol = 114
                } catch { $script:msg = ('Failed: ') + $_.Exception.Message; $script:msgCol = 203 }
                Wait-Key
            }
        }
        'settings' {
            $ini = Join-Path $env:LOCALAPPDATA 'SkyLyrics\settings.ini'
            if (Test-Path $ini) { Start-Process notepad.exe $ini; $script:msg = 'Settings opened. Most of them are also in the game menu (Insert).'; $script:msgCol = 244 }
            else { $script:msg = 'No settings yet: they are made on the first start of the game.'; $script:msgCol = 215 }
        }
        'log' {
            $log = Join-Path $c.Dir 'skylyrics.log'
            if (Test-Path $log) { Start-Process notepad.exe $log; $script:msg = ''; }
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
                'LeftArrow' { if ($present.Count -gt 1) { $ci = $present[($present.IndexOf($ci) + $present.Count - 1) % $present.Count]; Draw-Menu } }
                'RightArrow' { if ($present.Count -gt 1) { $ci = $present[($present.IndexOf($ci) + 1) % $present.Count]; Draw-Menu } }
                'Enter' { $run = $Items[$sel].Key }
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
