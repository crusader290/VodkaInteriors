<#
.SYNOPSIS
  Installs VI Interiors for VODKA: the interiors of a vi-interiors release, and the VISE plugin that loads them.

.DESCRIPTION
  Close the game first. Copies what is in the release's game\ folder into the game folder (the packs), the release's
  interior files into <runner>\plugins\addon-packs\interiors, and addon-packs.asi into <runner>\plugins.
  Each file is written beside the old one and then takes its place, so nothing is ever half written.
  No stock file is changed: the packs are new folders under the game's pack folder.

.PARAMETER Release
  An unzipped vi-interiors release (the folder with game\ and mods\ in it).

.PARAMETER Game
  The game folder: the one with game_scarlett_master.exe in it.

.PARAMETER Runner
  The VODKA folder with VISE installed in it (vise_core.dll beside vodka.exe).

.EXAMPLE
  .\install.ps1 -Release C:\Downloads\vi-interiors-0.3.0 -Game D:\GTA6 -Runner D:\VODKA
#>
param(
    [Parameter(Mandatory)] [string] $Release,
    [Parameter(Mandatory)] [string] $Game,
    [Parameter(Mandatory)] [string] $Runner
)
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path

if (-not (Test-Path (Join-Path $Game 'game_scarlett_master.exe'))) {
    throw "$Game is not the game's folder: no game_scarlett_master.exe in it"
}
if (-not (Test-Path (Join-Path $Runner 'vise_core.dll'))) {
    throw "$Runner has no vise_core.dll: install VISE into the VODKA folder first"
}
$interiors = Join-Path $Release 'mods\addon-packs\interiors'
if (-not (Test-Path (Join-Path $Release 'game')) -or -not (Test-Path $interiors)) {
    throw "$Release is not an unzipped vi-interiors release: it needs game\ and mods\addon-packs\interiors\"
}
$plugin = Join-Path $here 'addon-packs.asi'
if (-not (Test-Path $plugin)) { throw "addon-packs.asi is not beside this script" }

function Put-File([string] $From, [string] $To) {
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $To) | Out-Null
    Copy-Item -LiteralPath $From -Destination "$To.new" -Force
    Move-Item -LiteralPath "$To.new" -Destination $To -Force
}

function Put-Tree([string] $From, [string] $To) {
    $root = (Resolve-Path $From).Path.TrimEnd('\')
    Get-ChildItem -LiteralPath $root -Recurse -File | ForEach-Object {
        Put-File $_.FullName (Join-Path $To $_.FullName.Substring($root.Length + 1))
    }
}

Put-Tree (Join-Path $Release 'game') $Game
$modDir = Join-Path $Runner 'plugins\addon-packs'
Put-Tree $interiors (Join-Path $modDir 'interiors')
Put-File $plugin (Join-Path $Runner 'plugins\addon-packs.asi')

$names = Get-ChildItem -LiteralPath (Join-Path $modDir 'interiors') -Filter *.json |
    ForEach-Object { $_.BaseName -replace '^int_', '' }
Write-Host "installed: $($names -join ' ')"
Write-Host "log: $modDir\addon-packs.log (and VISE's vise.log beside vodka.exe)"
