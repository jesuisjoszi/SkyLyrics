# SkyLyrics helper: started hidden by version.dll, talks over stdout (UTF-8, one record per line).
#   T<tab>title<tab>artist    new track (empty title = nothing playing)
#   L<tab>ms<tab>text<tab>w   one lyric line; w = comma list of word start times (ms after the
#                             line start) when the lyrics have word timing, else empty
#   E<tab>count               end of the lyric block (0 = no lyrics found)
#   A<tab>path                cover art of the track as a 128x128 BMP (empty = none)
#   P<tab>positionMs<tab>0|1<tab>lengthMs  playback position, playing flag, song length (every 250 ms)
#   X<tab>message             error, logged by the DLL
#   U<tab>code<tab>version    update check: 1 = newer out, 2 = installed for the next start,
#                             3 = newer does not fit this game yet
# Now playing comes from the Windows media session (Spotify, browsers, most players),
# lyrics from own .lrc files first, then lrclib.net, NetEase and Kugou (title / artist / album / length only), cached in
# %LOCALAPPDATA%\SkyLyrics\lyrics. With -UpdateMode 1/2 (menu "Updates", off by default) it also
# reads SkyLyrics' own latest GitHub release once a game start (at most every 6 h).
param([int]$ParentPid = 0, [int]$UpdateMode = 0, [string]$Version = '')
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$w = New-Object IO.StreamWriter([Console]::OpenStandardOutput(), (New-Object Text.UTF8Encoding($false)))
function Emit([string]$s) { $w.WriteLine($s) }
function Clean([string]$s) { if ($null -eq $s) { return '' }; ($s -replace '[\t\r\n\u3000]', ' ').Trim() }   # \u3000 = the Japanese space
function Esc([string]$s) { [Uri]::EscapeDataString($s) }

