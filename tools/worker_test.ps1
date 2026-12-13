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
function Check-Update { Emit "U$Version/$UpdateMode/$clientRoot" }
$j=New-Worker Check-Update @()
$r=Read-Worker $j
if($r -ne "U0.2.0/0/$PSScriptRoot"){throw "update failed: $r"}
'workers ok'


