# SkyLyrics

The lyrics of the music you play on your PC, live in Hytale: in the sky, around you or on screen.
Synced word by word, 20+ styles, presets, fonts, colours from the album cover and a now-playing panel.

## Install

1. Download `SkyLyrics-<version>.zip` from [Releases](../../releases) and extract it anywhere.
2. Close Hytale.
3. Double click `SkyLyrics.cmd`.
4. Pick the game with Left / Right (Release or Pre-release), then **Install / reinstall**.

In game press **Insert** for the menu.

The same menu updates SkyLyrics from GitHub, uninstalls it and opens the settings or the log.
After a Hytale update that replaced the game files, run **Install / reinstall** again.

## What it does to your game

SkyLyrics is a client-side `SDL3.dll` proxy in the game's `Client` folder. The game's own
`SDL3.dll` is renamed to `SDL3_real.dll`; every replaced file is kept in `backups\` next to the
installer, and **Uninstall** puts the original back. It works next to Aurora Shaders and never
touches its files.

Song info comes from Windows (the media controls of Spotify, YouTube in a browser, YouTube Music
apps and others). To find lyrics it sends only the title, artist, album and length to
lrclib.net, NetEase and Kugou.

## Build from source

Windows x64, PowerShell 5.1 and Python 3. `.\build.ps1` downloads the Zig compiler once,
`.\install.ps1 [-Client release]` installs, `tools\package.ps1` makes the release zip.
