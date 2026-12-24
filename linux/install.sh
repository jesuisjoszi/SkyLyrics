#!/usr/bin/env bash
# SkyLyrics for Linux: installs into the Hytale client of the normal launcher.
#   bash install.sh                      install / reinstall (asks which client when both exist)
#   bash install.sh uninstall            restore the game's own libSDL3.so
#   bash install.sh [install|uninstall] --client release|pre-release
# The game's libSDL3.so is renamed to libSDL3.skylyrics-original.so and our libSDL3.so takes its
# place. Nothing is deleted: replaced files go to backups/<client>-<time>/ next to this script.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
action=install client=""
while [ $# -gt 0 ]; do
    case "$1" in
        install|uninstall) action="$1" ;;
        --client) client="${2:-}"; shift ;;
        *) echo "Unknown option: $1"; exit 2 ;;
    esac
    shift
done

data="${XDG_DATA_HOME:-$HOME/.local/share}/Hytale/install"
dir_of() { echo "$data/$1/package/game/latest/Client"; }
found=()
for c in pre-release release; do [ -f "$(dir_of $c)/libSDL3.so" ] && found+=("$c"); done
if [ ${#found[@]} -eq 0 ]; then
    if [ -d "$HOME/.var/app/com.hypixel.HytaleLauncher" ]; then
        echo "Only the Flatpak Hytale launcher was found. SkyLyrics supports the normal launcher for now."
    else
        echo "No Hytale client found in $data. Start the game once with the launcher first."
    fi
    exit 1
fi
if [ -z "$client" ]; then
    if [ ${#found[@]} -eq 1 ]; then client="${found[0]}"
    else
        read -r -p "Which game? [1] Pre-release  [2] Release: " pick
        case "$pick" in 2) client=release ;; *) client=pre-release ;; esac
    fi
fi
case "$client" in release|pre-release) ;; *) echo "--client must be release or pre-release"; exit 2 ;; esac

cdir="$(dir_of "$client")"
sdl="$cdir/libSDL3.so" real="$cdir/libSDL3.skylyrics-original.so"
helper="$cdir/skylyrics-helper.py" receipt="$cdir/.skylyrics-install"
backup="$here/backups/$client-$(date +%Y%m%d-%H%M%S)"
[ -d "$cdir" ] || { echo "No $client client in $cdir"; exit 1; }
if pgrep -x HytaleClient >/dev/null 2>&1; then echo "Close Hytale first."; exit 1; fi
if [ -e "$cdir/libSDL3.aurora-original.so" ]; then
    echo "Aurora Shaders is installed in this client. On Linux SkyLyrics cannot run next to it yet:"
    echo "uninstall Aurora first, or keep Aurora."
    exit 1
fi

save_aside() { mkdir -p "$backup"; mv "$1" "$backup/"; }
ours() { [ -f "$sdl" ] && grep -qa 'libSDL3.skylyrics-original.so' "$sdl"; }   # our file names its original

if [ "$action" = uninstall ]; then
    if ours; then
        [ -f "$real" ] || { echo "libSDL3.skylyrics-original.so is missing; verify the game files in the launcher."; exit 1; }
        save_aside "$sdl"
        mv "$real" "$sdl"
        echo "Removed. The game's libSDL3.so is back; SkyLyrics moved to $backup"
    else
        if [ -f "$real" ]; then save_aside "$real"; fi   # a game update already put a new libSDL3.so back
        echo "SkyLyrics was not active (game files already original)."
    fi
    for f in "$helper" "$receipt" "$cdir/skylyrics.log"; do if [ -f "$f" ]; then save_aside "$f"; fi; done   # the log names your songs
    exit 0
fi

for f in libSDL3.so skylyrics-helper.py; do
    [ -f "$here/$f" ] || { echo "$f is missing next to install.sh; extract the whole SkyLyrics package."; exit 1; }
done
command -v python3 >/dev/null || echo "Note: python3 is needed for the lyrics (install it with your package manager)."
command -v gdbus >/dev/null || echo "Note: gdbus is needed to see what plays (package glib2 / libglib2.0-bin)."
{ ldconfig -p 2>/dev/null || /sbin/ldconfig -p 2>/dev/null || true; } | grep -q 'libcairo.so.2' \
    || echo "Note: libcairo.so.2 is needed for the text (package cairo / libcairo2)."
{ fc-list : family 2>/dev/null || true; } | grep 'DejaVu Sans' >/dev/null \
    || echo "Note: without the font DejaVu Sans the icons of the menu show as empty boxes (package fonts-dejavu / ttf-dejavu)."

if ours; then
    save_aside "$sdl"                                  # reinstall / update: the old SkyLyrics goes aside
else
    if [ -f "$real" ]; then save_aside "$real"; fi    # stale copy from before a game update
    mv "$sdl" "$real"
fi
cp "$here/libSDL3.so" "$sdl.skylyrics-new"
mv -f "$sdl.skylyrics-new" "$sdl"
if [ -f "$helper" ]; then save_aside "$helper"; fi
cp "$here/skylyrics-helper.py" "$helper"
version="$(head -n1 "$here/version.txt" 2>/dev/null | tr -d '\r' || true)"
printf 'Owner=SkyLyrics\nVersion=%s\nInstalledHash=%s\nRealHash=%s\nDate=%s\n' "$version" \
    "$(sha256sum "$sdl" | cut -d' ' -f1)" "$(sha256sum "$real" | cut -d' ' -f1)" "$(date '+%F %T')" > "$receipt"
echo "Installed into $cdir. Log after start: $cdir/skylyrics.log"
echo "Settings: ${XDG_CONFIG_HOME:-$HOME/.config}/skylyrics/settings.ini (created on first start). Insert in game = menu."
