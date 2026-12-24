$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot
$errors=$null
$ast=[Management.Automation.Language.Parser]::ParseFile("$root/src/helper.ps1",[ref]$null,[ref]$errors)
if($errors){throw $errors}
$ast.FindAll({param($n) $n -is [Management.Automation.Language.FunctionDefinitionAst]},$true) | ForEach-Object { . ([scriptblock]::Create($_.Extent.Text)) }
$cacheDir=$myDir="$PWD"
$clientRoot=$PSScriptRoot
$misses=@{}
$Version='0.2.0'
$UpdateMode=0
[IO.File]::WriteAllText("$myDir/artist - test.lrc","[00:01.00]hello")
$j=New-Worker Get-Lyrics @('test','artist','',123)
$result=Read-Worker $j
if($result -ne '[00:01.00]hello'){throw "lyrics failed: $result"}
# An update by itself, all of it in a worker: there the modules of PowerShell do not load on every Windows.
$local=$env:LOCALAPPDATA; $json=${function:Get-Json}
$env:LOCALAPPDATA="$PWD"; $clientRoot="$PWD/client"; $UpdateMode=2; $env:SL_ZIP="$PWD/new.zip"
[void](New-Item -ItemType Directory -Force "$PWD/pkg/build",$clientRoot)
foreach($f in 'install.ps1','build/version.dll','build/skylyrics-helper.ps1'){[IO.File]::WriteAllText("$PWD/pkg/$f","new")}
foreach($f in 'version.dll','skylyrics-helper.ps1'){[IO.File]::WriteAllText("$clientRoot/$f","old")}
[IO.File]::WriteAllText("$clientRoot/.skylyrics-install.json",'{"Version":"0.2.0","Layout":"version"}')
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory("$PWD/pkg",$env:SL_ZIP)
function Get-Json([string]$url){
    function global:Invoke-WebRequest([string]$Uri,$OutFile,[switch]$UseBasicParsing,$TimeoutSec,$UserAgent){ Copy-Item $env:SL_ZIP $OutFile }
    [pscustomobject]@{tag_name='v0.2.1';assets=@([pscustomobject]@{name='SkyLyrics-0.2.1.zip';digest="sha256:$((Get-FileHash $env:SL_ZIP).Hash)";browser_download_url='x'})}
}
$r=Read-Worker (New-Worker Check-Update @())
if("$r" -ne "U`t2`t0.2.1"){throw "update by itself: $r"}
$is=foreach($f in 'version.dll','version.skylyrics-old.dll','skylyrics-helper.ps1'){[IO.File]::ReadAllText("$clientRoot/$f")}
if("$is" -ne 'new old new'){throw "update by itself, the files: $is"}
$env:LOCALAPPDATA=$local; ${function:Get-Json}=$json; $clientRoot=$PSScriptRoot; $UpdateMode=0

function Check-Update { Emit "U$Version/$UpdateMode/$clientRoot" }
$j=New-Worker Check-Update @()
$r=Read-Worker $j
if($r -ne "U0.2.0/0/$PSScriptRoot"){throw "update failed: $r"}

function Emit([string]$s){ $s }
function Same($got,$want,[string]$what){ if("$got" -cne "$want"){ throw "${what}: got '$got', want '$want'" } }

