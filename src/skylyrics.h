// Shared declarations of the SkyLyrics proxy (proxy.c = SDL/GL side, nowplaying.c = helper side).
#pragma once
#ifdef _WIN32
#include <windows.h>
#else
#include "linux_compat.h"
#endif

void sl_log(const char *fmt, ...);                 // startup / error lines, capped
void sl_path(wchar_t *out, const wchar_t *file);  // file next to our SDL3.dll

// Starts the hidden helper (once). updateMode 0 = no update check, 1 = tell, 2 = install.
void np_start(int updateMode, const char *version);
// Update news, given once: 0 = none, 1 = newer version out, 2 = installed for the next start,
// 3 = newer version does not fit this game. ver = that version.
int np_update(wchar_t *ver, int cap);
// Index of the lyric line to show now, or -1 (nothing / paused / no lyrics).
// *serial changes whenever the lyric set changes. *progress = 0..1 through the line (until
// the next one), *sinceMs = time since the line started. keepPaused: a paused song keeps its
// line, frozen where it stopped (else -1 while paused).
int np_current(int offsetMs, int keepPaused, unsigned *serial, float *progress, float *sinceMs, float *durMs);
// Instrumental break of 6 s or more (blank line, or the intro): 0..1 through it, -1 = none.
float np_break(int offsetMs, int *intro, float *sinceMs);
// Word start times (ms after the line start) when the lyrics have them; returns the count (0 = none).
int np_words(unsigned serial, int index, int *out, int max);
void np_text(unsigned serial, int index, wchar_t *buf, int cap);
void np_track(wchar_t *buf, int cap);              // "Artist – Title" or empty
// Now-playing widget data; *serial changes with the track or its cover. art = BMP path or "".
void np_info(wchar_t *title, wchar_t *artist, wchar_t *art, int cap, unsigned *serial, int *playing);
unsigned np_info_serial(int *playing);
float np_song_progress(int *at, int *len);         // 0..1 through the song, -1 = unknown; both also in ms
int np_found(void);                                // timed lines of the song, 0 = none found, -1 = still looking
void np_open_url(const wchar_t *url);             // opens a link or folder (menu buttons)
void np_pulse(int on);                             // music pulse wanted (starts the sound meter once)
float np_beat(void);                               // 0..1 beat now (0 on Linux / no sound)

#include <stdbool.h>
HMODULE sl_real_module(void);                      // SDL3_real.dll / the renamed libSDL3.so (loaded on first use)
void sl_set_real(HMODULE m);                       // the game's SDL3 module (version.dll shim hands it over)
const char *sl_version(void);
#ifdef _WIN32
void sl_shim_attach(void);                         // vershim.c: DllMain, hooks GetProcAddress when we are version.dll
void sl_shim_start(void);                          // vershim.c: first frame; moves an old SDL3.dll proxy install
#endif

// input.c: menu input taken from SDL while the menu is open (event thread -> render thread).
enum { IN_MOVE, IN_DOWN, IN_UP, IN_WHEEL, IN_KEY, IN_CHAR };
typedef struct { int type; float x, y; int key; wchar_t ch; } InEvent;   // x, y in pixels; key = SDL scancode / button / wheel step; IN_KEY: ch = SDL_Keymod
void in_capture(bool on);
bool in_captured(void);
int in_drain(InEvent *out, int max);