try {
    Add-Type -AssemblyName System.Runtime.WindowsRuntime
    $asTask = [System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {
        $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and
        $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' } | Select-Object -First 1
    function Await($op, [type]$type) {
        $task = $asTask.MakeGenericMethod($type).Invoke($null, @($op))
        if (-not $task.Wait(5000)) { throw "Media session timed out" }
        $task.Result
    }
    $mgrType = [Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager, Windows.Media.Control, ContentType = WindowsRuntime]
    $propsType = [Windows.Media.Control.GlobalSystemMediaTransportControlsSessionMediaProperties, Windows.Media.Control, ContentType = WindowsRuntime]
    $streamType = [Windows.Storage.Streams.IRandomAccessStreamWithContentType, Windows.Storage.Streams, ContentType = WindowsRuntime]
    $mgr = Await ($mgrType::RequestAsync()) $mgrType
} catch {
    Emit "X`tmedia session unavailable: $(Clean $_.Exception.Message)"; $w.Flush(); exit 1
}

$cacheDir = Join-Path $env:LOCALAPPDATA 'SkyLyrics\lyrics'
New-Item -ItemType Directory -Force $cacheDir | Out-Null
$myDir = Join-Path $env:LOCALAPPDATA 'SkyLyrics\my-lyrics'   # the player's own .lrc files (menu button opens it)
New-Item -ItemType Directory -Force $myDir | Out-Null
$misses = @{}
$clientRoot = $PSScriptRoot
Add-Type -AssemblyName System.Drawing
$artDir = Join-Path $env:LOCALAPPDATA 'SkyLyrics\art'
New-Item -ItemType Directory -Force $artDir | Out-Null
$artFlip = 0
$asStream = [System.IO.WindowsRuntimeStreamExtensions].GetMethod('AsStreamForRead',
    [type[]]@([Windows.Storage.Streams.IInputStream, Windows.Storage.Streams, ContentType = WindowsRuntime]))

# Cover from the media session -> centre square, 128x128, 24-bit BMP (the DLL loads it with
# LoadImage). Two files in turn, so the DLL never reads one while it is rewritten.
function Save-Art($p) {
    if (-not $p -or -not $p.Thumbnail) { return $null }
    $ras = $null; $net = $null; $img = $null; $bmp = $null; $g = $null
    try {
        $ras = Await ($p.Thumbnail.OpenReadAsync()) $streamType
        $net = $asStream.Invoke($null, @($ras))   # direct call fails on the COM object in PS 5.1
        $img = [Drawing.Image]::FromStream($net)
        $side = [math]::Min($img.Width, $img.Height)
        $bmp = New-Object Drawing.Bitmap 128, 128, ([Drawing.Imaging.PixelFormat]::Format24bppRgb)
        $g = [Drawing.Graphics]::FromImage($bmp)
        $g.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
        $g.DrawImage($img, (New-Object Drawing.Rectangle 0, 0, 128, 128),
            [int](($img.Width - $side) / 2), [int](($img.Height - $side) / 2), $side, $side, [Drawing.GraphicsUnit]::Pixel)
        $script:artFlip = 1 - $script:artFlip
        $file = Join-Path $artDir "cover$($script:artFlip).bmp"
        $bmp.Save($file, [Drawing.Imaging.ImageFormat]::Bmp)
        return $file
    } catch { return $null }
    finally { foreach ($o in $g, $bmp, $img, $net) { if ($o) { $o.Dispose() } } }
}

function Get-Json([string]$url) {
    try {
        $r = Invoke-WebRequest $url -UseBasicParsing -TimeoutSec 6 -UserAgent "SkyLyrics/$Version"
        # Decode as UTF-8 ourselves: PowerShell 5.1 guesses Latin-1 when no charset is sent.
        # Through a variable: straight from the pipe it hands a JSON list on as one single item.
        $json = [Text.Encoding]::UTF8.GetString($r.RawContentStream.ToArray()) | ConvertFrom-Json
        $json
    } catch {   # 400 / 404 is an answer ("no such song"); anything else: the site did not answer
        $e = $_; $code = 0
        try { $code = [int]$e.Exception.Response.StatusCode } catch { }
        if ($code -notin 400, 404) { $script:noAnswer = $true }
        throw $e
    }
}

# Name clean-up shared by all sources: "(feat. X)", "[Live]", "(Official Video)", "| Official", "#tiktok",
# " - Official Video", " - Remastered 2011", "Artist - Topic", "ArtistVEVO", and only the first of several artists.
function Core-Title([string]$t) {
    $t = $t -replace '\s*[\(\[][^\)\]]*[\)\]]', '' -replace '\s*[|\u2022].*$', '' -replace '\s+#[^\s\d]\S*', ''
    $t = $t -replace '(?i)\s+[-\u2013\u2014]\s+.*\b(remaster(ed)?|version|edit|mix|live|mono|stereo)\b.*$', ''
    $t = $t -replace '(?i)\s+[-\u2013\u2014]\s+(official|lyrics?|music)(\s+(music|lyrics?|hd|4k))?\s+(video|audio|clip|visualizer)(\s+(hd|hq|4k))?\s*$', ''
    $t = $t -replace '(?i)\s+(feat\.?|ft\.?|featuring)\s+.*$', ''
    $t.Trim()
}
# Players join artists in their own language: "A i B", "A and B". -whole keeps those: "Iron and Wine" is one band.
function Main-Artist([string]$a, [switch]$whole) {
    $a = $a -replace '(?i)\s*-\s*topic$', '' -replace '(?i)vevo$', ''
    $a = ($a -split '(?i)\s*(?:,|;|&|/|\bfeat\.?\s|\bft\.?\s|\bfeaturing\s)\s*')[0].Trim()
    if ($whole) { $a } else { ($a -split '(?i)\s(?:i|x|and|und|et|y)\s')[0].Trim() }
}
# Letters and digits only, without accents (joined again at the end: Korean falls apart otherwise).
function Norm([string]$s) { ($s.ToLowerInvariant().Replace([string][char]0x142, 'l').Normalize('FormD') -replace '[^\p{L}\p{N}]', '').Normalize('FormC') }
# $from = "artist title" as played: uploads name the artist in the title. A name in another script proves nothing.
function Same-Artist([string]$hit, [string]$from) {
    if ($hit -notmatch '[A-Za-z]{2}' -or $from -notmatch '[A-Za-z]{2}') { return $true }
    $n = Norm $from
    $n.Contains((Norm $hit)) -or @($hit -split '[^\p{L}\p{N}]+' | Where-Object {
            $_.Length -ge 3 -and $_ -notin 'the', 'and', 'die', 'der', 'los', 'las', 'lil' -and $n.Contains((Norm $_)) }).Count -gt 0
}
# Same song: the core titles match (or one holds the other) and, when both are known, the lengths are
# within 4 s ($hitDurS = 0: unknown). By another artist only the very same title within 2 s counts (a re-upload).
function Same-Song([string]$hitTitle, [double]$hitDurS, [string]$core, [int]$durS, [string]$hitArtist, [string]$from) {
    $a = Norm (Core-Title $hitTitle); $b = Norm $core
    if (-not $a -or -not $b) { return $false }
    $known = $durS -gt 0 -and $hitDurS -gt 0; $off = [math]::Abs($hitDurS - $durS)
    if (-not (Same-Artist $hitArtist $from)) { return ($a -eq $b -and $known -and $off -le 2) }
    if (-not ($a -eq $b -or ($a.Length -ge 4 -and $b.Contains($a)) -or ($b.Length -ge 4 -and $a.Contains($b)))) { return $false }
    -not ($known -and $off -gt 4)
}
# NetEase / Kugou put credits on the first timestamps ("composer : X", "Lyrics by: X", "Song - Artist").
# After the first sung line nothing is a credit any more: "she said: ..." stays.
function Strip-Credits([string]$lrc, [string]$core) {
    $sung = $false
    $keep = foreach ($line in $lrc -split "`r?`n") {
        $m = [regex]::Match($line, '^\[(\d+):(\d+(?:\.\d+)?)\](.*)$')
        if (-not $sung -and $m.Success -and ([int]$m.Groups[1].Value * 60 + [double]::Parse($m.Groups[2].Value, [Globalization.CultureInfo]::InvariantCulture)) -lt 40) {
            $txt = ($m.Groups[3].Value -replace '\[[\d:.]+\]', '').Trim()   # a chorus has all its times on one line
            if ($txt -match '^[^:\uFF1A]{1,30}\s*[:\uFF1A]' -or ($txt -match '\s-\s' -and (Norm $txt).Contains((Norm $core)))) { continue }
            if ($txt -and $txt -notmatch '\s-\s' -and (Norm $txt) -ne (Norm $core)) { $sung = $true }
        }
        $line
    }
    $keep -join "`n"
}
function Timed-Lines([string]$lrc) { ([regex]::Matches($lrc, '(?m)^\[\d+:\d+(?:\.\d+)?\]\s*\S')).Count }

function From-Lrclib([string]$title, [string]$artist, [string]$album, [int]$durS, [string]$core, [string]$main, [string]$from) {
    $urls = @("https://lrclib.net/api/get?track_name=$(Esc $core)&artist_name=$(Esc $main)&duration=$durS")
    if ($title) { $urls = @("https://lrclib.net/api/get?track_name=$(Esc $title)&artist_name=$(Esc $artist)&album_name=$(Esc $album)&duration=$durS") + $urls }
    foreach ($url in $urls) {
        try { $hit = Get-Json $url; if ($hit.syncedLyrics) { return [string]$hit.syncedLyrics } } catch { }
    }
    $list = @()
    try { $list = @(Get-Json "https://lrclib.net/api/search?q=$(Esc "$main $core")") } catch { }
    $ok = @($list | Where-Object { Same-Song $_.trackName ([double]$_.duration) $core $durS $_.artistName $from })
    $hit = $ok | Where-Object { $_.syncedLyrics } | Sort-Object { [math]::Abs([double]$_.duration - $durS) } | Select-Object -First 1
    if ($hit) { return [string]$hit.syncedLyrics }
    $hit = $ok | Where-Object { $_.plainLyrics } | Select-Object -First 1
    if ($hit) { return "#plain`n" + [string]$hit.plainLyrics }
    $null
}

function From-Netease([int]$durS, [string]$core, [string]$main, [string]$from) {
    $res = Get-Json "https://music.163.com/api/search/get?s=$(Esc "$main $core")&type=1&limit=10"
    foreach ($song in @($res.result.songs | Where-Object {
                Same-Song $_.name ([double]$_.duration / 1000) $core $durS (@($_.artists | ForEach-Object { $_.name }) -join ' ') $from } | Select-Object -First 2)) {
        $l = Get-Json "https://music.163.com/api/song/lyric?id=$($song.id)&lv=1"
        $lrc = Strip-Credits ([string]$l.lrc.lyric) $core
        if ((Timed-Lines $lrc) -ge 5) { return $lrc }
    }
    $null
}

function From-Kugou([int]$durS, [string]$core, [string]$main, [string]$from) {
    $d = if ($durS -gt 0) { "&duration=$($durS * 1000)" } else { '' }
    $res = Get-Json "https://lyrics.kugou.com/search?ver=1&man=yes&client=pc&keyword=$(Esc "$main - $core")$d"
    foreach ($c in @($res.candidates | Where-Object { Same-Song $_.song ([double]$_.duration / 1000) $core $durS $_.singer $from } | Select-Object -First 2)) {
        $dl = Get-Json "https://lyrics.kugou.com/download?ver=1&client=pc&id=$($c.id)&accesskey=$($c.accesskey)&fmt=lrc&charset=utf8"
        if (-not $dl.content) { continue }
        $lrc = Strip-Credits ([Text.Encoding]::UTF8.GetString([Convert]::FromBase64String([string]$dl.content))) $core
        if ((Timed-Lines $lrc) -ge 5) { return $lrc }
    }
    $null
}

# Own files first: "Artist - Title.lrc" (or just "Title.lrc"), names compared without punctuation.
# A file without timestamps is plain text, spread over the song.
function From-MyFolder([string]$title, [string]$artist) {
    $files = @(Get-ChildItem $myDir -Filter *.lrc -File -ErrorAction SilentlyContinue)
    if (-not $files.Count) { return $null }
    $core = Core-Title $title
    $want = @((Norm "$artist - $title"), (Norm "$(Main-Artist $artist -whole) - $core"), (Norm "$(Main-Artist $artist) - $core"), (Norm $title), (Norm $core)) | Where-Object { $_ }
    foreach ($n in $want) {
        $f = $files | Where-Object { (Norm $_.BaseName) -eq $n } | Select-Object -First 1
        if ($f) {
            try { $text = [IO.File]::ReadAllText($f.FullName, (New-Object Text.UTF8Encoding($false, $true))) }   # throws when it is not UTF-8
            catch { $text = [IO.File]::ReadAllText($f.FullName, [Text.Encoding]::Default) }   # the PC's old code page
            if ((Timed-Lines $text) -eq 0) { return "#plain`n" + $text }
            return $text
        }
    }
    $null
}

# Synced lyrics from lrclib.net, then NetEase, then Kugou; plain lrclib text only when nobody has timing.
# Only title / artist / album / length are sent. Cached on disk, misses remembered for this session
# (not when a site did not answer: then the song is looked up again the next time it plays).
function Get-Lyrics([string]$title, [string]$artist, [string]$album, [int]$durS) {
    $name = $title   # "Artist | Song" without the artist, but not "Artist | Official Video"
    if ($title -match '^(.+?)\s*[|\u2022](?!\s*(?:official|lyrics?|music)\b)\s*(.+)$' -and (Norm $Matches[1]) -eq (Norm (Main-Artist $artist -whole))) { $name = $Matches[2] }
    try { $mine = From-MyFolder $name $artist; if ($mine) { return $mine } } catch { }
    $id = -join ($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes("$artist|$title|$album")) | ForEach-Object { $_.ToString('x2') })
    $file = Join-Path $cacheDir "$id.lrc"
    if (Test-Path $file) { return [IO.File]::ReadAllText($file) }
    if ($misses.ContainsKey($id)) { return $null }
    $core = Core-Title $name; $main = Main-Artist $artist; $alt = $null
    # Browser videos: "Artist - Song (Official Video)" by the artist's own channel, "Song - Artist", or
    # "Artist - Song" by some other channel: that one is a second try, the title may really hold a dash.
    $bare = $name -replace '\s*[\(\[][^\)\]]*[\)\]]', '' -replace '\s*[|\u2022].*$', ''
    if ($bare -match '^(.+?)\s+[-\u2013\u2014]\s+(.+)$') {
        $left = $Matches[1]; $right = $Matches[2]   # taken now: the next -match writes over $Matches
        $l = Norm $left; $m = Norm $main
        if (-not $m -or $l.Contains($m) -or $m.Contains($l) -or $artist -match '(?i)vevo$|topic$') { $main = Main-Artist $left; $core = Core-Title $right }
        elseif ((Norm $right).StartsWith($m)) { $core = Core-Title $left }
        elseif ($right -notmatch '(?i)^(\d{4}\s+)?(remaster(ed)?|remix|live|acoustic|mono|stereo|(radio|single|album|extended)\s+(edit|version|mix))(\s+(version|\d{4}))?$|^live\s+(at|from)\b') {
            $alt = @((Main-Artist $left), (Core-Title $right))   # "Song - Radio Edit" names no other song
        }
    } elseif (-not $artist) { return $null }   # "YouTube Music", "(7) Instagram": a page, not a song
    if (-not $core) { $core = $title }
    $script:noAnswer = $false
    $from = "$artist $title"
    $text = $null; $plain = $null
    foreach ($try in 1, 2) {
        if ($try -eq 2) { if (-not $alt -or -not $alt[0] -or -not $alt[1]) { break }; $main = $alt[0]; $core = $alt[1] }
        try { $text = From-Lrclib $(if ($try -eq 1) { $title }) $artist $album $durS $core $main $from } catch { }
        if ($text -and $text.StartsWith('#plain')) { if (-not $plain) { $plain = $text }; $text = $null }
        if (-not $text) { try { $text = From-Netease $durS $core $main $from } catch { } }
        if (-not $text) { try { $text = From-Kugou $durS $core $main $from } catch { } }
        if ($text) { break }
    }
    if (-not $text -and -not $plain) {
        if ($script:noAnswer) { throw 'nothing found, but a lyric site did not answer' }
        $misses[$id] = 1; return $null
    }
    if (-not $text) { $text = $plain; if ($script:noAnswer) { return $text } }   # timed lyrics may turn up next time
    [IO.File]::WriteAllText($file, $text, (New-Object Text.UTF8Encoding($false)))
    $text
}

function ToMs([string]$min, [string]$sec) {
    [int64](([int]$min * 60 + [double]::Parse($sec, [Globalization.CultureInfo]::InvariantCulture)) * 1000)
}

function Send-Lyrics([string]$text, [double]$durMs) {
    $rows = @{}   # by time; of several lines at one time (song and translation) the first with text
    if ($text -and $text.StartsWith('#plain')) {
        # No timing: spread the lines over the song (5% .. 95%).
        $plain = @($text.Substring(6) -split "`n" | ForEach-Object { Clean $_ } | Where-Object { $_ })
        if ($durMs -le 0) { $durMs = 4000 * $plain.Count }   # length unknown
        $span = [math]::Max($durMs, 60000) * 0.9
        for ($i = 0; $i -lt $plain.Count; $i++) {
            $rows[[int64]($durMs * 0.05 + $span * $i / $plain.Count)] = [pscustomobject]@{ text = $plain[$i]; words = '' }
        }
    } elseif ($text) {
        $shift = if ($text -match '(?im)^\[offset:\s*([+-]?\d{1,7})\s*\]') { [int]$Matches[1] } else { 0 }   # + = earlier
        foreach ($line in $text -split "`n") {
            $tags = [regex]::Matches($line, '\[(\d+):(\d+(?:\.\d+)?)\]')
            if ($tags.Count -eq 0) { continue }
            $raw = $line.Substring($tags[$tags.Count - 1].Index + $tags[$tags.Count - 1].Length)
            $body = Clean ($raw -replace '<\d+:\d+(\.\d+)?>', '')
            $lineMs = ToMs $tags[0].Groups[1].Value $tags[0].Groups[2].Value
            # Enhanced LRC: "<mm:ss.xx>word <mm:ss.xx>word" gives the time of each word.
            $wordMs = New-Object Collections.Generic.List[int64]
            $prevSpace = $true
            foreach ($seg in [regex]::Matches($raw, '<(\d+):(\d+(?:\.\d+)?)>([^<]*)')) {
                $segText = $seg.Groups[3].Value
                if ($prevSpace -and $segText.Trim()) { $wordMs.Add((ToMs $seg.Groups[1].Value $seg.Groups[2].Value)) }
                if ($segText.Trim()) { $prevSpace = $segText -match '\s$' } elseif ($segText) { $prevSpace = $true }
            }
            $words = @($body -split '\s+' | Where-Object { $_ })
            $times = if ($wordMs.Count -gt 0 -and $wordMs.Count -eq $words.Count) { $wordMs } else { $null }
            $rel = if ($times) { ($times | ForEach-Object { [math]::Max(0, $_ - $lineMs) }) -join ',' } else { '' }
            foreach ($t in $tags) {
                $ms = [int64][math]::Max(0, (ToMs $t.Groups[1].Value $t.Groups[2].Value) - $shift)
                if (-not $rows[$ms] -or -not $rows[$ms].text) { $rows[$ms] = [pscustomobject]@{ text = $body; words = $rel } }
            }
        }
    }
    foreach ($ms in ($rows.Keys | Sort-Object)) { Emit "L`t$ms`t$($rows[$ms].text)`t$($rows[$ms].words)" }
    Emit "E`t$($rows.Count)"
}

# ---------------------------------------------------------------- update check (on unless turned off)
function Get-Sha([string]$path) { (Get-FileHash $path -Algorithm SHA256).Hash }
# Moves a file into the update folder under a unique name (nothing is ever deleted).
function Put-Aside([string]$path, [string]$dir) {
    if (Test-Path $path) { Move-Item $path (Join-Path $dir ("{0}.{1}" -f (Split-Path $path -Leaf), [DateTime]::Now.Ticks)) }
}

function Check-Update {
    $dir = Join-Path $env:LOCALAPPDATA 'SkyLyrics\update'
    New-Item -ItemType Directory -Force $dir | Out-Null
    $stamp = Join-Path $dir 'last-check.txt'
    if ((Test-Path $stamp) -and ([DateTime]::Now - (Get-Item $stamp).LastWriteTime).TotalHours -lt 6) { return }
    $have = $null; $new = $null
    if (-not [version]::TryParse($Version, [ref]$have)) { return }
    $rel = Get-Json 'https://api.github.com/repos/jesuisjoszi/SkyLyrics/releases/latest'
    [IO.File]::WriteAllText($stamp, [DateTime]::Now.ToString('s'))   # only now: no answer = asked again at the next start
    $tag = ([string]$rel.tag_name).TrimStart('v')
    if (-not [version]::TryParse($tag, [ref]$new) -or $new -le $have) { return }
    $client = $clientRoot
    $receiptPath = Join-Path $client '.skylyrics-install.json'
    $receipt = if (Test-Path $receiptPath) { Get-Content $receiptPath -Raw | ConvertFrom-Json } else { $null }
    if ($receipt -and $receipt.Version -eq $tag) { return }   # already installed, waits for the next start
    if ($UpdateMode -lt 2) { Emit "U`t1`t$tag"; return }

    # Install by itself: checked zip -> swap version.dll by renames (a loaded DLL can be renamed, not
    # overwritten). The running game keeps the old one until it closes. No game file is touched.
    $shim = Join-Path $client 'version.dll'
    if (-not $receipt -or $receipt.Layout -ne 'version' -or -not (Test-Path $shim)) {
        Emit "U`t1`t$tag"; return   # not our usual install: leave it to SkyLyrics.cmd
    }
    $asset = @($rel.assets | Where-Object { $_.name -like '*.zip' })[0]
    if (-not $asset -or ([string]$asset.digest) -notlike 'sha256:*') { Emit "U`t1`t$tag"; return }
    try { Install-Update $rel $tag $asset $client $receiptPath $shim $dir }
    catch { Emit "U`t1`t$tag"; Emit "X`tupdate: $(Clean $_.Exception.Message)" }   # the player still hears about it
}

function Install-Update($rel, [string]$tag, $asset, [string]$client, [string]$receiptPath, [string]$shim, [string]$dir) {
    $work = Join-Path $dir $tag
    New-Item -ItemType Directory -Force $work | Out-Null
    $zip = Join-Path $work 'package.zip'; $pkg = Join-Path $work 'pkg'
    Put-Aside $zip $work; Put-Aside $pkg $work
    Invoke-WebRequest $asset.browser_download_url -OutFile $zip -UseBasicParsing -TimeoutSec 60 -UserAgent "SkyLyrics/$Version"
    if ((Get-Sha $zip) -ne ([string]$asset.digest).Substring(7).ToUpperInvariant()) { throw 'update download is damaged (checksum)' }
    # not Expand-Archive: in a worker its module does not load on a Windows that is not in US English
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($zip, $pkg)
    $newShim = Join-Path $pkg 'build\version.dll'; $newHelper = Join-Path $pkg 'build\skylyrics-helper.ps1'
    if (-not (Test-Path $newShim) -or -not (Test-Path $newHelper) -or -not (Test-Path (Join-Path $pkg 'install.ps1'))) { throw 'update is not a SkyLyrics package' }
    $staged = Join-Path $client 'version.skylyrics-new.dll'; $old = Join-Path $client 'version.skylyrics-old.dll'
    Put-Aside $staged $dir; Put-Aside $old $dir   # an older leftover is no longer loaded
    Copy-Item $newShim $staged
    Unblock-File $staged
    if ((Get-Sha $staged) -ne (Get-Sha $newShim)) { Put-Aside $staged $dir; throw 'update copy failed' }
    Rename-Item $shim 'version.skylyrics-old.dll'
    try { Rename-Item $staged 'version.dll' } catch { Rename-Item $old 'version.dll'; throw }
    $helperPath = Join-Path $client 'skylyrics-helper.ps1'   # PowerShell has read this script already
    Copy-Item $helperPath (Join-Path $work ("skylyrics-helper.old.{0}.ps1" -f [DateTime]::Now.Ticks))
    Copy-Item $newHelper $helperPath -Force
    Unblock-File $helperPath
    Copy-Item $receiptPath (Join-Path $work ("skylyrics-install.old.{0}.json" -f [DateTime]::Now.Ticks))
    [ordered]@{
        Owner = 'SkyLyrics'
        Version = $tag
        Layout = 'version'
        InstalledHash = Get-Sha $shim
        Date = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
    } | ConvertTo-Json | Set-Content $receiptPath -Encoding utf8
    Emit "U`t2`t$tag"
}

function IsPlaying($x) { "$($x.GetPlaybackInfo().PlaybackStatus)" -eq 'Playing' }

# Asking the kept process object costs nothing; Get-Process takes 20 ms every time.
function Game-Gone {
    if (-not $game) { return $true }
    try { $game.HasExited } catch { -not (Get-Process -Id $ParentPid -ErrorAction SilentlyContinue) }
}

# A problem for the log: once, not again and again (the log holds 300 lines).
function Say([string]$text) { if ($text -ne $script:said) { $script:said = $text; Emit "X`t$text" } }

# Show lyrics = Off: nothing is asked. The game saves a change of the setting within a second.
function Lyrics-On {
    try {
        $t = [IO.File]::GetLastWriteTimeUtc($settings)
        if ($t -ne $script:settingsAt) {
            $script:lyricsOn = [IO.File]::ReadAllText($settings) -notmatch '(?im)^\s*Mode\s*=\s*off\s*$'
            $script:settingsAt = $t
        }
    } catch { }   # no file yet, or the game is writing it: as before
    $script:lyricsOn
}

# Windows' "current" session jumps to any browser video; prefer a playing music player, then
# the app we already follow while it plays, then any playing session, then Windows' choice.
function Pick-Session($prev) {
    $all = @($mgr.GetSessions())
    $playing = @($all | Where-Object { IsPlaying $_ })
    $pick = $playing | Where-Object { $_.SourceAppUserModelId -match 'Spotify|Music|Tidal|Deezer|foobar|AIMP|VLC|MusicBee|Winamp' } | Select-Object -First 1
    if (-not $pick -and $prev) { $pick = $playing | Where-Object { $_.SourceAppUserModelId -eq $prev.SourceAppUserModelId } | Select-Object -First 1 }
    if (-not $pick) { $pick = $playing | Select-Object -First 1 }
    if (-not $pick -and $prev -and ($all | Where-Object { $_.SourceAppUserModelId -eq $prev.SourceAppUserModelId })) { $pick = $prev }   # paused: stay
    if (-not $pick) { $pick = $mgr.GetCurrentSession() }
    $pick
}

# Workers return data only. The playback loop owns stdout and discards stale results.
function New-Worker([string]$command, [object[]]$arguments) {
    $ps = [PowerShell]::Create()
    $code = 'param($cacheDir,$myDir,$misses,$clientRoot,$Version,$UpdateMode,$command,$arguments)
        $ErrorActionPreference = "Stop"
        $ProgressPreference = "SilentlyContinue"
        $sha = [Security.Cryptography.SHA1]::Create()
        function Emit([string]$s) { $s }
    '
    foreach ($name in 'Clean','Esc','Get-Json','Core-Title','Main-Artist','Norm','Same-Artist','Same-Song','Strip-Credits',
        'Timed-Lines','From-Lrclib','From-Netease','From-Kugou','From-MyFolder','Get-Lyrics','Get-Sha','Put-Aside','Check-Update','Install-Update') {
        $body = (Get-Item "Function:$name").Definition
        $code += "function $name {`n$body`n}`n"
    }
    # Keep metadata out of executable script text.
    [void]$ps.AddScript($code + 'try { & $command @arguments } finally { $sha.Dispose() }')
    foreach ($value in @($cacheDir,$myDir,$misses,$clientRoot,$Version,$UpdateMode,$command)) { [void]$ps.AddArgument($value) }
    [void]$ps.AddArgument($arguments)
    [pscustomobject]@{ Engine = $ps; Handle = $ps.BeginInvoke() }
}

function Read-Worker($job) {
    try { $job.Engine.EndInvoke($job.Handle) }
    finally { $job.Engine.Dispose() }
}

$lyricJob = $null
$updateJob = $null
$pending = $null
$generation = 0
$key = $null
$artTries = 0
$tick = 0
$s = $null
$said = ''
$settings = Join-Path $env:LOCALAPPDATA 'SkyLyrics\settings.ini'
$settingsAt = $null
$lyricsOn = $true
$game = if ($ParentPid) { Get-Process -Id $ParentPid -ErrorAction SilentlyContinue }
while ($true) {
    try {
        if ($ParentPid -and ($tick % 8 -eq 0) -and (Game-Gone)) { break }
        if ($UpdateMode -gt 0 -and $tick -eq 240) {   # ~1 min after start, once
            try { $updateJob = New-Worker Check-Update @() } catch { Emit "X`tupdate check: $(Clean $_.Exception.GetBaseException().Message)" }
            $w.Flush()
        }
        if ($updateJob -and $updateJob.Handle.IsCompleted) {
            try { Read-Worker $updateJob | ForEach-Object { Emit $_ } }
            catch { Emit "X`tupdate check: $(Clean $_.Exception.GetBaseException().Message)" }
            finally { $updateJob = $null }
        }
        if ($tick % 4 -eq 0 -or -not $s) { $s = Pick-Session $s }
        if (-not $s) {
            if ($key -ne '') { $generation++; $pending = $null; $key = ''; Emit "T`t`t"; Emit "E`t0" }
            Emit "P`t0`t0"; $w.Flush(); Start-Sleep -Milliseconds 1000; $tick++; continue
        }
        $tl = $s.GetTimelineProperties()
        if ($tick % 4 -eq 0) {
            $p = Await ($s.TryGetMediaPropertiesAsync()) $propsType
            $k = "$($p.Artist)|$($p.Title)|$($p.AlbumTitle)"
            if ($p -and $k -ne $key) {
                $key = $k
                Emit "T`t$(Clean $p.Title)`t$(Clean $p.Artist)"; $w.Flush()
                $artTries = 6   # players often publish the cover a moment after the title
                $generation++
                $pending = @((Clean $p.Title), (Clean $p.Artist), (Clean $p.AlbumTitle))
                $pendingFrom = $tick + 2   # and the new song's length
                $tries = 0
            }
        }
        if ($lyricJob -and $lyricJob.Handle.IsCompleted) {
            try {
                $result = Read-Worker $lyricJob
                if ($jobGeneration -eq $generation) { Send-Lyrics $result $jobDuration }
            } catch {
                if ($jobGeneration -eq $generation) {
                    Say "lyrics: $(Clean $_.Exception.GetBaseException().Message)"
                    if (-not $tries) { Emit "E`t0" }
                    if (++$tries -lt 3) { $pending = $asked; $pendingFrom = $tick + 80 }   # no answer: again in 20 s
                }
            } finally { $lyricJob = $null }
        }
        if ($pending -and $lyricJob) {
            if (-not $stopping) { $stopping = $lyricJob.Engine.BeginStop($null, $null) }
        } elseif ($pending -and -not $pending[0]) {
            Emit "E`t0"
            $pending = $null
        } elseif ($pending -and $tick -ge $pendingFrom -and (Lyrics-On)) {
            $stopping = $null
            $jobGeneration = $generation
            $jobDuration = $tl.EndTime.TotalMilliseconds
            $lyricJob = New-Worker Get-Lyrics ($pending + [int]($jobDuration / 1000))
            $asked = $pending
            $pending = $null
        }
        if ($artTries -gt 0 -and $tick % 4 -eq 0) {
            $artTries--
            $art = Save-Art (Await ($s.TryGetMediaPropertiesAsync()) $propsType)
            if ($art) { Emit "A`t$art"; $artTries = 0 }
        }
        $info = $s.GetPlaybackInfo()
        $playing = "$($info.PlaybackStatus)" -eq 'Playing'
        $rate = if ($info.PlaybackRate) { $info.PlaybackRate } else { 1 }   # a video at 1.25x; browsers report once a minute
        $pos = $tl.Position.TotalMilliseconds
        if ($playing) { $pos += ([DateTimeOffset]::Now - $tl.LastUpdatedTime).TotalMilliseconds * $rate }
        $end = $tl.EndTime.TotalMilliseconds
        if ($end -gt 0 -and $pos -gt $end) { $pos = $end }
        if ($pos -lt 0) { $pos = 0 }
        Emit "P`t$([int64]$pos)`t$([int]$playing)`t$([int64][math]::Max($end, 0))"
        $w.Flush()
    } catch {
        $s = $null   # the player may have closed: pick again
        Say (Clean $_.Exception.Message); $w.Flush()
        try { $mgr = Await ($mgrType::RequestAsync()) $mgrType } catch { }   # the Windows media service may have started anew
        Start-Sleep -Milliseconds 2000
    }
    Start-Sleep -Milliseconds 250
    $tick++
}