# Names as players send them.
Same (Core-Title 'Mercedesy - Official Video') 'Mercedesy' 'official video'
Same (Core-Title 'Toc Toc (Tik Tok viral song) #tiktok #trending') 'Toc Toc' 'hashtags'
Same (Core-Title 'All eyes on me | Remix |4k') 'All eyes on me' 'after |'
Same (Core-Title 'Song #1') 'Song #1' 'a number is no hashtag'
Same (Core-Title 'Video Killed The Radio Star') 'Video Killed The Radio Star' 'video in a title'
Same (Core-Title 'Heroes - 2017 Remaster') 'Heroes' 'remaster'
Same (Main-Artist 'Kayah i Bregovic') 'Kayah' 'joined with i'
Same (Main-Artist 'Florence and the Machine' -whole) 'Florence and the Machine' 'one band'
Same (Main-Artist 'Queen - Topic') 'Queen' 'topic'
Same (Same-Artist 'The Others' 'The Smiths Home') $false 'only "the" in common'
Same (Same-Artist 'The Smiths' 'Smiths Home') $true 'the name without "the"'
Same (Norm "Mi$([char]0x142)o$([char]0x15B)$([char]0x107)") 'milosc' 'accents'
$han=[string][char]0xAC00+[char]0xB098
Same (Norm $han) $han 'Korean stays whole'
Same (Same-Song 'Vision' 203 'Vision' 200 'Somebody Else' 'Zed Vision') $false 'same title, other artist'
Same (Same-Song 'Vision' 201 'Vision' 200 'Somebody Else' 'uploader Vision') $true 're-upload'
Same (Same-Song 'Vision (Live)' 203 'Vision' 200 'Zed & Co' 'Zed Vision') $true 'same artist'
Same (Same-Song 'Vision' 210 'Vision' 200 'Zed' 'Zed Vision') $false 'other length'

# Credits go, the chorus with all its times and a sung line with a colon stay.
$lrc="[00:00.00]composer : X`n[00:01.00]Test - Artist`n[00:15.00][01:05.00]Chorus`n[00:22.00]she said: yes`n[00:30.00]more"
Same ((Strip-Credits $lrc 'Test') -split "`n").Count 3 'credits'

# What reaches the game.
Same ((Send-Lyrics "[offset:500]`n[00:10.00]one`n[00:20.00]two`n[00:10.00]eins`n[00:20.00]zwei" 60000) -join '/') "L`t9500`tone`t/L`t19500`ttwo`t/E`t2" 'offset and translation'
Same ((Send-Lyrics "[00:01.00]<00:01.00>a <00:01.50>b" 60000) -join '/') "L`t1000`ta b`t0,500/E`t1" 'word times'
Same (@(Send-Lyrics ("#plain`n"+(('x')*40 -replace 'x',"x`n")) 0)[39] -split "`t")[1] 148400 'plain text, unknown length'
Same (Send-Lyrics '' 0) "E`t0" 'nothing'
Same (Clean "a$([char]0x3000)b") 'a b' 'the Japanese space'

# A list of hits, through the real Get-Json: every hit is looked at, not the list as one thing.
$sha=[Security.Cryptography.SHA1]::Create()
function Invoke-WebRequest([string]$Url){
    if($Url -notmatch 'lrclib.net/api/search'){ throw '404' }
    $hits='[{"trackName":"Other","artistName":"Zed","duration":90,"syncedLyrics":"[00:01.00]no"},{"trackName":"List","artistName":"Zed","duration":201,"syncedLyrics":"[00:01.00]yes"}]'
    [pscustomobject]@{RawContentStream=New-Object IO.MemoryStream (,[Text.Encoding]::UTF8.GetBytes($hits))}
}
Same (Get-Lyrics 'List' 'Zed' '' 200) '[00:01.00]yes' 'a list of hits'

