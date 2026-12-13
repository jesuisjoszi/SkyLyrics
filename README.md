# SkyLyrics

The lyrics of the music you play on your PC, live in Hytale: written in the sky, floating around you
or as a line on screen. Synced line by line and word by word, with 27 styles, 12 ready-made looks and
5 of your own presets, 17 colour sets (from the album cover, rainbow or any colour you pick), fonts,
particles, a beat pulse and a now-playing panel.

[![SkyLyrics preview: lyrics in the sky while rowing at night (click to play)](docs/preview.jpg)](docs/preview.mp4)

![SkyLyrics under the aurora](docs/night.jpg)

| In the sky | Around you |
| --- | --- |
| ![Lyrics in the sky](docs/sky.gif) | ![Lyrics around the player](docs/around-you.gif) |

- [Install](#install)
- [Where the lyrics show](#where-the-lyrics-show)
- [Styles](#styles)
- [Presets](#presets)
- [Settings](#settings)
- [Now-playing panel](#now-playing-panel)
- [Main menu and loading screens](#main-menu-and-loading-screens)
- [Keys and settings file](#keys-and-settings-file)
- [Where the lyrics come from](#where-the-lyrics-come-from)
- [What it does to your game](#what-it-does-to-your-game)
- [Troubleshooting](#troubleshooting)

## Install

1. Download `SkyLyrics-<version>.zip` from [Releases](../../releases) and extract it anywhere.
2. Close Hytale.
3. Double click `SkyLyrics.cmd`.
4. Pick the game with Left / Right (Release or Pre-release), then **Install / repair**.

Hytale installed somewhere else (the setup says *not found*)? Choose **Add game folder...** and
type or paste the folder with `HytaleClient.exe`, the game folder above it, or the whole Hytale
folder; just Enter opens a folder picker. The folder then shows as *Own folder* next to Release and
Pre-release (Del forgets it). From a command line: `.\install.ps1 -GameDir "D:\Games\Hytale\Client"`.

Start the game, play a song in Spotify, a browser or any player that shows in the Windows media
controls, and press **Insert** for the menu.

The same setup window also has:

| Option | What it does |
| --- | --- |
| Install / repair | Installs SkyLyrics, or repairs an older install that blocks Hytale updates |
| Update from GitHub | Downloads the newest release, checks it and installs it |
| Auto update | Install by itself (default) / Only tell me / Off, the same setting as Settings > Updates in the game (Hytale must be closed) |
| Uninstall | Removes SkyLyrics and restores the original game file |
| Add game folder... | Adds a Hytale installed in another folder |
| Open settings file | Opens `settings.ini` in Notepad |
| Open log | Opens `skylyrics.log` of the chosen game |

### Linux (experimental)

For the Hytale client of the normal launcher (not the Flatpak one), on its own: not next to
Aurora Shaders on Linux yet. No album cover and no cover colours on Linux yet.

1. Download `SkyLyrics-<version>-linux.tar.gz` from [Releases](../../releases) and extract it.
2. Close Hytale and run `bash install.sh` in the extracted folder (`bash install.sh uninstall`
   removes it again; `--client release` or `--client pre-release` picks the game).

It needs `python3`, `gdbus` (GLib) and Cairo, which most desktops already have. The song comes from
any player that shows in the desktop's media controls (MPRIS): Spotify, browsers, most players.
Settings live in `~/.config/skylyrics/settings.ini`, found lyrics in `~/.cache/skylyrics`. Windows
font names fall back to the closest installed font.

On Linux SkyLyrics still replaces the game's `libSDL3.so`. If the launcher will not update the
game, run `bash install.sh uninstall` first, update, then install again.

## Where the lyrics show

Chosen in **Start > Show lyrics**.

| Mode | Description |
| --- | --- |
| In the sky | Big letters on the sky dome, above the horizon, always behind the world |
| Around you | Lines placed in the world a few blocks from you; they can appear ahead or to the sides and follow you as you turn, or stay where they appeared while you walk on |
| On screen | A line on the screen like subtitles |
| Off | Nothing is shown |

## Styles

Chosen in **Look > Text > Style**. The first 14 animate the whole line, the other 13 animate every word on its own.

**Line styles**

| Style | Description |
| --- | --- |
| Classic | Clean line with an outline |
| Glow | Soft light around the letters |
| Karaoke | The line fills with the accent colour as it is sung |
| Wave | The letters ripple like a wave |
| Typewriter | The line is typed out letter by letter |
| Rainbow | Colours run through the line |
| Gradient | Main colour on the left, accent colour on the right |
| Neon | A glowing neon tube |
| Shimmer | A shine sweeps across the letters |
| Arc | The line bends into an arc |
| Pulse | The line beats gently |
| Rise | The line floats up into place |
| Shadow | A coloured drop shadow under the letters |
| Aurora | Shifting green and violet like the northern lights |

**Word styles**

| Style | Description |
| --- | --- |
| Floating words | Words scattered around their place, each one appears when it is sung and drifts |
| Word by word | The line builds up as each word pops in on time |
| Falling words | Words drop into the line from above |
| Assemble | The whole line starts scattered and each word flies into place when sung |
| Bouncing words | The word being sung jumps |
| Spiral | Words laid along a slowly turning spiral |
| Stairs | Every word one step lower |
| One word | Only the word being sung, big, in the middle |
| Stack | The words built into a block of short rows, short words small and long ones big; each pops when sung |
| Shaking words | Every word trembles, the one being sung the most |
| Wavy words | A wave runs along the line |
| Zoom in | Each word flies in big from the front and settles into the line |
| Swinging words | The words rock like hanging signs |

When a song has word timing the words follow it exactly; otherwise the words are spread over the line.

## Presets

**Look > Presets > Preset** is one list: your own presets on top, ready-made looks below.

- **Save as my preset 1-5**: click a number and everything you have set now (look, place, panel)
  is saved as that preset. Grey numbers are empty, a bright one is replaced.
- **Preset name**: type a name before you save and the preset shows under it in the list. To rename
  one, pick it, type the new name and press Enter.
- Pick **My preset N** from the list to get all those settings back. Your keys, the global Timing,
  the language and the update choice stay as they are.
- A **ready-made look** changes only the look (style, colours, next line, background, brightness,
  font, weight, capitals).
- Editing the look by hand switches the preset list to *Custom*.
- **Share as a code** copies everything you have set now as one line of text that starts with
  `SL1-`. Send it on Discord or anywhere. Whoever clicks the **Paste a code** field, pastes it
  with Ctrl+V (or types it) and presses Enter gets the same look and the same place (sky, around
  you or on screen) at once; save it as one of your presets to keep it. No account or website is
  needed: the code itself holds the settings. Your keys, Timing, language and update choice are not
  in it.

| Preset | Look |
| --- | --- |
| Clean | Classic, white, next line and a background box |
| Neon | Neon tube in candy colours |
| Music video | Word by word in bold capitals over a background |
| Karaoke | Karaoke fill in gold |
| Sunset | Gradient in sunset colours, Georgia font |
| Aurora | Aurora colours in the sky |
| Retro | Typewriter in Consolas with lime colours |
| Dreamy | Floating words in lavender, handwritten font |
| Campfire | Pulsing fire colours |
| Poster | One big word at a time in Impact capitals |
| Frost | Shimmer in ice colours |
| Scattered | Words assembling in mint colours |

**Colours** (Look > Colours): White, Sunset, Ocean, Aurora, Fire, Candy, Gold, Mint, Lavender, Rose,
Ice, Lime, Synthwave, Forest, *From the album cover*, which picks the main and accent colour from the
cover of the song that is playing, and *Rainbow (every word)*: every word gets its own colour, the
colours flow slowly and jump on each beat when Pulse with the music is on. *Own colour* takes any
colour from the colour wheel (Look > Own colour) or an exact code like #FF8800 (Look > Colour code).

**Fonts** (Look > Font): Segoe UI, Bahnschrift, Georgia, Trebuchet MS, Arial, Impact, Segoe Print,
Segoe Script, Comic Sans MS, Consolas, Gabriola (shipped with Windows 10 / 11), Lexend and Noto Sans
(Hytale's own fonts, read from the game folder), Pixel (Lexend in big square pixels), Ink Free,
Lucida Handwriting, Palatino Linotype, Candara, Franklin Gothic Medium and Segoe UI Black.
**Weight**: Normal, Semibold, Bold, Extra bold. Any font can also be *italic* and get more or less
room between its letters.

**Animation** (Look > Animation) works with every style:
*Entrance* (Fade up, Pop, Zoom in, Drop, Swirl, Slide in, Letter by letter, Random),
*Exit* of the old line when the next one comes (Fade, Float away, Fall away, Shrink, Grow and fade,
Backspace, Dissolve, Random) and *Motion* while the line shows (Float, Sway, Breathe, Wave, Bounce,
Shake, which shakes harder on the beat). **Moment effect** (Look > Extras) adds a burst: sparks from
each word as it is sung, a burst of notes, a shooting star or a firework when a new line starts.

## Settings

![Start](docs/menu-start.png)

![Look](docs/menu-look.png)

Offline renders in Polish. The live preview is drawn by the game.

Press Insert to open the menu. Start offers the current mode, preset, size, timing,
next line and player switch. Click a palette card for one of the twelve ready-made looks.
Use the Preset list to recall a saved slot. Changes take effect immediately.

- **Look** opens one section at a time. Click the heading or press Enter.
- **Position** follows the selected mode. Switch modes here or on Start.
- **Player** holds the cover, layout, animation and display duration.
- **Settings** includes per-song timing, menu scale (85–140%, limited by window size),
  particle budget (24, 64 or 128), language, updates and local lyrics.

Type a setting, group or section name in English or Polish to find hidden controls too.
The description card explains why a dimmed setting has no effect. Esc clears the search.
Menu scale and particle budget stay local when loading or sharing a preset.

**Start and Settings**

| Setting | Range | Description |
| --- | --- | --- |
| *Lyrics* | | |
| Show lyrics | In the sky / Around you / On screen / Off | Where the lyrics show |
| Timing (+ = earlier) | -5000 to +5000 ms | Moves the lyrics earlier or later when they do not match the song |
| This song only | -5000 to +5000 ms | Extra timing for the song playing now, remembered and used every time it plays again (added to Timing) |
| When the music pauses | Hide the lyrics / Keep the line / Keep it, dimmed | What the lyrics do while the song is paused |
| Menu and loading screens | on / off | Lyrics outside a world too (off by default) |
| Look in the menu | 5 looks | How the lyrics look in the main menu and while loading |
| *Own lyrics* | | |
| My lyrics folder | button | Opens the folder for your own `.lrc` files, see [Where the lyrics come from](#where-the-lyrics-come-from) |
| *SkyLyrics* | | |
| Language | Auto / English / Polish | Language of the menu and messages; Auto follows your system |
| Updates | Off / Only tell me / Install by itself | Looks for a new SkyLyrics on GitHub about a minute after the game starts (at most every 6 hours). *Install by itself* (the default) checks the download and swaps it in; the new version runs from the next game start. On Linux it only tells you. |
| Author's website | button | Opens [josza.eu](https://josza.eu/) with more mods and tools |

**Look**

| Setting | Range | Description |
| --- | --- | --- |
| *Presets* | | |
| Preset | My presets 1-5 + 12 looks | Pick one from the list, see [Presets](#presets) |
| Preset name | text | Name for the preset you save next, or a new name for the picked one (Enter) |
| Save as my preset | 1 to 5 | Saves everything you have set now under that number |
| Share as a code | button | Copies your settings as a code (`SL1-...`) to share |
| Paste a code | text | Paste a code with Ctrl+V (or type it), Enter puts its look on |
| *Text* | | |
| Style | 27 styles | How the line appears and moves |
| Long lines | One line / Rows, narrow / Rows, wide | Breaks a long line into rows under each other; a line too long for one row always wraps. Word styles keep one row and use smaller letters instead |
| Brightness | 25 to 400 % | Text brightness in the sky and around you |
| *Colour* | | |
| Colours | 17 colour sets | Main and accent colour; Rainbow colours every word; Own colour uses the two rows below |
| Own colour | 0-359° | Any colour from the colour wheel; moving it switches Colours to Own colour |
| Colour code | #RRGGBB | An exact colour, e.g. #FF8800 (Enter to use it); also switches Colours to Own colour |
| Colour fill | One colour / Horizontal gradient / Vertical gradient / New colour every line | Main to accent colour across or down the line, or a new rainbow colour for each line |
| *Letters* | | |
| Font / Weight | | Typeface (20 fonts) and boldness |
| Italic / Letter spacing | on / off, -10 to +40 % | Slanted letters; more or less room between them (letter spacing is Windows only for now) |
| Capitals | on / off | CAPITAL LETTERS |
| *Glow and outline* | | |
| Glow | 0 to 100 % | A soft light around the letters (the Glow style always has it) |
| Glow colour | Accent colour / Main colour / White / Dark shadow | Dark shadow makes the text easier to read on a bright sky |
| Outline | Off / Thin / Normal / Thick | The edge around each letter |
| Outline colour | Black / White / Accent colour / Darker main colour | Colour of that edge |
| *Animation* | | |
| Entrance | Style's own + 7 + Random | How a new line comes in; Random picks another one for every line |
| Exit | None + 7 + Random | How the old line leaves when the next one comes (Stays in the world keeps its own fade) |
| Motion | None / Float / Sway / Breathe / Wave / Bounce / Shake | How the text moves while it shows |
| Motion strength | 10 to 200 % | How far it moves |
| *Extras* | | |
| Next line below | on / off | The upcoming line, smaller, under the current one |
| Countdown in long breaks | on / off | In an instrumental part of 6 s or more, three dots fill up until the singing starts again |
| Song title at the start | on / off | Artist and title for a few seconds before the first line |
| Particles | Off / Notes / Stars / Notes and stars / Hearts / Sparkles / Confetti / Snow / Everything | Little things around the text: rising notes, stars or hearts, sparkles twinkling over the words, confetti shot up on each new line, falling snow |
| Moment effect | Off / Word sparks / Note burst / Shooting star / Firework / All of them | A burst when a word is sung or a new line starts |
| Pulse with the music | 0 to 100% | The text grows a little on each beat and strong beats send particles up. Reads only how loud your PC plays (Windows; nothing is recorded). 0 = off |
| *Background* | | |
| Background behind the text | on / off | A dark rounded box, easier to read on a bright sky |
| Background opacity | 10 to 90 % | How dark that box is |

**Position – Sky**

| Setting | Range | Description |
| --- | --- | --- |
| Size | 25 to 300 % | Size of the text in the sky |
| Height above the horizon | 5 to 80 degrees | How high the text hangs |
| Clouds | Auto, Behind the clouds, In front of the clouds | Auto keeps the text in front of Aurora Shaders' volumetric clouds and behind the game's own clouds |

**Position – Around you**

| Setting | Range | Description |
| --- | --- | --- |
| *Position* | | |
| Placement | Ahead / Left and right in turn / Left / Right / Random side / Left, ahead, right | Where each new line appears; *Left, ahead, right* moves the lines from your left, to ahead of you, to your right |
| Lines in one place | 1 to 10 | For the placements in turn: how many lines stay in one place before moving on (5 = five lines in one spot, then five in the next) |
| Side angle | 10 to 80 degrees | How far to the side the lines appear |
| Distance | 2 to 30 blocks | How far from you the text stands |
| Height (eye level = 0) | -3 to +6 blocks | Height compared to your eyes |
| Size | 25 to 300 % | Size of the text |
| Visible through walls | on / off | Shows the text even when blocks are in the way |
| *Movement* | | |
| Following | Locked in view / Glides after you / Stays until you look away / Stays in the world | How the text follows you; with *Stays in the world* each line stays where it appeared and the next one shows up in front of you, while the old one fades out |
| Following speed | 1 to 100 % | How quickly the text catches up when gliding |
| Old line stays | 0 to 10 s | With *Stays in the world*: how long the line before stays at its spot before it fades out (1 s by default, 0 = at once) |
| Keep in view | on / off | Never lets the text drift far from where you look |
| Gentle floating | on / off | The text bobs gently up and down |

**Position – Screen**

| Setting | Range | Description |
| --- | --- | --- |
| Size | 25 to 300 % | Size of the line |
| Position from the top | 5 to 95 % | How far down the screen it sits |
| Side | Centre / Left and right in turn / Left / Right | Where the line sits across; in turn, every new line moves to the other side |

## Now-playing panel

**Player** tab: a small panel with the album cover, title and artist.

| Setting | Range | Description |
| --- | --- | --- |
| Enable player | on / off | Turns the panel on |
| Layout | Title and artist / One line / Cover only | What the panel shows |
| Background | None / Glass / Card | Behind the panel; None gives the text a soft shadow |
| Place | Top left / Top right / Bottom left / Bottom right / Your spot | Corner, or drag the panel anywhere with the mouse while the menu is open |
| Size | 50 to 200 % | Size of the panel |
| Song progress | on / off | A thin line showing how far into the song you are |
| Album cover | on / off | Shows the cover from your player |
| Cover shape | Rounded square / Circle / Vinyl record (turns) | Vinyl record turns while music plays. Cover only + None + Vinyl record = just a spinning record |
| Equaliser | Off / Green / Cover colour / White | The small bouncing bars |
| When a song starts | None / Fade in / Slide in from the edge / Pop | How the panel comes in for a new song |
| Display duration | Always / For a moment when a song starts | Only for 8 seconds after a song starts (always while the menu is open) |

## Main menu and loading screens

Off by default. Turn on **Settings > Menu and loading screens** and pick a look: Subtitles,
Karaoke, Big in the middle, Neon, or Like in the game (your own settings).

![Lyrics in the Hytale main menu](docs/main-menu.gif)

## Keys and settings file

| Key | Action |
| --- | --- |
| Insert | Opens and closes the menu |
| Mouse, wheel, arrows, Enter | Use the menu; Esc closes it |
| Typing | Searches all settings by name |
| Drag the top of the menu | Moves the menu |

The settings live in `%LOCALAPPDATA%\SkyLyrics\settings.ini` (created on the first start). Extra
keys can be set there as Windows virtual-key codes, `0` = none:

| Entry | Default | Action |
| --- | --- | --- |
| `MenuKey` | `45` (Insert) | Opens the menu |
| `ToggleKey` | `0` | Shows / hides the lyrics |
| `EarlierKey` / `LaterKey` | `0` | Moves the timing earlier / later while playing |

## Where the lyrics come from

The song comes from the Windows media controls (Spotify, YouTube in a browser, YouTube Music apps and
other players). Lyrics are looked up on lrclib.net first, then NetEase and Kugou. Titles such as
"Song (Official Video) ft. Someone" or channels like "Artist - Topic" are cleaned up before the search.
Only the title, artist, album and length are sent. Found lyrics are cached on your PC.

**Your own lyrics**: Settings > *My lyrics folder* opens `%LOCALAPPDATA%\SkyLyrics\my-lyrics`
(Linux `~/.config/skylyrics/my-lyrics`). Put `.lrc` files there named `Artist - Title.lrc` (or just
`Title.lrc`); they are used before any website. A file without timestamps is spread over the song.
With Settings > Updates switched on, SkyLyrics also reads its own latest release on GitHub
(api.github.com); nothing about you or your music is sent there.

## What it does to your game

SkyLyrics adds one file, `version.dll`, to the game's `Client` folder (Hytale has no file of that
name, so Windows takes this one). No file of the game is changed, so the Hytale launcher can still
check and update the game. **Uninstall** takes the file away again; our old files are kept in
`backups\` next to the installer. It works next to Aurora Shaders and never touches its files.
Nothing is added to worlds or servers.

SkyLyrics 0.1.5 and older replaced the game's `SDL3.dll` instead. Newer versions undo that by
themselves on the next game start, and **Install / repair** in the setup does it at once.

## Troubleshooting

- **The Hytale launcher says "Existing Hytale installation is corrupted"** and will not update: an
  older SkyLyrics (0.1.5 or earlier) replaced the game's `SDL3.dll`. Close Hytale, run
  `SkyLyrics.cmd` and choose **Install / repair** (or **Uninstall**), then start the launcher again.
  Newer SkyLyrics never change game files, and an older install that updates itself repairs this
  on its own at the next game start.
- **Nothing shows after a Hytale update**: run `SkyLyrics.cmd` and choose Install / repair.
- **No lyrics for a song**: none of the sources has it, or the player reports a strange title.
  The song name still shows in the panel. Lyrics found later are picked up the next time.
- **Lyrics are early or late**: use Start > Timing.
- **Something else**: ask on [Discord](https://discord.com/invite/6cmUR94bhA) (the in-game menu has a
  *Help on Discord* button too) and include the log from the setup window.

More mods and tools by the author: [josza.eu](https://josza.eu/) (Settings > *Author's website* in the menu).

## Regression tests

After the first Windows build, run 'powershell -NoProfile -File tools/test.ps1'.
The tests use a temporary profile, an offline menu renderer and simulated media sources.

## Build from source

Windows x64, PowerShell 5.1 and Python 3. `.\build.ps1` downloads the Zig compiler once,
`.\install.ps1 [-Client release]` installs, `tools\package.ps1` makes the release zip.
`.\build-linux.ps1` cross-compiles the Linux `libSDL3.so` with the same Zig (`src/linux_compat.c`
stands in for the Windows parts).