# The questions asked, with no network: the first search of every try.
$asked=New-Object Collections.Generic.List[string]
function Get-Json([string]$url){ $asked.Add([Uri]::UnescapeDataString($url)); if($script:down){ $script:noAnswer=$true; throw 'down' } }
function Asked([string]$artist,[string]$title){
    $asked.Clear(); $r=Get-Lyrics $title $artist '' 200
    if($r){throw 'lyrics out of nowhere'}
    @($asked | Where-Object { $_ -match 'search\?q=' } | ForEach-Object { $_ -replace '^.*q=','' }) -join ' + '
}
Same (Asked 'Tobi King' 'TOBI KING - Samochody (Oficjalny wideoklip)') 'TOBI KING Samochody' 'own channel'
Same (Asked 'BandVEVO' 'Band - Song (Official Video)') 'Band Song' 'vevo channel'
Same (Asked 'MYSTIC' 'Juicy J - Thug') 'MYSTIC Juicy J - Thug + Juicy J Thug' 'other channel'
Same (Asked 'Akcent' 'Mercedesy - Akcent') 'Akcent Mercedesy' 'song first'
Same (Asked '' 'Kult - Arahja') 'Kult Arahja' 'no artist'
Same (Asked '' "Kult $([char]0x2014) Baranek") 'Kult Baranek' 'a long dash'
Same (Asked 'NENA' 'NENA | 99 Luftballons [1983]') 'NENA 99 Luftballons' 'artist before a bar'
Same (Asked 'Iron Maiden' 'Iron Maiden | Official Video') 'Iron Maiden Iron Maiden' 'no song after the bar'
Same (Asked 'Queen' 'Innuendo - Remastered 2011') 'Queen Innuendo' 'a remaster is no other song'
Same (Asked 'MYSTIC' 'Oasis - Live Forever - Remastered') 'MYSTIC Oasis + Oasis Live Forever' 'a song called Live ...'
Same (Asked '' 'YouTube Music') '' 'a page is not a song'
Same $asked.Count 0 'a page: nothing sent'
Same (Asked 'MYSTIC' 'Juicy J - Thug') '' 'a miss is remembered'
$down=$true
try{ [void](Asked 'Zed' 'Gone'); throw 'no error' }catch{ if("$_" -notmatch 'did not answer'){throw} }
$down=$false
Same (Asked 'Zed' 'Gone') 'Zed Gone' 'no answer is not a miss'

# Another artist's song of the same name is refused, the right one is taken and cached.
function Get-Json([string]$url){
    if($url -like '*lrclib.net/api/search*'){ [pscustomobject]@{trackName='Vision';artistName='Else';duration=203;syncedLyrics='[00:01.00]wrong'}
        [pscustomobject]@{trackName='Vision';artistName='Zed';duration=204;syncedLyrics='[00:01.00]right'} }
}
Same (Get-Lyrics 'Vision' 'Zed' '' 200) '[00:01.00]right' 'artist check'
function Get-Json([string]$url){ throw 'asked again' }
Same (Get-Lyrics 'Vision' 'Zed' '' 200) '[00:01.00]right' 'cache'

# An own file saved in the PC's old code page.
[IO.File]::WriteAllText("$myDir/old.lrc","[00:01.00]caf$([char]0xE9) x",[Text.Encoding]::Default)
Same (Get-Lyrics 'old' 'x' '' 1) "[00:01.00]caf$([char]0xE9) x" 'old code page'

# A damaged letter in a UTF-8 file does not spoil the others; a band with "and" in its name finds its file.
[IO.File]::WriteAllText("$myDir/damaged.lrc","[00:01.00]mi$([char]0x142)o $([char]0xFFFD)")
Same (Get-Lyrics 'damaged' 'x' '' 1) "[00:01.00]mi$([char]0x142)o $([char]0xFFFD)" 'damaged UTF-8'
[IO.File]::WriteAllText("$myDir/Iron and Wine - Home.lrc","[00:01.00]mine")
Same (Get-Lyrics 'Home (Official Video)' 'Iron and Wine' '' 1) '[00:01.00]mine' 'own file of a band with "and"'

# Show lyrics = Off is read from settings.ini, again only after it changed.
$settings="$PWD/settings.ini"; $settingsAt=$null; $lyricsOn=$true
Same (Lyrics-On) $true 'no file'
[IO.File]::WriteAllText($settings,"[SkyLyrics]`r`nMode=off`r`nStyle=1`r`n")
Same (Lyrics-On) $false 'off'
[IO.File]::WriteAllText($settings,"[SkyLyrics]`r`nMode=sky`r`n"); [IO.File]::SetLastWriteTimeUtc($settings,[DateTime]::UtcNow.AddSeconds(5))
Same (Lyrics-On) $true 'on again'
$ParentPid=$PID; $game=Get-Process -Id $PID
Same (Game-Gone) $false 'game runs'
'workers ok'


