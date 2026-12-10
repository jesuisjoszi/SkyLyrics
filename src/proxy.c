// SkyLyrics: SDL3 proxy that shows the lyrics of the song playing on the PC in the sky,
// around the player or as a line on screen, with styles, colour palettes and an in-game menu (Insert).
//
// Hytale loads SDL3.dll from its Client folder and takes all OpenGL through it. Every SDL
// export of this DLL is a PE forwarder to SDL3_real.dll (SDL3.def, tools/gen_exports.py);
// only SDL_GL_SwapWindow and SDL_GL_GetProcAddress have code here. Aurora Shaders'
// opengl32.dll sits below SDL, so both work together; every GL pointer we use comes from
// SDL, i.e. through Aurora when it is installed.
//
// Sky: the game's sky program is found by its fragment shader source (uStarsTexture);
// its uMVPMatrix is captured from glProgramUniformMatrix4fv or glUniformMatrix4fv, and right after each sky
// draw we draw one textured quad as a direction (w = 0), so it sits on the sky dome and
// is covered by terrain exactly like the sky. Screen line and menu: drawn at SwapWindow.
#include "skylyrics.h"
#include <stdbool.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

#define SL_VERSION "0.1.5"
#define SETTINGS_VERSION 3

// ---------------------------------------------------------------- SDL side
typedef void SDL_Window;
typedef void (*SDL_FunctionPointer)(void);
typedef bool (*PFN_SwapWindow)(SDL_Window *);
typedef SDL_FunctionPointer (*PFN_GetProcAddress)(const char *);
typedef bool (*PFN_GetWindowSizeInPixels)(SDL_Window *, int *, int *);

#ifdef _WIN32
static HMODULE g_self;
#define SL_REAL_FILE L"SDL3_real.dll"
#else
#define SL_REAL_FILE L"libSDL3.skylyrics-original.so"   // the game's own libSDL3.so, renamed by install.sh
#endif
static HMODULE g_real;
static PFN_SwapWindow r_SwapWindow;
static PFN_GetProcAddress r_GetProcAddress;
static PFN_GetWindowSizeInPixels r_GetWindowSizeInPixels;

// ---------------------------------------------------------------- log
static FILE *g_log;
static int g_logLines;

void sl_path(wchar_t *out, const wchar_t *file)
{
#ifdef _WIN32
    GetModuleFileNameW(g_self, out, MAX_PATH);
    wchar_t *slash = wcsrchr(out, L'\\');
#else
    Dl_info di;
    out[0] = 0;
    if (dladdr((void *)sl_path, &di) && di.dli_fname) MultiByteToWideChar(CP_UTF8, 0, di.dli_fname, -1, out, MAX_PATH);
    wchar_t *slash = wcsrchr(out, L'/');
#endif
    if (slash) slash[1] = 0;
    wcsncat(out, file, MAX_PATH - wcslen(out) - 1);
}

void sl_log(const char *fmt, ...)
{
    if (g_logLines >= 300) return;   // hard cap: never spam
    if (!g_log) {
        wchar_t path[MAX_PATH];
        sl_path(path, L"skylyrics.log");
        g_log = _wfopen(path, L"w");
        if (!g_log) return;
    }
    g_logLines++;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d ", t.wHour, t.wMinute, t.wSecond);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

// ---------------------------------------------------------------- texts (en / pl)
static bool g_pl, g_sysPl;   // menu in Polish / the system language is Polish
static void lang_apply(void);
#define TR(en, pl) (g_pl ? (pl) : (en))

// Stored by id in settings.ini, so the order may change.
enum { MODE_SKY, MODE_WORLD, MODE_SCREEN, MODE_OFF, MODE_COUNT };
static const wchar_t *MODE_IDS[MODE_COUNT] = { L"sky", L"world", L"screen", L"off" };
static const wchar_t *MODE_EN[MODE_COUNT] = { L"In the sky", L"Around you", L"On screen", L"Off" };
static const wchar_t *MODE_PL[MODE_COUNT] = { L"Na niebie", L"Przy graczu", L"Na ekranie", L"Wyłączone" };

// Styles: the shader switches on the index, so the order is part of the settings format.
// From WORD_FIRST on, every word is its own quad with its own time (word styles).
#define STYLE_COUNT 27
#define WORD_FIRST 14
static const wchar_t *STYLE_EN[STYLE_COUNT] = {
    L"Classic", L"Glow", L"Karaoke", L"Wave", L"Typewriter", L"Rainbow", L"Gradient",
    L"Neon", L"Shimmer", L"Arc", L"Pulse", L"Rise", L"Shadow", L"Aurora",
    L"Floating words", L"Word by word", L"Falling words", L"Assemble", L"Bouncing words",
    L"Spiral", L"Stairs", L"One word", L"Stack", L"Shaking words", L"Wavy words", L"Zoom in",
    L"Swinging words" };
static const wchar_t *STYLE_PL[STYLE_COUNT] = {
    L"Klasyczny", L"Poświata", L"Karaoke", L"Fala", L"Maszyna do pisania", L"Tęcza", L"Gradient",
    L"Neon", L"Połysk", L"Łuk", L"Puls", L"Wznoszenie", L"Cień", L"Zorza",
    L"Słowa w niebie", L"Słowo po słowie", L"Spadające słowa", L"Rozsypane", L"Skaczące słowa",
    L"Wir", L"Schody", L"Jedno słowo", L"Stos", L"Drżące słowa", L"Falujące słowa", L"Najazd",
    L"Kołyszące się słowa" };

#define PALETTE_COUNT 12   // plain palettes; then album (12), rainbow (13), synthwave (14), forest (15), own (16)
#define PAL_TOTAL 17
static const float PALETTES[PAL_TOTAL][6] = {   // main colour, accent colour
    { 1.00f, 1.00f, 1.00f, 0.70f, 0.82f, 1.00f },   // White
    { 1.00f, 0.75f, 0.35f, 1.00f, 0.35f, 0.55f },   // Sunset
    { 0.45f, 0.90f, 1.00f, 0.20f, 0.45f, 1.00f },   // Ocean
    { 0.40f, 1.00f, 0.70f, 0.65f, 0.40f, 1.00f },   // Aurora
    { 1.00f, 0.90f, 0.30f, 1.00f, 0.30f, 0.10f },   // Fire
    { 1.00f, 0.55f, 0.85f, 0.45f, 0.90f, 1.00f },   // Candy
    { 1.00f, 0.85f, 0.45f, 0.85f, 0.55f, 0.15f },   // Gold
    { 0.70f, 1.00f, 0.85f, 0.30f, 0.80f, 0.60f },   // Mint
    { 0.85f, 0.75f, 1.00f, 0.55f, 0.45f, 0.95f },   // Lavender
    { 1.00f, 0.70f, 0.75f, 0.90f, 0.30f, 0.40f },   // Rose
    { 0.85f, 0.95f, 1.00f, 0.50f, 0.75f, 1.00f },   // Ice
    { 0.80f, 1.00f, 0.40f, 0.30f, 0.90f, 0.30f },   // Lime
    { 1.00f, 1.00f, 1.00f, 0.70f, 0.82f, 1.00f },   // (album: g_album is used)
    { 1.00f, 1.00f, 1.00f, 1.00f, 0.60f, 0.90f },   // Rainbow: words get their own hue; this is for the rest
    { 1.00f, 0.45f, 0.85f, 0.30f, 0.90f, 1.00f },   // Synthwave
    { 0.70f, 0.92f, 0.45f, 0.95f, 0.75f, 0.35f },   // Forest
    { 1.00f, 1.00f, 1.00f, 1.00f, 1.00f, 1.00f },   // (own colour: made from S.hue)
};
#define PAL_OWN 16
#define PAL_RAINBOW 13
#define PAL_ALBUM PALETTE_COUNT   // colours taken from the album cover
static const wchar_t *PALETTE_EN[PAL_TOTAL] = {
    L"White", L"Sunset", L"Ocean", L"Aurora", L"Fire", L"Candy", L"Gold", L"Mint",
    L"Lavender", L"Rose", L"Ice", L"Lime", L"From the album cover", L"Rainbow (every word)", L"Synthwave", L"Forest", L"Own colour" };
static const wchar_t *PALETTE_PL[PAL_TOTAL] = {
    L"Biały", L"Zachód słońca", L"Ocean", L"Zorza", L"Ogień", L"Cukierek", L"Złoty", L"Miętowy",
    L"Lawenda", L"Róża", L"Lód", L"Limonka", L"Z okładki albumu", L"Tęcza (każde słowo)", L"Synthwave", L"Las", L"Własny kolor" };
static float g_album[6] = { 1, 1, 1, 0.70f, 0.82f, 1 };   // filled from the cover (album_update)

// Lyric fonts (Windows 10 / 11 ones, plus Hytale's Lexend / Noto Sans) and weights.
#define FONT_COUNT 20
#define FONT_PIXEL 13   // "Pixel": Lexend drawn PIXK times smaller without smoothing, then blown up into blocks
#define PIXK 6
static const wchar_t *FONTS[FONT_COUNT] = { L"Segoe UI", L"Bahnschrift", L"Georgia", L"Trebuchet MS", L"Arial",
    L"Impact", L"Segoe Print", L"Segoe Script", L"Comic Sans MS", L"Consolas", L"Gabriola",
    L"Lexend", L"Noto Sans", L"Pixel",   // Lexend / Noto Sans: Hytale's own, see fonts_load
    L"Ink Free", L"Lucida Handwriting", L"Palatino Linotype", L"Candara", L"Franklin Gothic Medium", L"Segoe UI Black" };
#define WEIGHT_COUNT 4
static const int WEIGHTS[WEIGHT_COUNT] = { FW_NORMAL, FW_SEMIBOLD, FW_BOLD, FW_BLACK };
static const wchar_t *WEIGHT_EN[WEIGHT_COUNT] = { L"Normal", L"Semibold", L"Bold", L"Extra bold" };
static const wchar_t *WEIGHT_PL[WEIGHT_COUNT] = { L"Normalna", L"Półgruba", L"Pogrubiona", L"Bardzo gruba" };

// Now-playing widget looks.
// Panel = layout x background x cover shape, each its own setting (old WidgetStyle is migrated).
enum { WLAY_TWO, WLAY_LINE, WLAY_COVER, WLAY_COUNT };
static const wchar_t *WLAY_EN[WLAY_COUNT] = { L"Title and artist", L"One line", L"Cover only" };
static const wchar_t *WLAY_PL[WLAY_COUNT] = { L"Tytuł i wykonawca", L"Jedna linijka", L"Sama okładka" };
enum { WBG_NONE, WBG_GLASS, WBG_CARD, WBG_COUNT };
static const wchar_t *WBG_EN[WBG_COUNT] = { L"None", L"Glass", L"Card" };
static const wchar_t *WBG_PL[WBG_COUNT] = { L"Brak", L"Szkło", L"Karta" };
enum { WSHAPE_SQUARE, WSHAPE_ROUND, WSHAPE_VINYL, WSHAPE_COUNT };
static const wchar_t *WSHAPE_EN[WSHAPE_COUNT] = { L"Rounded square", L"Circle", L"Vinyl record (turns)" };
static const wchar_t *WSHAPE_PL[WSHAPE_COUNT] = { L"Zaokrąglony kwadrat", L"Koło", L"Płyta winylowa (kręci się)" };
#define WEQ_COUNT 4   // equaliser bars
static const wchar_t *WEQ_EN[WEQ_COUNT] = { L"Off", L"Green", L"Cover colour", L"White" };
static const wchar_t *WEQ_PL[WEQ_COUNT] = { L"Wyłączone", L"Zielone", L"Kolor okładki", L"Białe" };
#define WANIM_COUNT 4   // how the panel comes in when a song starts
static const wchar_t *WANIM_EN[WANIM_COUNT] = { L"None", L"Fade in", L"Slide in from the edge", L"Pop" };
static const wchar_t *WANIM_PL[WANIM_COUNT] = { L"Brak", L"Pojawia się", L"Wjeżdża z boku", L"Wyskakuje" };
#define WSHOW_COUNT 2
#define WSHOW_MS 8000.0
static const wchar_t *WSHOW_EN[WSHOW_COUNT] = { L"Always", L"For a moment when a song starts" };
static const wchar_t *WSHOW_PL[WSHOW_COUNT] = { L"Zawsze", L"Chwilę po starcie utworu" };

// Lyrics outside a world (main menu, loading screens): off by default, with their own looks.
// style, next line, background, background opacity, height from the top (%), size (%); -1 = your settings.
#define LOBBY_COUNT 5
static const int LOBBY[LOBBY_COUNT][6] = {
    { 0, 1, 1, 55, 86, 80 },       // Subtitles
    { 2, 1, 1, 50, 82, 100 },      // Karaoke
    { 1, 0, 0, 45, 50, 170 },      // Big, in the middle
    { 7, 1, 0, 45, 78, 120 },      // Neon
    { -1 },                        // like in the game
};
static const wchar_t *LOBBY_EN[LOBBY_COUNT] = { L"Subtitles", L"Karaoke", L"Big, in the middle", L"Neon", L"Like in the game" };
#define UPDATE_COUNT 3
static const wchar_t *UPDATE_EN[UPDATE_COUNT] = { L"Off", L"Only tell me", L"Install by itself" };
static const wchar_t *UPDATE_PL[UPDATE_COUNT] = { L"Wył.", L"Tylko powiedz", L"Instaluj sam" };
static const wchar_t *LOBBY_PL[LOBBY_COUNT] = { L"Napisy na dole", L"Karaoke", L"Duży, na środku", L"Neon", L"Jak w grze" };

// "Around you" placement and how the line follows the view.
#define PLACE_COUNT 6
static const wchar_t *PLACE_EN[PLACE_COUNT] = { L"Ahead", L"Left and right in turn", L"Left", L"Right", L"Random side", L"Left, ahead, right" };
static const wchar_t *PLACE_PL[PLACE_COUNT] = { L"Na wprost", L"Na zmianę lewo i prawo", L"Po lewej", L"Po prawej", L"Losowo", L"Lewo, środek, prawo" };
#define FOLLOW_COUNT 4
#define FOLLOW_WORLD 3   // each line stays where it appeared; you can walk past it
static const wchar_t *FOLLOW_EN[FOLLOW_COUNT] = { L"Locked in view", L"Glides after you", L"Stays until you look away",
    L"Stays in the world" };
static const wchar_t *FOLLOW_PL[FOLLOW_COUNT] = { L"Przyklejony do widoku", L"Płynie za tobą", L"Zostaje, aż odwrócisz wzrok",
    L"Zostaje w świecie" };

// Long lines: one row, or broken into rows under each other (narrow / wide rows).
#define WRAP_COUNT 3
static const wchar_t *WRAP_EN[WRAP_COUNT] = { L"One line", L"Rows, narrow", L"Rows, wide" };
static const wchar_t *WRAP_PL[WRAP_COUNT] = { L"Jedna linijka", L"Wiersze, wąskie", L"Wiersze, szerokie" };
// Particles rising around the text.
#define PARTS_COUNT 9
static const wchar_t *PARTS_EN[PARTS_COUNT] = { L"Off", L"Notes", L"Stars", L"Notes and stars", L"Hearts",
    L"Sparkles", L"Confetti", L"Snow", L"Everything" };
static const wchar_t *PARTS_PL[PARTS_COUNT] = { L"Wyłączone", L"Nutki", L"Gwiazdki", L"Nutki i gwiazdki", L"Serduszka",
    L"Iskierki", L"Konfetti", L"Śnieg", L"Wszystko" };
// Line animation: how a line comes in, goes out and moves while it shows. 0 = as before.
#define ENTER_COUNT 9
#define ENTER_LETTERS 7
static const wchar_t *ENTER_EN[ENTER_COUNT] = { L"Style's own", L"Fade up", L"Pop", L"Zoom in", L"Drop", L"Swirl",
    L"Slide in", L"Letter by letter", L"Random" };
static const wchar_t *ENTER_PL[ENTER_COUNT] = { L"Jak w stylu", L"Wyłonienie z dołu", L"Wyskok", L"Przybliżenie", L"Spadek",
    L"Wir", L"Wjazd z boku", L"Litera po literze", L"Losowo" };
#define EXIT_COUNT 9
#define EXIT_BACKSPACE 6
#define EXIT_DISSOLVE 7
static const wchar_t *EXIT_EN[EXIT_COUNT] = { L"None", L"Fade", L"Float away", L"Fall away", L"Shrink", L"Grow and fade",
    L"Backspace", L"Dissolve", L"Random" };
static const wchar_t *EXIT_PL[EXIT_COUNT] = { L"Brak", L"Zanikanie", L"Odlot w górę", L"Opadanie", L"Kurczenie",
    L"Rozrost i zanik", L"Kasowanie", L"Rozsypanie", L"Losowo" };
#define MOTION_COUNT 7
#define MOTION_WAVE 4
static const wchar_t *MOTION_EN[MOTION_COUNT] = { L"None", L"Float", L"Sway", L"Breathe", L"Wave", L"Bounce", L"Shake" };
static const wchar_t *MOTION_PL[MOTION_COUNT] = { L"Brak", L"Unoszenie", L"Kołysanie", L"Oddech", L"Fala", L"Podskoki", L"Drżenie" };
// Colour fill: one colour, main -> accent across / down the line, a new colour for every line.
#define FILL_COUNT 4
#define FILL_LINE 3
static const wchar_t *FILL_EN[FILL_COUNT] = { L"One colour", L"Horizontal gradient", L"Vertical gradient", L"New colour every line" };
static const wchar_t *FILL_PL[FILL_COUNT] = { L"Jeden kolor", L"Gradient poziomy", L"Gradient pionowy", L"Nowy kolor co linijkę" };
// When the music pauses: lyrics hidden (as before), the line kept, or kept dimmed.
#define PAUSE_COUNT 3
static const wchar_t *PAUSE_EN[PAUSE_COUNT] = { L"Hide the lyrics", L"Keep the line", L"Keep it, dimmed" };
static const wchar_t *PAUSE_PL[PAUSE_COUNT] = { L"Ukryj tekst", L"Zostaw linijkę", L"Zostaw, przygaszoną" };
// On the screen: where the line sits across.
#define SIDE_COUNT 4
static const wchar_t *SIDE_EN[SIDE_COUNT] = { L"Centre", L"Left and right in turn", L"Left", L"Right" };
static const wchar_t *SIDE_PL[SIDE_COUNT] = { L"Na środku", L"Na zmianę lewo i prawo", L"Po lewej", L"Po prawej" };
// Sky text and the game's cloud pass: Auto = in front when Aurora Shaders' volumetric clouds are in.
#define CLOUDS_COUNT 3
static const wchar_t *CLOUDS_EN[CLOUDS_COUNT] = { L"Auto", L"Behind the clouds", L"In front of the clouds" };
static const wchar_t *CLOUDS_PL[CLOUDS_COUNT] = { L"Automatycznie", L"Za chmurami", L"Przed chmurami" };
// Moment effects: one-off bursts when a word is sung or a new line starts.
#define MOMENT_COUNT 6
static const wchar_t *MOMENT_EN[MOMENT_COUNT] = { L"Off", L"Word sparks", L"Note burst", L"Shooting star", L"Firework", L"All of them" };
static const wchar_t *MOMENT_PL[MOMENT_COUNT] = { L"Wył.", L"Iskry ze słów", L"Wybuch nutek", L"Spadająca gwiazda", L"Fajerwerk", L"Wszystkie" };
// Glow / outline colours and outline width.
#define GLOWC_COUNT 4
static const wchar_t *GLOWC_EN[GLOWC_COUNT] = { L"Accent colour", L"Main colour", L"White", L"Dark shadow" };
static const wchar_t *GLOWC_PL[GLOWC_COUNT] = { L"Kolor dodatkowy", L"Kolor główny", L"Biały", L"Ciemny cień" };
#define OUTLINE_COUNT 4
static const float OUTLINE_W[OUTLINE_COUNT] = { 3.0f, 2.0f, 3.0f, 5.0f };   // texels; Normal = the old look, Off keeps neon's rim
static const wchar_t *OUTLINE_EN[OUTLINE_COUNT] = { L"Off", L"Thin", L"Normal", L"Thick" };
static const wchar_t *OUTLINE_PL[OUTLINE_COUNT] = { L"Wył.", L"Cienki", L"Normalny", L"Gruby" };
#define OUTC_COUNT 4
static const wchar_t *OUTC_EN[OUTC_COUNT] = { L"Black", L"White", L"Accent colour", L"Darker main colour" };
static const wchar_t *OUTC_PL[OUTC_COUNT] = { L"Czarny", L"Biały", L"Kolor dodatkowy", L"Ciemniejszy główny" };

// Ready-made looks: style, palette, next line, background, background opacity, brightness.
// Placement, timing and the widget stay as they are. 0 = own settings.
// Then font (FONTS index), weight, capitals.
#define PRESET_COUNT 13
static const int PRESETS[PRESET_COUNT][9] = {
    { 0 },
    { 0, 0, 1, 1, 40, 100, 0, 1, 0 },     // Clean
    { 7, 5, 1, 0, 45, 150, 1, 2, 0 },     // Neon
    { 15, 0, 0, 1, 60, 120, 0, 3, 1 },    // Music video
    { 2, 6, 1, 1, 50, 120, 0, 2, 0 },     // Karaoke
    { 6, 1, 1, 0, 45, 130, 2, 2, 0 },     // Sunset
    { 13, 3, 0, 0, 45, 160, 0, 1, 0 },    // Aurora
    { 4, 11, 1, 1, 70, 110, 9, 2, 0 },    // Retro
    { 14, 8, 0, 0, 45, 130, 7, 0, 0 },    // Dreamy
    { 10, 4, 0, 0, 45, 140, 3, 2, 0 },    // Campfire
    { 21, 0, 0, 0, 45, 130, 5, 0, 1 },    // Poster
    { 8, 10, 1, 1, 35, 120, 1, 1, 0 },    // Frost
    { 17, 7, 0, 0, 45, 130, 0, 2, 0 },    // Scattered
};
static const wchar_t *PRESET_EN[PRESET_COUNT] = { L"Your own look", L"Clean", L"Neon", L"Music video", L"Karaoke",
    L"Sunset", L"Aurora", L"Retro", L"Dreamy", L"Campfire", L"Poster", L"Frost", L"Scattered" };
static const wchar_t *PRESET_PL[PRESET_COUNT] = { L"Twój własny wygląd", L"Czysty", L"Neon", L"Teledysk", L"Karaoke",
    L"Zachód słońca", L"Zorza", L"Retro", L"Marzenie", L"Ognisko", L"Plakat", L"Szron", L"Rozsypane" };

// ---------------------------------------------------------------- settings
static struct {
    int mode, style, palette, menuKey, toggleKey, earlierKey, laterKey, offsetMs;
    int skyElevation, skySize, skyBrightness, screenY, screenSize;
    int worldDistance, worldHeight, worldSize, worldWalls;   // height in 0.1 blocks
    int nextLine, background, bgOpacity, widget, widgetCorner, widgetSize, widgetCover;
    int fontId, fontWeight, caps, widgetProgress, widgetX, widgetY, lobby, lobbyLook, widgetLayout, widgetBg, widgetShape, preset, worldPlace, worldSpread, worldFollow, worldFollowSpeed, worldFloat, worldKeep, wrap, particles, worldOld, updates, pulse, lang, breaks, titleCard, hue, ownRgb, worldRun;
    int enterFx, exitFx, motion, motionAmt, moment, italic, spacing, glow, glowCol, outline, outlineCol, fill, pauseShow, screenSide, clouds, widgetEq, widgetAnim, widgetShow;
    wchar_t font[64];
} S;
static wchar_t g_ini[MAX_PATH];
// Preset list: 0..4 = my presets (whole settings, presets\presetN.ini), 5.. = ready-made looks
// (PRESETS[1..]), -1 = changed by hand since. g_saveTo: the save row (-1 = nothing pressed).
static int g_pick = -1, g_saveTo = -1;
#define NAME_MAX 24
static wchar_t g_presetName[5][NAME_MAX + 1];   // own names of my presets ("" = "My preset N")
static wchar_t g_nameBuf[NAME_MAX + 1];         // the name field in the menu
static int *g_textFocus;                        // text field being typed in (&g_nameRow / &g_hexRow), NULL = none
static wchar_t g_hexBuf[8];                     // the colour code field while typing ("#RRGGBB")
#define CODE_FIELD 255
static wchar_t g_codeBuf[CODE_FIELD + 1];       // the preset code field ("SL1-...")

static int hue_rgb(int deg)   // the hue slider's colour (lightened, readable on the sky) as 0xRRGGBB
{
    int c = 0;
    for (int i = 0; i < 3; i++) {
        float v = fabsf(fmodf(deg / 360.0f + (i == 0 ? 0.0f : i == 1 ? 2.0f / 3.0f : 1.0f / 3.0f) + 10.0f, 1.0f) * 6.0f - 3.0f) - 1.0f;
        v = 0.3f + 0.7f * (v < 0 ? 0 : v > 1 ? 1 : v);
        c = c << 8 | (int)(v * 255 + 0.5f);
    }
    return c;
}

static int rgb_hue(int c)   // hue of 0xRRGGBB in degrees (grey: 0)
{
    float r = (c >> 16 & 255) / 255.0f, g = (c >> 8 & 255) / 255.0f, b = (c & 255) / 255.0f;
    float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), d = mx - mn, h;
    if (d < 1e-4f) return 0;
    h = mx == r ? fmodf((g - b) / d + 6, 6) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4;
    return (int)(h * 60 + 0.5f) % 360;
}

static int parse_hex(const wchar_t *t)   // "#RGB" / "#RRGGBB", # optional; -1 = not a colour
{
    if (*t == L'#') t++;
    int n = (int)wcslen(t), c = 0;
    if (n != 3 && n != 6) return -1;
    for (int i = 0; i < n; i++) {
        int d = t[i] >= L'0' && t[i] <= L'9' ? t[i] - L'0' : t[i] >= L'a' && t[i] <= L'f' ? t[i] - L'a' + 10 :
                t[i] >= L'A' && t[i] <= L'F' ? t[i] - L'A' + 10 : -1;
        if (d < 0) return -1;
        c = n == 3 ? c << 8 | d * 17 : c << 4 | d;
    }
    return c;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static int ini_int(const wchar_t *key, int def, int lo, int hi)
{
    wchar_t s[24];   // read as text: GetPrivateProfileInt may turn negative values into 0
    GetPrivateProfileStringW(L"SkyLyrics", key, L"", s, 24, g_ini);
    return clampi(s[0] ? (int)wcstol(s, NULL, 10) : def, lo, hi);
}

static void ini_put(const wchar_t *key, int v)
{
    wchar_t s[16];
    _snwprintf(s, 16, L"%d", v);
    s[15] = 0;
    WritePrivateProfileStringW(L"SkyLyrics", key, s, g_ini);
}

static void settings_save(void)
{
    WritePrivateProfileStringW(L"SkyLyrics", L"Mode", MODE_IDS[S.mode], g_ini);
    ini_put(L"Style", S.style);
    ini_put(L"Palette", S.palette);
    ini_put(L"OffsetMs", S.offsetMs);
    ini_put(L"SkyElevation", S.skyElevation);
    ini_put(L"SkySize", S.skySize);
    ini_put(L"SkyBrightness", S.skyBrightness);
    ini_put(L"ScreenY", S.screenY);
    ini_put(L"ScreenSize", S.screenSize);
    ini_put(L"WorldDistance", S.worldDistance);
    ini_put(L"WorldHeight", S.worldHeight);
    ini_put(L"WorldSize", S.worldSize);
    ini_put(L"WorldThroughWalls", S.worldWalls);
    ini_put(L"NextLine", S.nextLine);
    ini_put(L"Background", S.background);
    ini_put(L"BackgroundOpacity", S.bgOpacity);
    ini_put(L"Widget", S.widget);
    ini_put(L"WidgetCorner", S.widgetCorner);
    ini_put(L"WidgetX", S.widgetX);
    ini_put(L"FontWeight", S.fontWeight);
    ini_put(L"Capitals", S.caps);
    ini_put(L"WidgetProgress", S.widgetProgress);
    ini_put(L"WidgetY", S.widgetY);
    ini_put(L"WidgetSize", S.widgetSize);
    ini_put(L"WidgetCover", S.widgetCover);
    ini_put(L"WidgetLayout", S.widgetLayout);
    ini_put(L"WidgetBackground", S.widgetBg);
    ini_put(L"WidgetCoverShape", S.widgetShape);
    ini_put(L"WidgetEqualiser", S.widgetEq);
    ini_put(L"WidgetAnimation", S.widgetAnim);
    ini_put(L"WidgetShow", S.widgetShow);
    ini_put(L"MenuLyrics", S.lobby);
    ini_put(L"MenuLyricsLook", S.lobbyLook);
    ini_put(L"Preset", S.preset);
    ini_put(L"WorldPlacement", S.worldPlace);
    ini_put(L"WorldSideAngle", S.worldSpread);
    ini_put(L"WorldSideLines", S.worldRun);
    ini_put(L"WorldFollow", S.worldFollow);
    ini_put(L"WorldFollowSpeed", S.worldFollowSpeed);
    ini_put(L"WorldFloat", S.worldFloat);
    ini_put(L"WorldKeepInView", S.worldKeep);
    ini_put(L"LineWrap", S.wrap);
    ini_put(L"Particles", S.particles);
    ini_put(L"WorldOldLineMs", S.worldOld);
    ini_put(L"AutoUpdate", S.updates);
    ini_put(L"MusicPulse", S.pulse);
    ini_put(L"Language", S.lang);
    ini_put(L"BreakCountdown", S.breaks);
    ini_put(L"SongTitle", S.titleCard);
    ini_put(L"OwnColourHue", S.hue);
    ini_put(L"OwnColour", S.ownRgb);
    ini_put(L"Entrance", S.enterFx);
    ini_put(L"Exit", S.exitFx);
    ini_put(L"Motion", S.motion);
    ini_put(L"MotionStrength", S.motionAmt);
    ini_put(L"MomentEffect", S.moment);
    ini_put(L"Italic", S.italic);
    ini_put(L"LetterSpacing", S.spacing);
    ini_put(L"Glow", S.glow);
    ini_put(L"GlowColour", S.glowCol);
    ini_put(L"Outline", S.outline);
    ini_put(L"OutlineColour", S.outlineCol);
    ini_put(L"ColourFill", S.fill);
    ini_put(L"WhenPaused", S.pauseShow);
    ini_put(L"ScreenSide", S.screenSide);
    ini_put(L"SkyClouds", S.clouds);
    ini_put(L"PresetPick", g_pick);
    ini_put(L"MenuKey", S.menuKey);
    ini_put(L"ToggleKey", S.toggleKey);
    ini_put(L"EarlierKey", S.earlierKey);
    ini_put(L"LaterKey", S.laterKey);
    WritePrivateProfileStringW(L"SkyLyrics", L"Font", S.font, g_ini);
    ini_put(L"Version", SETTINGS_VERSION);
}

// Lexend / Noto Sans come with the game (Client/Data/Shared/UI/Fonts): used from there, private
// to this process, never copied.
static void fonts_load(void)
{
#ifdef _WIN32
#define SL_FONT_DIR L"Data\\Shared\\UI\\Fonts\\"
#else
#define SL_FONT_DIR L"Data/Shared/UI/Fonts/"
#endif
    static const wchar_t *files[2] = { SL_FONT_DIR L"Lexend-Bold.ttf", SL_FONT_DIR L"NotoSans-Bold.ttf" };
    int ok = 0;
    for (int i = 0; i < 2; i++) {
        wchar_t path[MAX_PATH];
        sl_path(path, files[i]);
        ok += AddFontResourceExW(path, FR_PRIVATE, 0) > 0;
    }
    sl_log("game fonts loaded: %d of 2", ok);
}

#ifdef _WIN32
#define SL_SEP L"\\"
#else
#define SL_SEP L"/"
#endif
#define MYPRESET_COUNT 5
static wchar_t g_dir[MAX_PATH], g_songIni[MAX_PATH];   // %LOCALAPPDATA%\SkyLyrics (Linux ~/.config/skylyrics)
static bool g_slotUsed[MYPRESET_COUNT];
static void settings_read(void);

// "New" dots on settings added lately (and their tabs), for the first NEWS_OPENS menu opens.
// Bump NEWS_ID and refill NEW_ROWS when new settings come.
#define NEWS_ID 4
#define NEWS_OPENS 5
static int g_newsOpens;   // menu opens since this news came (settings.ini NewsOpens)

static void news_opened(void)
{
    if (g_newsOpens > NEWS_OPENS) return;
    g_newsOpens++;
    ini_put(L"NewsOpens", g_newsOpens);
}

static void my_preset_path(wchar_t *out, int slot)
{
    _snwprintf(out, MAX_PATH, L"%ls" SL_SEP L"presets" SL_SEP L"preset%d.ini", g_dir, slot + 1);
    out[MAX_PATH - 1] = 0;
}

static bool file_exists(const wchar_t *path)
{
    FILE *f = _wfopen(path, L"rb");
    if (f) fclose(f);
    return f != NULL;
}

static bool my_preset_exists(int slot)
{
    wchar_t path[MAX_PATH];
    my_preset_path(path, slot);
    return file_exists(path);
}

static void make_dir(const wchar_t *path)
{
#ifdef _WIN32
    CreateDirectoryW(path, NULL);
#else
    char p8[MAX_PATH * 4];
    sl_utf8(path, -1, p8, sizeof p8);
    mkdir(p8, 0755);
#endif
}

static void settings_load(void)
{
#ifdef _WIN32
    wchar_t dir[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH);
    if (!n || n >= MAX_PATH - 40) wcscpy(dir, L".");
    _snwprintf(g_ini, MAX_PATH, L"%ls\\SkyLyrics", dir);
    CreateDirectoryW(g_ini, NULL);
    wcsncat(g_ini, L"\\settings.ini", MAX_PATH - wcslen(g_ini) - 1);
#else
    // ~/.config/skylyrics/settings.ini (XDG_CONFIG_HOME when set)
    const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    char dir[MAX_PATH];
    if (xdg && xdg[0]) snprintf(dir, sizeof dir, "%s/skylyrics", xdg);
    else snprintf(dir, sizeof dir, "%s/.config/skylyrics", home ? home : ".");
    char *cut = strrchr(dir, '/');
    if (cut) { *cut = 0; mkdir(dir, 0755); *cut = '/'; }
    mkdir(dir, 0755);
    strncat(dir, "/settings.ini", sizeof dir - strlen(dir) - 1);
    MultiByteToWideChar(CP_UTF8, 0, dir, -1, g_ini, MAX_PATH);
#endif
    wcscpy(g_dir, g_ini);
    wchar_t *sep = wcsrchr(g_dir, SL_SEP[0]);
    if (sep) *sep = 0;
    _snwprintf(g_songIni, MAX_PATH, L"%ls" SL_SEP L"song-timing.ini", g_dir);
    g_songIni[MAX_PATH - 1] = 0;
    settings_read();
    g_pick = ini_int(L"PresetPick", -1, -1, MYPRESET_COUNT + PRESET_COUNT - 2);
    for (int i = 0; i < MYPRESET_COUNT; i++) {
        g_slotUsed[i] = my_preset_exists(i);
        wchar_t path[MAX_PATH];
        my_preset_path(path, i);
        GetPrivateProfileStringW(L"SkyLyrics", L"PresetName", L"", g_presetName[i], NAME_MAX + 1, path);
    }
    if (g_pick >= 0 && g_pick < MYPRESET_COUNT) wcscpy(g_nameBuf, g_presetName[g_pick]);
    if (ini_int(L"NewsId", 0, 0, 1000000) == NEWS_ID) g_newsOpens = ini_int(L"NewsOpens", 0, 0, 1000);
    else {   // new things since the last start: show the dots again
        g_newsOpens = 0;
        ini_put(L"NewsId", NEWS_ID);
        ini_put(L"NewsOpens", 0);
    }
    settings_save();   // writes missing keys and the v2 migration
    fonts_load();
    sl_log("settings: %ls (mode %ls, style %d, palette %d)", g_ini, MODE_IDS[S.mode], S.style, S.palette);
}

// Every setting from g_ini (settings.ini, or a saved preset while loading one).
static void settings_read(void)
{
    int version = ini_int(L"Version", 1, 0, 1000);
    wchar_t mode[16];
    GetPrivateProfileStringW(L"SkyLyrics", L"Mode", L"sky", mode, 16, g_ini);
    S.mode = MODE_SKY;
    for (int i = 0; i < MODE_COUNT; i++) if (!_wcsicmp(mode, MODE_IDS[i])) S.mode = i;
    S.style = ini_int(L"Style", 0, 0, STYLE_COUNT - 1);
    S.palette = ini_int(L"Palette", 0, 0, PAL_TOTAL - 1);
    S.menuKey = ini_int(L"MenuKey", VK_INSERT, 1, 254);
    // Virtual-key codes; 0 = off. v1 (0.1.0) bound F7/F8/F9, which Hytale uses itself.
    S.toggleKey = version < 2 ? 0 : ini_int(L"ToggleKey", 0, 0, 254);
    S.earlierKey = version < 2 ? 0 : ini_int(L"EarlierKey", 0, 0, 254);
    S.laterKey = version < 2 ? 0 : ini_int(L"LaterKey", 0, 0, 254);
    S.offsetMs = ini_int(L"OffsetMs", 0, -5000, 5000);
    S.skyElevation = ini_int(L"SkyElevation", 30, 5, 80);
    S.skySize = ini_int(L"SkySize", 100, 25, 300);
    S.skyBrightness = ini_int(L"SkyBrightness", 150, 25, 400);
    S.screenY = ini_int(L"ScreenY", 85, 5, 95);
    S.screenSize = ini_int(L"ScreenSize", 100, 25, 300);
    S.worldDistance = ini_int(L"WorldDistance", 7, 2, 30);
    S.worldHeight = ini_int(L"WorldHeight", 15, -30, 60);
    S.worldSize = ini_int(L"WorldSize", 100, 25, 300);
    S.worldWalls = ini_int(L"WorldThroughWalls", 0, 0, 1);
    S.nextLine = ini_int(L"NextLine", 1, 0, 1);
    S.preset = ini_int(L"Preset", 0, 0, PRESET_COUNT - 1);
    S.worldPlace = ini_int(L"WorldPlacement", 1, 0, PLACE_COUNT - 1);
    S.worldSpread = ini_int(L"WorldSideAngle", 35, 10, 80);
    S.worldRun = ini_int(L"WorldSideLines", 1, 1, 10);
    S.worldFollow = ini_int(L"WorldFollow", 1, 0, FOLLOW_COUNT - 1);
    S.worldFollowSpeed = ini_int(L"WorldFollowSpeed", 30, 1, 100);
    S.worldFloat = ini_int(L"WorldFloat", 1, 0, 1);
    S.worldKeep = ini_int(L"WorldKeepInView", 1, 0, 1);
    S.wrap = ini_int(L"LineWrap", 1, 0, WRAP_COUNT - 1);
    S.particles = ini_int(L"Particles", 3, 0, PARTS_COUNT - 1);
    S.enterFx = ini_int(L"Entrance", 0, 0, ENTER_COUNT - 1);
    S.exitFx = ini_int(L"Exit", 0, 0, EXIT_COUNT - 1);
    S.motion = ini_int(L"Motion", 0, 0, MOTION_COUNT - 1);
    S.motionAmt = ini_int(L"MotionStrength", 100, 10, 200);
    S.moment = ini_int(L"MomentEffect", 0, 0, MOMENT_COUNT - 1);
    S.italic = ini_int(L"Italic", 0, 0, 1);
    S.spacing = ini_int(L"LetterSpacing", 0, -10, 40);
    S.glow = ini_int(L"Glow", 0, 0, 100);
    S.glowCol = ini_int(L"GlowColour", 0, 0, GLOWC_COUNT - 1);
    S.outline = ini_int(L"Outline", 2, 0, OUTLINE_COUNT - 1);
    S.outlineCol = ini_int(L"OutlineColour", 0, 0, OUTC_COUNT - 1);
    S.fill = ini_int(L"ColourFill", 0, 0, FILL_COUNT - 1);
    S.pauseShow = ini_int(L"WhenPaused", 0, 0, PAUSE_COUNT - 1);
    S.screenSide = ini_int(L"ScreenSide", 0, 0, SIDE_COUNT - 1);
    S.clouds = ini_int(L"SkyClouds", 0, 0, CLOUDS_COUNT - 1);
    S.worldOld = ini_int(L"WorldOldLineMs", 1000, 0, 10000);
    // Install by itself unless turned off: players should never be stuck on an old SkyLyrics.
    // Settings before v3 saved the old default (Off) without anyone choosing it: switched on once.
    S.updates = version < 3 ? 2 : ini_int(L"AutoUpdate", 2, 0, UPDATE_COUNT - 1);
    S.background = ini_int(L"Background", 0, 0, 1);
    S.bgOpacity = ini_int(L"BackgroundOpacity", 45, 10, 90);
    S.widget = ini_int(L"Widget", 1, 0, 1);
    S.widgetCorner = ini_int(L"WidgetCorner", 0, 0, 4);   // 4 = dragged by hand (WidgetX / WidgetY)
    S.widgetX = ini_int(L"WidgetX", 0, 0, 1000);
    S.fontWeight = ini_int(L"FontWeight", 1, 0, WEIGHT_COUNT - 1);
    S.caps = ini_int(L"Capitals", 0, 0, 1);
    S.widgetProgress = ini_int(L"WidgetProgress", 1, 0, 1);
    // Font: a name from FONTS (older versions wrote "Segoe UI Semibold" = Segoe UI, semibold).
    GetPrivateProfileStringW(L"SkyLyrics", L"Font", L"Segoe UI Semibold", S.font, 64, g_ini);
    S.fontId = 0;
    for (int i = 0; i < FONT_COUNT; i++) if (!_wcsicmp(S.font, FONTS[i])) S.fontId = i;
    S.widgetY = ini_int(L"WidgetY", 0, 0, 1000);   // share of the free space, 1000 = right / bottom edge
    S.widgetSize = ini_int(L"WidgetSize", 100, 50, 200);
    S.widgetCover = ini_int(L"WidgetCover", 1, 0, 1);
    S.widgetLayout = ini_int(L"WidgetLayout", -1, -1, WLAY_COUNT - 1);
    S.widgetBg = ini_int(L"WidgetBackground", 0, 0, WBG_COUNT - 1);
    S.widgetShape = ini_int(L"WidgetCoverShape", 0, 0, WSHAPE_COUNT - 1);
    if (S.widgetLayout < 0) {   // migrate WidgetStyle: 0 minimal, 1 glass, 2 card, 3 one line (4, 5 never released)
        static const signed char lay[6] = { 0, 0, 0, 1, 2, 0 }, bg[6] = { 0, 1, 2, 0, 0, 1 }, sh[6] = { 0, 0, 0, 0, 0, 2 };
        int old = ini_int(L"WidgetStyle", 0, 0, 5);
        S.widgetLayout = lay[old]; S.widgetBg = bg[old]; S.widgetShape = sh[old];
    }
    S.widgetEq = ini_int(L"WidgetEqualiser", 1, 0, WEQ_COUNT - 1);
    S.widgetAnim = ini_int(L"WidgetAnimation", 1, 0, WANIM_COUNT - 1);
    S.widgetShow = ini_int(L"WidgetShow", 0, 0, WSHOW_COUNT - 1);
    S.lobby = ini_int(L"MenuLyrics", 0, 0, 1);
    S.lobbyLook = ini_int(L"MenuLyricsLook", 0, 0, LOBBY_COUNT - 1);
    S.pulse = ini_int(L"MusicPulse", 0, 0, 100);
    S.lang = ini_int(L"Language", 0, 0, 2);
    S.breaks = ini_int(L"BreakCountdown", 1, 0, 1);
    S.titleCard = ini_int(L"SongTitle", 1, 0, 1);
    S.hue = ini_int(L"OwnColourHue", 200, 0, 359);
    S.ownRgb = ini_int(L"OwnColour", -1, -1, 0xFFFFFF);   // -1: not set yet, made from the hue
}

// ---------------------------------------------------------------- GL
typedef unsigned int GLenum, GLuint, GLbitfield;
typedef int GLint, GLsizei;
typedef unsigned char GLboolean;
typedef float GLfloat;
typedef char GLchar;

#define GL_TRIANGLE_STRIP 0x0005
#define GL_ONE 1
#define GL_ZERO 0
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_GREATER 0x0204
#define GL_GEQUAL 0x0206
#define GL_CULL_FACE 0x0B44
#define GL_DEPTH_TEST 0x0B71
#define GL_DEPTH_WRITEMASK 0x0B72
#define GL_DEPTH_FUNC 0x0B74
#define GL_STENCIL_TEST 0x0B90
#define GL_VIEWPORT 0x0BA2
#define GL_BLEND 0x0BE2
#define GL_SCISSOR_BOX 0x0C10
#define GL_SCISSOR_TEST 0x0C11
#define GL_COLOR_WRITEMASK 0x0C23
#define GL_UNPACK_ROW_LENGTH 0x0CF2
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_TEXTURE_2D 0x0DE1
#define GL_UNSIGNED_BYTE 0x1401
#define GL_LINEAR 0x2601
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_FUNC_ADD 0x8006
#define GL_BLEND_EQUATION_RGB 0x8009
#define GL_TEXTURE_BINDING_2D 0x8069
#define GL_BGRA 0x80E1
#define GL_BLEND_DST_RGB 0x80C8
#define GL_BLEND_SRC_RGB 0x80C9
#define GL_BLEND_DST_ALPHA 0x80CA
#define GL_BLEND_SRC_ALPHA 0x80CB
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_RG 0x8227
#define GL_RG8 0x822B
#define GL_RGBA8 0x8058
#define GL_TEXTURE0 0x84C0
#define GL_ACTIVE_TEXTURE 0x84E0
#define GL_VERTEX_ARRAY_BINDING 0x85B5
#define GL_BLEND_EQUATION_ALPHA 0x883D
#define GL_PIXEL_UNPACK_BUFFER 0x88EC
#define GL_PIXEL_UNPACK_BUFFER_BINDING 0x88EF
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_CURRENT_PROGRAM 0x8B8D
#define GL_SAMPLER_BINDING 0x8919
#define GL_DRAW_FRAMEBUFFER_BINDING 0x8CA6
#define GL_DRAW_FRAMEBUFFER 0x8CA9

#define GL_FUNCS(X) \
    X(void, glShaderSource, (GLuint, GLsizei, const GLchar *const *, const GLint *)) \
    X(void, glAttachShader, (GLuint, GLuint)) \
    X(GLint, glGetUniformLocation, (GLuint, const GLchar *)) \
    X(void, glProgramUniformMatrix4fv, (GLuint, GLint, GLsizei, GLboolean, const GLfloat *)) \
    X(void, glProgramUniform3fv, (GLuint, GLint, GLsizei, const GLfloat *)) \
    X(void, glProgramUniform3f, (GLuint, GLint, GLfloat, GLfloat, GLfloat)) \
    X(void, glUniform3fv, (GLint, GLsizei, const GLfloat *)) \
    X(void, glUseProgram, (GLuint)) \
    X(void, glDrawElements, (GLenum, GLsizei, GLenum, const void *)) \
    X(void, glDrawArrays, (GLenum, GLint, GLsizei)) \
    X(GLuint, glCreateShader, (GLenum)) \
    X(void, glCompileShader, (GLuint)) \
    X(void, glGetShaderiv, (GLuint, GLenum, GLint *)) \
    X(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *)) \
    X(GLuint, glCreateProgram, (void)) \
    X(void, glLinkProgram, (GLuint)) \
    X(void, glGetProgramiv, (GLuint, GLenum, GLint *)) \
    X(void, glGetProgramInfoLog, (GLuint, GLsizei, GLsizei *, GLchar *)) \
    X(void, glUniform1i, (GLint, GLint)) \
    X(void, glUniform1f, (GLint, GLfloat)) \
    X(void, glUniform2f, (GLint, GLfloat, GLfloat)) \
    X(void, glUniform3f, (GLint, GLfloat, GLfloat, GLfloat)) \
    X(void, glUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(void, glUniform1fv, (GLint, GLsizei, const GLfloat *)) \
    X(void, glUniformMatrix4fv, (GLint, GLsizei, GLboolean, const GLfloat *)) \
    X(void, glGenVertexArrays, (GLsizei, GLuint *)) \
    X(void, glBindVertexArray, (GLuint)) \
    X(void, glGenTextures, (GLsizei, GLuint *)) \
    X(void, glBindTexture, (GLenum, GLuint)) \
    X(void, glActiveTexture, (GLenum)) \
    X(void, glBindSampler, (GLuint, GLuint)) \
    X(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) \
    X(void, glTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *)) \
    X(void, glTexParameteri, (GLenum, GLenum, GLint)) \
    X(void, glPixelStorei, (GLenum, GLint)) \
    X(void, glBindBuffer, (GLenum, GLuint)) \
    X(void, glGetIntegerv, (GLenum, GLint *)) \
    X(void, glGetIntegeri_v, (GLenum, GLuint, GLint *)) \
    X(void, glGetBooleanv, (GLenum, GLboolean *)) \
    X(void, glGetBooleani_v, (GLenum, GLuint, GLboolean *)) \
    X(GLboolean, glIsEnabled, (GLenum)) \
    X(GLboolean, glIsEnabledi, (GLenum, GLuint)) \
    X(void, glEnable, (GLenum)) \
    X(void, glDisable, (GLenum)) \
    X(void, glEnablei, (GLenum, GLuint)) \
    X(void, glDisablei, (GLenum, GLuint)) \
    X(void, glBlendFuncSeparatei, (GLuint, GLenum, GLenum, GLenum, GLenum)) \
    X(void, glBlendEquationSeparatei, (GLuint, GLenum, GLenum)) \
    X(void, glColorMaski, (GLuint, GLboolean, GLboolean, GLboolean, GLboolean)) \
    X(void, glDepthMask, (GLboolean)) \
    X(void, glBindFramebuffer, (GLenum, GLuint)) \
    X(void, glViewport, (GLint, GLint, GLsizei, GLsizei)) \
    X(void, glScissor, (GLint, GLint, GLsizei, GLsizei))

#define X_DECL(ret, name, args) typedef ret (APIENTRY *PFN_##name) args; static PFN_##name name##_;
GL_FUNCS(X_DECL)

// ---------------------------------------------------------------- sky detection (game thread)
static GLuint g_skyShaders[8];
static int g_nSkyShaders;
static GLuint g_skyProg;
static GLint g_skyMvpLoc = -1;
static GLint g_skyCamLoc = -1;   // the sky's uCameraPosition: the eye in world blocks
static float g_camW[3];
static bool g_haveCamW;
static GLuint g_curProg;
static float g_mvp[16];
static bool g_haveMvp;
static unsigned g_frame, g_skyFrame = 0xFFFFFFF0u;

// The game's cloud program (vanilla CloudsFS: uCloudsTextureCount). Aurora sits below us, so we
// see the game's source even when Aurora swaps in its volumetric clouds.
static GLuint g_cloudShaders[8];
static int g_nCloudShaders;
static GLuint g_cloudProg;
static unsigned g_cloudFrame = 0xFFFFFFF0u;   // last frame the clouds were drawn after the sky
static bool g_skyPending;                    // sky text waits for this frame's cloud draw

static bool has_marker(const char *s, GLint len, const char *marker)
{
    size_t m = strlen(marker);
    if (!s) return false;
    if (len < 0) return strstr(s, marker) != NULL;
    for (GLint i = 0; i + (GLint)m <= len; i++)
        if (s[i] == 'u' && !memcmp(s + i, marker, m)) return true;
    return false;
}

static bool in_set(const GLuint *set, int n, GLuint sh)
{
    for (int i = 0; i < n; i++) if (set[i] == sh) return true;
    return false;
}

static void set_mark(GLuint *set, int *n, GLuint sh, bool on)
{
    for (int i = 0; i < *n; i++)   // shader ids are reused after delete
        if (set[i] == sh) set[i--] = set[--*n];
    if (on && *n < 8) set[(*n)++] = sh;
}

static void APIENTRY hk_glShaderSource(GLuint sh, GLsizei n, const GLchar *const *s, const GLint *len)
{
    bool sky = false, cloud = false;
    for (GLsizei i = 0; i < n; i++) {
        sky = sky || has_marker(s[i], len ? len[i] : -1, "uStarsTexture");
        cloud = cloud || has_marker(s[i], len ? len[i] : -1, "uCloudsTextureCount");
    }
    set_mark(g_skyShaders, &g_nSkyShaders, sh, sky);
    set_mark(g_cloudShaders, &g_nCloudShaders, sh, cloud && !sky);
    glShaderSource_(sh, n, s, len);
}

static void APIENTRY hk_glAttachShader(GLuint prog, GLuint sh)
{
    if (in_set(g_cloudShaders, g_nCloudShaders, sh) && g_cloudProg != prog) {
        g_cloudProg = prog;
        sl_log("cloud program found: %u", prog);
    }
    if (in_set(g_skyShaders, g_nSkyShaders, sh) && g_skyProg != prog) {
        g_skyProg = prog;
        g_skyMvpLoc = -1;
        g_skyCamLoc = -1;
        g_haveMvp = false;
        sl_log("sky program found: %u", prog);
    }
    glAttachShader_(prog, sh);
}

static GLint APIENTRY hk_glGetUniformLocation(GLuint prog, const GLchar *name)
{
    GLint loc = glGetUniformLocation_(prog, name);
    if (prog && prog == g_skyProg && name && !strcmp(name, "uMVPMatrix")) g_skyMvpLoc = loc;
    if (prog && prog == g_skyProg && name && !strcmp(name, "uCameraPosition")) g_skyCamLoc = loc;
    return loc;
}

static void cam_seen(GLfloat x, GLfloat y, GLfloat z)
{
    g_camW[0] = x; g_camW[1] = y; g_camW[2] = z;
    g_haveCamW = true;
}

static void APIENTRY hk_glProgramUniform3fv(GLuint prog, GLint loc, GLsizei count, const GLfloat *v)
{
    if (prog == g_skyProg && loc >= 0 && loc == g_skyCamLoc && v && count >= 1) cam_seen(v[0], v[1], v[2]);
    glProgramUniform3fv_(prog, loc, count, v);
}

static void APIENTRY hk_glProgramUniform3f(GLuint prog, GLint loc, GLfloat x, GLfloat y, GLfloat z)
{
    if (prog == g_skyProg && loc >= 0 && loc == g_skyCamLoc) cam_seen(x, y, z);
    glProgramUniform3f_(prog, loc, x, y, z);
}

static void APIENTRY hk_glUniform3fv(GLint loc, GLsizei count, const GLfloat *v)
{
    if (g_curProg && g_curProg == g_skyProg && loc >= 0 && loc == g_skyCamLoc && v && count >= 1) cam_seen(v[0], v[1], v[2]);
    glUniform3fv_(loc, count, v);
}

static void APIENTRY hk_glUniform3f(GLint loc, GLfloat x, GLfloat y, GLfloat z)
{
    if (g_curProg && g_curProg == g_skyProg && loc >= 0 && loc == g_skyCamLoc) cam_seen(x, y, z);
    glUniform3f_(loc, x, y, z);
}

static void mvp_seen(GLboolean tr, const GLfloat *v)
{
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) g_mvp[c * 4 + r] = tr ? v[r * 4 + c] : v[c * 4 + r];
    g_haveMvp = true;
}

static void APIENTRY hk_glProgramUniformMatrix4fv(GLuint prog, GLint loc, GLsizei count, GLboolean tr, const GLfloat *v)
{
    if (prog == g_skyProg && loc >= 0 && loc == g_skyMvpLoc && v && count >= 1) mvp_seen(tr, v);
    glProgramUniformMatrix4fv_(prog, loc, count, tr, v);
}

static void APIENTRY hk_glUniformMatrix4fv(GLint loc, GLsizei count, GLboolean tr, const GLfloat *v)
{
    // The release client sets the sky MVP on the bound program instead
    if (g_curProg && g_curProg == g_skyProg && loc >= 0 && loc == g_skyMvpLoc && v && count >= 1) mvp_seen(tr, v);
    glUniformMatrix4fv_(loc, count, tr, v);
}

static void APIENTRY hk_glUseProgram(GLuint prog)
{
    g_curProg = prog;
    glUseProgram_(prog);
}

static void sky_after_draw(void);
static void cloud_after_draw(void);

static void APIENTRY hk_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *idx)
{
    glDrawElements_(mode, count, type, idx);
    if (g_curProg && g_curProg == g_skyProg) sky_after_draw();
    else if (g_curProg && g_curProg == g_cloudProg) cloud_after_draw();
}

static void APIENTRY hk_glDrawArrays(GLenum mode, GLint first, GLsizei count)
{
    glDrawArrays_(mode, first, count);
    if (g_curProg && g_curProg == g_skyProg) sky_after_draw();
    else if (g_curProg && g_curProg == g_cloudProg) cloud_after_draw();
}

// ---------------------------------------------------------------- shaders
// Quad from gl_VertexID; uExpand grows it around the text so wave / arc / rise styles
// have room to move. vUV is text space: 0..1 covers the text texture.
static const char *VS =
    "#version 330 core\n"
    "uniform int uSky; uniform vec4 uRect; uniform mat4 uMVP; uniform vec2 uExpand; uniform vec2 uSub;\n"
    "uniform vec3 uC; uniform vec3 uR; uniform vec3 uU; uniform float uZ;\n"
    "out vec2 vUV;\n"
    "void main() {\n"
    "  vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));\n"
    "  vUV = (vec2(c.x, 1.0 - c.y) - 0.5) * uExpand + 0.5;\n"
    "  vUV.x = mix(uSub.x, uSub.y, vUV.x);\n"
    "  vec2 s = (c * 2.0 - 1.0) * uExpand;\n"
    "  if (uSky == 1) {\n"
    "    vec4 p = uMVP * vec4(uC + uR * s.x + uU * s.y, 0.0);\n"
    "    gl_Position = vec4(p.xy, p.w * uZ, p.w);\n"
    "  } else if (uSky == 3) gl_Position = uMVP * vec4(uC + uR * s.x + uU * s.y, 1.0);\n"
    "  else if (uSky == 2) gl_Position = vec4((uC + uR * s.x + uU * s.y).xy, 0.0, 1.0);\n"
    "  else gl_Position = vec4(mix(uRect.xy, uRect.zw, c), 0.0, 1.0);\n"
    "}\n";

static const char *FS =
    "#version 330 core\n"
    "uniform sampler2D uTex; uniform vec2 uUVMax; uniform vec2 uTexel; uniform vec2 uSub;\n"
    "uniform int uStyle; uniform int uMenu; uniform vec3 uColA; uniform vec3 uColB;\n"
    "uniform float uBright; uniform float uAlpha; uniform float uOutline; uniform float uGlow;\n"
    "uniform float uTime; uniform float uProgress; uniform float uSince; uniform float uAspect;\n"
    "uniform vec2 uUVOff; uniform vec4 uBars; uniform vec4 uProgRect; uniform float uProgVal; uniform vec4 uSpin; uniform float uSpinA;\n"
    "uniform int uRainbow; uniform int uWordN; uniform float uWordX[32]; uniform float uHueOff;\n"
    "uniform int uFx; uniform float uFxK; uniform float uWave; uniform vec3 uGlowC; uniform vec3 uOutC; uniform float uOutW; uniform int uGrad;\n"
    "in vec2 vUV; layout(location = 0) out vec4 oColor;\n"
    "float S(vec2 uv) {\n"
    "  if (uv.x < uSub.x || uv.y < 0.0 || uv.x > uSub.y || uv.y > 1.0) return 0.0;\n"
    "  return texture(uTex, uUVOff + uv * uUVMax).r;\n"
    "}\n"
    "float B(vec2 uv) {\n"   // soft blurred copy of the text (green channel, made on the CPU)
    "  if (uv.x < uSub.x || uv.y < 0.0 || uv.x > uSub.y || uv.y > 1.0) return 0.0;\n"
    "  return texture(uTex, uUVOff + uv * uUVMax).g;\n"
    "}\n"
    "vec3 hue(float h) { return clamp(abs(fract(h + vec3(0.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0) - 1.0, 0.0, 1.0); }\n"
    "void main() {\n"
    "  if (uMenu == 1) {\n"   // menu / widget panel; uBars = equaliser rect in panel space
    "    vec2 tuv = vUV;\n"
    "    if (uSpin.z > 0.0) { vec2 p = (vUV - uSpin.xy) / uSpin.zw;\n"   // vinyl: turn the round cover
    "      if (dot(p, p) < 1.0) { float c = cos(uSpinA), s = sin(uSpinA);\n"
    "        tuv = uSpin.xy + vec2(c * p.x - s * p.y, s * p.x + c * p.y) * uSpin.zw; } }\n"
    "    vec4 m = texture(uTex, tuv * uUVMax);\n"
    "    if (uBars.z > uBars.x && vUV.x > uBars.x && vUV.x < uBars.z && vUV.y > uBars.y && vUV.y < uBars.w) {\n"
    "      float fx = (vUV.x - uBars.x) / (uBars.z - uBars.x) * 4.0, i = floor(fx);\n"
    "      float h = 0.2 + 0.8 * abs(sin(uTime * (2.1 + i * 0.83) + i * 1.9)) * uProgress;\n"
    "      if (fract(fx) < 0.62 && (uBars.w - vUV.y) / (uBars.w - uBars.y) < h) m = vec4(uColA, 1.0);\n"
    "    }\n"
    "    if (uProgRect.z > uProgRect.x && vUV.x > uProgRect.x && vUV.x < uProgRect.z && vUV.y > uProgRect.y && vUV.y < uProgRect.w) {\n"
    "      float a = (vUV.x - uProgRect.x) / (uProgRect.z - uProgRect.x) < uProgVal ? 0.92 : 0.24;\n"
    "      m = vec4(mix(m.rgb, vec3(1.0), a), max(m.a, a));\n"
    "    }\n"
    "    oColor = vec4(m.rgb * m.a, m.a) * uAlpha; return;\n"
    "  }\n"
    "  if (uMenu == 2) {\n"   // rounded dark box behind the text; uAspect = box width / height
    "    vec2 p = (vUV - 0.5) * vec2(uAspect, 1.0), q = abs(p) - (vec2(uAspect, 1.0) * 0.5 - 0.3);\n"
    "    float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - 0.3;\n"
    "    float al = (1.0 - smoothstep(-0.03, 0.03, d)) * uAlpha;\n"
    "    oColor = vec4(vec3(0.02, 0.02, 0.035) * al, al); return;\n"
    "  }\n"
    "  vec2 uv = vUV; float t = uTime; float appear = 1.0;\n"
    "  if (uStyle == 3) uv.y += sin(uv.x * uAspect * 1.3 - t * 3.0) * 0.09;\n"            // wave
    "  if (uStyle == 9) uv.y -= (uv.x - 0.5) * (uv.x - 0.5) * 0.9 - 0.11;\n"              // arc
    "  if (uStyle == 10) uv = (uv - 0.5) / (1.0 + 0.06 * sin(t * 6.2832)) + 0.5;\n"     // pulse
    "  if (uStyle == 11) { float k = clamp(uSince / 450.0, 0.0, 1.0);\n"                 // rise
    "    uv.y -= (1.0 - k) * (1.0 - k) * 0.45; appear = k; }\n"
    "  if (uWave > 0.0) uv.y += sin(uv.x * uAspect * 1.3 - t * 3.0) * uWave;\n"          // Motion: wave
    "  float x = uv.x;\n"
    "  if (uStyle == 4) { float r = clamp(uSince / 900.0, 0.0, 1.0) * 1.08;\n"            // typewriter
    "    appear = 1.0 - smoothstep(r - 0.06, r, x); }\n"
    "  if (uFx == 1) { float k = clamp((uFxK * 1.4 - x) / 0.4, 0.0, 1.0);\n"            // in letter by letter
    "    uv.y -= (1.0 - k) * (1.0 - k) * 0.35; appear *= k; }\n"
    "  if (uFx == 2) appear *= 1.0 - smoothstep(0.97 - uFxK, 1.0 - uFxK, x);\n"          // out: backspace
    "  if (uFx == 3) { vec2 q = floor(uv / (uTexel * 4.0));\n"                           // out: dissolve
    "    appear *= step(uFxK, fract(sin(dot(q, vec2(12.9898, 78.233))) * 43758.5453)); }\n"
    "  float a = S(uv);\n"
    "  float o = 0.0;\n"
    "  for (int i = 0; i < 8; i++) { float an = float(i) * 0.7853982;\n"
    "    o = max(o, S(uv + vec2(cos(an), sin(an)) * uTexel * uOutW)); }\n"
    "  vec3 base = uColA;\n"
    "  if (uGrad > 0 && uUVOff.y == 0.0) base = mix(uColA, uColB, clamp(uGrad == 1 ? x : uv.y, 0.0, 1.0));\n"   // Colour fill
    "  if (uStyle == 2) base = x < uProgress ? uColB : uColA * 0.6;\n"                    // karaoke
    "  if (uStyle == 5) base = hue(x * 0.8 - t * 0.15);\n"                               // rainbow
    "  if (uStyle == 6) base = mix(uColA, uColB, x);\n"                                  // gradient
    "  if (uStyle == 8) base = uColA + vec3(0.9) * (1.0 - smoothstep(0.0, 0.12, abs(x - (fract(t * 0.35) * 1.6 - 0.3))));\n"
    "  if (uStyle == 13) base = mix(vec3(0.2, 1.0, 0.6), vec3(0.65, 0.35, 1.0), 0.5 + 0.5 * sin(x * 6.0 - t * 1.5 + uv.y * 2.0));\n"
    // Rainbow colours, main line only (next / previous line, particles and single words have
    // another uUVOff or uSub). uWordX = borders between words; uWordN < 0: no borders, flow by x.
    "  if (uRainbow == 1 && uUVOff.y == 0.0 && uSub == vec2(0.0, 1.0)) {\n"
    "    float k = 0.0;\n"
    "    for (int i = 0; i < 32; i++) { if (i >= uWordN) break; if (x > uWordX[i]) k += 1.0; }\n"
    "    vec3 h = 0.15 + 0.85 * hue(uWordN >= 0 ? k * 0.137 + uHueOff : x * 0.8 + uHueOff);\n"
    "    base = uStyle == 2 && x >= uProgress ? h * 0.6 : h;\n"
    "  }\n"
    "  float al; vec3 col;\n"
    "  if (uStyle == 7) {\n"                                                              // neon tube
    "    float g = B(uv) * (0.95 + 0.05 * sin(t * 23.0) * sin(t * 7.0)) * 0.6, rim = o * 0.8;\n"
    "    vec3 core = mix(uColA, vec3(1.0), smoothstep(0.6, 1.0, a));\n"
    "    float h = max(rim, g);\n"
    "    al = max(a, h);\n"
    "    col = (core * a + uColA * h * (1.0 - a)) / max(al, 1e-4);\n"
    "  } else if (uStyle == 12) {\n"                                                     // coloured drop shadow, glow under it
    "    float sh = 0.0;\n"
    "    for (int i = 1; i <= 6; i++) sh = max(sh, S(uv - vec2(float(i), float(i)) * uTexel));\n"
    "    float la = max(a, sh), g = B(uv) * uGlow * 0.55;\n"
    "    vec3 lit = (base * a + uColB * 0.6 * sh * (1.0 - a)) / max(la, 1e-4);\n"
    "    al = la + g * (1.0 - la);\n"
    "    col = (lit * la + uGlowC * g * (1.0 - la)) / max(al, 1e-4);\n"
    "  } else {\n"                                                                       // letters + outline, glow under them
    "    float la = max(a, o * uOutline * (uGlow > 0.0 ? 0.5 : 1.0));\n"
    "    vec3 lit = mix(uOutC, base, a / max(max(a, o * sign(uOutline)), 1e-4));\n"
    "    float g = B(uv) * uGlow * 0.55;\n"
    "    al = la + g * (1.0 - la);\n"
    "    col = (lit * la + uGlowC * g * (1.0 - la)) / max(al, 1e-4);\n"
    "  }\n"
    "  al *= uAlpha * appear;\n"
    "  oColor = vec4(col * uBright * al, al);\n"
    "}\n";

// ---------------------------------------------------------------- renderer state
#define TEX_W 2048
#define TEX_H 448          // the line, up to 4 rows. Texture rows: line, next line, previous line, particles
#define NEXT_H 160
#define PREV_ROW (TEX_H + NEXT_H)
#define PART_ROW (PREV_ROW + TEX_H)
#define PART_CELL 128      // 8 glyph cells: notes, stars, heart, sparkle, confetti, snowflake
#define PART_CELLS 8
#define TEX_ROWS (PART_ROW + PART_CELL)
#define PAD 14
// Menu layout (menu units; x scale = pixels). Two columns: settings list left; preview, now
// playing and the description of the pointed-at setting right.
#define MENU_W 1040
#define MENU_PAD 24
#define HDR_Y0 16
#define HDR_Y1 60
#define SEARCH_X0 400
#define SEARCH_X1 728
#define HELP_X0 740
#define HELP_X1 952
#define CLOSE_X0 964
#define HELP_URL L"https://discord.com/invite/6cmUR94bhA"
#define SITE_URL L"https://josza.eu/"
#define TAB_Y 80           // tiles, names under them, lit bar
#define TILE 40
#define TAB_SLOT 100
#define TAB_H 70
#define COL_X0 24          // settings column
#define COL_X1 632
#define CTRL_X0 356
#define CTRL_X1 (COL_X1 - 8)
#define TRACK_X1 (CTRL_X1 - 116)
#define SIDE_X0 656        // right column
#define SIDE_X1 (MENU_W - MENU_PAD)
#define NP_Y0 (TAB_Y - 2)
#define NP_Y1 (TAB_Y + 62)
#define LIST_Y 168
#define ROW_H 44
#define LIST_H (11 * ROW_H)
#define PV_Y0 LIST_Y
#define PV_Y1 (LIST_Y + 244)
#define DESC_Y0 (PV_Y1 + 12)
#define DESC_Y1 (LIST_Y + LIST_H)
#define FOOT_Y (LIST_Y + LIST_H + 12)
#define MENU_H (FOOT_Y + 40)
#define WID_W 460
#define WID_H 104
#define UI_MAX_W 2080       // panel textures hold the menu up to scale 2, the widget up to 4
#define UI_MAX_H 1328
#define WID_TEX_H 448
static bool g_glTried, g_ready;
static GLuint g_prog, g_vao, g_tex, g_menuTex, g_widTex;
static GLint u_rainbow, u_wordn, u_wordx, u_hueoff, u_fx, u_fxk, u_wave, u_glowc, u_outc, u_outw, u_grad;
static GLint u_spin, u_spina, u_prect, u_pval, u_uvoff, u_bars, u_glow, u_sub, u_sky, u_rect, u_mvp, u_expand, u_c, u_r, u_u, u_z, u_tex, u_uvmax, u_texel, u_style, u_menu,
    u_colA, u_colB, u_bright, u_alpha, u_outline, u_time, u_progress, u_since, u_aspect;
static int g_textW, g_textH;          // size of the text in the texture, 0 = nothing
static int g_nextW, g_nextH;          // next line (texture rows TEX_H..), 0 = none
static float g_alpha, g_progress, g_since;
// Line animation: the old line's pixels go to the "previous" texture rows when the next line
// starts and leave from there (Exit); g_enterPick = this line's Entrance when it is Random.
#define ENTER_MS 550.0f
#define EXIT_MS 450.0f
static int g_enterPick = 1, g_exitKind, g_exW, g_exH;
static float g_exRowsK = 1, g_glowBase, g_lineHue = 0.55f, g_exPal[3];   // g_exPal: the leaving line keeps its colour   // g_lineHue: Colour fill, new colour every line
static float g_exScrX, g_scrX;   // screen centres (NDC x) of the old / this line
static int g_scrTurn;   // On the screen, Left and right in turn: lines so far
static bool g_screenDraw;   // draw_text is drawing on the screen (screen basis)
static bool g_paused;   // the song is paused and its line kept (When the music pauses)
static double g_exStart = -1e9;
static float g_fwdX = 0, g_fwdZ = -1; // smoothed horizontal camera direction
static float g_camX = 0, g_camZ = -1; // camera direction now (horizontal)
static float g_ancX = 0, g_ancZ = -1; // "around you": heading the line hangs off (per follow mode)
static float g_lineSide, g_lineJit;   // side (-1 left, 0 ahead, +1 right) and a small angle (rad) per line
static unsigned g_rng = 0x2545F491u;
static double g_qpcToMs, g_startMs, g_lastMs, g_fadeStart, g_toastUntil;
static float g_pulse;                 // 0..1 beat now x Pulse with the music (0 = off / no sound)
static int g_songOff;                 // "This song only" timing of the track playing now
static wchar_t g_songKey[12];         // its key in song-timing.ini, "" = nothing playing
static bool g_songDirty;
static bool g_menuOpen, g_menuDirty;
static int g_menuSel = -1;

static double now_ms(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * g_qpcToMs;
}

static GLuint compile(GLenum type, const char *src)
{
    GLuint sh = glCreateShader_(type);
    glShaderSource_(sh, 1, &src, NULL);
    glCompileShader_(sh);
    GLint ok = 0;
    glGetShaderiv_(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char msg[1024];
        glGetShaderInfoLog_(sh, sizeof msg, NULL, msg);
        sl_log("shader compile failed: %s", msg);
        return 0;
    }
    return sh;
}

static GLuint make_texture(GLint internal, int w, int h, GLenum format)
{
    GLuint tex;
    glGenTextures_(1, &tex);
    glBindTexture_(GL_TEXTURE_2D, tex);
    glTexImage2D_(GL_TEXTURE_2D, 0, internal, w, h, 0, format, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return tex;
}

static void gl_init(void)
{
    g_glTried = true;
#define X_LOAD(ret, name, args) if (!name##_) name##_ = (PFN_##name)r_GetProcAddress(#name); \
    if (!name##_) { sl_log("missing GL function %s", #name); return; }
    GL_FUNCS(X_LOAD)

    GLuint vs = compile(GL_VERTEX_SHADER, VS), fs = compile(GL_FRAGMENT_SHADER, FS);
    if (!vs || !fs) return;
    GLint prevProg = 0, prevVao = 0, prevActive = 0, prevTex = 0, prevUnpack = 0;
    glGetIntegerv_(GL_CURRENT_PROGRAM, &prevProg);
    glGetIntegerv_(GL_VERTEX_ARRAY_BINDING, &prevVao);
    glGetIntegerv_(GL_ACTIVE_TEXTURE, &prevActive);

    g_prog = glCreateProgram_();
    glAttachShader_(g_prog, vs);
    glAttachShader_(g_prog, fs);
    glLinkProgram_(g_prog);
    GLint ok = 0;
    glGetProgramiv_(g_prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char msg[1024];
        glGetProgramInfoLog_(g_prog, sizeof msg, NULL, msg);
        sl_log("program link failed: %s", msg);
        return;
    }
#define LOC(v, n) v = glGetUniformLocation_(g_prog, n);
    LOC(u_spin, "uSpin") LOC(u_spina, "uSpinA") LOC(u_prect, "uProgRect") LOC(u_pval, "uProgVal") LOC(u_uvoff, "uUVOff") LOC(u_bars, "uBars") LOC(u_glow, "uGlow") LOC(u_sub, "uSub")LOC(u_sky, "uSky") LOC(u_rect, "uRect") LOC(u_mvp, "uMVP") LOC(u_expand, "uExpand") LOC(u_c, "uC")
    LOC(u_r, "uR") LOC(u_u, "uU") LOC(u_z, "uZ") LOC(u_tex, "uTex") LOC(u_uvmax, "uUVMax")
    LOC(u_texel, "uTexel") LOC(u_style, "uStyle") LOC(u_menu, "uMenu") LOC(u_colA, "uColA")
    LOC(u_colB, "uColB") LOC(u_bright, "uBright") LOC(u_alpha, "uAlpha") LOC(u_outline, "uOutline")
    LOC(u_time, "uTime") LOC(u_progress, "uProgress") LOC(u_since, "uSince") LOC(u_aspect, "uAspect")
    LOC(u_rainbow, "uRainbow") LOC(u_wordn, "uWordN") LOC(u_wordx, "uWordX") LOC(u_hueoff, "uHueOff")
    LOC(u_fx, "uFx") LOC(u_fxk, "uFxK") LOC(u_wave, "uWave") LOC(u_glowc, "uGlowC") LOC(u_outc, "uOutC") LOC(u_outw, "uOutW") LOC(u_grad, "uGrad")
    glUseProgram_(g_prog);
    glUniform1i_(u_tex, 15);
    glUseProgram_((GLuint)prevProg);

    glGenVertexArrays_(1, &g_vao);   // core profile needs a VAO even without attributes
    glBindVertexArray_(g_vao);
    glBindVertexArray_((GLuint)prevVao);

    glActiveTexture_(GL_TEXTURE0 + 15);
    glGetIntegerv_(GL_TEXTURE_BINDING_2D, &prevTex);
    glGetIntegerv_(GL_PIXEL_UNPACK_BUFFER_BINDING, &prevUnpack);
    glBindBuffer_(GL_PIXEL_UNPACK_BUFFER, 0);
    g_tex = make_texture(GL_RG8, TEX_W, TEX_ROWS, GL_RG);   // r = text, g = blurred text
    g_menuTex = make_texture(GL_RGBA8, UI_MAX_W, UI_MAX_H, GL_BGRA);
    g_widTex = make_texture(GL_RGBA8, UI_MAX_W, WID_TEX_H, GL_BGRA);
    glBindTexture_(GL_TEXTURE_2D, (GLuint)prevTex);
    glBindBuffer_(GL_PIXEL_UNPACK_BUFFER, (GLuint)prevUnpack);
    glActiveTexture_((GLenum)prevActive);
    g_ready = true;
    sl_log("renderer ready");
}

// Uploads tightly packed pixels into the top-left of a texture on unit 15, state restored.
static void upload_at(GLuint tex, int y, int w, int h, GLenum format, const void *pixels)
{
    if (!tex) return;   // no texture yet (and the offline menu test has no GL)
    GLint prevActive = 0, prevTex = 0, prevUnpack = 0, prevAlign = 0, prevRow = 0;
    glGetIntegerv_(GL_ACTIVE_TEXTURE, &prevActive);
    glActiveTexture_(GL_TEXTURE0 + 15);
    glGetIntegerv_(GL_TEXTURE_BINDING_2D, &prevTex);
    glGetIntegerv_(GL_PIXEL_UNPACK_BUFFER_BINDING, &prevUnpack);
    glGetIntegerv_(GL_UNPACK_ALIGNMENT, &prevAlign);
    glGetIntegerv_(GL_UNPACK_ROW_LENGTH, &prevRow);
    glBindBuffer_(GL_PIXEL_UNPACK_BUFFER, 0);
    glPixelStorei_(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei_(GL_UNPACK_ROW_LENGTH, 0);
    glBindTexture_(GL_TEXTURE_2D, tex);
    glTexSubImage2D_(GL_TEXTURE_2D, 0, 0, y, w, h, format, GL_UNSIGNED_BYTE, pixels);
    glBindTexture_(GL_TEXTURE_2D, (GLuint)prevTex);
    glPixelStorei_(GL_UNPACK_ROW_LENGTH, prevRow);
    glPixelStorei_(GL_UNPACK_ALIGNMENT, prevAlign);
    glBindBuffer_(GL_PIXEL_UNPACK_BUFFER, (GLuint)prevUnpack);
    glActiveTexture_((GLenum)prevActive);
}

static void upload(GLuint tex, int w, int h, GLenum format, const void *pixels) { upload_at(tex, 0, w, h, format, pixels); }

// ---- GDI canvases (render thread, only when something changes)
typedef struct { HDC dc; HBITMAP bmp; unsigned char *bits; int w, h; } Canvas;

static bool canvas_init(Canvas *c, int w, int h)
{
    if (c->dc) return c->bits != NULL;
    c->dc = CreateCompatibleDC(NULL);
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;   // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    c->bmp = CreateDIBSection(c->dc, &bi, DIB_RGB_COLORS, (void **)&c->bits, NULL, 0);
    if (!c->dc || !c->bmp || !c->bits) { sl_log("GDI canvas setup failed"); c->bits = NULL; return false; }
    SelectObject(c->dc, c->bmp);
    SetBkMode(c->dc, TRANSPARENT);
    c->w = w; c->h = h;
    return true;
}

static HFONT font_q(int px, int weight, const wchar_t *face, int quality, int italic)
{
    return CreateFontW(-px, 0, 0, 0, weight, italic, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS,
        CLIP_DEFAULT_PRECIS, quality, DEFAULT_PITCH, face);
}

static HFONT font(int px, int weight, const wchar_t *face) { return font_q(px, weight, face, ANTIALIASED_QUALITY, 0); }
// Menu / widget text: ClearType natural widths. Plain antialiasing snaps Segoe UI advances to
// whole pixels, which opens gaps ("W m enu") at some scales; ui_text averages the channels to grey.
static HFONT ui_font(int px, int weight, const wchar_t *face) { return font_q(px, weight, face, CLEARTYPE_NATURAL_QUALITY, 0); }

static Canvas g_textCanvas;
static HFONT g_lyricFont;
static unsigned char g_mask[TEX_W * TEX_H * 2], g_nmask[TEX_W * NEXT_H * 2];
static int g_pixK = 1, g_org = PAD;   // pixel look: drawn g_pixK times smaller; g_org = text origin in those pixels
static float g_rowsK = 1;             // text height / one row's height: sizes keep one row the same size
static HFONT g_fitFont;               // smaller lyric font for a line too long for one canvas row
static bool g_prevOk, g_ancOk;        // "Stays in the world": previous line kept / anchor placed
static unsigned short g_blurA[TEX_W * TEX_H], g_blurB[TEX_W * TEX_H];

// Box blur of one row / column (radius R, running sum), src -> dst, n samples, stride st.
#define BLUR_R 5
static void box(const unsigned short *src, unsigned short *dst, int n, int st)
{
    int sum = 0;
    for (int i = -BLUR_R; i <= BLUR_R; i++) if (i >= 0 && i < n) sum += src[i * st];
    for (int i = 0; i < n; i++) {
        dst[i * st] = (unsigned short)(sum / (2 * BLUR_R + 1));
        int add = i + BLUR_R + 1, sub = i - BLUR_R;
        if (add < n) sum += src[add * st];
        if (sub >= 0) sum -= src[sub * st];
    }
}


// Words of the shown line: pixel span in the text texture, start ms after the line start.
#define MAX_WORDS 64
typedef struct { float x0, x1, at, len; } Word;
static Word g_w[MAX_WORDS];
static int g_nw;
static bool g_wordTimes;   // false = g_w[].at still needs the even spread (no word timing)
static int g_shownIdx = -2;   // -2 = toast / nothing, -3 = menu preview
static unsigned g_shownSerial;

// Draws one line into the text canvas; returns false when there is nothing to draw.
// Long lines (wrap on, line styles: word styles need one row) are broken at spaces into up to 4
// rows of about the same width, centred under each other. *rowsK = text height / one row's height.
static bool draw_line(const wchar_t *text, bool wrap, int *pw, int *ph, float *rowsK)
{
    if (!text || !text[0] || !g_ready || !canvas_init(&g_textCanvas, TEX_W, TEX_H)) return false;
    Canvas *c = &g_textCanvas;
    bool pixel = S.fontId == FONT_PIXEL;
    int P = pixel ? PIXK : 1;
    if (!g_lyricFont)
        g_lyricFont = pixel ? font_q(78 / PIXK, WEIGHTS[S.fontWeight], L"Lexend", NONANTIALIASED_QUALITY, S.italic)
                            : font_q(78, WEIGHTS[S.fontWeight], FONTS[S.fontId], ANTIALIASED_QUALITY, S.italic);
    SelectObject(c->dc, g_lyricFont);   // the particle atlas may have used the canvas
    SetTextCharacterExtra(c->dc, (int)lroundf((pixel ? 78 / PIXK : 78) * S.spacing / 100.0f));
    SetTextColor(c->dc, RGB(255, 255, 255));
    g_pixK = P;
    g_org = pixel ? 2 : PAD;
    int org = g_org, len = (int)wcslen(text);
    SIZE full = { 0, 0 };
    GetTextExtentPoint32W(c->dc, text, len, &full);
    int lineH = full.cy > 0 ? full.cy : 1;
    int avail = TEX_W / P - 2 * org;
    if (full.cx > avail && (!wrap || S.style >= WORD_FIRST)) {
        // no rows here (next line, word styles): smaller letters instead of a cut-off "..." line
        SelectObject(c->dc, g_lyricFont);
        if (g_fitFont) DeleteObject(g_fitFont);
        int px = (int)((pixel ? 78 / PIXK : 78) * (float)avail / full.cx * 0.97f);
        if (px < 6) px = 6;
        g_fitFont = font_q(px, WEIGHTS[S.fontWeight], pixel ? L"Lexend" : FONTS[S.fontId],
                           pixel ? NONANTIALIASED_QUALITY : ANTIALIASED_QUALITY, S.italic);
        SelectObject(c->dc, g_fitFont);
        SetTextCharacterExtra(c->dc, (int)lroundf(px * S.spacing / 100.0f));
        GetTextExtentPoint32W(c->dc, text, len, &full);
        lineH = full.cy > 0 ? full.cy : 1;
    }
    // rows: when Long lines asks for them, and always when the line does not fit in one row
    int rs[4] = { 0 }, re[4] = { len }, n = 1, maxW = S.wrap ? (S.wrap == 2 ? 1150 : 760) / P : avail;
    if (wrap && S.style < WORD_FIRST && full.cx > maxW) {
        int want = (full.cx + maxW - 1) / maxW;
        if (want > 4) want = 4;
        if (!S.wrap && want < 2) want = 2;
        float target = (float)full.cx / want;
        n = 0;
        for (int i = 0; i < len && n < want;) {
            while (i < len && text[i] == L' ') i++;
            if (i >= len) break;
            int start = i, best = -1;
            for (int j = i + 1; j <= len && n < want - 1; j++) {   // last row takes the rest
                if (j < len && text[j] != L' ') continue;
                SIZE e = { 0, 0 };
                GetTextExtentPoint32W(c->dc, text + start, j - start, &e);
                if (best > start && e.cx > target * 1.08f) break;
                best = j;
                if (e.cx >= target * 0.92f) break;
            }
            int end = best > start ? best : len;
            rs[n] = start; re[n] = end; n++;
            i = end;
        }
        if (n == 0) { n = 1; rs[0] = 0; re[0] = len; }
    }
    int rowW = 0;
    for (int k = 0; k < n; k++) {
        SIZE e = { 0, 0 };
        GetTextExtentPoint32W(c->dc, text + rs[k], re[k] - rs[k], &e);
        if (e.cx > rowW) rowW = e.cx;
    }
    int w = clampi(rowW + 2 * org, 1, TEX_W / P), h = clampi(n * lineH + 2 * org, 1, TEX_H / P);
    memset(c->bits, 0, (size_t)TEX_W * h * P * 4);
    for (int k = 0; k < n; k++) {
        RECT r = { org, org + k * lineH, w - org, org + (k + 1) * lineH };
        DrawTextW(c->dc, text + rs[k], re[k] - rs[k], &r, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    GdiFlush();
    if (P > 1)   // blow the small text up into blocks, in place: back to front, sources are read first
        for (int y = h * P - 1; y >= 0; y--)
            for (int x = w * P - 1; x >= 0; x--)
                c->bits[(y * TEX_W + x) * 4 + 2] = c->bits[((y / P) * TEX_W + x / P) * 4 + 2];
    *pw = w * P;
    *ph = h * P;
    if (rowsK) *rowsK = (float)(n * lineH + 2 * org) / (float)(lineH + 2 * org);
    return true;
}

// The next line goes into rows TEX_H.. without the glow channel (drawn plain and smaller).
static void upload_next(const wchar_t *text)
{
    int w, h;
    g_nextW = 0;
    if (!draw_line(text, false, &w, &h, NULL)) return;
    if (h > NEXT_H) h = NEXT_H;
    const unsigned char *bits = g_textCanvas.bits;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) { g_nmask[(y * w + x) * 2] = bits[(y * TEX_W + x) * 4 + 2]; g_nmask[(y * w + x) * 2 + 1] = 0; }
    upload_at(g_tex, TEX_H, w, h, GL_RG, g_nmask);
    g_nextW = w;
    g_nextH = h;
}

// Note and star glyphs for the particles, drawn once into their texture rows.
static void particles_atlas(void)
{
    static bool done;
    if (done || !g_ready || !canvas_init(&g_textCanvas, TEX_W, TEX_H)) return;
    done = true;
    Canvas *c = &g_textCanvas;
    HFONT f = font(96, FW_BOLD, L"Segoe UI Symbol");
    SelectObject(c->dc, f);
    SetTextCharacterExtra(c->dc, 0);   // Letter spacing is for the lyrics only
    SetTextColor(c->dc, RGB(255, 255, 255));
    memset(c->bits, 0, (size_t)TEX_W * PART_CELL * 4);
    // two notes, two stars, heart, sparkle, confetti square, snowflake
    static const wchar_t *glyphs[PART_CELLS] = { L"\x266A", L"\x266B", L"\x2605", L"\x2726", L"\x2665", L"\x2727",
        L"\x25A0", L"\x2744" };
    for (int i = 0; i < PART_CELLS; i++) {
        RECT r = { i * PART_CELL, 0, (i + 1) * PART_CELL, PART_CELL };
        DrawTextW(c->dc, glyphs[i], -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    GdiFlush();
    for (int y = 0; y < PART_CELL; y++)
        for (int x = 0; x < PART_CELLS * PART_CELL; x++) {
            unsigned char v = c->bits[(y * TEX_W + x) * 4 + 2];
            g_nmask[(y * PART_CELLS * PART_CELL + x) * 2] = v;
            g_nmask[(y * PART_CELLS * PART_CELL + x) * 2 + 1] = v / 2;
        }
    upload_at(g_tex, PART_ROW, PART_CELLS * PART_CELL, PART_CELL, GL_RG, g_nmask);
    if (g_lyricFont) SelectObject(c->dc, g_lyricFont);
    DeleteObject(f);
}

static void upload_text(const wchar_t *text)
{
    int w, h;
    g_textW = 0;
    particles_atlas();
    if (!draw_line(text, true, &w, &h, &g_rowsK)) return;
    Canvas *c = &g_textCanvas;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) g_blurA[y * w + x] = c->bits[(y * TEX_W + x) * 4 + 2];
    for (int i = 0; i < w * h; i++) g_mask[i * 2] = (unsigned char)g_blurA[i];
    // Two box passes each way ~ a soft Gaussian halo for glow / neon (only when the line changes).
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < h; y++) box(g_blurA + y * w, g_blurB + y * w, w, 1);
        for (int x = 0; x < w; x++) box(g_blurB + x, g_blurA + x, h, w);
    }
    for (int i = 0; i < w * h; i++) { int v = g_blurA[i] * 2; g_mask[i * 2 + 1] = (unsigned char)(v > 255 ? 255 : v); }
    upload(g_tex, w, h, GL_RG, g_mask);
    g_textW = w;
    g_textH = h;

    // Word spans: extent of the prefix up to each word's start and end.
    g_nw = 0;
    for (int i = 0; text[i] && g_nw < MAX_WORDS;) {
        if (text[i] == L' ') { i++; continue; }
        int j = i;
        while (text[j] && text[j] != L' ') j++;
        SIZE a = { 0, 0 }, b = { 0, 0 };
        if (i) GetTextExtentPoint32W(c->dc, text, i, &a);
        GetTextExtentPoint32W(c->dc, text, j, &b);
        int o = g_org * g_pixK;   // the canvas still has the (small, for pixel) lyric font
        if (o + b.cx * g_pixK > w - o) break;   // cut off by the ellipsis
        g_w[g_nw++] = (Word){ (float)(o + a.cx * g_pixK), (float)(o + b.cx * g_pixK), 0, (float)(j - i) };
        i = j;
    }
}

// ---------------------------------------------------------------- menu
// Window with a search box, tabs (rounded tiles), a scrolling list of settings (sliders,
// switches, choices) and a live preview box (the text is drawn into it by the shader).
// Mouse and keyboard: while it is open, input.c takes the SDL input away from the game.
enum { K_CHOICE, K_SLIDER, K_TOGGLE, K_BUTTON, K_SEGMENT, K_HEADER, K_TEXT };   // K_HEADER: section title, no value; K_TEXT: preset name / colour code field
typedef struct {
    int tab, kind;
    const wchar_t *en, *pl;
    int *v, lo, hi, step;
    const wchar_t *unitEn, *unitPl;
    const wchar_t *hintEn, *hintPl;   // shown in the description card while the row is pointed at
} Row;
static int g_actLyrics, g_actSite, g_actCopy, g_codeRow, g_nameRow, g_hexRow;   // button / text rows point at an int of their own
#define HEAD(tab, en, pl) { tab, K_HEADER, en, pl, NULL, 0, 0, 0, NULL, NULL, NULL, NULL }
static const Row ROWS[] = {
    HEAD(0, L"Lyrics", L"Tekst"),
    { 0, K_CHOICE, L"Show lyrics", L"Pokazuj tekst", &S.mode, 0, MODE_COUNT - 1, 1, NULL, NULL,
      L"Where the lyrics show: in the sky, around you, on the screen, or not at all.",
      L"Gdzie pokazywać tekst: na niebie, przy graczu, na ekranie albo wcale." },
    { 0, K_SLIDER, L"Timing (+ = earlier)", L"Synchronizacja (+ = wcześniej)", &S.offsetMs, -5000, 5000, 50, L" ms", L" ms",
      L"Move the lyrics earlier (+) or later (−) when they do not match the song. Used for every song.",
      L"Przesuń tekst wcześniej (+) albo później (−), gdy nie zgadza się z piosenką. Dla każdej piosenki." },
    { 0, K_SLIDER, L"This song only", L"Tylko ta piosenka", &g_songOff, -5000, 5000, 50, L" ms", L" ms",
      L"Extra timing for the song playing now. It is remembered and comes back every time this song plays. Added to Timing.",
      L"Dodatkowe przesunięcie dla piosenki, która teraz gra. Zostaje zapamiętane i wraca, gdy ta piosenka zagra znowu. Dodawane do synchronizacji." },
    { 0, K_CHOICE, L"When the music pauses", L"Gdy muzyka jest wstrzymana", &S.pauseShow, 0, PAUSE_COUNT - 1, 1, NULL, NULL,
      L"What the lyrics do while the song is paused: go away, or keep the line where it stopped (as it is or dimmed).",
      L"Co robi tekst, gdy piosenka jest wstrzymana: znika albo zostaje linijka, na której stanęła (zwykła lub przygaszona)." },
    { 0, K_TOGGLE, L"In the main menu and loading", L"W menu głównym i przy wczytywaniu", &S.lobby, 0, 1, 1, NULL, NULL,
      L"Shows the lyrics outside a world too: main menu, loading screens.",
      L"Pokazuje tekst także poza światem: w menu głównym i na ekranach wczytywania." },
    { 0, K_CHOICE, L"Look in the menu", L"Wygląd w menu", &S.lobbyLook, 0, LOBBY_COUNT - 1, 1, NULL, NULL,
      L"How the lyrics look in the main menu and while loading.",
      L"Jak wygląda tekst w menu głównym i podczas wczytywania." },
    HEAD(0, L"Own lyrics", L"Własne teksty"),
    { 0, K_BUTTON, L"My lyrics folder", L"Folder z moimi tekstami", &g_actLyrics, 0, 0, 0, NULL, NULL,
      L"Opens the folder for your own .lrc files. Name them \"Artist - Title.lrc\": they are used before any website.",
      L"Otwiera folder na własne pliki .lrc. Nazwij je „Wykonawca - Tytuł.lrc”: mają pierwszeństwo przed stronami." },
    HEAD(0, L"SkyLyrics", L"SkyLyrics"),
    { 0, K_SEGMENT, L"Language", L"Język", &S.lang, 0, 2, 1, NULL, NULL,
      L"Language of this menu and the messages. Auto follows your system language.",
      L"Język tego menu i komunikatów. Auto: taki jak język systemu." },
    { 0, K_SEGMENT, L"Updates", L"Aktualizacje", &S.updates, 0, UPDATE_COUNT - 1, 1, NULL, NULL,
      L"Looks for a new SkyLyrics on GitHub when the game starts. Tell me: a note in the game. Install: checked, installed, and used from the next start.",
      L"Szuka nowego SkyLyrics na GitHubie przy starcie gry. Powiedz: informacja w grze. Instaluj: sprawdza, instaluje i działa od następnego startu." },
    { 0, K_BUTTON, L"Author's website", L"Strona autora", &g_actSite, 0, 0, 0, NULL, NULL,
      L"Opens josza.eu in your browser: more mods and tools by the author of SkyLyrics.",
      L"Otwiera josza.eu w przeglądarce: więcej modów i narzędzi autora SkyLyrics." },

    HEAD(1, L"Presets", L"Presety"),
    { 1, K_CHOICE, L"Preset", L"Preset", &g_pick, 0, MYPRESET_COUNT + PRESET_COUNT - 2, 1, NULL, NULL,
      L"My presets 1-5 are the ones you saved yourself: they bring back all your settings. Below them are ready-made looks that change only the look. Change anything by hand and the list shows \"Your changes\" until you save them.",
      L"Moje presety 1-5 to te, które zapisałeś sam: przywracają wszystkie twoje ustawienia. Pod nimi są gotowe wyglądy, które zmieniają tylko wygląd. Gdy coś zmienisz ręcznie, lista pokazuje „Twoje zmiany”, dopóki ich nie zapiszesz." },
    { 1, K_TEXT, L"Preset name", L"Nazwa presetu", &g_nameRow, 0, 0, 0, NULL, NULL,
      L"Type a name, then click a number below to save under it. While one of your presets is picked, type a new name and press Enter to rename it.",
      L"Wpisz nazwę, potem kliknij numer poniżej, aby zapisać pod nią. Gdy wybrany jest jeden z twoich presetów, wpisz nową nazwę i naciśnij Enter, aby zmienić mu nazwę." },
    { 1, K_SEGMENT, L"Save as my preset", L"Zapisz jako mój preset", &g_saveTo, 0, MYPRESET_COUNT - 1, 1, NULL, NULL,
      L"Click a number to save everything you have set now as that preset. Grey numbers are empty; a bright one is replaced. Then pick it any time from the Preset list above.",
      L"Kliknij numer, aby zapisać wszystko, co teraz masz ustawione, jako ten preset. Szare numery są puste, jasny zostanie zastąpiony. Potem wybierzesz go w każdej chwili z listy Preset powyżej." },
    { 1, K_BUTTON, L"Share as a code", L"Udostępnij jako kod", &g_actCopy, 0, 0, 0, NULL, NULL,
      L"Copies everything you have set now as one line of text (SL1-...). Send it on Discord or anywhere: anyone can paste it below and get the same look. Keys, language, updates and timing are not in it.",
      L"Kopiuje wszystko, co teraz masz ustawione, jako jedną linijkę tekstu (SL1-...). Wyślij ją na Discordzie albo gdziekolwiek: każdy wklei ją niżej i dostanie ten sam wygląd. Klawisze, język, aktualizacje i synchronizacja nie są w nim." },
    { 1, K_TEXT, L"Paste a code", L"Wklej kod", &g_codeRow, 0, 0, 0, NULL, NULL,
      L"Click the field, paste a SkyLyrics preset code with Ctrl+V (or type it) and press Enter: its look goes on at once. Language, keys, updates and timing stay yours. Save it as one of your presets to keep it.",
      L"Kliknij pole, wklej kod presetu SkyLyrics przez Ctrl+V (albo go wpisz) i naciśnij Enter: jego wygląd włącza się od razu. Język, klawisze, aktualizacje i synchronizacja zostają twoje. Zapisz go jako swój preset, żeby go zachować." },
    HEAD(1, L"Text", L"Tekst"),
    { 1, K_CHOICE, L"Style", L"Styl", &S.style, 0, STYLE_COUNT - 1, 1, NULL, NULL,
      L"The look of the line: colours, shape and its own effect. Animation below adds an entrance, an exit and motion to any style.",
      L"Wygląd linijki: kolory, kształt i własny efekt. Animacja niżej dodaje wejście, wyjście i ruch do każdego stylu." },
    { 1, K_CHOICE, L"Long lines", L"Długie linijki", &S.wrap, 0, WRAP_COUNT - 1, 1, NULL, NULL,
      L"Rows under each other for long lines. Word styles keep one row, smaller.",
      L"Wiersze jeden pod drugim dla długich linijek. Style słów: jeden wiersz, mniejszy." },
    { 1, K_SLIDER, L"Brightness", L"Jasność", &S.skyBrightness, 25, 400, 5, L"%", L"%",
      L"Text brightness in the sky and around you (not on the screen).",
      L"Jasność tekstu na niebie i przy graczu (nie dotyczy ekranu)." },
    HEAD(1, L"Colour", L"Barwy"),
    { 1, K_CHOICE, L"Colours", L"Kolory", &S.palette, 0, PAL_TOTAL - 1, 1, NULL, NULL,
      L"Main and accent colour of the text. From the album cover takes them from the cover. Rainbow gives every word its own colour; the colours flow, and jump on the beat when Pulse with the music is on.",
      L"Główny i dodatkowy kolor tekstu. Z okładki albumu bierze je z okładki. Tęcza daje każdemu słowu własny kolor; kolory płyną i przeskakują w rytm, gdy włączony jest puls w rytm muzyki." },
    { 1, K_SLIDER, L"Own colour", L"Własny kolor", &S.hue, 0, 359, 5, L"°", L"°",
      L"Pick any colour on the colour wheel. Moving it switches Colours to Own colour.",
      L"Wybierz dowolny kolor z koła barw. Przesunięcie ustawia Kolory na Własny kolor." },
    { 1, K_TEXT, L"Colour code", L"Kod koloru", &g_hexRow, 0, 0, 0, NULL, NULL,
      L"Type an exact colour as #RRGGBB (or #RGB), e.g. #FF8800, and press Enter. It switches Colours to Own colour.",
      L"Wpisz dokładny kolor jako #RRGGBB (albo #RGB), np. #FF8800, i naciśnij Enter. Ustawia Kolory na Własny kolor." },
    { 1, K_CHOICE, L"Colour fill", L"Rozłożenie koloru", &S.fill, 0, FILL_COUNT - 1, 1, NULL, NULL,
      L"One colour, a gradient from the main to the accent colour across or down the line, or a new rainbow colour for every line.",
      L"Jeden kolor, gradient od głównego do dodatkowego koloru w poziomie albo w pionie, albo nowy kolor tęczy dla każdej linijki." },
    HEAD(1, L"Letters", L"Litery"),
    { 1, K_CHOICE, L"Font", L"Czcionka", &S.fontId, 0, FONT_COUNT - 1, 1, NULL, NULL,
      L"Typeface of the lyrics.", L"Krój pisma tekstu piosenki." },
    { 1, K_CHOICE, L"Weight", L"Grubość", &S.fontWeight, 0, WEIGHT_COUNT - 1, 1, NULL, NULL,
      L"How bold the lyrics are.", L"Jak gruby (pogrubiony) jest tekst piosenki." },
    { 1, K_TOGGLE, L"Italic", L"Kursywa", &S.italic, 0, 1, 1, NULL, NULL,
      L"Slanted letters.", L"Pochylone litery." },
    { 1, K_SLIDER, L"Letter spacing", L"Odstęp liter", &S.spacing, -10, 40, 5, L"%", L"%",
      L"More or less room between the letters (Windows). 0 = the font's own.",
      L"Więcej albo mniej miejsca między literami (Windows). 0 = jak w czcionce." },
    { 1, K_TOGGLE, L"Capitals", L"Wielkie litery", &S.caps, 0, 1, 1, NULL, NULL,
      L"Writes the lyrics in CAPITAL LETTERS.", L"Pisze tekst WIELKIMI LITERAMI." },
    HEAD(1, L"Glow and outline", L"Poświata i obrys"),
    { 1, K_SLIDER, L"Glow", L"Poświata", &S.glow, 0, 100, 5, L"%", L"%",
      L"A soft light around the letters. 0 = off; the Glow style always has it.",
      L"Miękkie światło wokół liter. 0 = wył.; styl Poświata ma je zawsze." },
    { 1, K_CHOICE, L"Glow colour", L"Kolor poświaty", &S.glowCol, 0, GLOWC_COUNT - 1, 1, NULL, NULL,
      L"Colour of the glow. Dark shadow makes the text easier to read on a bright sky.",
      L"Kolor poświaty. Ciemny cień poprawia czytelność na jasnym niebie." },
    { 1, K_CHOICE, L"Outline", L"Obrys", &S.outline, 0, OUTLINE_COUNT - 1, 1, NULL, NULL,
      L"The edge around each letter.", L"Krawędź wokół każdej litery." },
    { 1, K_CHOICE, L"Outline colour", L"Kolor obrysu", &S.outlineCol, 0, OUTC_COUNT - 1, 1, NULL, NULL,
      L"Colour of the edge around the letters.", L"Kolor krawędzi wokół liter." },
    HEAD(1, L"Animation", L"Animacja"),
    { 1, K_CHOICE, L"Entrance", L"Wejście", &S.enterFx, 0, ENTER_COUNT - 1, 1, NULL, NULL,
      L"How a new line comes in. Style's own keeps the style's entry; Random picks another one for every line.",
      L"Jak pojawia się nowa linijka. Jak w stylu zostawia wejście stylu; Losowo wybiera inne dla każdej linijki." },
    { 1, K_CHOICE, L"Exit", L"Wyjście", &S.exitFx, 0, EXIT_COUNT - 1, 1, NULL, NULL,
      L"How the old line leaves when the next one comes. None = it simply changes.",
      L"Jak znika stara linijka, gdy przychodzi następna. Brak = po prostu się zmienia." },
    { 1, K_CHOICE, L"Motion", L"Ruch", &S.motion, 0, MOTION_COUNT - 1, 1, NULL, NULL,
      L"How the text moves while it shows. Shake is stronger on the beat when Pulse with the music is on.",
      L"Jak tekst się porusza, gdy jest widoczny. Drżenie jest mocniejsze w rytm, gdy włączony jest puls w rytm muzyki." },
    { 1, K_SLIDER, L"Motion strength", L"Siła ruchu", &S.motionAmt, 10, 200, 10, L"%", L"%",
      L"How far the text moves.", L"Jak mocno tekst się porusza." },
    HEAD(1, L"Extras", L"Dodatki"),
    { 1, K_TOGGLE, L"Next line below", L"Następna linijka pod spodem", &S.nextLine, 0, 1, 1, NULL, NULL,
      L"Shows the upcoming line, smaller, under the current one.", L"Pokazuje kolejną linijkę, mniejszą, pod obecną." },
    { 1, K_TOGGLE, L"Countdown in long breaks", L"Odliczanie w długich przerwach", &S.breaks, 0, 1, 1, NULL, NULL,
      L"In an instrumental part of 6 s or more, three dots fill up until the singing starts again.",
      L"W części instrumentalnej od 6 s trzy kropki zapełniają się, aż śpiew wróci." },
    { 1, K_TOGGLE, L"Song title at the start", L"Tytuł piosenki na początku", &S.titleCard, 0, 1, 1, NULL, NULL,
      L"Before the first line of a song, its artist and title show for a few seconds.",
      L"Przed pierwszą linijką piosenki przez kilka sekund widać wykonawcę i tytuł." },
    { 1, K_CHOICE, L"Particles", L"Cząsteczki", &S.particles, 0, PARTS_COUNT - 1, 1, NULL, NULL,
      L"Little notes, stars, hearts, sparkles, confetti or snow around the text.",
      L"Małe nutki, gwiazdki, serduszka, iskierki, konfetti albo śnieg wokół tekstu." },
    { 1, K_CHOICE, L"Moment effect", L"Efekt chwili", &S.moment, 0, MOMENT_COUNT - 1, 1, NULL, NULL,
      L"A burst at special moments: sparks fly from each word as it is sung, or notes burst out, a shooting star or a firework crosses the sky when a new line starts.",
      L"Wybuch w ważnych chwilach: iskry lecą z każdego śpiewanego słowa, albo przy nowej linijce wybuchają nutki, niebo przecina spadająca gwiazda lub fajerwerk." },
    { 1, K_SLIDER, L"Pulse with the music", L"Puls w rytm muzyki", &S.pulse, 0, 100, 5, L"%", L"%",
      L"Text and particles pulse with the sound of your PC (Windows). Only the loudness is read, nothing is recorded. 0 = off.",
      L"Tekst i cząsteczki pulsują w rytm dźwięku z komputera (Windows). Czytana jest tylko głośność, nic nie jest nagrywane. 0 = wył." },
    HEAD(1, L"Background", L"Tło"),
    { 1, K_TOGGLE, L"Background behind the text", L"Tło za tekstem", &S.background, 0, 1, 1, NULL, NULL,
      L"A dark rounded box behind the text, easier to read on a bright sky.",
      L"Ciemny, zaokrąglony prostokąt za tekstem, czytelniejszy na jasnym niebie." },
    { 1, K_SLIDER, L"Background opacity", L"Krycie tła", &S.bgOpacity, 10, 90, 5, L"%", L"%",
      L"How dark the box behind the text is.", L"Jak ciemny jest prostokąt za tekstem." },

    HEAD(2, L"In the sky", L"Na niebie"),
    { 2, K_SLIDER, L"Size", L"Rozmiar", &S.skySize, 25, 300, 5, L"%", L"%",
      L"Size of the text in the sky.", L"Wielkość tekstu na niebie." },
    { 2, K_SLIDER, L"Height above the horizon", L"Wysokość nad horyzontem", &S.skyElevation, 5, 80, 1, L"°", L"°",
      L"How high above the horizon the text hangs.", L"Jak wysoko nad horyzontem wisi tekst." },
    { 2, K_CHOICE, L"Clouds", L"Chmury", &S.clouds, 0, CLOUDS_COUNT - 1, 1, NULL, NULL,
      L"Whether clouds pass over the text. Auto: the text goes in front of Aurora Shaders' clouds and behind the game's own.",
      L"Czy chmury przesuwają się po tekście. Automatycznie: tekst jest przed chmurami Aurora Shaders, a za zwykłymi chmurami gry." },

    HEAD(3, L"Position", L"Położenie"),
    { 3, K_CHOICE, L"Placement", L"Ustawienie", &S.worldPlace, 0, PLACE_COUNT - 1, 1, NULL, NULL,
      L"Where each new line appears: ahead of you or to the sides.",
      L"Gdzie pojawia się każda nowa linijka: przed tobą albo po bokach." },
    { 3, K_SLIDER, L"Lines in one place", L"Linijek w jednym miejscu", &S.worldRun, 1, 10, 1, L"", L"",
      L"Placements in turn: how many lines stay in one place before moving on (1 = every line).",
      L"Ustawienia na zmianę: ile linijek zostaje w jednym miejscu, zanim przejdą dalej (1 = co linijkę)." },
    { 3, K_SLIDER, L"Side angle", L"Kąt z boku", &S.worldSpread, 10, 80, 5, L"°", L"°",
      L"How far to the side the lines appear.", L"Jak daleko z boku pojawiają się linijki." },
    { 3, K_SLIDER, L"Distance", L"Odległość", &S.worldDistance, 2, 30, 1, L" blocks", L" bl.",
      L"How far from you the text stands.", L"Jak daleko od ciebie stoi tekst." },
    { 3, K_SLIDER, L"Height (eye level = 0)", L"Wysokość (oczy = 0)", &S.worldHeight, -30, 60, 1, L" blocks", L" bl.",
      L"Height of the text compared to your eyes.", L"Wysokość tekstu względem twoich oczu." },
    { 3, K_SLIDER, L"Size", L"Rozmiar", &S.worldSize, 25, 300, 5, L"%", L"%",
      L"Size of the text around you.", L"Wielkość tekstu przy graczu." },
    { 3, K_TOGGLE, L"Visible through walls", L"Widoczny przez ściany", &S.worldWalls, 0, 1, 1, NULL, NULL,
      L"Shows the text even when blocks are in the way.", L"Pokazuje tekst, nawet gdy zasłaniają go bloki." },
    HEAD(3, L"Following", L"Podążanie"),
    { 3, K_CHOICE, L"Following", L"Podążanie", &S.worldFollow, 0, FOLLOW_COUNT - 1, 1, NULL, NULL,
      L"How the text follows you. Stays in the world: each line stays where it appeared and you can walk past it.",
      L"Jak tekst za tobą podąża. Zostaje w świecie: linijka zostaje tam, gdzie się pojawiła, i możesz ją minąć." },
    { 3, K_SLIDER, L"Following speed", L"Szybkość podążania", &S.worldFollowSpeed, 1, 100, 1, L"%", L"%",
      L"How quickly the text catches up in \"Glides after you\".",
      L"Jak szybko tekst cię dogania w trybie „Płynie za tobą”." },
    { 3, K_SLIDER, L"Old line stays", L"Stara linijka znika po", &S.worldOld, 0, 10000, 250, L" s", L" s",
      L"Stays in the world: how long the line before stays, then it fades (0 = at once).",
      L"Zostaje w świecie: jak długo zostaje poprzednia linijka, potem znika (0 = od razu)." },
    { 3, K_TOGGLE, L"Keep in view", L"Trzymaj w polu widzenia", &S.worldKeep, 0, 1, 1, NULL, NULL,
      L"Never lets the text drift far from where you look (not in Stays in the world).",
      L"Nie pozwala, by tekst uciekł daleko od wzroku (nie w trybie Zostaje w świecie)." },
    { 3, K_TOGGLE, L"Gentle floating", L"Delikatne unoszenie", &S.worldFloat, 0, 1, 1, NULL, NULL,
      L"The text bobs gently up and down here. Look > Animation > Motion moves it in every mode.",
      L"Tekst lekko unosi się i opada tutaj. Wygląd > Animacja > Ruch porusza nim w każdym trybie." },

    HEAD(4, L"On the screen", L"Na ekranie"),
    { 4, K_SLIDER, L"Size", L"Rozmiar", &S.screenSize, 25, 300, 5, L"%", L"%",
      L"Size of the text on the screen.", L"Wielkość tekstu na ekranie." },
    { 4, K_SLIDER, L"Position from the top", L"Pozycja od góry", &S.screenY, 5, 95, 1, L"%", L"%",
      L"How far down the screen the text sits.", L"Jak nisko na ekranie jest tekst." },
    { 4, K_CHOICE, L"Side", L"Strona", &S.screenSide, 0, SIDE_COUNT - 1, 1, NULL, NULL,
      L"Where the line sits across the screen. In turn: every new line moves to the other side.",
      L"Gdzie w poziomie stoi linijka. Na zmianę: każda nowa linijka przechodzi na drugą stronę." },

    HEAD(5, L"Panel", L"Panel"),
    { 5, K_TOGGLE, L"Show what is playing", L"Pokazuj, co gra", &S.widget, 0, 1, 1, NULL, NULL,
      L"A small panel with the cover, title and artist of the song.",
      L"Mały panel z okładką, tytułem i wykonawcą piosenki." },
    { 5, K_CHOICE, L"Layout", L"Układ", &S.widgetLayout, 0, WLAY_COUNT - 1, 1, NULL, NULL,
      L"What the panel shows: title and artist in two rows, everything in one line, or only the cover.",
      L"Co pokazuje panel: tytuł i wykonawcę w dwóch wierszach, wszystko w jednej linijce albo samą okładkę." },
    { 5, K_CHOICE, L"Background", L"Tło", &S.widgetBg, 0, WBG_COUNT - 1, 1, NULL, NULL,
      L"Behind the panel: nothing (text with a soft shadow), dark glass or a card.",
      L"Za panelem: nic (tekst z miękkim cieniem), ciemne szkło albo karta." },
    { 5, K_CHOICE, L"Place", L"Miejsce", &S.widgetCorner, 0, 4, 1, NULL, NULL,
      L"A corner, or drag the panel anywhere with the mouse while this menu is open.",
      L"Róg ekranu albo przy otwartym menu chwyć panel myszką i przeciągnij go, gdzie chcesz." },
    { 5, K_SLIDER, L"Size", L"Rozmiar", &S.widgetSize, 50, 200, 5, L"%", L"%",
      L"Size of the panel.", L"Wielkość panelu." },
    { 5, K_TOGGLE, L"Song progress", L"Pasek postępu", &S.widgetProgress, 0, 1, 1, NULL, NULL,
      L"A thin line in the panel showing how far into the song you are.",
      L"Cienka linia w panelu pokazująca, ile piosenki już minęło." },
    { 5, K_TOGGLE, L"Album cover", L"Okładka", &S.widgetCover, 0, 1, 1, NULL, NULL,
      L"Shows the album cover from your music player.", L"Pokazuje okładkę albumu z odtwarzacza." },
    { 5, K_CHOICE, L"Cover shape", L"Kształt okładki", &S.widgetShape, 0, WSHAPE_COUNT - 1, 1, NULL, NULL,
      L"Vinyl record: a round record with grooves that turns while music plays.",
      L"Płyta winylowa: okrągła płyta z rowkami, która kręci się, gdy gra muzyka." },
    { 5, K_CHOICE, L"Equaliser", L"Słupki korektora", &S.widgetEq, 0, WEQ_COUNT - 1, 1, NULL, NULL,
      L"The small bouncing bars while music plays. Cover colour takes the strongest colour of the album cover.",
      L"Małe skaczące słupki, gdy gra muzyka. Kolor okładki bierze najmocniejszy kolor z okładki albumu." },
    HEAD(5, L"Animation", L"Animacja"),
    { 5, K_CHOICE, L"When a song starts", L"Gdy zaczyna się utwór", &S.widgetAnim, 0, WANIM_COUNT - 1, 1, NULL, NULL,
      L"How the panel comes in for a new song. Slide in also slides it out when it hides.",
      L"Jak panel wchodzi przy nowym utworze. Wjeżdża z boku: chowając się, też odjeżdża." },
    { 5, K_CHOICE, L"Show the panel", L"Pokazuj panel", &S.widgetShow, 0, WSHOW_COUNT - 1, 1, NULL, NULL,
      L"Always, or only for 8 seconds after a song starts (always while this menu is open).",
      L"Zawsze albo tylko przez 8 sekund po starcie utworu (przy otwartym menu zawsze)." },
};
#define ROW_COUNT ((int)(sizeof ROWS / sizeof ROWS[0]))
#define TAB_COUNT 6
static const wchar_t *TAB_EN[TAB_COUNT] = { L"General", L"Look", L"Sky", L"Around you", L"Screen", L"Now playing" };
static const wchar_t *TAB_PL[TAB_COUNT] = { L"Ogólne", L"Wygląd", L"Niebo", L"Przy graczu", L"Ekran", L"Teraz gra" };
// Each tab has its colour (tile rim, name, section titles) and a Segoe MDL2 glyph.
static const COLORREF TABCOL[TAB_COUNT] = { RGB(230, 181, 102), RGB(232, 143, 176), RGB(127, 182, 232),
    RGB(127, 209, 168), RGB(179, 157, 219), RGB(240, 163, 94) };
static const wchar_t *TAB_ICON[TAB_COUNT] = { L"\xE713", L"\xE790", L"\xE753", L"\xE707", L"\xE7F4", L"\xE8D6" };
static const wchar_t *UPDATE_SHORT_EN[UPDATE_COUNT] = { L"Off", L"Tell me", L"Install" };
static const wchar_t *UPDATE_SHORT_PL[UPDATE_COUNT] = { L"Wył.", L"Powiedz", L"Instaluj" };
static const wchar_t *CORNER_EN[5] = { L"Top left", L"Top right", L"Bottom left", L"Bottom right", L"Your spot (dragged)" };
static const wchar_t *CORNER_PL[5] = { L"Lewy górny róg", L"Prawy górny róg", L"Lewy dolny róg", L"Prawy dolny róg", L"Własne (przeciągnięte)" };

static int g_menuTab;                  // g_menuSel: -1 = tab bar, else index in the shown list
static wchar_t g_search[40];
static bool g_searchFocus, g_dragWin;
static int g_scroll, g_hover = -1, g_dragRow = -1;
static int g_drop = -1, g_dropTop, g_dropHi;   // open drop-down: shown item, first visible option, pointed option
static int g_tabX0[TAB_COUNT], g_tabX1[TAB_COUNT];
static float g_menuPX = -1, g_menuPY = -1;   // top-left in pixels, -1 = default place
static float g_mX0, g_mY0, g_mScale = 1;     // where the menu was drawn last frame
static int g_menuPW, g_menuPH, g_widPW, g_widPH;   // panel sizes in pixels (last render)
static float g_wX0, g_wY0, g_wW, g_wH;              // where the widget was drawn (pixels), w = 0: not shown
static float g_scrW = 1, g_scrH = 1;                // window size in pixels
static bool g_dragWid;
static float g_wDX, g_wDY;
static float g_dragDX, g_dragDY;

static bool contains_ci(const wchar_t *hay, const wchar_t *needle)
{
    wchar_t h[160], n[40];
    wcsncpy(h, hay, 159); h[159] = 0;
    wcsncpy(n, needle, 39); n[39] = 0;
    CharLowerBuffW(h, (DWORD)wcslen(h));
    CharLowerBuffW(n, (DWORD)wcslen(n));
    return wcsstr(h, n) != NULL;
}

// The rows shown now: the tab's rows, or every row whose label / tab matches the search
// (in both languages).
static int menu_items(const Row **out)
{
    int n = 0;
    for (int i = 0; i < ROW_COUNT; i++) {
        const Row *r = &ROWS[i];
        bool ok = !g_search[0] ? r->tab == g_menuTab : r->kind != K_HEADER && (
            contains_ci(r->pl, g_search) || contains_ci(r->en, g_search) ||
            contains_ci(TAB_PL[r->tab], g_search) || contains_ci(TAB_EN[r->tab], g_search));
        if (ok) out[n++] = r;
    }
    return n;
}

static void row_value(const Row *r, wchar_t *out, int cap)
{
    int v = *r->v;
    if (r->v == &S.mode) _snwprintf(out, cap, L"%ls", TR(MODE_EN, MODE_PL)[v]);
    else if (r->v == &S.style) _snwprintf(out, cap, L"%ls  %d/%d", TR(STYLE_EN, STYLE_PL)[v], v + 1, STYLE_COUNT);
    else if (r->v == &S.palette) _snwprintf(out, cap, L"%ls", TR(PALETTE_EN, PALETTE_PL)[v]);
    else if (r->v == &S.widgetCorner) _snwprintf(out, cap, L"%ls", TR(CORNER_EN, CORNER_PL)[v]);
    else if (r->v == &S.fontId) _snwprintf(out, cap, L"%ls", FONTS[v]);
    else if (r->v == &S.fontWeight) _snwprintf(out, cap, L"%ls", TR(WEIGHT_EN, WEIGHT_PL)[v]);
    else if (r->v == &S.lobbyLook) _snwprintf(out, cap, L"%ls", TR(LOBBY_EN, LOBBY_PL)[v]);
    else if (r->v == &S.updates) _snwprintf(out, cap, L"%ls", TR(UPDATE_EN, UPDATE_PL)[v]);
    else if (r->v == &S.widgetLayout) _snwprintf(out, cap, L"%ls", TR(WLAY_EN, WLAY_PL)[v]);
    else if (r->v == &S.widgetBg) _snwprintf(out, cap, L"%ls", TR(WBG_EN, WBG_PL)[v]);
    else if (r->v == &S.widgetShape) _snwprintf(out, cap, L"%ls", TR(WSHAPE_EN, WSHAPE_PL)[v]);
    else if (r->v == &S.widgetEq) _snwprintf(out, cap, L"%ls", TR(WEQ_EN, WEQ_PL)[v]);
    else if (r->v == &S.widgetAnim) _snwprintf(out, cap, L"%ls", TR(WANIM_EN, WANIM_PL)[v]);
    else if (r->v == &S.widgetShow) _snwprintf(out, cap, L"%ls", TR(WSHOW_EN, WSHOW_PL)[v]);
    else if (r->v == &S.worldPlace) _snwprintf(out, cap, L"%ls", TR(PLACE_EN, PLACE_PL)[v]);
    else if (r->v == &S.worldFollow) _snwprintf(out, cap, L"%ls", TR(FOLLOW_EN, FOLLOW_PL)[v]);
    else if (r->v == &S.wrap) _snwprintf(out, cap, L"%ls", TR(WRAP_EN, WRAP_PL)[v]);
    else if (r->v == &S.particles) _snwprintf(out, cap, L"%ls", TR(PARTS_EN, PARTS_PL)[v]);
    else if (r->v == &S.enterFx) _snwprintf(out, cap, L"%ls", TR(ENTER_EN, ENTER_PL)[v]);
    else if (r->v == &S.exitFx) _snwprintf(out, cap, L"%ls", TR(EXIT_EN, EXIT_PL)[v]);
    else if (r->v == &S.motion) _snwprintf(out, cap, L"%ls", TR(MOTION_EN, MOTION_PL)[v]);
    else if (r->v == &S.moment) _snwprintf(out, cap, L"%ls", TR(MOMENT_EN, MOMENT_PL)[v]);
    else if (r->v == &S.glowCol) _snwprintf(out, cap, L"%ls", TR(GLOWC_EN, GLOWC_PL)[v]);
    else if (r->v == &S.outline) _snwprintf(out, cap, L"%ls", TR(OUTLINE_EN, OUTLINE_PL)[v]);
    else if (r->v == &S.outlineCol) _snwprintf(out, cap, L"%ls", TR(OUTC_EN, OUTC_PL)[v]);
    else if (r->v == &S.fill) _snwprintf(out, cap, L"%ls", TR(FILL_EN, FILL_PL)[v]);
    else if (r->v == &S.pauseShow) _snwprintf(out, cap, L"%ls", TR(PAUSE_EN, PAUSE_PL)[v]);
    else if (r->v == &S.screenSide) _snwprintf(out, cap, L"%ls", TR(SIDE_EN, SIDE_PL)[v]);
    else if (r->v == &S.clouds) _snwprintf(out, cap, L"%ls", TR(CLOUDS_EN, CLOUDS_PL)[v]);
    else if (r->v == &S.spacing) _snwprintf(out, cap, v ? L"%+d%%" : L"%d%%", v);
    else if (r->v == &g_pick) {
        if (v < 0) _snwprintf(out, cap, L"%ls", TR(L"Your changes (not saved)", L"Twoje zmiany (niezapisane)"));
        else if (v < MYPRESET_COUNT)
        {
            if (g_slotUsed[v] && g_presetName[v][0]) _snwprintf(out, cap, L"%d · %ls", v + 1, g_presetName[v]);
            else _snwprintf(out, cap, g_slotUsed[v] ? TR(L"My preset %d", L"Mój preset %d") : TR(L"My preset %d  (empty)", L"Mój preset %d  (pusty)"), v + 1);
        }
        else _snwprintf(out, cap, L"%ls", TR(PRESET_EN, PRESET_PL)[v - MYPRESET_COUNT + 1]);
    }
    else if (r->kind == K_TOGGLE) _snwprintf(out, cap, L"%ls", v ? TR(L"On", L"Wł.") : TR(L"Off", L"Wył."));
    else if (r->v == &S.worldHeight) _snwprintf(out, cap, L"%+.1f%ls", v / 10.0, TR(r->unitEn, r->unitPl));
    else if (r->v == &S.worldOld) _snwprintf(out, cap, L"%d%ls%02d s", v / 1000, TR(L".", L","), (v % 1000) / 10);
    else if (r->v == &S.offsetMs || r->v == &g_songOff) _snwprintf(out, cap, L"%+d%ls", v, TR(r->unitEn, r->unitPl));
    else if (r->v == &g_actLyrics) _snwprintf(out, cap, L"%ls", TR(L"Open", L"Otwórz"));
    else if (r->v == &g_actSite) _snwprintf(out, cap, L"%ls", TR(L"Visit josza.eu", L"Odwiedź josza.eu"));
    else if (r->v == &g_actCopy) _snwprintf(out, cap, L"%ls", TR(L"Copy code", L"Kopiuj kod"));
    else _snwprintf(out, cap, L"%d%ls", v, TR(r->unitEn, r->unitPl));
    out[cap - 1] = 0;
}

// dir = -1 / +1; boost grows while a key is held. Choices wrap, numbers clamp.
// New font / weight / capitals: the lyric font is made again and the line drawn again.
static void font_reset(void)
{
    if (g_lyricFont) DeleteObject(g_lyricFont);
    g_lyricFont = NULL;
    wcsncpy(S.font, FONTS[S.fontId], 63);
    S.font[63] = 0;
    g_shownIdx = -2;
}

// "This song only": kept in song-timing.ini, one key per track ("Artist – Title" hashed).
static void song_flush(void)
{
    if (!g_songDirty || !g_songKey[0]) return;
    g_songDirty = false;
    wchar_t v[16];
    _snwprintf(v, 16, L"%d", g_songOff);
    v[15] = 0;
    WritePrivateProfileStringW(L"SongTiming", g_songKey, v, g_songIni);
}

static void song_track(const wchar_t *track)   // when the track may have changed (rare, not per frame)
{
    wchar_t key[12] = L"";
    if (track[0]) {
        unsigned h = 2166136261u;
        for (const wchar_t *c = track; *c; c++) { h ^= (unsigned)*c; h *= 16777619u; }
        _snwprintf(key, 12, L"s%08x", h);
        key[11] = 0;
    }
    if (!wcscmp(key, g_songKey)) return;
    song_flush();
    wcscpy(g_songKey, key);
    g_songOff = 0;
    if (key[0]) {
        wchar_t s[24];
        GetPrivateProfileStringW(L"SongTiming", key, L"0", s, 24, g_songIni);
        g_songOff = clampi((int)wcstol(s, NULL, 10), -5000, 5000);
    }
}

static void toast(const wchar_t *text, double now);

static void my_preset_save(int slot)
{
    wchar_t dir[MAX_PATH], keep[MAX_PATH];
    _snwprintf(dir, MAX_PATH, L"%ls" SL_SEP L"presets", g_dir);
    dir[MAX_PATH - 1] = 0;
    make_dir(dir);
    wcscpy(keep, g_ini);
    my_preset_path(g_ini, slot);
    settings_save();   // the same keys as settings.ini, into the preset file
    wcscpy(g_ini, keep);
    g_slotUsed[slot] = my_preset_exists(slot);
}

static void my_preset_name(int slot, const wchar_t *name)
{
    wchar_t path[MAX_PATH];
    my_preset_path(path, slot);
    wcsncpy(g_presetName[slot], name, NAME_MAX);
    g_presetName[slot][NAME_MAX] = 0;
    WritePrivateProfileStringW(L"SkyLyrics", L"PresetName", g_presetName[slot], path);
}

// Puts on all settings of a preset file. Not a look: the update choice, language, keys and the
// global timing stay as they are.
static void look_load(const wchar_t *path)
{
    wchar_t keep[MAX_PATH];
    int updates = S.updates, lang = S.lang, off = S.offsetMs, k[4] = { S.menuKey, S.toggleKey, S.earlierKey, S.laterKey };
    wcscpy(keep, g_ini);
    wcscpy(g_ini, path);
    settings_read();
    wcscpy(g_ini, keep);
    S.updates = updates;
    S.lang = lang;
    S.offsetMs = off;
    S.menuKey = k[0]; S.toggleKey = k[1]; S.earlierKey = k[2]; S.laterKey = k[3];
    settings_save();
    font_reset();
    g_ancOk = g_prevOk = false;
}

static bool my_preset_load(int slot)
{
    wchar_t path[MAX_PATH];
    my_preset_path(path, slot);
    if (!file_exists(path)) return false;
    look_load(path);
    return true;
}

// Preset codes: all of a look as one line of text ("SL1-..."), to share anywhere and paste back.
// Made from the same ini keys as a preset file, so a pasted code goes through settings_read and its
// clamps like any file. Bytes: format 1, font name (varint length + varint chars), one zigzag
// varint per CODE_KEYS entry, 16-bit checksum; then base64url.
// CODE_KEYS is append-only: an older code lacks the newest keys (they get defaults), a newer one
// has more (ignored). Not in a code: OffsetMs, AutoUpdate, Language, the keys, PresetPick.
static const wchar_t *const CODE_KEYS[] = {
    L"Mode", L"Style", L"Palette", L"SkyElevation", L"SkySize", L"SkyBrightness", L"ScreenY", L"ScreenSize",
    L"WorldDistance", L"WorldHeight", L"WorldSize", L"WorldThroughWalls", L"NextLine", L"Background",
    L"BackgroundOpacity", L"Widget", L"WidgetCorner", L"WidgetX", L"FontWeight", L"Capitals", L"WidgetProgress",
    L"WidgetY", L"WidgetSize", L"WidgetCover", L"WidgetLayout", L"WidgetBackground", L"WidgetCoverShape",
    L"WidgetEqualiser", L"WidgetAnimation", L"WidgetShow", L"MenuLyrics", L"MenuLyricsLook", L"Preset",
    L"WorldPlacement", L"WorldSideAngle", L"WorldSideLines", L"WorldFollow", L"WorldFollowSpeed", L"WorldFloat",
    L"WorldKeepInView", L"LineWrap", L"Particles", L"WorldOldLineMs", L"MusicPulse", L"BreakCountdown",
    L"SongTitle", L"OwnColourHue", L"OwnColour", L"Entrance", L"Exit", L"Motion", L"MotionStrength",
    L"MomentEffect", L"Italic", L"LetterSpacing", L"Glow", L"GlowColour", L"Outline", L"OutlineColour",
    L"ColourFill", L"WhenPaused", L"ScreenSide", L"SkyClouds",
};
#define CODE_N (int)(sizeof CODE_KEYS / sizeof *CODE_KEYS)
#define CODE_BYTES 512
#define CODE_TEXT (CODE_BYTES * 4 / 3 + 8)
static const char B64URL[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
enum { CODE_OK, CODE_NONE, CODE_BAD, CODE_NEWER };

static unsigned code_sum(const unsigned char *b, int n)
{
    unsigned h = 2166136261u;   // FNV-1a, folded to 16 bits
    for (int i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return (h ^ h >> 16) & 0xFFFF;
}

static int code_put(unsigned char *b, int n, int v)
{
    unsigned u = (unsigned)v << 1 ^ (unsigned)-(v < 0);   // zigzag: small negatives stay short
    do {
        if (n >= CODE_BYTES - 2) return n;   // never: a look is ~100 bytes
        b[n++] = (unsigned char)((u & 127) | (u > 127 ? 128 : 0));
        u >>= 7;
    } while (u);
    return n;
}

static bool code_get(const unsigned char *b, int *p, int n, int *v)
{
    unsigned u = 0;
    for (int sh = 0; sh < 35; sh += 7) {
        if (*p >= n) return false;
        unsigned c = b[(*p)++];
        u |= (c & 127) << sh;
        if (!(c & 128)) { *v = (int)(u >> 1) ^ -(int)(u & 1); return true; }
    }
    return false;
}

static void code_path(wchar_t *out)
{
    _snwprintf(out, MAX_PATH, L"%ls" SL_SEP L"presets" SL_SEP L"code.ini", g_dir);
    out[MAX_PATH - 1] = 0;
}

static void file_clear(const wchar_t *path)
{
    FILE *f = _wfopen(path, L"wb");
    if (f) fclose(f);
}

// The current look as a code, NUL-terminated ASCII; out holds CODE_TEXT chars.
static void preset_code_make(char *out)
{
    wchar_t path[MAX_PATH], keep[MAX_PATH], dir[MAX_PATH], v[24];
    _snwprintf(dir, MAX_PATH, L"%ls" SL_SEP L"presets", g_dir);
    dir[MAX_PATH - 1] = 0;
    make_dir(dir);
    code_path(path);
    file_clear(path);
    wcscpy(keep, g_ini);
    wcscpy(g_ini, path);
    settings_save();
    wcscpy(g_ini, keep);
    unsigned char b[CODE_BYTES];
    int n = 0, fl = (int)wcslen(S.font);
    b[n++] = 1;
    n = code_put(b, n, fl);
    for (int i = 0; i < fl; i++) n = code_put(b, n, S.font[i]);
    for (int i = 0; i < CODE_N; i++) {
        GetPrivateProfileStringW(L"SkyLyrics", CODE_KEYS[i], L"0", v, 24, path);
        int x = (int)wcstol(v, NULL, 10);
        if (i == 0) for (int m = 0; m < MODE_COUNT; m++) if (!_wcsicmp(v, MODE_IDS[m])) x = m;   // Mode is a word
        n = code_put(b, n, x);
    }
    unsigned sum = code_sum(b, n);
    b[n++] = (unsigned char)(sum >> 8);
    b[n++] = (unsigned char)sum;
    char *o = out + sprintf(out, "SL1-");
    for (int i = 0; i < n; i += 3) {
        unsigned w = (unsigned)b[i] << 16 | (i + 1 < n ? b[i + 1] << 8 : 0) | (i + 2 < n ? b[i + 2] : 0);
        int k = n - i >= 3 ? 4 : n - i + 1;
        for (int j = 0; j < k; j++) *o++ = B64URL[w >> (18 - 6 * j) & 63];
    }
    *o = 0;
}

// Puts on the look of a code found anywhere in text (Discord may add quotes or `` around it).
static int preset_code_read(const char *text)
{
    const char *c = text ? strstr(text, "SL1-") : NULL;
    if (!c) return CODE_NONE;
    c += 4;
    unsigned char b[CODE_BYTES];
    int n = 0, bits = 0;
    unsigned acc = 0;
    for (; *c; c++) {
        const char *q = strchr(B64URL, *c);
        if (!q) break;
        acc = acc << 6 | (unsigned)(q - B64URL);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= CODE_BYTES) return CODE_BAD;
            b[n++] = (unsigned char)(acc >> bits);
        }
    }
    if (n < 4 || code_sum(b, n - 2) != ((unsigned)b[n - 2] << 8 | b[n - 1])) return CODE_BAD;
    if (b[0] != 1) return CODE_NEWER;
    n -= 2;
    int p = 1, fl, ch, x;
    wchar_t font[64], v[16], path[MAX_PATH];
    if (!code_get(b, &p, n, &fl) || fl < 0 || fl > 63) return CODE_BAD;
    for (int i = 0; i < fl; i++) {
        if (!code_get(b, &p, n, &ch) || ch < 32 || ch > 0xFFFF) return CODE_BAD;
        font[i] = (wchar_t)ch;
    }
    font[fl] = 0;
    code_path(path);
    file_clear(path);
    _snwprintf(v, 16, L"%d", SETTINGS_VERSION);
    WritePrivateProfileStringW(L"SkyLyrics", L"Version", v, path);
    if (fl) WritePrivateProfileStringW(L"SkyLyrics", L"Font", font, path);
    for (int i = 0; i < CODE_N && code_get(b, &p, n, &x); i++) {
        if (i == 0) { WritePrivateProfileStringW(L"SkyLyrics", L"Mode", MODE_IDS[clampi(x, 0, MODE_COUNT - 1)], path); continue; }
        _snwprintf(v, 16, L"%d", x);
        v[15] = 0;
        WritePrivateProfileStringW(L"SkyLyrics", CODE_KEYS[i], v, path);
    }
    look_load(path);   // settings_read clamps every value
    return CODE_OK;
}

// Clipboard through the game's own SDL (Windows and Linux alike).
typedef bool (*PFN_SetClipboardText)(const char *);
typedef char *(*PFN_GetClipboardText)(void);
typedef void (*PFN_SDLFree)(void *);

static void preset_code_copy(void)
{
    static char code[CODE_TEXT];
    PFN_SetClipboardText set = (PFN_SetClipboardText)(void *)GetProcAddress(g_real, "SDL_SetClipboardText");
    preset_code_make(code);
    bool ok = set && set(code);
    toast(ok ? TR(L"Preset code copied: paste it on Discord or anywhere", L"Kod presetu skopiowany: wklej go na Discordzie albo gdziekolwiek")
             : TR(L"Could not copy the preset code", L"Nie udało się skopiować kodu presetu"), g_lastMs);
}

// Ctrl+V in the code field: the clipboard's printable ASCII goes in (a code is ASCII only).
static void code_field_paste(void)
{
    PFN_GetClipboardText get = (PFN_GetClipboardText)(void *)GetProcAddress(g_real, "SDL_GetClipboardText");
    PFN_SDLFree sfree = (PFN_SDLFree)(void *)GetProcAddress(g_real, "SDL_free");
    char *text = get ? get() : NULL;
    size_t n = wcslen(g_codeBuf);
    for (const char *c = text; c && *c && n < CODE_FIELD; c++) if (*c > 32 && *c < 127) g_codeBuf[n++] = (wchar_t)*c;
    g_codeBuf[n] = 0;
    if (text && sfree) sfree(text);
    g_menuDirty = true;
}

static void code_field_apply(void)   // Enter in the code field
{
    char text[CODE_FIELD + 1];
    int i = 0;
    for (; g_codeBuf[i] && i < CODE_FIELD; i++) text[i] = g_codeBuf[i] < 128 ? (char)g_codeBuf[i] : '?';
    text[i] = 0;
    int r = preset_code_read(text);
    if (r == CODE_OK) { g_pick = -1; g_codeBuf[0] = 0; }
    else if (r == CODE_NONE && !text[0]) return;   // an empty field: nothing to say
    static const wchar_t *const EN[] = { L"Preset code pasted: the look is on. Save it as your preset to keep it",
        L"Not a preset code: it starts with SL1-", L"This preset code is damaged: copy it again, all of it",
        L"This preset code is from a newer SkyLyrics: update first" };
    static const wchar_t *const PL[] = { L"Kod presetu wklejony: wygląd włączony. Zapisz go jako swój preset, żeby go zachować",
        L"To nie jest kod presetu: zaczyna się od SL1-", L"Ten kod presetu jest uszkodzony: skopiuj go jeszcze raz, w całości",
        L"Ten kod presetu jest z nowszego SkyLyrics: najpierw zaktualizuj" };
    toast(TR(EN[r], PL[r]), g_lastMs);
    g_menuDirty = true;
}


static void row_action(const Row *r)
{
    if (r->v == &g_actLyrics) {
        wchar_t dir[MAX_PATH];
        _snwprintf(dir, MAX_PATH, L"%ls" SL_SEP L"my-lyrics", g_dir);
        dir[MAX_PATH - 1] = 0;
        make_dir(dir);
        np_open_url(dir);
    } else if (r->v == &g_actSite) np_open_url(SITE_URL);
    else if (r->v == &g_actCopy) preset_code_copy();
}

// Choosing a preset puts its look on; changing a look row by hand makes it "own settings".
static void row_changed(const Row *r)
{
    wchar_t m[96];
    if (r->v == &g_saveTo) {   // save everything as my preset N
        int i = g_saveTo;
        g_saveTo = -1;
        if (i < 0) return;
        g_pick = i;
        g_textFocus = NULL;
        my_preset_save(i);
        my_preset_name(i, g_nameBuf);
        if (g_nameBuf[0]) _snwprintf(m, 96, TR(L"Saved as %d · %ls", L"Zapisano jako %d · %ls"), i + 1, g_nameBuf);
        else _snwprintf(m, 96, TR(L"Saved as my preset %d", L"Zapisano jako mój preset %d"), i + 1);
        m[95] = 0;
        toast(m, g_lastMs);
        return;
    }
    if (r->v == &g_pick && g_pick >= 0 && g_pick < MYPRESET_COUNT) {   // my preset: all settings back
        int i = g_pick;
        if (my_preset_load(i)) _snwprintf(m, 96, TR(L"My preset %d is on", L"Mój preset %d włączony"), i + 1);
        else _snwprintf(m, 96, TR(L"My preset %d is empty: save it first below", L"Mój preset %d jest pusty: najpierw zapisz go niżej"), i + 1);
        g_pick = g_slotUsed[i] ? i : -1;
        if (g_pick >= 0) wcscpy(g_nameBuf, g_presetName[i]);
        m[95] = 0;
        toast(m, g_lastMs);
        return;
    }
    if (r->v == &g_pick) {   // ready-made look: only the look changes
        if (g_pick < 0) return;
        S.preset = g_pick - MYPRESET_COUNT + 1;
        const int *p = PRESETS[S.preset];
        S.style = p[0]; S.palette = p[1]; S.nextLine = p[2]; S.background = p[3]; S.bgOpacity = p[4]; S.skyBrightness = p[5];
        S.fontId = p[6]; S.fontWeight = p[7]; S.caps = p[8];
        S.italic = 0; S.spacing = 0; S.glow = 0; S.glowCol = 0; S.outline = 2; S.outlineCol = 0; S.fill = 0;   // as the look was made
        font_reset();
        return;
    }
    if (r->v == &g_nameRow || r->v == &g_hexRow) return;
    if (r->v == &S.lang) { lang_apply(); return; }
    if (r->v == &S.hue) { S.palette = PAL_OWN; S.ownRgb = hue_rgb(S.hue); }
    if (r->v != &g_songOff && r->v != &S.offsetMs && r->v != &S.updates) g_pick = -1;   // changed by hand
    if (r->v == &S.worldFollow || r->v == &S.worldDistance || r->v == &S.worldHeight ||
               r->v == &S.worldPlace || r->v == &S.worldSpread || r->v == &S.worldRun) {
        g_ancOk = false;   // "Stays in the world": placed again where you look now
        if (r->v == &S.worldFollow) g_prevOk = false;
    } else if (r->v == &S.wrap) {
        g_shownIdx = -2;   // draw the line again
    } else if (r->v == &g_songOff) {
        if (g_songKey[0]) g_songDirty = true; else g_songOff = 0;   // nothing playing: nothing to remember
    } else if (r->tab == 1 && r->v != &S.particles && r->v != &S.pulse && r->v != &S.moment && r->v != &S.enterFx &&
               r->v != &S.exitFx && r->v != &S.motion && r->v != &S.motionAmt) {   // these leave the look preset alone
        S.preset = 0;
        if (r->v == &S.fontId || r->v == &S.fontWeight || r->v == &S.caps || r->v == &S.style || r->v == &S.italic ||
            r->v == &S.spacing) font_reset();
    }
}

static void row_change(const Row *r, int dir, int boost)
{
    if (r->kind == K_SLIDER) *r->v = clampi(*r->v + dir * r->step * boost, r->lo, r->hi);
    else { int n = r->hi - r->lo + 1; *r->v = r->lo + ((*r->v - r->lo + dir) % n + n) % n; }
    row_changed(r);
}

static void slider_set(const Row *r, float x)   // x in menu units
{
    float k = (x - CTRL_X0) / (float)(TRACK_X1 - CTRL_X0);
    k = k < 0 ? 0 : k > 1 ? 1 : k;
    int steps = (int)(k * (r->hi - r->lo) / r->step + 0.5f);
    int v = clampi(r->lo + steps * r->step, r->lo, r->hi);
    if (v != *r->v) { *r->v = v; row_changed(r); }
}

// ---- UI renderer (menu, widget): antialiased rounded shapes and text with real alpha, drawn at
// the screen's own pixel scale so nothing is stretched. Coordinates are in menu units (x U.s).
// GDI only rasterises text: white on black into g_uiCanvas, read back as coverage. Runs only when
// something changed, never per frame.


static unsigned char g_uiPix[UI_MAX_W * UI_MAX_H * 4];   // straight-alpha BGRA, row stride = U.w
static Canvas g_uiCanvas;
static struct { int w, h; float s; int clipY0, clipY1; } U;

static void ui_begin(int w, int h, float s)
{
    U.w = w < UI_MAX_W ? w : UI_MAX_W;
    U.h = h < UI_MAX_H ? h : UI_MAX_H;
    U.s = s;
    U.clipY0 = 0;
    U.clipY1 = U.h;
    memset(g_uiPix, 0, (size_t)U.w * U.h * 4);
}

static void ui_clip(float y0, float y1)
{
    U.clipY0 = clampi((int)(y0 * U.s), 0, U.h);
    U.clipY1 = clampi((int)(y1 * U.s + 0.5f), 0, U.h);
}

static void ui_px(int i, int b, int g, int r, int a)   // "over", a = 0..255
{
    if (a <= 0) return;
    unsigned char *d = g_uiPix + i * 4;
    int da = d[3] * (255 - a) / 255, oa = a + da;
    d[0] = (unsigned char)((b * a + d[0] * da) / oa);
    d[1] = (unsigned char)((g * a + d[1] * da) / oa);
    d[2] = (unsigned char)((r * a + d[2] * da) / oa);
    d[3] = (unsigned char)oa;
}

// Coverage of pixel (px, py) by a rounded box (pixel units); stroke > 0 = only an inner band.
static float rr_cov(float px, float py, float cx, float cy, float hx, float hy, float rad, float stroke)
{
    float qx = fabsf(px - cx) - (hx - rad), qy = fabsf(py - cy) - (hy - rad), d;
    if (qx > 0 || qy > 0) { float ax = fmaxf(qx, 0), ay = fmaxf(qy, 0); d = sqrtf(ax * ax + ay * ay) - rad; }
    else d = fmaxf(qx, qy) - rad;
    float c = fminf(1.0f, fmaxf(0.0f, 0.5f - d));
    if (stroke > 0) c -= fminf(1.0f, fmaxf(0.0f, 0.5f - (d + stroke)));
    return c;
}

static void ui_rect(float x0, float y0, float x1, float y1, float rad, float stroke, COLORREF col, int a)
{
    float s = U.s;
    x0 *= s; y0 *= s; x1 *= s; y1 *= s; rad *= s; stroke *= s;
    float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hx = (x1 - x0) / 2, hy = (y1 - y0) / 2;
    if (hx <= 0 || hy <= 0) return;
    rad = fminf(rad, fminf(hx, hy));
    int ix0 = clampi((int)floorf(x0), 0, U.w), ix1 = clampi((int)ceilf(x1), 0, U.w);
    int iy0 = clampi((int)floorf(y0), U.clipY0, U.clipY1), iy1 = clampi((int)ceilf(y1), U.clipY0, U.clipY1);
    for (int y = iy0; y < iy1; y++)
        for (int x = ix0; x < ix1; x++) {
            float c = rr_cov(x + 0.5f, y + 0.5f, cx, cy, hx, hy, rad, stroke);
            if (c > 0) ui_px(y * U.w + x, GetBValue(col), GetGValue(col), GetRValue(col), (int)(a * c + 0.5f));
        }
}

static float ui_textw(HFONT f, const wchar_t *t)
{
    SIZE e = { 0, 0 };
    SelectObject(g_uiCanvas.dc, f);
    GetTextExtentPoint32W(g_uiCanvas.dc, t, (int)wcslen(t), &e);
    return e.cx / U.s;
}

static void ui_text(HFONT f, const wchar_t *t, float x0, float y0, float x1, float y1, COLORREF col, int a, UINT fmt)
{
    Canvas *cv = &g_uiCanvas;
    float s = U.s;
    RECT r = { (LONG)(x0 * s), (LONG)(y0 * s), (LONG)(x1 * s + 0.5f), (LONG)(y1 * s + 0.5f) };
    RECT c = { clampi(r.left, 0, U.w), clampi(r.top, 0, U.h), clampi(r.right, 0, U.w), clampi(r.bottom, 0, U.h) };
    if (c.right <= c.left || c.bottom <= c.top || !t[0]) return;
    FillRect(cv->dc, &c, (HBRUSH)GetStockObject(BLACK_BRUSH));
    SelectObject(cv->dc, f);
    SetTextColor(cv->dc, RGB(255, 255, 255));
    DrawTextW(cv->dc, t, -1, &r, fmt | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    GdiFlush();
    int ya = c.top > U.clipY0 ? c.top : U.clipY0, yb = c.bottom < U.clipY1 ? c.bottom : U.clipY1;
    for (int y = ya; y < yb; y++)
        for (int x = c.left; x < c.right; x++) {
            const unsigned char *p = &cv->bits[(y * cv->w + x) * 4];
            int cov = (p[0] + p[1] + p[2]) / 3;
            if (cov) ui_px(y * U.w + x, GetBValue(col), GetGValue(col), GetRValue(col), cov * a / 255);
        }
}

// Fonts follow the scale (re-made only when it changes).
static HFONT F_TITLE, F_ROW, F_ROWB, F_SMALL, F_SMALLB, F_TAB, F_TABB, F_HEAD, F_ICON, F_ICONS, F_ICONT;
static float g_fontScale;

static void ui_fonts(float s)
{
    if (s == g_fontScale) return;
    HFONT *all[] = { &F_TITLE, &F_ROW, &F_ROWB, &F_SMALL, &F_SMALLB, &F_TAB, &F_TABB, &F_HEAD, &F_ICON, &F_ICONS, &F_ICONT };
    for (int i = 0; i < 11; i++) if (*all[i]) DeleteObject(*all[i]);
    F_TITLE = ui_font((int)(24 * s + 0.5f), FW_SEMIBOLD, L"Segoe UI");
    F_ROW = ui_font((int)(16 * s + 0.5f), FW_SEMIBOLD, L"Segoe UI");
    F_ROWB = ui_font((int)(16 * s + 0.5f), FW_BOLD, L"Segoe UI");
    F_SMALL = ui_font((int)(14 * s + 0.5f), FW_NORMAL, L"Segoe UI");
    F_SMALLB = ui_font((int)(14 * s + 0.5f), FW_SEMIBOLD, L"Segoe UI");
    F_TAB = ui_font((int)(14 * s + 0.5f), FW_SEMIBOLD, L"Segoe UI");
    F_TABB = ui_font((int)(14 * s + 0.5f), FW_BOLD, L"Segoe UI");
    F_HEAD = ui_font((int)(14 * s + 0.5f), FW_BOLD, L"Segoe UI");
    F_ICON = ui_font((int)(17 * s + 0.5f), FW_NORMAL, L"Segoe MDL2 Assets");
    F_ICONS = ui_font((int)(12 * s + 0.5f), FW_NORMAL, L"Segoe MDL2 Assets");
    F_ICONT = ui_font((int)(20 * s + 0.5f), FW_NORMAL, L"Segoe MDL2 Assets");
    g_fontScale = s;
}

// Text broken into lines of whole words inside a box (own wrap: works the same on Linux).
static float ui_wrap(HFONT f, const wchar_t *t, float x0, float y0, float x1, float y1, COLORREF col, int a)   // returns the y below the text
{
    SIZE e = { 0, 0 };
    SelectObject(g_uiCanvas.dc, f);
    GetTextExtentPoint32W(g_uiCanvas.dc, L"Ag", 2, &e);
    float lh = e.cy / U.s + 3, y = y0;
    wchar_t line[256];
    const wchar_t *p = t;
    while (*p && y + lh <= y1 + 0.5f) {
        int n = 0, fit = 0;   // longest run of whole words that fits the width
        for (;;) {
            int m = n;
            while (p[m] == L' ') m++;
            while (p[m] && p[m] != L' ') m++;
            if (m == n || m > 255) break;
            wcsncpy(line, p, m);
            line[m] = 0;
            if (fit && ui_textw(f, line) > x1 - x0) break;
            fit = n = m;
            if (!p[m]) break;
        }
        if (!fit) break;
        wcsncpy(line, p, fit);
        line[fit] = 0;
        ui_text(f, line, x0, y, x1, y + lh, col, a, 0);
        p += fit;
        while (*p == L' ') p++;
        y += lh;
    }
    return y;
}

static void seg_label(const Row *r, int i, wchar_t *out, int cap)
{
    if (r->v == &S.updates) _snwprintf(out, cap, L"%ls", TR(UPDATE_SHORT_EN, UPDATE_SHORT_PL)[i]);
    else if (r->v == &S.lang) _snwprintf(out, cap, L"%ls", i == 0 ? L"Auto" : i == 1 ? TR(L"English", L"Angielski") : TR(L"Polish", L"Polski"));
    else _snwprintf(out, cap, L"%d", i + 1);
    out[cap - 1] = 0;
}

static const int *const NEW_ROWS[] = { &g_actCopy, &g_codeRow };

static bool row_new(const Row *r)
{
    if (g_newsOpens > NEWS_OPENS || !r->v) return false;
    for (size_t i = 0; i < sizeof NEW_ROWS / sizeof *NEW_ROWS; i++) if (NEW_ROWS[i] == r->v) return true;
    return false;
}

static bool tab_new(int tab)
{
    for (size_t i = 0; i < sizeof ROWS / sizeof *ROWS; i++) if (ROWS[i].tab == tab && row_new(&ROWS[i])) return true;
    return false;
}

#define NEW_DOT RGB(232, 72, 64)

// A row that has no effect with the other settings as they are: shown dimmed, with the reason.
static const wchar_t *row_idle(const Row *r)
{
    if (r->tab == 2 && r->kind != K_HEADER && S.mode != MODE_SKY)
        return TR(L"Used only when Show lyrics is In the sky.", L"Działa tylko, gdy Pokazuj tekst = Na niebie.");
    if (r->tab == 3 && r->kind != K_HEADER && S.mode != MODE_WORLD)
        return TR(L"Used only when Show lyrics is Around you.", L"Działa tylko, gdy Pokazuj tekst = Przy graczu.");
    if (r->tab == 4 && r->kind != K_HEADER && S.mode != MODE_SCREEN && !S.lobby)
        return TR(L"Used only when Show lyrics is On screen, and in the main menu.", L"Działa tylko, gdy Pokazuj tekst = Na ekranie, oraz w menu głównym.");
    if (r->tab == 5 && r->kind != K_HEADER && r->v != &S.widget && !S.widget)
        return TR(L"Turn on Show what is playing first.", L"Najpierw włącz Pokazuj, co gra.");
    if (r->v == &S.widgetCover && S.widgetLayout == WLAY_COVER)
        return TR(L"Cover only always shows the cover.", L"Sama okładka zawsze ją pokazuje.");
    if (r->v == &S.widgetShape && !S.widgetCover && S.widgetLayout != WLAY_COVER)
        return TR(L"Turn on Album cover first.", L"Najpierw włącz Okładkę.");
    if (r->v == &S.widgetEq && S.widgetLayout == WLAY_COVER)
        return TR(L"Cover only has no equaliser.", L"Sama okładka nie ma słupków.");
    if (r->v == &S.lobbyLook && !S.lobby)
        return TR(L"Turn on In the main menu and loading first.", L"Najpierw włącz W menu głównym i przy wczytywaniu.");
    if (r->v == &S.bgOpacity && !S.background)
        return TR(L"Turn on Background behind the text first.", L"Najpierw włącz Tło za tekstem.");
    if (r->v == &S.wrap && S.style >= WORD_FIRST)
        return TR(L"Word styles always keep one row.", L"Style słów zawsze mają jeden wiersz.");
    if (r->v == &S.skyBrightness && S.mode == MODE_SCREEN)
        return TR(L"Not used on the screen.", L"Nie dotyczy ekranu.");
    if (r->v == &S.worldRun && S.worldPlace != 1 && S.worldPlace != 5)
        return TR(L"Only for placements in turn.", L"Tylko dla ustawień na zmianę.");
    if ((r->v == &S.palette || r->v == &S.hue || r->v == &g_hexRow) && S.fill == FILL_LINE)
        return TR(L"Colour fill: New colour every line picks the colours.", L"Rozłożenie koloru: Nowy kolor co linijkę wybiera kolory.");
    if (r->v == &S.motionAmt && !S.motion)
        return TR(L"Pick a Motion first.", L"Najpierw wybierz Ruch.");
    if ((r->v == &S.glow || r->v == &S.glowCol || r->v == &S.outline || r->v == &S.outlineCol) && S.style == 7)
        return TR(L"The Neon style has its own glow and edge.", L"Styl Neon ma własną poświatę i krawędź.");
    if (r->v == &S.glow && S.style == 1)
        return TR(L"The Glow style always glows fully.", L"Styl Poświata zawsze świeci w pełni.");
    if (r->v == &S.glowCol && !S.glow && S.style != 1)
        return TR(L"Turn up Glow first.", L"Najpierw zwiększ Poświatę.");
    if (r->v == &S.outlineCol && !S.outline)
        return TR(L"Outline is off.", L"Obrys jest wyłączony.");
    if (r->v == &S.fill && (S.fill == 1 || S.fill == 2) && (S.palette == PAL_RAINBOW ||
        S.style == 2 || S.style == 5 || S.style == 6 || S.style == 7 || S.style == 8 || S.style == 13))
        return TR(L"This style or Rainbow colours paint the text themselves; the gradient shows with the others.",
                  L"Ten styl albo kolory Tęcza malują tekst po swojemu; gradient widać przy innych.");
    if (r->v == &S.exitFx && S.mode == MODE_WORLD && S.worldFollow == FOLLOW_WORLD)
        return TR(L"Stays in the world: the old line fades at its own spot.", L"Zostaje w świecie: stara linijka gaśnie na swoim miejscu.");
    if (r->v == &S.worldSpread && S.worldPlace == 0)
        return TR(L"Only for placements to the side.", L"Tylko dla ustawień z boku.");
    if (r->v == &S.worldFollowSpeed && S.worldFollow != 1)
        return TR(L"Only for Following: Glides after you.", L"Tylko dla Podążanie: Płynie za tobą.");
    if (r->v == &S.worldOld && S.worldFollow != FOLLOW_WORLD)
        return TR(L"Only for Following: Stays in the world.", L"Tylko dla Podążanie: Zostaje w świecie.");
    if (r->v == &S.worldKeep && (S.worldFollow == 0 || S.worldFollow == FOLLOW_WORLD))
        return TR(L"Not used with this Following.", L"Nie działa przy tym podążaniu.");
    return NULL;
}

// ---- drop-down list of a choice row
#define OPT_H 32
#define DROP_VIS 8

static void choice_label(const Row *r, int v, wchar_t *out, int cap)
{
    if (r->v == &S.style) { _snwprintf(out, cap, L"%ls", TR(STYLE_EN, STYLE_PL)[v]); out[cap - 1] = 0; return; }
    int keep = *r->v;   // row_value reads the row's own int
    *r->v = v;
    row_value(r, out, cap);
    *r->v = keep;
}

// Under the row, or above it when it would leave the window (menu units).
static int drop_box(const Row *r, int at, float *x0, float *y0, float *x1, float *y1)
{
    int cnt = r->hi - r->lo + 1, vis = cnt < DROP_VIS ? cnt : DROP_VIS;
    float h = vis * OPT_H + 8, ry0 = LIST_Y + at * ROW_H - g_scroll, ry1 = ry0 + ROW_H - 4;
    *y0 = ry1 + 4 + h <= FOOT_Y - 4 ? ry1 + 4 : ry0 - 4 - h;   // never over the key help footer
    if (*y0 < 8) *y0 = 8;
    *y1 = *y0 + h;
    *x0 = CTRL_X0;
    *x1 = CTRL_X1;
    return vis;
}

static void drop_open(const Row *r, int at)
{
    int cnt = r->hi - r->lo + 1, vis = cnt < DROP_VIS ? cnt : DROP_VIS;
    g_drop = at;
    g_dropHi = clampi(*r->v - r->lo, 0, cnt - 1);
    g_dropTop = clampi(g_dropHi - vis / 2, 0, cnt - vis);
}

static void drop_pick(const Row *r, int o, double now)
{
    g_drop = -1;
    if (*r->v == r->lo + o) return;
    int oldStyle = S.style;
    *r->v = r->lo + o;
    row_changed(r);
    if (S.style != oldStyle) g_fadeStart = now;   // replay entry effects of the new style
}

static void menu_render(float s)
{
    if (!g_ready || !canvas_init(&g_uiCanvas, UI_MAX_W, UI_MAX_H)) return;
    ui_fonts(s);
    ui_begin((int)(MENU_W * s + 0.5f), (int)(MENU_H * s + 0.5f), s);
    const COLORREF GOLD = RGB(230, 181, 102), INK = RGB(36, 26, 16), WHITE = RGB(255, 255, 255), BLACK = RGB(0, 0, 0),
        TEXT = RGB(244, 236, 222), SUB = RGB(186, 174, 158), MUTED = RGB(140, 130, 118), WARM = RGB(255, 214, 150);

    // Window: warm glass, the game shows through
    ui_rect(0, 0, MENU_W, MENU_H, 20, 0, RGB(26, 20, 16), 200);
    ui_rect(0, 0, MENU_W, MENU_H, 20, 1.2f, WARM, 46);

    ui_rect(MENU_PAD, HDR_Y0, MENU_PAD + 44, HDR_Y1, 12, 0, GOLD, 255);
    ui_text(F_ICONT, L"\xEC4F", MENU_PAD, HDR_Y0, MENU_PAD + 44, HDR_Y1, INK, 255, DT_CENTER | DT_VCENTER);
    ui_text(F_TITLE, L"SkyLyrics", MENU_PAD + 58, HDR_Y0 - 3, SEARCH_X0 - 12, HDR_Y0 + 27, TEXT, 255, DT_VCENTER);
    ui_text(F_SMALL, TR(L"Lyrics in the sky  ·  v" SL_VERSION, L"Tekst piosenek na niebie  ·  v" SL_VERSION),
        MENU_PAD + 58, HDR_Y0 + 25, SEARCH_X0 - 12, HDR_Y1, SUB, 255, DT_VCENTER);
    bool f = g_searchFocus;
    ui_rect(SEARCH_X0, HDR_Y0 + 2, SEARCH_X1, HDR_Y1 - 2, 12, 0, BLACK, f ? 96 : 64);
    ui_rect(SEARCH_X0, HDR_Y0 + 2, SEARCH_X1, HDR_Y1 - 2, 12, f ? 1.5f : 1.0f, f ? GOLD : WHITE, f ? 230 : 24);
    ui_text(F_ICON, L"\xE721", SEARCH_X0 + 6, HDR_Y0, SEARCH_X0 + 38, HDR_Y1, f ? GOLD : SUB, 255, DT_CENTER | DT_VCENTER);
    wchar_t field[64];
    if (g_search[0]) _snwprintf(field, 64, f ? L"%ls|" : L"%ls", g_search);
    else _snwprintf(field, 64, L"%ls", f ? L"|" : TR(L"Search settings", L"Szukaj ustawień"));
    field[63] = 0;
    ui_text(F_ROW, field, SEARCH_X0 + 40, HDR_Y0, SEARCH_X1 - 12, HDR_Y1, g_search[0] || f ? TEXT : MUTED, 255, DT_VCENTER);
    ui_rect(HELP_X0, HDR_Y0 + 2, HELP_X1, HDR_Y1 - 2, 12, 0, GOLD, 26);
    ui_rect(HELP_X0, HDR_Y0 + 2, HELP_X1, HDR_Y1 - 2, 12, 1, GOLD, 120);
    ui_text(F_ICON, L"\xE8BD", HELP_X0 + 10, HDR_Y0, HELP_X0 + 38, HDR_Y1, GOLD, 255, DT_CENTER | DT_VCENTER);
    ui_text(F_SMALLB, TR(L"Help on Discord", L"Pomoc na Discordzie"), HELP_X0 + 38, HDR_Y0, HELP_X1 - 10, HDR_Y1, GOLD, 255,
        DT_CENTER | DT_VCENTER);
    float ccx = (CLOSE_X0 + SIDE_X1) / 2.0f, ccy = (HDR_Y0 + HDR_Y1) / 2.0f;
    ui_rect(ccx - 20, ccy - 20, ccx + 20, ccy + 20, 20, 0, WHITE, 16);
    ui_text(F_ICONS, L"\xE8BB", ccx - 20, ccy - 20, ccx + 20, ccy + 20, TEXT, 255, DT_CENTER | DT_VCENTER);

    for (int i = 0; i < TAB_COUNT; i++) {
        float x = COL_X0 + i * TAB_SLOT, cx = x + TAB_SLOT / 2.0f, tx0 = cx - 28, tx1 = cx + 28, ty0 = TAB_Y, ty1 = TAB_Y + TILE;
        g_tabX0[i] = (int)x;
        g_tabX1[i] = (int)(x + TAB_SLOT);
        bool on = !g_search[0] && i == g_menuTab;
        COLORREF c = TABCOL[i];
        if (on) {
            ui_rect(tx0 - 6, ty0 - 6, tx1 + 6, ty1 + 6, 18, 0, c, 34);
            ui_rect(tx0, ty0, tx1, ty1, 12, 0, c, 96);
            ui_rect(tx0, ty0, tx1, ty1, 12, 1.5f, c, 255);
            if (g_menuSel < 0) ui_rect(tx0 - 3, ty0 - 3, tx1 + 3, ty1 + 3, 15, 1.2f, WHITE, 190);   // keyboard is on the tabs
        } else {
            ui_rect(tx0, ty0, tx1, ty1, 12, 0, WHITE, 12);
            ui_rect(tx0, ty0, tx1, ty1, 12, 1.2f, c, 120);
        }
        ui_text(F_ICONT, TAB_ICON[i], tx0, ty0, tx1, ty1, WHITE, on ? 255 : 190, DT_CENTER | DT_VCENTER);
        if (tab_new(i)) {   // red dot on the tile's corner, with a dark ring
            ui_rect(tx1 - 9, ty0 - 7, tx1 + 7, ty0 + 9, 8, 0, RGB(24, 20, 18), 255);
            ui_rect(tx1 - 6, ty0 - 4, tx1 + 4, ty0 + 6, 5, 0, NEW_DOT, 255);
        }
        ui_text(on ? F_TABB : F_TAB, TR(TAB_EN, TAB_PL)[i], x, ty1 + 4, x + TAB_SLOT, ty1 + 24, c, on ? 255 : 175,
            DT_CENTER | DT_VCENTER);
        if (on) ui_rect(cx - 14, ty1 + 27, cx + 14, ty1 + 30, 1.5f, 0, GOLD, 255);
    }

    wchar_t track[256];
    np_track(track, 256);
    ui_rect(SIDE_X0, NP_Y0, SIDE_X1, NP_Y1, 14, 0, BLACK, 70);
    ui_rect(SIDE_X0, NP_Y0, SIDE_X1, NP_Y1, 14, 1, WHITE, 14);
    ui_rect(SIDE_X0 + 12, NP_Y0 + 12, SIDE_X0 + 52, NP_Y1 - 12, 10, 0, GOLD, track[0] ? 60 : 24);
    ui_text(F_ICON, L"\xE8D6", SIDE_X0 + 12, NP_Y0 + 12, SIDE_X0 + 52, NP_Y1 - 12, GOLD, track[0] ? 255 : 130, DT_CENTER | DT_VCENTER);
    ui_text(F_SMALL, TR(L"Now playing", L"Teraz gra"), SIDE_X0 + 64, NP_Y0 + 10, SIDE_X1 - 14, NP_Y0 + 30, SUB, 255, DT_VCENTER);
    ui_text(F_ROWB, track[0] ? track : TR(L"Nothing is playing", L"Nic nie gra"), SIDE_X0 + 64, NP_Y0 + 30, SIDE_X1 - 14,
        NP_Y1 - 8, track[0] ? TEXT : MUTED, 255, DT_VCENTER);
    ui_rect(COL_X0, LIST_Y - 12.5f, SIDE_X1, LIST_Y - 11.5f, 0, 0, WHITE, 16);

    const Row *rows[ROW_COUNT];
    int n = menu_items(rows);
    COLORREF tc = g_search[0] ? GOLD : TABCOL[g_menuTab];
    ui_clip(LIST_Y, LIST_Y + LIST_H);
    if (!n) ui_text(F_ROW, TR(L"Nothing matches", L"Brak wyników"), COL_X0, LIST_Y, COL_X1, LIST_Y + ROW_H, MUTED, 255,
        DT_CENTER | DT_VCENTER);
    for (int i = 0; i < n; i++) {
        const Row *r = rows[i];
        float y0 = LIST_Y + i * ROW_H - g_scroll, y1 = y0 + ROW_H - 4, my = (y0 + y1) / 2;
        if (y1 < LIST_Y || y0 > LIST_Y + LIST_H) continue;
        if (r->kind == K_HEADER) {   // title close to its own rows, a hairline to the right
            const wchar_t *t = TR(r->en, r->pl);
            float tw = ui_textw(F_HEAD, t), ty = y0 + 26;
            ui_text(F_HEAD, t, COL_X0 + 4, ty - 11, COL_X1, ty + 11, tc, 240, DT_VCENTER);
            ui_rect(COL_X0 + 4 + tw + 12, ty - 0.5f, COL_X1, ty + 0.5f, 0, 0, WHITE, 18);
            continue;
        }
        bool on = i == g_menuSel, hover = i == g_hover;
        if (on || hover) ui_rect(COL_X0, y0, COL_X1, y1, 10, 0, WHITE, on ? 18 : 10);
        if (on) ui_rect(COL_X0 + 4, y0 + 10, COL_X0 + 7, y1 - 10, 1.5f, 0, GOLD, 255);
        float lx = COL_X0 + 16;
        if (g_search[0]) {   // results from every tab: "Tab  ›  Label"
            wchar_t pre[48];
            _snwprintf(pre, 48, L"%ls  ›  ", TR(TAB_EN, TAB_PL)[r->tab]);
            pre[47] = 0;
            ui_text(F_ROW, pre, lx, y0, CTRL_X0 - 12, y1, TABCOL[r->tab], 220, DT_VCENTER);
            lx += ui_textw(F_ROW, pre);
        }
        ui_text(F_ROW, TR(r->en, r->pl), lx, y0, CTRL_X0 - 12, y1, row_idle(r) ? MUTED : on ? WHITE : TEXT, 255, DT_VCENTER);
        if (row_new(r)) {   // red "new" dot after the label
            float dx = fminf(lx + ui_textw(F_ROW, TR(r->en, r->pl)) + 12, CTRL_X0 - 16);
            ui_rect(dx - 4, my - 4, dx + 4, my + 4, 4, 0, NEW_DOT, 255);
        }

        wchar_t v[96];
        if (r->kind != K_SEGMENT && r->kind != K_TEXT) row_value(r, v, 96);
        if (r->kind == K_SLIDER) {
            float k = fminf(1.0f, fmaxf(0.0f, (float)(*r->v - r->lo) / (float)(r->hi - r->lo))), kx = CTRL_X0 + k * (TRACK_X1 - CTRL_X0);
            if (r->v == &S.hue) {   // the track is the colour wheel itself
                for (int q = 0; q < 36; q++) {
                    int c = hue_rgb(q * 10 + 5);
                    float qx0 = CTRL_X0 + q * (TRACK_X1 - CTRL_X0) / 36.0f, qx1 = CTRL_X0 + (q + 1) * (TRACK_X1 - CTRL_X0) / 36.0f;
                    ui_rect(qx0, my - 4, qx1 + 0.6f, my + 4, q == 0 || q == 35 ? 4 : 0, 0, RGB(c >> 16 & 255, c >> 8 & 255, c & 255), 255);
                }
            } else {
                ui_rect(CTRL_X0, my - 2.5f, TRACK_X1, my + 2.5f, 2.5f, 0, WHITE, 32);
                ui_rect(CTRL_X0, my - 2.5f, kx, my + 2.5f, 2.5f, 0, GOLD, on || hover ? 255 : 215);
            }
            if (on || hover) ui_rect(kx - 13, my - 13, kx + 13, my + 13, 13, 0, GOLD, 46);
            ui_rect(kx - 8, my - 8, kx + 8, my + 8, 8, 0, RGB(250, 244, 232), 255);
            ui_text(F_ROWB, v, TRACK_X1 + 8, y0, CTRL_X1, y1, on ? WHITE : GOLD, 255, DT_RIGHT | DT_VCENTER);
        } else if (r->kind == K_TOGGLE) {
            bool v1 = *r->v != 0;
            float px1 = CTRL_X1, px0 = px1 - 48, kx = v1 ? px1 - 13 : px0 + 13;
            ui_text(F_SMALLB, v, CTRL_X0, y0, px0 - 10, y1, v1 ? GOLD : MUTED, 255, DT_RIGHT | DT_VCENTER);
            ui_rect(px0, my - 13, px1, my + 13, 13, 0, v1 ? GOLD : WHITE, v1 ? 255 : 34);
            if (!v1 && (on || hover)) ui_rect(px0, my - 13, px1, my + 13, 13, 1.2f, WHITE, 70);
            ui_rect(kx - 10, my - 10, kx + 10, my + 10, 10, 0, v1 ? RGB(255, 252, 246) : RGB(206, 196, 184), 255);
        } else if (r->kind == K_BUTTON) {
            ui_rect(CTRL_X0, my - 16, CTRL_X1, my + 16, 10, 0, GOLD, on || hover ? 52 : 28);
            ui_rect(CTRL_X0, my - 16, CTRL_X1, my + 16, 10, 1, GOLD, on || hover ? 220 : 130);
            ui_text(F_ROWB, v, CTRL_X0, my - 16, CTRL_X1, my + 16, on ? WHITE : GOLD, 255, DT_CENTER | DT_VCENTER);
        } else if (r->kind == K_TEXT) {   // the preset name / colour code field
            bool nf = g_textFocus == r->v, hex = r->v == &g_hexRow, code = r->v == &g_codeRow;
            const wchar_t *buf = hex ? g_hexBuf : code ? g_codeBuf : g_nameBuf;
            size_t bl = wcslen(buf);
            if (code && bl > 15) buf += bl - 15;   // a long code: its end, where the typing is
            ui_rect(CTRL_X0, my - 16, CTRL_X1, my + 16, 10, 0, BLACK, nf ? 96 : 64);
            ui_rect(CTRL_X0, my - 16, CTRL_X1, my + 16, 10, nf ? 1.5f : 1, nf || on || hover ? GOLD : WHITE, nf ? 230 : on || hover ? 150 : 22);
            if (hex) {   // swatch of the own colour
                int c = S.ownRgb < 0 ? hue_rgb(S.hue) : S.ownRgb;
                ui_rect(CTRL_X0 + 8, my - 9, CTRL_X0 + 26, my + 9, 5, 0, RGB(c >> 16 & 255, c >> 8 & 255, c & 255), 255);
                ui_rect(CTRL_X0 + 8, my - 9, CTRL_X0 + 26, my + 9, 5, 1, WHITE, 60);
                if (nf) _snwprintf(v, 96, L"%ls|", buf);
                else _snwprintf(v, 96, L"#%06X", c);
            } else {
                ui_text(F_ICONS, L"\xE70F", CTRL_X0 + 4, my - 16, CTRL_X0 + 32, my + 16, nf ? GOLD : SUB, 255, DT_CENTER | DT_VCENTER);
                if (buf[0] || nf) _snwprintf(v, 96, nf ? L"%ls%ls|" : L"%ls%ls", code && bl > 15 ? L"…" : L"", buf);
                else if (code) _snwprintf(v, 96, L"%ls", TR(L"SL1-...  Ctrl+V, then Enter", L"SL1-...  Ctrl+V, potem Enter"));
                else _snwprintf(v, 96, L"%ls", TR(L"e.g. Evening, Concert", L"np. Wieczór, Koncert"));
            }
            v[95] = 0;
            ui_text(F_ROW, v, CTRL_X0 + 34, my - 16, CTRL_X1 - 12, my + 16, hex || buf[0] || nf ? TEXT : MUTED, 255, DT_VCENTER);
        } else if (r->kind == K_SEGMENT) {   // every choice visible, the chosen one filled
            int cnt = r->hi - r->lo + 1;
            float sw = (CTRL_X1 - CTRL_X0) / (float)cnt;
            ui_rect(CTRL_X0, my - 16, CTRL_X1, my + 16, 10, 0, BLACK, 64);
            ui_rect(CTRL_X0, my - 16, CTRL_X1, my + 16, 10, 1, WHITE, on || hover ? 44 : 22);
            for (int k = 0; k < cnt; k++) {
                float sx0 = CTRL_X0 + k * sw, sx1 = sx0 + sw;
                bool sel = *r->v == r->lo + k, dim = r->v == &g_saveTo && !sel && !g_slotUsed[k];
                wchar_t lb[24];
                seg_label(r, k, lb, 24);
                if (sel) ui_rect(sx0 + 3, my - 13, sx1 - 3, my + 13, 8, 0, GOLD, 255);
                ui_text(sel ? F_ROWB : F_ROW, lb, sx0, my - 16, sx1, my + 16, sel ? INK : dim ? MUTED : TEXT, 255,
                    DT_CENTER | DT_VCENTER);
            }
        } else {   // choice: a drop-down box
            bool open = i == g_drop, own = r->v == &g_pick && g_pick < 0;
            ui_rect(CTRL_X0, my - 16, CTRL_X1, my + 16, 10, 0, BLACK, on || open ? 84 : 60);
            ui_rect(CTRL_X0, my - 16, CTRL_X1, my + 16, 10, open ? 1.5f : 1, on || hover || open ? GOLD : WHITE,
                open ? 230 : on || hover ? 150 : 22);
            ui_text(own ? F_ROW : F_ROWB, v, CTRL_X0 + 14, my - 16, CTRL_X1 - 36, my + 16, own ? MUTED : on ? WHITE : GOLD, 255,
                DT_VCENTER);
            ui_text(F_ICONS, open ? L"\xE70E" : L"\xE70D", CTRL_X1 - 34, my - 16, CTRL_X1 - 6, my + 16,
                on || hover || open ? GOLD : SUB, 255, DT_CENTER | DT_VCENTER);
        }
    }
    ui_clip(0, MENU_H);
    int content = n * ROW_H;
    if (content > LIST_H) {   // scroll thumb
        float bh = (float)LIST_H * LIST_H / content, by = LIST_Y + (LIST_H - bh) * g_scroll / (content - LIST_H);
        ui_rect(COL_X1 + 6, by, COL_X1 + 10, by + bh, 2, 0, WHITE, 70);
    }
    if (g_drop >= 0 && g_drop < n) {   // the open list, over the rows
        const Row *r = rows[g_drop];
        float dx0, dy0, dx1, dy1;
        int vis = drop_box(r, g_drop, &dx0, &dy0, &dx1, &dy1), cnt = r->hi - r->lo + 1;
        ui_rect(dx0 - 4, dy0 + 2, dx1 + 4, dy1 + 8, 14, 0, BLACK, 70);
        ui_rect(dx0, dy0, dx1, dy1, 10, 0, RGB(36, 29, 24), 255);
        ui_rect(dx0, dy0, dx1, dy1, 10, 1, GOLD, 130);
        for (int k = 0; k < vis; k++) {
            int o = g_dropTop + k;
            float oy0 = dy0 + 4 + k * OPT_H, oy1 = oy0 + OPT_H;
            bool sel = *r->v == r->lo + o;
            wchar_t lb[96];
            choice_label(r, r->lo + o, lb, 96);
            if (o == g_dropHi) ui_rect(dx0 + 4, oy0, dx1 - 4, oy1, 7, 0, WHITE, 22);
            bool empty = r->v == &g_pick && r->lo + o < MYPRESET_COUNT && !g_slotUsed[r->lo + o];
            ui_text(sel ? F_ROWB : F_ROW, lb, dx0 + 14, oy0, dx1 - 36, oy1, sel ? GOLD : empty ? MUTED : TEXT, 255, DT_VCENTER);
            if (r->v == &g_pick && r->lo + o == MYPRESET_COUNT)   // ready-made looks start here
                ui_rect(dx0 + 10, oy0 - 0.5f, dx1 - 10, oy0 + 0.5f, 0, 0, WHITE, 30);
            if (sel) ui_text(F_ICONS, L"\xE73E", dx1 - 34, oy0, dx1 - 8, oy1, GOLD, 255, DT_CENTER | DT_VCENTER);
        }
        if (cnt > vis) {
            float th = (dy1 - dy0 - 12) * vis / cnt, ty = dy0 + 6 + (dy1 - dy0 - 12 - th) * g_dropTop / (cnt - vis);
            ui_rect(dx1 - 7, ty, dx1 - 4, ty + th, 1.5f, 0, WHITE, 80);
        }
    }

    // Preview (the text is drawn into it by the shader)
    ui_rect(SIDE_X0, PV_Y0, SIDE_X1, PV_Y1, 14, 0, BLACK, 110);
    ui_rect(SIDE_X0, PV_Y0, SIDE_X1, PV_Y1, 14, 1, WHITE, 16);
    ui_text(F_SMALLB, TR(L"Preview", L"Podgląd"), SIDE_X0 + 16, PV_Y0 + 10, SIDE_X1 - 16, PV_Y0 + 32, SUB, 255, DT_VCENTER);

    ui_rect(SIDE_X0, DESC_Y0, SIDE_X1, DESC_Y1, 14, 0, BLACK, 70);
    ui_rect(SIDE_X0, DESC_Y0, SIDE_X1, DESC_Y1, 14, 1, WHITE, 14);
    const Row *hint = g_hover >= 0 && g_hover < n ? rows[g_hover] : g_menuSel >= 0 && g_menuSel < n ? rows[g_menuSel] : NULL;
    if (hint && hint->kind == K_HEADER) hint = NULL;
    if (hint) {
        ui_text(F_ROWB, TR(hint->en, hint->pl), SIDE_X0 + 16, DESC_Y0 + 12, SIDE_X1 - 16, DESC_Y0 + 40, TEXT, 255, DT_VCENTER);
        const wchar_t *idle = row_idle(hint);
        if (idle) {   // why it does nothing now, above the usual text
            float y = ui_wrap(F_SMALL, idle, SIDE_X0 + 16, DESC_Y0 + 44, SIDE_X1 - 16, DESC_Y1 - 10, GOLD, 255);
            ui_wrap(F_SMALL, TR(hint->hintEn, hint->hintPl), SIDE_X0 + 16, y + 8, SIDE_X1 - 16, DESC_Y1 - 10, SUB, 255);
        } else ui_wrap(F_SMALL, TR(hint->hintEn, hint->hintPl), SIDE_X0 + 16, DESC_Y0 + 44, SIDE_X1 - 16, DESC_Y1 - 10, SUB, 255);
    } else {
        ui_text(F_ROWB, g_search[0] ? TR(L"Search", L"Wyszukiwanie") : TR(TAB_EN, TAB_PL)[g_menuTab], SIDE_X0 + 16, DESC_Y0 + 12,
            SIDE_X1 - 16, DESC_Y0 + 40, tc, 255, DT_VCENTER);
        ui_wrap(F_SMALL, TR(L"Point at a setting to see here what it does. Type anywhere to search all settings.",
                            L"Wskaż ustawienie, a tutaj zobaczysz, co robi. Pisz w dowolnym miejscu, aby szukać we wszystkich."),
            SIDE_X0 + 16, DESC_Y0 + 44, SIDE_X1 - 16, DESC_Y1 - 10, SUB, 255);
    }

    wchar_t keyName[32] = L"Insert", help[200];
    if (S.menuKey != VK_INSERT) {
#ifdef _WIN32
        UINT scan = MapVirtualKeyW(S.menuKey, MAPVK_VK_TO_VSC);
        if (!GetKeyNameTextW((LONG)(scan << 16), keyName, 32))
#endif
            _snwprintf(keyName, 32, L"%d", S.menuKey);
    }
    _snwprintf(help, 200, TR(L"Mouse or ↑↓ ←→   ·   type to search   ·   drag the top to move   ·   %ls / Esc close",
                             L"Mysz albo ↑↓ ←→   ·   pisz, aby szukać   ·   przeciągnij za górę, by przesunąć   ·   %ls / Esc zamyka"), keyName);
    help[199] = 0;
    ui_text(F_SMALL, help, COL_X0, FOOT_Y, SIDE_X1, FOOT_Y + 28, MUTED, 255, DT_CENTER | DT_VCENTER);
    upload(g_menuTex, U.w, U.h, GL_BGRA, g_uiPix);
    g_menuPW = U.w;
    g_menuPH = U.h;
}

// ---- menu input (render thread; events come from input.c)
static void menu_close(void)
{
    g_menuOpen = false;
    g_drop = -1;
    g_textFocus = NULL;
    g_searchFocus = false;
    g_dragRow = -1;
    g_dragWin = false;
    settings_save();
    song_flush();
    g_shownIdx = -2;
}

static void clamp_scroll(int n)
{
    int max = n * ROW_H - LIST_H;
    g_scroll = clampi(g_scroll, 0, max > 0 ? max : 0);
}

static void ensure_visible(int n)
{
    if (g_menuSel >= 0) {
        int top = g_menuSel * ROW_H;
        if (top < g_scroll) g_scroll = top;
        if (top + ROW_H > g_scroll + LIST_H) g_scroll = top + ROW_H - LIST_H;
    }
    clamp_scroll(n);
}

static void menu_change(const Row *r, int dir, int boost, double now)
{
    if (r->kind == K_BUTTON) {   // one press = one action, also while a key repeats
        static double last = -1e9;
        if (now - last > 600) { last = now; row_action(r); }
        return;
    }
    if (r->v == &g_saveTo || r->kind == K_TEXT) return;   // saving is a click on a number
    int oldStyle = S.style;
    row_change(r, dir, boost);
    if (S.style != oldStyle) g_fadeStart = now;   // replay entry effects of the new style
}

static void search_changed(void)
{
    g_drop = -1;
    g_scroll = 0;
    g_menuSel = g_search[0] ? 0 : -1;
}

// SDL scancodes: Right 79, Left 80, Down 81, Up 82, Enter 40 / 88, Esc 41, Backspace 42.
static void text_commit(void);
static void text_focus(int *field);

static void lang_apply(void) { g_pl = S.lang == 0 ? g_sysPl : S.lang == 2; }

static void menu_key(int sc, int boost, double now)
{
    const Row *items[ROW_COUNT];
    int n = menu_items(items);
    if (g_drop >= 0 && g_drop < n) {
        const Row *r = items[g_drop];
        int cnt = r->hi - r->lo + 1, vis = cnt < DROP_VIS ? cnt : DROP_VIS;
        if (sc == 82 || sc == 81) {
            g_dropHi = clampi(g_dropHi + (sc == 81 ? 1 : -1), 0, cnt - 1);
            if (g_dropHi < g_dropTop) g_dropTop = g_dropHi;
            if (g_dropHi >= g_dropTop + vis) g_dropTop = g_dropHi - vis + 1;
        } else if (sc == 40 || sc == 88) drop_pick(r, g_dropHi, now);
        else if (sc == 41 || sc == 80 || sc == 79) g_drop = -1;
        else return;
        g_menuDirty = true;
        return;
    }
    g_drop = -1;
    if (g_textFocus) {
        wchar_t *buf = g_textFocus == &g_hexRow ? g_hexBuf : g_textFocus == &g_codeRow ? g_codeBuf : g_nameBuf;
        if (sc == 42 && buf[0]) buf[wcslen(buf) - 1] = 0;
        else if (sc == 40 || sc == 88) text_commit();
        else if (sc == 41) g_textFocus = NULL;
        else return;
        g_menuDirty = true;
        return;
    }
    switch (sc) {
    case 41:
        if (g_search[0]) { g_search[0] = 0; search_changed(); }
        else if (g_searchFocus) g_searchFocus = false;
        else { menu_close(); return; }
        break;
    case 42:
        if (g_search[0]) { g_search[wcslen(g_search) - 1] = 0; search_changed(); }
        break;
    case 82:
        do g_menuSel = g_menuSel < 0 ? n - 1 : g_menuSel - 1; while (g_menuSel >= 0 && items[g_menuSel]->kind == K_HEADER);
        break;
    case 81:
        do g_menuSel = g_menuSel >= n - 1 ? -1 : g_menuSel + 1; while (g_menuSel >= 0 && items[g_menuSel]->kind == K_HEADER);
        break;
    case 80: case 79: case 40: case 88: {
        int dir = sc == 80 ? -1 : 1;
        if ((sc == 40 || sc == 88) && g_menuSel >= 0 && g_menuSel < n && items[g_menuSel]->kind == K_TEXT) {
            text_focus(items[g_menuSel]->v);
            break;
        }
        if ((sc == 40 || sc == 88) && g_menuSel >= 0 && g_menuSel < n && items[g_menuSel]->kind == K_CHOICE) {
            drop_open(items[g_menuSel], g_menuSel);
            break;
        }
        if (g_menuSel < 0) { g_menuTab = (g_menuTab + dir + TAB_COUNT) % TAB_COUNT; g_search[0] = 0; g_scroll = 0; }
        else if (g_menuSel < n && items[g_menuSel]->kind != K_HEADER) menu_change(items[g_menuSel], dir, boost, now);
        break; }
    default: return;
    }
    n = menu_items(items);
    if (g_menuSel >= n) g_menuSel = n - 1;
    ensure_visible(n);
    g_menuDirty = true;
}

static void text_focus(int *field)
{
    g_textFocus = field;
    g_searchFocus = false;
    if (field == &g_hexRow) {   // start from the colour in use
        _snwprintf(g_hexBuf, 8, L"#%06X", S.ownRgb < 0 ? hue_rgb(S.hue) : S.ownRgb);
        g_hexBuf[7] = 0;
    }
}

static void hex_commit(void)   // Enter in the colour code field
{
    int c = parse_hex(g_hexBuf);
    if (c < 0) { toast(TR(L"Not a colour code: use #RRGGBB", L"To nie kod koloru: użyj #RRGGBB"), g_lastMs); return; }
    S.ownRgb = c;
    S.hue = rgb_hue(c);
    S.palette = PAL_OWN;
    g_pick = -1;
    S.preset = 0;
    settings_save();
}

static void name_commit(void)   // Enter in the name field: renames the picked preset of yours
{
    if (g_pick < 0 || g_pick >= MYPRESET_COUNT || !wcscmp(g_nameBuf, g_presetName[g_pick])) return;
    my_preset_name(g_pick, g_nameBuf);
    toast(TR(L"Preset renamed", L"Zmieniono nazwę presetu"), g_lastMs);
}

static void text_commit(void)
{
    int *f = g_textFocus;
    g_textFocus = NULL;
    if (f == &g_hexRow) hex_commit(); else if (f == &g_nameRow) name_commit(); else if (f == &g_codeRow) code_field_apply();
}

static void menu_char(wchar_t ch)
{
    if (g_textFocus == &g_hexRow) {   // # and hex digits only; a whole code shows at once
        size_t n = wcslen(g_hexBuf);
        bool ok = (ch == L'#' && n == 0) || (ch >= L'0' && ch <= L'9') || (ch >= L'a' && ch <= L'f') || (ch >= L'A' && ch <= L'F');
        if (ok && n < 7) {
            g_hexBuf[n] = ch;
            g_hexBuf[n + 1] = 0;
            int c = wcslen(g_hexBuf) == (g_hexBuf[0] == L'#' ? 7u : 6u) ? parse_hex(g_hexBuf) : -1;
            if (c >= 0) { S.ownRgb = c; S.hue = rgb_hue(c); S.palette = PAL_OWN; }
            g_menuDirty = true;
        }
        return;
    }
    if (g_textFocus == &g_codeRow) {
        size_t n = wcslen(g_codeBuf);
        if (ch > 32 && ch < 127 && n < CODE_FIELD) { g_codeBuf[n] = ch; g_codeBuf[n + 1] = 0; g_menuDirty = true; }
        return;
    }
    if (g_textFocus) {
        size_t n = wcslen(g_nameBuf);
        if (ch >= 32 && ch != 127 && n < NAME_MAX) { g_nameBuf[n] = ch; g_nameBuf[n + 1] = 0; g_menuDirty = true; }
        return;
    }
    size_t len = wcslen(g_search);
    if (len + 1 >= sizeof g_search / sizeof g_search[0]) return;
    g_search[len] = ch;
    g_search[len + 1] = 0;
    g_searchFocus = true;
    search_changed();
    g_menuDirty = true;
}

static void menu_mouse(const InEvent *e, double now)
{
    float x = (e->x - g_mX0) / g_mScale, y = (e->y - g_mY0) / g_mScale;
    const Row *items[ROW_COUNT];
    int n = menu_items(items);
    bool inList = x >= COL_X0 - 8 && x < COL_X1 + 12 && y >= LIST_Y && y < LIST_Y + LIST_H;
    int at = inList ? (int)((y - LIST_Y + g_scroll) / ROW_H) : -1;
    if (at >= n) at = -1;
    switch (e->type) {
    case IN_WHEEL:
        if (g_drop >= 0 && g_drop < n) {
            const Row *r = items[g_drop];
            int cnt = r->hi - r->lo + 1, vis = cnt < DROP_VIS ? cnt : DROP_VIS;
            g_dropTop = clampi(g_dropTop - e->key, 0, cnt - vis);
            g_menuDirty = true;
            return;
        }
        if (x >= 0 && x < MENU_W && y >= 0 && y < MENU_H) { g_scroll -= e->key * ROW_H; clamp_scroll(n); g_menuDirty = true; }
        return;
    case IN_MOVE:
        if (g_dragWid) {   // the widget follows the mouse; stored as a share of the free space
            float fw = g_scrW - g_wW, fh = g_scrH - g_wH;
            float nx = fmaxf(0, fminf(e->x - g_wDX, fw)), ny = fmaxf(0, fminf(e->y - g_wDY, fh));
            S.widgetX = fw > 0 ? (int)(nx / fw * 1000 + 0.5f) : 0;
            S.widgetY = fh > 0 ? (int)(ny / fh * 1000 + 0.5f) : 0;
            if (S.widgetCorner != 4) { S.widgetCorner = 4; g_menuDirty = true; }
            return;
        }
        if (g_dragWin) { g_menuPX = e->x - g_dragDX; g_menuPY = e->y - g_dragDY; }
        if (g_drop >= 0 && g_drop < n) {
            float dx0, dy0, dx1, dy1;
            const Row *r = items[g_drop];
            int vis = drop_box(r, g_drop, &dx0, &dy0, &dx1, &dy1);
            if (x >= dx0 && x < dx1 && y >= dy0 + 4 && y < dy0 + 4 + vis * OPT_H) {
                int o = g_dropTop + (int)((y - dy0 - 4) / OPT_H);
                if (o != g_dropHi) { g_dropHi = o; g_menuDirty = true; }
            }
            return;
        }
        if (g_dragRow >= 0 && g_dragRow < n) { slider_set(items[g_dragRow], x); g_menuDirty = true; }
        if (at != g_hover) { g_hover = at; g_menuDirty = true; }
        return;
    case IN_UP:
        g_dragRow = -1;
        g_dragWin = false;
        g_dragWid = false;
        return;
    case IN_DOWN:
        if (g_drop >= 0) {   // a click picks from the open list or closes it
            if (g_drop < n && e->key == 1) {
                float dx0, dy0, dx1, dy1;
                const Row *r = items[g_drop];
                int vis = drop_box(r, g_drop, &dx0, &dy0, &dx1, &dy1);
                if (x >= dx0 && x < dx1 && y >= dy0 + 4 && y < dy0 + 4 + vis * OPT_H)
                    drop_pick(r, g_dropTop + (int)((y - dy0 - 4) / OPT_H), now);
            }
            g_drop = -1;
            g_menuDirty = true;
            return;
        }
        if (e->key == 1 && (x < 0 || y < 0 || x >= MENU_W || y >= MENU_H) && g_wW > 0 &&
            e->x >= g_wX0 && e->x < g_wX0 + g_wW && e->y >= g_wY0 && e->y < g_wY0 + g_wH) {
            g_dragWid = true;
            g_wDX = e->x - g_wX0;
            g_wDY = e->y - g_wY0;
            return;
        }
        if (e->key != 1 || x < 0 || y < 0 || x >= MENU_W || y >= MENU_H) return;
        g_menuDirty = true;
        bool hdr = y >= HDR_Y0 && y < HDR_Y1;
        if (hdr && x >= CLOSE_X0) { menu_close(); return; }
        if (hdr && x >= HELP_X0 && x < HELP_X1) {
            static double lastHelp = -1e9;   // one browser tab per click, not one per double click
            if (now - lastHelp > 2000) { lastHelp = now; np_open_url(HELP_URL); }
            return;
        }
        if (g_textFocus) text_commit();
        if (hdr && x >= SEARCH_X0 && x < SEARCH_X1) { g_searchFocus = true; return; }
        g_searchFocus = false;
        if (y >= TAB_Y - 6 && y < TAB_Y + TAB_H && x < COL_X0 + TAB_COUNT * TAB_SLOT) {
            for (int i = 0; i < TAB_COUNT; i++)
                if (x >= g_tabX0[i] && x < g_tabX1[i]) { g_drop = -1; g_menuTab = i; g_search[0] = 0; g_menuSel = -1; g_scroll = 0; }
            return;
        }
        if (at >= 0) {
            const Row *r = items[at];
            if (r->kind == K_HEADER) return;
            g_menuSel = at;
            if (r->kind == K_SLIDER) { if (x >= CTRL_X0 - 12) { g_dragRow = at; slider_set(r, x); } }
            else if (r->kind == K_TOGGLE) menu_change(r, 1, 1, now);
            else if (r->kind == K_BUTTON) { if (x >= CTRL_X0) menu_change(r, 1, 1, now); }
            else if (r->kind == K_TEXT) { if (x >= CTRL_X0) text_focus(r->v); }
            else if (r->kind == K_SEGMENT) {   // the clicked choice
                if (x >= CTRL_X0 && x < CTRL_X1) {
                    int cnt = r->hi - r->lo + 1, k = clampi((int)((x - CTRL_X0) * cnt / (CTRL_X1 - CTRL_X0)), 0, cnt - 1);
                    if (*r->v != r->lo + k) { *r->v = r->lo + k; row_changed(r); }
                }
            }
            else if (x >= CTRL_X0 && x < CTRL_X1) drop_open(r, at);
            return;
        }
        if (y < TAB_Y) { g_dragWin = true; g_dragDX = e->x - g_mX0; g_dragDY = e->y - g_mY0; }
        return;
    }
}

// ---------------------------------------------------------------- now-playing widget
// Built with the UI renderer at its on-screen size (ws = pixels per widget unit).
static HFONT g_widTitleFont, g_widArtistFont;
static float g_widFontScale, g_widTX = 22;   // g_widTX: where the text starts (widget units)
static float g_widUW = WID_W;                // panel width in widget units (Cover only is square)
static float g_widCov[3];                    // cover centre x, y and radius (widget units), for the vinyl spin
static unsigned char g_shA[UI_MAX_W * WID_TEX_H], g_shB[UI_MAX_W * WID_TEX_H];

static void widget_render(const wchar_t *title, const wchar_t *artist, const wchar_t *art, float ws)
{
    if (!g_ready || !canvas_init(&g_uiCanvas, UI_MAX_W, UI_MAX_H)) return;
    if (ws > 4.0f) ws = 4.0f;
    Canvas *c = &g_uiCanvas;
    HDC dc = c->dc;
    int bgs = S.widgetBg;
    if (ws != g_widFontScale) {
        if (g_widTitleFont) { DeleteObject(g_widTitleFont); DeleteObject(g_widArtistFont); }
        g_widTitleFont = ui_font((int)(27 * ws + 0.5f), FW_BOLD, L"Segoe UI");
        g_widArtistFont = ui_font((int)(20 * ws + 0.5f), FW_SEMIBOLD, L"Segoe UI");
        g_widFontScale = ws;
    }
    bool only = S.widgetLayout == WLAY_COVER, disc = S.widgetShape == WSHAPE_VINYL, round = S.widgetShape != WSHAPE_SQUARE;
    g_widUW = only ? WID_H : WID_W;
    ui_begin((int)(g_widUW * ws + 0.5f), (int)(WID_H * ws + 0.5f), ws);
    if (bgs == WBG_GLASS) ui_rect(0, 0, g_widUW, WID_H, 30, 0, RGB(8, 8, 12), 110);
    if (bgs == WBG_CARD) {
        ui_rect(0, 0, g_widUW, WID_H, 26, 0, RGB(18, 15, 13), 228);
        ui_rect(0, 0, g_widUW, WID_H, 26, 1.2f, RGB(255, 214, 150), 54);
    }
    bool line = S.widgetLayout == WLAY_LINE;
    float cs = line ? 52 : WID_H - 24, cy = (WID_H - cs) / 2, tx = line ? 14 : 22;
    RECT all = { 0, 0, U.w, U.h };
    g_widCov[2] = 0;
    if (S.widgetCover || only) {
        float cx = line ? 8 : 12, rad = round ? cs / 2 : line ? 10 : 14;
        if (disc) { g_widCov[0] = cx + cs / 2; g_widCov[1] = cy + cs / 2; g_widCov[2] = cs / 2; }
        int px0 = (int)(cx * ws), py0 = (int)(cy * ws), pw = (int)(cs * ws + 0.5f);
        FillRect(dc, &all, (HBRUSH)GetStockObject(BLACK_BRUSH));
#ifdef _WIN32
        HBITMAP bmp = art[0] ? (HBITMAP)LoadImageW(NULL, art, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION) : NULL;
        if (bmp) {
            BITMAP bi;
            GetObject(bmp, sizeof bi, &bi);
            HDC m = CreateCompatibleDC(dc);
            HGDIOBJ old = SelectObject(m, bmp);
            SetStretchBltMode(dc, HALFTONE);
            SetBrushOrgEx(dc, 0, 0, NULL);
            StretchBlt(dc, px0, py0, pw, pw, m, 0, 0, bi.bmWidth, bi.bmHeight, SRCCOPY);
            SelectObject(m, old);
            DeleteDC(m);
            DeleteObject(bmp);
        } else
#else
        (void)art;   // no covers on Linux yet: the note placeholder
#endif
        {
            RECT r = { px0, py0, px0 + pw, py0 + pw };
            HBRUSH br = CreateSolidBrush(RGB(58, 43, 29));
            FillRect(dc, &r, br);
            DeleteObject(br);
            SelectObject(dc, g_widTitleFont);
            SetTextColor(dc, RGB(242, 192, 102));
            DrawTextW(dc, L"♪", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        GdiFlush();
        float h = pw / 2.0f;
        for (int y = py0; y < py0 + pw && y < U.h; y++)
            for (int x = px0; x < px0 + pw && x < U.w; x++) {
                float k = rr_cov(x + 0.5f, y + 0.5f, px0 + h, py0 + h, h, h, rad * ws, 0);
                const unsigned char *p = c->bits + (y * c->w + x) * 4;
                if (k > 0) ui_px(y * U.w + x, p[0], p[1], p[2], (int)(k * (bgs == WBG_NONE ? 240 : 255)));
            }
        if (disc) {   // grooves and the centre hole (they turn with the cover in the shader); sizes for an 80-unit cover
            float k = cs / 80, mx = cx + cs / 2, my = cy + cs / 2;
            ui_rect(cx + 7 * k, cy + 7 * k, cx + cs - 7 * k, cy + cs - 7 * k, cs / 2, 0.8f, RGB(0, 0, 0), 70);
            ui_rect(cx + 17 * k, cy + 17 * k, cx + cs - 17 * k, cy + cs - 17 * k, cs / 2, 0.8f, RGB(0, 0, 0), 55);
            ui_rect(mx - 8 * k, my - 8 * k, mx + 8 * k, my + 8 * k, 8 * k, 0, RGB(20, 18, 22), 255);
            ui_rect(mx - 2.5f * k, my - 2.5f * k, mx + 2.5f * k, my + 2.5f * k, 2.5f * k, 0, RGB(230, 224, 210), 255);
        }
        if (only && bgs == WBG_NONE) ui_rect(cx, cy, cx + cs, cy + cs, rad, 1.0f, RGB(255, 255, 255), 40);
        tx = cx + cs + 14;
    }
    g_widTX = tx;
    if (only) {   // no text: just the cover
        upload(g_widTex, U.w, U.h, GL_BGRA, g_uiPix);
        g_widPW = U.w;
        g_widPH = U.h;
        return;
    }
    // Text: title in the red channel, artist in the green one, one GDI pass for both.
    FillRect(dc, &all, (HBRUSH)GetStockObject(BLACK_BRUSH));
    float tr = WID_W - 66;
    if (line) {
        SelectObject(dc, g_widTitleFont);
        RECT m = { 0, 0, 0, 0 };   // DrawText's own width: GetTextExtent runs short and the title lost letters to "..."
        DrawTextW(dc, title, -1, &m, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        float tw = fminf(m.right / ws + 1, tr - tx);
        RECT r1 = { (LONG)(tx * ws), 0, (LONG)((tx + tw) * ws + 1), U.h };
        SetTextColor(dc, RGB(255, 0, 0));
        DrawTextW(dc, title, -1, &r1, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (artist[0] && tx + tw + 30 < tr) {
            SelectObject(dc, g_widArtistFont);
            SetTextColor(dc, RGB(0, 255, 0));
            RECT r2 = { (LONG)((tx + tw + 6) * ws), 0, (LONG)((tx + tw + 24) * ws), U.h };
            DrawTextW(dc, L"·", -1, &r2, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            RECT r3 = { (LONG)((tx + tw + 26) * ws), (LONG)(2 * ws), (LONG)(tr * ws), U.h };
            DrawTextW(dc, artist, -1, &r3, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
    } else {
        SelectObject(dc, g_widTitleFont);
        SetTextColor(dc, RGB(255, 0, 0));
        RECT r1 = { (LONG)(tx * ws), (LONG)(14 * ws), (LONG)(tr * ws), (LONG)(52 * ws) };
        DrawTextW(dc, title, -1, &r1, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, g_widArtistFont);
        SetTextColor(dc, RGB(0, 255, 0));
        RECT r2 = { (LONG)(tx * ws), (LONG)(52 * ws), (LONG)((WID_W - 20) * ws), (LONG)(88 * ws) };
        DrawTextW(dc, artist, -1, &r2, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    GdiFlush();
    int W = U.w, H = U.h < WID_TEX_H ? U.h : WID_TEX_H;
    if (bgs == WBG_NONE) {
        // Soft shadow so the text reads without a background: separable box blur of the coverage.
        int rad = (int)(2 * ws + 0.5f), ox = (int)(1 * ws + 0.5f), oy = (int)(2 * ws + 0.5f), win = 2 * rad + 1;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                const unsigned char *p = c->bits + (y * c->w + x) * 4;
                g_shA[y * W + x] = p[2] > p[1] ? p[2] : p[1];
            }
        for (int y = 0; y < H; y++) {
            int sum = 0;
            for (int x = -rad; x <= rad; x++) sum += x >= 0 && x < W ? g_shA[y * W + x] : 0;
            for (int x = 0; x < W; x++) {
                g_shB[y * W + x] = (unsigned char)(sum / win);
                int add = x + rad + 1, sub = x - rad;
                sum += (add < W ? g_shA[y * W + add] : 0) - (sub >= 0 ? g_shA[y * W + sub] : 0);
            }
        }
        for (int x = 0; x < W; x++) {
            int sum = 0;
            for (int y = -rad; y <= rad; y++) sum += y >= 0 && y < H ? g_shB[y * W + x] : 0;
            for (int y = 0; y < H; y++) {
                g_shA[y * W + x] = (unsigned char)(sum / win);
                int add = y + rad + 1, sub = y - rad;
                sum += (add < H ? g_shB[add * W + x] : 0) - (sub >= 0 ? g_shB[sub * W + x] : 0);
            }
        }
        for (int y = oy; y < H; y++)
            for (int x = ox; x < W; x++) ui_px(y * W + x, 0, 0, 0, g_shA[(y - oy) * W + x - ox] * 170 / 255);
    }
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const unsigned char *p = c->bits + (y * c->w + x) * 4;
            if (p[1]) ui_px(y * W + x, 208, 216, 226, p[1] * 235 / 255);   // artist: soft light grey
            if (p[2]) ui_px(y * W + x, 255, 255, 255, p[2]);               // title: white
        }
    upload(g_widTex, U.w, U.h, GL_BGRA, g_uiPix);
    g_widPW = U.w;
    g_widPH = U.h;
}

// The most vivid colour of the cover (hue buckets weighted by saturation x brightness) becomes the
// accent, a lighter version the main text colour. Grey covers keep white / light blue.
static void album_update(const wchar_t *art)
{
    float def[6] = { 1, 1, 1, 0.70f, 0.82f, 1 };
    memcpy(g_album, def, sizeof def);
#ifndef _WIN32
    (void)art;   // no covers on Linux yet
#else
    HBITMAP bmp = art[0] ? (HBITMAP)LoadImageW(NULL, art, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION) : NULL;
    if (!bmp) return;
    DIBSECTION ds;
    if (GetObject(bmp, sizeof ds, &ds) == sizeof ds && ds.dsBm.bmBits && ds.dsBm.bmBitsPixel >= 24) {
        int bpp = ds.dsBm.bmBitsPixel / 8, n = ds.dsBm.bmWidth * ds.dsBm.bmHeight;
        float wsum[12] = { 0 }, cs[12][3] = { { 0 } };
        for (int y = 0; y < ds.dsBm.bmHeight; y++) {
            const unsigned char *row = (const unsigned char *)ds.dsBm.bmBits + y * ds.dsBm.bmWidthBytes;
            for (int x = 0; x < ds.dsBm.bmWidth; x++) {
                float b = row[x * bpp] / 255.0f, g = row[x * bpp + 1] / 255.0f, r = row[x * bpp + 2] / 255.0f;
                float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), sat = mx > 0 ? (mx - mn) / mx : 0;
                if (sat < 0.25f || mx < 0.2f) continue;
                float hue = mx == r ? fmodf((g - b) / (mx - mn) + 6, 6) : mx == g ? (b - r) / (mx - mn) + 2 : (r - g) / (mx - mn) + 4;
                int k = (int)(hue * 2) % 12;
                float wgt = sat * mx * sat;
                wsum[k] += wgt; cs[k][0] += r * wgt; cs[k][1] += g * wgt; cs[k][2] += b * wgt;
            }
        }
        int best = 0;
        for (int k = 1; k < 12; k++) if (wsum[k] > wsum[best]) best = k;
        if (wsum[best] > n * 0.004f) {
            float r = cs[best][0] / wsum[best], g = cs[best][1] / wsum[best], b = cs[best][2] / wsum[best];
            float mx = fmaxf(r, fmaxf(g, b)), k = mx > 0 ? 1.0f / mx : 1;   // full brightness
            r *= k; g *= k; b *= k;
            g_album[3] = r; g_album[4] = g; g_album[5] = b;
            g_album[0] = 0.55f + 0.45f * r; g_album[1] = 0.55f + 0.45f * g; g_album[2] = 0.55f + 0.45f * b;
        }
    }
    DeleteObject(bmp);
#endif
}

static float g_hueBeat;
   // Rainbow: every strong beat moves the colours on
static float hue_off(void) { return (float)fmod((g_lastMs - g_startMs) / 1000.0 * 0.06 + g_hueBeat, 1.0); }
static void hue3(float h, float *out)   // the shader's hue(), brightened like the rainbow words
{
    for (int i = 0; i < 3; i++) {
        float v = fabsf(fmodf(h + (i == 0 ? 0.0f : i == 1 ? 2.0f / 3.0f : 1.0f / 3.0f) + 10.0f, 1.0f) * 6.0f - 3.0f) - 1.0f;
        out[i] = 0.15f + 0.85f * (v < 0 ? 0 : v > 1 ? 1 : v);
    }
}

static const float *pal_now(void)
{
    if (S.fill == FILL_LINE) {   // main: this line's hue; accent: lighter
        static float lc[6];
        hue3(g_lineHue, lc);
        for (int i = 0; i < 3; i++) lc[i + 3] = lc[i] * 0.6f + 0.4f;
        return lc;
    }
    if (S.palette == PAL_OWN) {   // main: exactly the own colour; accent: a lighter version of it
        static float own[6];
        int c = S.ownRgb < 0 ? hue_rgb(S.hue) : S.ownRgb;
        for (int i = 0; i < 3; i++) {
            own[i] = ((c >> (16 - 8 * i)) & 255) / 255.0f;
            own[i + 3] = own[i] * 0.6f + 0.4f;
        }
        return own;
    }
    return S.palette == PAL_ALBUM ? g_album : PALETTES[S.palette];
}

// ---------------------------------------------------------------- drawing
typedef struct {
    GLint prog, vao, active, tex, samp, src, dst, srcA, dstA, eq, eqA;
    GLboolean blend, cull, depthMask, mask[8][4];
} GlState;

static void state_save(GlState *s)
{
    glGetIntegerv_(GL_CURRENT_PROGRAM, &s->prog);
    glGetIntegerv_(GL_VERTEX_ARRAY_BINDING, &s->vao);
    glGetIntegerv_(GL_ACTIVE_TEXTURE, &s->active);
    glActiveTexture_(GL_TEXTURE0 + 15);
    glGetIntegerv_(GL_TEXTURE_BINDING_2D, &s->tex);
    glGetIntegerv_(GL_SAMPLER_BINDING, &s->samp);
    s->blend = glIsEnabledi_(GL_BLEND, 0);
    glGetIntegeri_v_(GL_BLEND_SRC_RGB, 0, &s->src);
    glGetIntegeri_v_(GL_BLEND_DST_RGB, 0, &s->dst);
    glGetIntegeri_v_(GL_BLEND_SRC_ALPHA, 0, &s->srcA);
    glGetIntegeri_v_(GL_BLEND_DST_ALPHA, 0, &s->dstA);
    glGetIntegeri_v_(GL_BLEND_EQUATION_RGB, 0, &s->eq);
    glGetIntegeri_v_(GL_BLEND_EQUATION_ALPHA, 0, &s->eqA);
    for (GLuint i = 0; i < 8; i++) glGetBooleani_v_(GL_COLOR_WRITEMASK, i, s->mask[i]);
    s->cull = glIsEnabled_(GL_CULL_FACE);
    glGetBooleanv_(GL_DEPTH_WRITEMASK, &s->depthMask);
}

static void state_restore(const GlState *s)
{
    glDepthMask_(s->depthMask);
    if (s->cull) glEnable_(GL_CULL_FACE);
    for (GLuint i = 0; i < 8; i++) glColorMaski_(i, s->mask[i][0], s->mask[i][1], s->mask[i][2], s->mask[i][3]);
    glBlendEquationSeparatei_(0, (GLenum)s->eq, (GLenum)s->eqA);
    glBlendFuncSeparatei_(0, (GLenum)s->src, (GLenum)s->dst, (GLenum)s->srcA, (GLenum)s->dstA);
    if (s->blend) glEnablei_(GL_BLEND, 0); else glDisablei_(GL_BLEND, 0);
    glBindSampler_(15, (GLuint)s->samp);
    glBindTexture_(GL_TEXTURE_2D, (GLuint)s->tex);   // unit 15 is still active
    glActiveTexture_((GLenum)s->active);
    glBindVertexArray_((GLuint)s->vao);
    glUseProgram_((GLuint)s->prog);
}

static const float EXPAND_X = 1.12f, EXPAND_Y = 1.9f;   // room for wave / arc / rise

// Uniforms of the lyric line (also restores them after the background / next line).
static void text_uniforms(void)
{
    const float *pal = pal_now();
    glUniform1i_(u_menu, 0);
    glUniform2f_(u_expand, EXPAND_X, EXPAND_Y);
    glUniform2f_(u_sub, 0.0f, 1.0f);
    glUniform2f_(u_uvoff, 0.0f, 0.0f);
    glUniform2f_(u_uvmax, (float)g_textW / TEX_W, (float)g_textH / TEX_ROWS);
    glUniform2f_(u_texel, 1.0f / (float)(g_textW ? g_textW : 1), 1.0f / (float)(g_textH ? g_textH : 1));
    glUniform1i_(u_style, S.style);
    g_glowBase = S.style == 1 ? 1.0f : S.glow / 100.0f;
    glUniform1f_(u_glow, g_glowBase);
    glUniform1i_(u_fx, 0);
    glUniform1f_(u_wave, S.motion == MOTION_WAVE && S.style != 3 ? fminf(0.11f, 0.09f * S.motionAmt / 100.0f) : 0.0f);   // more would cut letters at the row edges   // the Wave style waves already
    glUniform3f_(u_colA, pal[0], pal[1], pal[2]);
    glUniform1f_(u_alpha, g_alpha);
    glUniform1f_(u_aspect, g_textH ? (float)g_textW / g_textH : 1.0f);
    glUniform1i_(u_grad, S.fill == 1 || S.fill == 2 ? S.fill : 0);
    glUniform1i_(u_rainbow, S.palette == PAL_RAINBOW && S.fill != FILL_LINE);
    if (S.palette == PAL_RAINBOW && S.fill != FILL_LINE) {
        float bx[32];
        int n = g_rowsK <= 1.01f ? (g_nw > 1 ? g_nw - 1 : 0) : -1;   // rows: word places unknown, flow by x
        if (n > 32) n = 32;
        for (int i = 0; i < n; i++) bx[i] = (g_w[i].x1 + g_w[i + 1].x0) * 0.5f / (float)(g_textW ? g_textW : 1);
        if (n > 0) glUniform1fv_(u_wordx, n, bx);
        glUniform1i_(u_wordn, n);
        glUniform1f_(u_hueoff, hue_off());
    }
}

// Our program must be bound (glUseProgram_) before this; sets the shared uniforms.
// sky: 0 = rect (panels), 1 = direction in the sky, 2 = screen basis, 3 = point in the world.
// overlay: RGBA panel texture (menu / widget) drawn into uRect, or 0 for the lyric text.
static void draw_setup(int sky, GLuint overlay, float outline, float brightness)
{
    glBindSampler_(15, 0);
    glBindTexture_(GL_TEXTURE_2D, overlay ? overlay : g_tex);
    glBindVertexArray_(g_vao);
    glEnablei_(GL_BLEND, 0);
    // Premultiplied colour; destination alpha left as it was.
    glBlendFuncSeparatei_(0, GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    glBlendEquationSeparatei_(0, GL_FUNC_ADD, GL_FUNC_ADD);
    glColorMaski_(0, 1, 1, 1, 1);
    for (GLuint i = 1; i < 8; i++) glColorMaski_(i, 0, 0, 0, 0);  // other G-buffer targets untouched
    glDepthMask_(0);
    glDisable_(GL_CULL_FACE);
    const float *pal = pal_now();
    glUniform1i_(u_sky, sky);
    glUniform3f_(u_colB, pal[3], pal[4], pal[5]);
    glUniform1f_(u_bright, brightness);
    static const float white[3] = { 1, 1, 1 }, black[3] = { 0, 0, 0 };
    const float *gc = S.glowCol == 0 ? pal + 3 : S.glowCol == 1 ? pal : S.glowCol == 2 ? white : black;
    const float *oc = S.outlineCol == 0 ? black : S.outlineCol == 1 ? white : S.outlineCol == 2 ? pal + 3 : pal;
    float ok = S.outlineCol == 3 ? 0.35f : 1.0f;
    glUniform3f_(u_glowc, gc[0], gc[1], gc[2]);
    glUniform3f_(u_outc, oc[0] * ok, oc[1] * ok, oc[2] * ok);
    glUniform1f_(u_outline, S.outline ? outline : 0.0f);
    glUniform1f_(u_outw, OUTLINE_W[S.outline]);
    glUniform1f_(u_time, (float)fmod((g_lastMs - g_startMs) / 1000.0, 3600.0));
    glUniform1f_(u_progress, g_progress);
    glUniform1f_(u_since, g_since);
    if (overlay) {
        glUniform1i_(u_menu, 1);
        glUniform2f_(u_expand, 1.0f, 1.0f);
        glUniform2f_(u_sub, 0.0f, 1.0f);
        glUniform2f_(u_uvoff, 0.0f, 0.0f);
        glUniform2f_(u_uvmax, 1.0f, 1.0f);
        glUniform4f_(u_bars, 0, 0, 0, 0);
        glUniform4f_(u_prect, 0, 0, 0, 0);
        glUniform4f_(u_spin, 0, 0, 0, 0);
        glUniform1f_(u_alpha, 1.0f);
    } else text_uniforms();
}

static void quad(void) { glDrawArrays_(GL_TRIANGLE_STRIP, 0, 4); }

static void put3(GLint loc, const float *v, float k) { glUniform3f_(loc, v[0] * k, v[1] * k, v[2] * k); }

// Where the text goes: centre, unit right / up vectors (sky: directions; screen: NDC per
// pixel, so rotation keeps its shape), half width / height of the whole line in those units.
typedef struct { float c[3], r[3], u[3], hw, hh; } Basis;

static float hash01(unsigned n)
{
    n = (n << 13) ^ n;
    n = n * (n * n * 15731u + 789221u) + 1376312589u;
    return (float)(n & 0x7fffffffu) / 2147483647.0f;
}

static float clamp01(float k) { return k < 0 ? 0 : k > 1 ? 1 : k; }
static float ease_out(float k) { k = 1 - clamp01(k); return 1 - k * k * k; }

// One word as its own quad: (dx, dy) from the line centre in basis units, scale, angle (rad).
// state: 0 = not sung yet, 1 = being sung, 2 = sung.
static void put_word(const Basis *b, const Word *w, float dx, float dy, float scale, float angle, float alpha, int state)
{
    const float *pal = pal_now();
    float k = 2.0f * b->hh / g_textH, ca = cosf(angle), sa = sinf(angle), c[3], r[3], u[3];
    for (int a = 0; a < 3; a++) {
        r[a] = b->r[a] * ca + b->u[a] * sa;
        u[a] = b->u[a] * ca - b->r[a] * sa;
        c[a] = b->c[a] + b->r[a] * dx + b->u[a] * dy;
    }
    put3(u_c, c, 1);
    put3(u_r, r, ((w->x1 - w->x0) / 2 + 12) * k * scale);   // 12 px room for outline / glow
    put3(u_u, u, b->hh * scale);
    glUniform2f_(u_sub, (w->x0 - 12) / g_textW, (w->x1 + 12) / g_textW);
    float dim = state == 0 ? 0.55f : 1.0f, rb[3];
    if (S.palette == PAL_RAINBOW && S.fill != FILL_LINE) {   // each word its own colour
        hue3((float)(w - g_w) * 0.137f + hue_off(), rb);
        pal = rb;
    }
    if (state == 1) glUniform3f_(u_colA, 0.5f + pal[0] * 0.5f, 0.5f + pal[1] * 0.5f, 0.5f + pal[2] * 0.5f);
    else glUniform3f_(u_colA, pal[0] * dim, pal[1] * dim, pal[2] * dim);
    glUniform1i_(u_style, 0);
    glUniform1f_(u_glow, state == 1 ? fmaxf(0.6f, g_glowBase) : g_glowBase);   // the word being sung: soft accent glow
    glUniform1f_(u_alpha, g_alpha * alpha);
    quad();
}

// Floating words: scattered spots, in line heights (H), that do not cover each other or the next
// line. Worked out once per line (seeded tries, first free one wins), not per frame.
static float g_fx[MAX_WORDS], g_fy[MAX_WORDS], g_fa[MAX_WORDS];
static unsigned g_fKey = ~0u;

static void float_layout(unsigned seed, float ny, float nw, float nh)
{
    // the text width is in the key: a font change remakes the word spans for the same line
    unsigned key = seed ^ (unsigned)g_nw * 2654435761u ^ (unsigned)g_textW * 40503u ^ (nw > 0 ? 0x5bd1e995u : 0);
    if (key == g_fKey) return;
    g_fKey = key;
    float hxs[MAX_WORDS], hys[MAX_WORDS], u = 2.0f / g_textH;   // text px -> H
    for (int i = 0; i < g_nw; i++) {
        float lx = ((g_w[i].x0 + g_w[i].x1) / 2 - g_textW / 2.0f) * u, half = (g_w[i].x1 - g_w[i].x0) / 2 * u;
        float best = 1e9f;
        for (int tr = 0; tr < 32; tr++) {
            unsigned s = seed + i * 3u + tr * 977u;
            float spread = 1.0f + (tr / 8) * 0.35f;   // widen the area when the near spots are taken
            float dx = lx * 0.85f + (hash01(s) * 2 - 1) * 2.0f * spread;
            float dy = (hash01(s + 1) * 2 - 1) * 2.6f * spread;
            float a = (hash01(s + 2) * 2 - 1) * 0.22f, ca = fabsf(cosf(a)), sa = fabsf(sinf(a));
            // footprint: rotated box, 1.15 = size of the word being sung, + margin and drift
            float hx = (half * ca + sa) * 1.15f + 0.15f, hy = (ca + half * sa) * 1.15f + 0.2f;
            float hit = 0;
            for (int j = 0; j < i; j++) {
                float ox = hx + hxs[j] - fabsf(dx - g_fx[j]), oy = hy + hys[j] - fabsf(dy - g_fy[j]);
                if (ox > 0 && oy > 0) hit += ox * oy;
            }
            if (nw > 0) {
                float ox = hx + nw - fabsf(dx), oy = hy + nh - fabsf(dy - ny);
                if (ox > 0 && oy > 0) hit += ox * oy;
            }
            if (hit < best) { best = hit; g_fx[i] = dx; g_fy[i] = dy; g_fa[i] = a; hxs[i] = hx; hys[i] = hy; }
            if (hit <= 0) break;
        }
    }
}

// Stack: the words built into a block of short rows, centred; short words small, long ones big.
// In H (line half heights), once per line. The block's bottom sits at the line's bottom edge.
static float g_kx[MAX_WORDS], g_ky[MAX_WORDS], g_ks[MAX_WORDS];
static unsigned g_kKey = ~0u;

static void stack_layout(unsigned seed)
{
    unsigned key = seed ^ (unsigned)g_nw * 2654435761u ^ (unsigned)g_textW * 40503u;
    if (key == g_kKey) return;
    g_kKey = key;
    const float u = 2.0f / g_textH, maxRow = 7.0f, gap = 0.45f, rowGap = 0.2f;
    float wi[MAX_WORDS], rowW[MAX_WORDS], rowH[MAX_WORDS];
    int row[MAX_WORDS], nRows = 0;
    for (int i = 0; i < g_nw; i++) {
        g_ks[i] = g_w[i].len <= 3 ? 0.55f : g_w[i].len >= 7 ? 1.15f : 1.0f;
        wi[i] = (g_w[i].x1 - g_w[i].x0) * u * g_ks[i];
        if (!nRows || rowW[nRows - 1] + gap + wi[i] > maxRow) { rowW[nRows] = -gap; rowH[nRows] = 0; nRows++; }
        row[i] = nRows - 1;
        rowW[nRows - 1] += gap + wi[i];
        if (2 * g_ks[i] > rowH[nRows - 1]) rowH[nRows - 1] = 2 * g_ks[i];
    }
    float T = -rowGap;
    for (int r = 0; r < nRows; r++) T += rowH[r] + rowGap;
    float top = T - 1, x = 0;   // bottom of the block = -1 (the line's bottom edge)
    for (int i = 0; i < g_nw; i++) {
        if (i == 0 || row[i] != row[i - 1]) {
            if (i) top -= rowH[row[i - 1]] + rowGap;
            x = -rowW[row[i]] / 2;
        }
        g_kx[i] = x + wi[i] / 2;
        g_ky[i] = top - rowH[row[i]] / 2;
        x += wi[i] + gap;
    }
}

// ny / nw / nh: next line centre and half sizes in line heights, nw = 0 when it is not shown.
static void draw_words(const Basis *b, float ny, float nw, float nh)
{
    float k = 2.0f * b->hh / g_textH, H = b->hh, lineW = g_textW * k, since = g_since;
    float t = (float)fmod((g_lastMs - g_startMs) / 1000.0, 3600.0);
    unsigned seed = g_shownSerial * 7919u + (unsigned)(g_shownIdx + 3) * 104729u;
    int cur = -1, st = S.style - WORD_FIRST;
    if (st == 0) float_layout(seed, ny, nw, nh);
    if (st == 8) stack_layout(seed);
    for (int i = 0; i < g_nw; i++) if (since >= g_w[i].at) cur = i;
    glUniform2f_(u_expand, 1.25f, 1.35f);
    float theta = t * 0.15f, prevHalf = 0;   // spiral
    for (int i = 0; i < g_nw; i++) {
        const Word *w = &g_w[i];
        float lx = ((w->x0 + w->x1) / 2 - g_textW / 2.0f) * k, half = (w->x1 - w->x0) / 2 * k;
        float age = since - w->at, pop = ease_out(age / 300.0f);
        int state = i == cur ? 1 : age < 0 ? 0 : 2;
        float rx = hash01(seed + i * 3u) * 2 - 1, ry = hash01(seed + i * 3u + 1) * 2 - 1,
            rz = hash01(seed + i * 3u + 2) * 2 - 1;
        float dx = lx, dy = 0, scale = 1, ang = 0, alpha = age < 0 ? 0 : 1;
        switch (st) {
        case 0:   // floating words: scattered around their place, appear when sung, drift
            dx = g_fx[i] * H;
            dy = (g_fy[i] + sinf(t * 1.3f + i * 1.7f) * 0.15f) * H;
            ang = g_fa[i];
            scale = (0.5f + 0.5f * pop) * (state == 1 ? 1.15f : 1.0f);
            break;
        case 1:   // word by word: in the line, each pops in on its time
            alpha *= pop;
            scale = 1.4f - 0.4f * pop;
            break;
        case 2:   // falling: drop into the line from above
            dy = (1 - ease_out(age / 450.0f)) * 3.0f * H;
            alpha *= clamp01(age / 150.0f);
            break;
        case 3: { // assemble: the whole line scattered, each word flies into place when sung
            float m = age < 0 ? 0 : ease_out(age / 400.0f);
            alpha = 1;
            dx = (lx + rx * 3.0f * H) * (1 - m) + lx * m;
            dy = ry * 3.0f * H * (1 - m);
            ang = rz * 0.6f * (1 - m);
            break; }
        case 4:   // bouncing: the word being sung jumps
            alpha = 1;
            if (state == 1) { dy = fabsf(sinf(age * 0.008f)) * 0.6f * H; scale = 1.1f; }
            break;
        case 5: { // spiral: words laid along a slowly turning spiral from the centre
            float rad = H * (2.0f + i * 0.9f);
            theta += (prevHalf + half + 0.6f * H) / rad;
            prevHalf = half;
            dx = cosf(theta) * rad * 1.6f;
            dy = sinf(theta) * rad;
            alpha *= pop;
            scale = 0.6f + 0.4f * pop;
            break; }
        case 6: { // stairs: every word one step lower
            float step = fminf(1.1f * H, 8.0f * H / (float)(g_nw > 1 ? g_nw : 1));
            dy = ((g_nw - 1) / 2.0f - i) * step;
            alpha *= pop;
            scale = 1.3f - 0.3f * pop;
            break; }
        case 8:   // stack: a block of short rows; words not sung yet wait faintly, a sung one pops
            dx = g_kx[i] * H;
            dy = g_ky[i] * H;
            alpha = age < 0 ? 0.3f : 1;
            scale = g_ks[i] * (age < 0 ? 1 : 1.15f - 0.15f * pop) * (state == 1 ? 1.06f : 1.0f);
            break;
        case 9: { // shaking: every word trembles, the one being sung the most
            unsigned tick = (unsigned)(t * 20);
            float amp = (state == 1 ? 0.14f : 0.05f) * H;
            alpha = 1;
            dx = lx + (hash01(seed + i * 7u + tick * 131u) * 2 - 1) * amp;
            dy = (hash01(seed + i * 7u + tick * 131u + 1) * 2 - 1) * amp;
            ang = (hash01(seed + i * 7u + tick * 131u + 2) * 2 - 1) * (state == 1 ? 0.08f : 0.03f);
            if (state == 1) scale = 1.12f;
            break; }
        case 10:  // wavy: a wave runs along the line
            alpha = 1;
            dy = sinf(t * 3.2f - lx / H * 0.7f) * 0.3f * H;
            if (state == 1) scale = 1.1f;
            break;
        case 11:  // zoom in: each word flies in big from the front and settles
            alpha *= clamp01(age / 250.0f);
            scale = 1.0f + 1.6f * (1 - ease_out(age / 380.0f));
            break;
        case 12: { // swinging: words rock like hanging signs
            float sw = sinf(t * 2.4f + i * 0.9f);
            alpha *= pop;
            ang = sw * 0.22f;
            dy = -fabsf(sw) * 0.1f * H;
            break; }
        default:  // one word: only the word being sung, big, the previous one fades out
            dx = 0;
            scale = 2.0f * (0.8f + 0.2f * pop);
            if (state != 1) {
                float gone = cur > 0 && i == cur - 1 ? 1 - clamp01((since - g_w[cur].at) / 220.0f) : 0;
                alpha = gone;
                scale = 2.0f + 0.4f * (1 - gone);
            }
            if (lineW > 0 && half * scale > lineW * 0.5f + 4 * H) scale = (lineW * 0.5f + 4 * H) / half;
            break;
        }
        if (alpha > 0.01f) put_word(b, w, dx, dy, scale, ang, alpha, state);
    }
}

// Break countdown: the dots of "• • •" light up one after another as the break goes by.
static void break_dots(const Basis *b)
{
    float k = 2.0f * b->hh / g_textH;
    glUniform2f_(u_expand, 1.25f, 1.35f);
    for (int i = 0; i < g_nw; i++) {
        float f = clamp01(g_progress * g_nw - i), lx = ((g_w[i].x0 + g_w[i].x1) / 2 - g_textW / 2.0f) * k;
        put_word(b, &g_w[i], lx, 0, 1 + 0.3f * f, 0, 0.35f + 0.65f * f, f >= 1 ? 2 : f > 0 ? 1 : 0);
    }
}

#define NEXT_SCALE 0.6f   // next line height relative to the line

// Particles: notes / stars rising from the top of the text. x, y in row half heights (y from the top edge).
// kind: 0 plain, 1 firework rocket (bursts when it dies), 2 shooting star (trail), 3 spark in its own hue.
typedef struct { float x, y, vx, vy, g, age, life, rot, vr, size, hue; int glyph, kind; } Part;
#define PART_MAX 128
enum { PG_NOTE, PG_NOTE2, PG_STAR, PG_STAR2, PG_HEART, PG_SPARK, PG_CONFETTI, PG_SNOW };
static Part g_parts[PART_MAX];
static int g_nparts, g_partWord = -1;
static double g_partNext;

static float rnd01(void) { g_rng = g_rng * 1664525u + 1013904223u; return (float)(g_rng >> 8) / 16777216.0f; }

static int part_glyph(void)
{
    static const int mix[6] = { PG_NOTE, PG_NOTE2, PG_STAR, PG_HEART, PG_SPARK, PG_CONFETTI };
    int pick = rnd01() < 0.5f ? 0 : 1;
    switch (S.particles) {
    case 1: return PG_NOTE + pick;
    case 2: return PG_STAR + pick;
    case 3: return (int)(rnd01() * 3.999f);
    case 4: return PG_HEART;
    case 5: return PG_SPARK;
    case 6: return PG_CONFETTI;
    case 7: return PG_SNOW;
    default: return mix[(int)(rnd01() * 5.999f)];
    }
}

static Part *part_new(int glyph, float x, float y)
{
    if (g_nparts >= PART_MAX) return NULL;
    Part *q = &g_parts[g_nparts++];
    memset(q, 0, sizeof *q);
    q->glyph = glyph;
    q->x = x; q->y = y;
    q->hue = rnd01();
    return q;
}

static void part_spawn(float x, float y)
{
    if (!S.particles) return;
    Part *q = part_new(part_glyph(), x, y);
    if (!q) return;
    q->vx = (rnd01() * 2 - 1) * 0.35f;
    q->vy = 0.45f + rnd01() * 0.5f;
    q->g = 0;
    q->age = 0;
    q->life = 1.6f + rnd01() * 1.0f;
    q->rot = (rnd01() * 2 - 1) * 0.4f;
    q->vr = (rnd01() * 2 - 1) * 0.8f;
    q->size = 0.32f + rnd01() * 0.22f;
    q->hue = rnd01();
    switch (q->glyph) {
    case PG_SPARK:      // twinkles in place over the text
        q->vx *= 0.15f; q->vy = 0.05f; q->vr *= 0.3f;
        q->y -= rnd01() * 2.2f * g_rowsK;
        q->life = 0.9f + rnd01() * 0.7f;
        break;
    case PG_CONFETTI:   // shot up, spins, falls back
        q->vx *= 2.4f; q->vy = 1.4f + rnd01() * 0.8f; q->g = 2.8f;
        q->vr = (rnd01() * 2 - 1) * 7.0f;
        q->size = 0.15f + rnd01() * 0.1f;
        q->life = 1.4f + rnd01() * 0.7f;
        break;
    case PG_SNOW:       // drifts down from above
        q->y += 1.2f + rnd01() * 1.2f; q->vy = -(0.25f + rnd01() * 0.25f); q->vx *= 0.5f;
        q->size = 0.2f + rnd01() * 0.15f;
        q->life = 2.6f + rnd01() * 1.2f;
        break;
    }
}

// Moment effects. A ring of n particles flying out of (x, y); hue < 0: each its own.
static void moment_burst(float x, float y, int n, int glyph, float speed, int kind, float hue)
{
    for (int k = 0; k < n; k++) {
        Part *q = part_new(glyph, x, y);
        if (!q) return;
        float an = (k + rnd01() * 0.6f) / n * 6.2832f, v = speed * (0.6f + rnd01() * 0.6f);
        q->vx = cosf(an) * v;
        q->vy = sinf(an) * v + speed * 0.3f;
        q->g = speed * 1.2f;
        q->life = 0.7f + rnd01() * 0.5f;
        q->size = 0.2f + rnd01() * 0.12f;
        q->vr = (rnd01() * 2 - 1) * 3;
        q->kind = kind;
        if (hue >= 0) q->hue = hue;
    }
}

// A new line starts: notes burst out of it, a shooting star crosses above it, a rocket goes up.
static void moment_line(float A)
{
    int m = S.moment;
    if (m == 2 || m == 5)
        for (int k = 0; k < 12; k++) {
            Part *q = part_new(rnd01() < 0.5f ? PG_NOTE : PG_NOTE2, (rnd01() * 2 - 1) * A * 0.8f, -rnd01() * 1.6f * g_rowsK);
            if (!q) break;
            q->vx = q->x / fmaxf(A, 0.5f) * 1.8f + (rnd01() * 2 - 1) * 0.5f;
            q->vy = 1.2f + rnd01() * 1.4f;
            q->g = 2.2f;
            q->life = 1.1f + rnd01() * 0.5f;
            q->size = 0.3f + rnd01() * 0.2f;
            q->vr = (rnd01() * 2 - 1) * 2.5f;
        }
    if (m == 3 || m == 5) {
        float dir = rnd01() < 0.5f ? 1.0f : -1.0f;
        Part *q = part_new(PG_STAR, -dir * (A + 1.5f), 2.2f + rnd01() * 1.2f);
        if (q) { q->kind = 2; q->vx = dir * (2 * A + 3) / 1.1f; q->vy = -0.9f; q->life = 1.1f; q->size = 0.4f; }
    }
    if (m == 4 || m == 5) {
        Part *q = part_new(PG_SPARK, (rnd01() * 2 - 1) * A * 0.6f, -0.5f);
        if (q) { q->kind = 1; q->vy = 4.5f; q->g = 3.0f; q->life = 0.75f; q->size = 0.25f; }
    }
}

// Per frame, at most PART_MAX small structs: ages and moves them, spawns a few while a line shows.
static void particles_update(float dt, double now, bool lineShown, bool newLine)
{
    for (int i = 0; i < g_nparts;) {
        Part *q = &g_parts[i];
        q->age += dt;
        q->vy -= q->g * dt;
        if (q->glyph == PG_SNOW) q->x += sinf(q->age * 2.0f + q->hue * 6.28f) * 0.15f * dt;
        q->x += q->vx * dt; q->y += q->vy * dt; q->rot += q->vr * dt;
        if (q->age < q->life) { i++; continue; }
        Part dead = *q;
        g_parts[i] = g_parts[--g_nparts];
        if (dead.kind == 1) moment_burst(dead.x, dead.y, 18, PG_SPARK, 2.4f, 3, dead.hue);   // the rocket bursts
    }
    if (!lineShown || !g_textH) return;
    float A = (float)g_textW / g_textH * g_rowsK;   // half width in row half heights
    static float lastSince;   // the menu preview loops its sample line: a new line every round
    bool loop = g_shownIdx == -3 && g_since < lastSince;
    lastSince = g_since;
    if (S.moment && (newLine || loop)) moment_line(A);
    if (newLine) g_partWord = -1;
    int cur = -1;   // a word starting to be sung sends one up from its place (one row only)
    for (int i = 0; i < g_nw; i++) if (g_since >= g_w[i].at) cur = i;
    if (cur != g_partWord && cur >= 0 && g_rowsK <= 1.01f) {
        float wx = ((g_w[cur].x0 + g_w[cur].x1) / 2 - g_textW / 2.0f) / (g_textH / 2.0f);
        part_spawn(wx, 0.0f);
        if (S.moment == 1 || S.moment == 5) moment_burst(wx, -0.4f, 7, PG_SPARK, 1.8f, 0, -1);
    }
    g_partWord = cur;
    if (!S.particles) return;
    int burst = S.particles == 6 ? 14 : S.particles == 8 ? 8 : 5;
    if (newLine) for (int k = 0; k < burst; k++) part_spawn((rnd01() * 2 - 1) * A * 0.9f, rnd01() * 0.3f);
    if (now >= g_partNext) {
        part_spawn((rnd01() * 2 - 1) * A * 0.95f, rnd01() * 0.2f);
        g_partNext = now + (S.particles == 5 ? 120 + rnd01() * 140 : S.particles == 7 ? 180 + rnd01() * 200 :
                            300 + rnd01() * 350);
    }
    static bool beatHeld;   // a strong beat sends a few up
    if (g_pulse > 0.5f && !beatHeld) {
        beatHeld = true;
        for (int k = 0; k < 3; k++) part_spawn((rnd01() * 2 - 1) * A * 0.9f, rnd01() * 0.2f);
    } else if (g_pulse < 0.25f) beatHeld = false;
}

static void particles_draw(const Basis *b)
{
    if (!g_nparts) return;
    const float *pal = pal_now();
    float H = b->hh / g_rowsK;   // particles keep the size of one row
    glUniform2f_(u_uvoff, 0.0f, (float)PART_ROW / TEX_ROWS);
    glUniform2f_(u_uvmax, (float)PART_CELLS * PART_CELL / TEX_W, (float)PART_CELL / TEX_ROWS);
    glUniform2f_(u_texel, 1.0f / (PART_CELLS * PART_CELL), 1.0f / PART_CELL);
    glUniform2f_(u_expand, 1.0f, 1.0f);
    glUniform1i_(u_style, 0);
    glUniform1i_(u_fx, 0);
    glUniform1f_(u_wave, 0.0f);
    for (int i = 0; i < g_nparts; i++) {
        const Part *q = &g_parts[i];
        float k = q->age / q->life, a = clamp01(q->age / 0.15f) * clamp01((1 - k) / 0.4f);
        float ca = cosf(q->rot), sa = sinf(q->rot), c[3], r[3], u[3];
        for (int j = 0; j < 3; j++) {
            r[j] = b->r[j] * ca + b->u[j] * sa;
            u[j] = b->u[j] * ca - b->r[j] * sa;
        }
        float sz = q->size * H;
        if (q->glyph == PG_SPARK && q->kind != 1) sz *= 0.35f + 0.65f * fabsf(sinf(q->age * 7.0f + q->hue * 6.28f));
        glUniform2f_(u_sub, q->glyph / (float)PART_CELLS, (q->glyph + 1) / (float)PART_CELLS);
        if (q->kind == 3) {   // firework spark: its rocket's colour
            float rgb[3];
            hue3(q->hue, rgb);
            glUniform3f_(u_colA, rgb[0], rgb[1], rgb[2]);
        } else switch (q->glyph) {
        case PG_NOTE: case PG_NOTE2: case PG_HEART: glUniform3f_(u_colA, pal[3], pal[4], pal[5]); break;
        case PG_CONFETTI: {   // its own rainbow colour
            float h6 = q->hue * 6, f = h6 - floorf(h6), rgb[3];
            int k = (int)h6 % 6;
            float v1 = 1, v2 = 1 - f, v3 = f;
            rgb[0] = k == 0 || k == 5 ? v1 : k == 1 ? v2 : k == 4 ? v3 : 0.15f;
            rgb[1] = k == 1 || k == 2 ? v1 : k == 0 ? v3 : k == 3 ? v2 : 0.15f;
            rgb[2] = k == 3 || k == 4 ? v1 : k == 2 ? v3 : k == 5 ? v2 : 0.15f;
            glUniform3f_(u_colA, rgb[0], rgb[1], rgb[2]);
            break; }
        case PG_SNOW: glUniform3f_(u_colA, 0.9f, 0.95f, 1.0f); break;
        default: glUniform3f_(u_colA, 0.6f + pal[0] * 0.4f, 0.6f + pal[1] * 0.4f, 0.6f + pal[2] * 0.4f);
        }
        glUniform1f_(u_glow, q->glyph == PG_STAR || q->glyph == PG_STAR2 || q->glyph == PG_SPARK ? 0.5f : 0.0f);
        int trail = q->kind == 2 ? 7 : 0;   // shooting star: fading copies behind it
        for (int t = 0; t <= trail; t++) {
            float back = t * 0.04f, f = 1 - t / (trail + 1.0f);
            for (int j = 0; j < 3; j++)
                c[j] = b->c[j] + b->r[j] * (q->x - q->vx * back) * H + b->u[j] * (b->hh + (q->y - q->vy * back) * H);
            put3(u_c, c, 1);
            put3(u_r, r, sz * f);
            put3(u_u, u, sz * f);
            glUniform1f_(u_alpha, g_alpha * a * 0.9f * f);
            quad();
        }
    }
    text_uniforms();
}

// "Stays in the world": the line before keeps its spot and fades out there.
static int g_prevW, g_prevH;
static float g_curHH, g_prevHH, g_prevAnc[3], g_anc[3];
static double g_prevStart;
#define PREV_FADE_MS 600.0   // after Old line stays (S.worldOld ms) it fades out over this

static bool prev_visible(void)
{
    return S.mode == MODE_WORLD && S.worldFollow == FOLLOW_WORLD && g_prevOk && g_prevW &&
        g_lastMs - g_prevStart < S.worldOld + PREV_FADE_MS;
}

// Exit: the old line still leaving (not in "Stays in the world", which keeps it at its spot).
static bool exit_visible(void)
{
    return g_exitKind && g_exW && g_exH && g_lastMs - g_exStart < EXIT_MS &&
        !(S.mode == MODE_WORLD && S.worldFollow == FOLLOW_WORLD);
}

// Size of what is drawn: the line, or the old line while only that one is still leaving.
static float line_rows(void) { return g_textW ? g_rowsK : g_exRowsK; }
static float line_aspect(void) { return g_textW ? (float)g_textW / g_textH : (float)g_exW / g_exH; }

// Basis moved by (dx, dy) basis units, turned by ang (rad) and scaled by sc.
static void basis_move(Basis *b, float dx, float dy, float ang, float sc)
{
    float ca = cosf(ang), sa = sinf(ang);
    for (int a = 0; a < 3; a++) {
        float r = b->r[a], u = b->u[a];
        b->c[a] += r * dx + u * dy;
        b->r[a] = r * ca + u * sa;
        b->u[a] = u * ca - r * sa;
    }
    b->hw *= sc;
    b->hh *= sc;
}

// Motion: the whole block moves while it shows. H = half a row's height.
static void motion_apply(Basis *b, float H)
{
    float t = (float)fmod((g_lastMs - g_startMs) / 1000.0, 3600.0), m = S.motionAmt / 100.0f;
    float dx = 0, dy = 0, ang = 0, sc = 1;
    switch (S.motion) {
    case 1: dy = sinf(t * 1.6f) * 0.25f * H * m; break;                  // float
    case 2: ang = sinf(t * 1.1f) * 0.05f * m; break;                      // sway
    case 3: sc = 1 + 0.045f * m * sinf(t * 2.3f); break;                  // breathe
    case 5: dy = fabsf(sinf(t * 3.2f)) * 0.3f * H * m; break;             // bounce
    case 6: {                                                             // shake, stronger on a beat
        unsigned f = (unsigned)(t * 24);
        float k = 0.06f * H * m * (0.3f + 2.0f * g_pulse);
        dx = (hash01(f) * 2 - 1) * k;
        dy = (hash01(f + 7919u) * 2 - 1) * k;
        break; }
    }
    basis_move(b, dx, dy, ang, sc);
}

// Entrance of the line (not Letter by letter, which the shader does): moves e, returns the alpha.
static float enter_apply(Basis *e, float H, float tin, int kind)
{
    float k = clamp01(tin / ENTER_MS), s = ease_out(k);
    switch (kind) {
    case 1: basis_move(e, 0, -(1 - s) * 1.2f * H, 0, 1); return k;                  // fade up
    case 2: {                                                                        // pop: overshoot, settle
        float p = k < 0.6f ? ease_out(k / 0.6f) * 1.12f : 1.12f - 0.12f * ease_out((k - 0.6f) / 0.4f);
        basis_move(e, 0, 0, 0, fmaxf(p, 0.01f));
        return clamp01(k * 4); }
    case 3: basis_move(e, 0, 0, 0, 1 + (1 - s) * 1.6f); return k;                   // zoom in
    case 4: {                                                                        // drop, small bounce
        float f = k / 0.7f, up = k < 0.7f ? 1 - f * f : 0.15f * sinf((k - 0.7f) / 0.3f * 3.14159f);
        basis_move(e, 0, up * 2.5f * H, 0, 1);
        return clamp01(k * 5); }
    case 5: basis_move(e, 0, 0, (1 - s) * 1.4f, 0.25f + 0.75f * s); return k;      // swirl
    case 6: basis_move(e, -(1 - s) * e->hw * 0.8f, 0, 0, 1); return k;             // slide in
    }
    return 1;
}

// Exit: the old line (texture rows PREV_ROW) leaving where the line is. rowsK = rows of b.
static void draw_exit(const Basis *b, float rowsK)
{
    float k = clamp01((float)(g_lastMs - g_exStart) / EXIT_MS), s = ease_out(k), H = b->hh / rowsK, a = 1 - k;
    Basis e = *b;
    if (g_screenDraw) e.c[0] += g_exScrX - g_scrX;   // On the screen, Side: the old line leaves from its own side
    e.hh = H * g_exRowsK;
    e.hw = e.hh * g_exW / g_exH;
    int fx = 0;
    switch (g_exitKind) {
    case 2: basis_move(&e, 0, s * 1.6f * H, 0, 1); break;            // float away
    case 3: basis_move(&e, 0, -k * k * 3.0f * H, 0, 1); break;        // fall away
    case 4: basis_move(&e, 0, 0, 0, 1 - 0.85f * s); break;            // shrink
    case 5: basis_move(&e, 0, 0, 0, 1 + 0.7f * s); break;             // grow and fade
    case EXIT_BACKSPACE: fx = 2; a = 1; break;
    case EXIT_DISSOLVE: fx = 3; a = 1 - k * k; break;
    }
    const float *pal = g_exPal;
    put3(u_c, e.c, 1);
    put3(u_r, e.r, e.hw);
    put3(u_u, e.u, e.hh);
    glUniform2f_(u_uvoff, 0.0f, (float)PREV_ROW / TEX_ROWS);
    glUniform2f_(u_uvmax, (float)g_exW / TEX_W, (float)g_exH / TEX_ROWS);
    glUniform2f_(u_texel, 1.0f / g_exW, 1.0f / g_exH);
    glUniform1f_(u_aspect, (float)g_exW / g_exH);
    glUniform1i_(u_style, S.style < WORD_FIRST ? S.style : 0);
    glUniform3f_(u_colA, pal[0], pal[1], pal[2]);
    glUniform1f_(u_progress, 1.0f);   // fully sung, fully in
    glUniform1f_(u_since, 1e6f);
    glUniform1i_(u_fx, fx);
    glUniform1f_(u_fxk, k);
    glUniform1f_(u_alpha, a);
    quad();
    glUniform1f_(u_progress, g_progress);
    glUniform1f_(u_since, g_since);
    text_uniforms();
}

static void draw_prev(const Basis *b, float alpha)
{
    const float *pal = pal_now();
    put3(u_c, b->c, 1);
    put3(u_r, b->r, b->hw);
    put3(u_u, b->u, b->hh);
    glUniform2f_(u_uvoff, 0.0f, (float)PREV_ROW / TEX_ROWS);
    glUniform2f_(u_uvmax, (float)g_prevW / TEX_W, (float)g_prevH / TEX_ROWS);
    glUniform2f_(u_texel, 1.0f / g_prevW, 1.0f / g_prevH);
    glUniform2f_(u_sub, 0.0f, 1.0f);
    glUniform2f_(u_expand, 1.05f, 1.15f);
    glUniform1i_(u_style, 0);
    glUniform1f_(u_glow, 0.0f);
    glUniform3f_(u_colA, pal[0] * 0.8f, pal[1] * 0.8f, pal[2] * 0.8f);
    glUniform1f_(u_alpha, alpha);
    quad();
    text_uniforms();
}

// Background box, the line (line styles) or every word (word styles), then the next line,
// smaller and dimmer below it. State already set by draw_setup.
static void draw_text(const Basis *b)
{
    bool toast = g_shownIdx == -2, next = S.nextLine && g_nextW > 0 && !toast;
    float rowsK = line_rows();
    Basis pb = *b;
    if (g_pulse > 0.01f && !toast) {   // Pulse with the music: the whole block grows a little on a beat
        pb.hw *= 1 + 0.14f * g_pulse;
        pb.hh *= 1 + 0.14f * g_pulse;
    }
    if (S.motion && !toast) motion_apply(&pb, pb.hh / rowsK);
    b = &pb;
    float nh = b->hh * NEXT_SCALE, nw = next ? nh * g_nextW / g_nextH : 0, nwMax = fmaxf(b->hw, b->hh * 8);
    if (nw > nwMax) { nh *= nwMax / nw; nw = nwMax; }
    float ny = -(b->hh + nh) * 0.92f;   // centre of the next line
    if (S.background && !toast) {
        float top = b->hh * 0.82f, bottom = next ? ny - nh * 0.8f : -b->hh * 0.82f;
        float half = fmaxf(b->hw, nw) + b->hh * 0.4f, cy = (top + bottom) / 2, hy = (top - bottom) / 2, c[3];
        for (int a = 0; a < 3; a++) c[a] = b->c[a] + b->u[a] * cy;
        put3(u_c, c, 1);
        put3(u_r, b->r, half);
        put3(u_u, b->u, hy);
        glUniform1i_(u_menu, 2);
        glUniform2f_(u_expand, 1.0f, 1.0f);
        glUniform1f_(u_aspect, half / hy);
        glUniform1f_(u_alpha, g_alpha * S.bgOpacity / 100.0f);
        quad();
        text_uniforms();
    }
    if (!toast && exit_visible()) draw_exit(b, rowsK);
    Basis eb = *b;   // the line itself, with its Entrance
    float keepA = g_alpha;
    if (!toast && g_textW && S.enterFx) {
        float tin = g_shownIdx == -3 ? g_since : (float)(g_lastMs - g_fadeStart);   // the preview loops every 4 s
        int kind = S.enterFx == ENTER_COUNT - 1 ? g_enterPick : S.enterFx;
        if (kind == ENTER_LETTERS) {
            glUniform1i_(u_fx, 1);
            glUniform1f_(u_fxk, clamp01(tin / 900.0f));
        } else g_alpha *= enter_apply(&eb, b->hh / rowsK, tin, kind);
        glUniform1f_(u_alpha, g_alpha);
    }
    if (g_shownIdx == -4 && g_nw > 0) break_dots(&eb);
    else if (S.style >= WORD_FIRST && g_nw > 0 && !toast)
        draw_words(&eb, ny / b->hh, next ? nw / b->hh : 0, nh / b->hh);
    else {
        put3(u_c, eb.c, 1);
        put3(u_r, eb.r, eb.hw);
        put3(u_u, eb.u, eb.hh);
        quad();
    }
    g_alpha = keepA;
    glUniform1i_(u_fx, 0);
    glUniform1f_(u_alpha, g_alpha);
    if (next) {
        const float *pal = pal_now();
        float c[3];
        for (int a = 0; a < 3; a++) c[a] = b->c[a] + b->u[a] * ny;
        put3(u_c, c, 1);
        put3(u_r, b->r, nw);
        put3(u_u, b->u, nh);
        glUniform2f_(u_uvoff, 0.0f, (float)TEX_H / TEX_ROWS);
        glUniform2f_(u_uvmax, (float)g_nextW / TEX_W, (float)g_nextH / TEX_ROWS);
        glUniform2f_(u_texel, 1.0f / g_nextW, 1.0f / g_nextH);
        glUniform2f_(u_sub, 0.0f, 1.0f);
        glUniform2f_(u_expand, 1.05f, 1.15f);
        glUniform1i_(u_style, 0);
        glUniform1f_(u_glow, 0.0f);
        glUniform3f_(u_colA, pal[0] * 0.85f, pal[1] * 0.85f, pal[2] * 0.85f);
        glUniform1f_(u_alpha, g_alpha * 0.55f);
        quad();
        text_uniforms();
    }
    if (!toast) particles_draw(b);
}

static void project(const float *v, float *out)  // MVP * (v, 0)
{
    for (int r = 0; r < 4; r++) out[r] = g_mvp[r] * v[0] + g_mvp[4 + r] * v[1] + g_mvp[8 + r] * v[2];
}

// Right / up on screen: flip r or u when the projection shows them mirrored (handedness unknown).
static bool orient(const float *c, float *r, float *u)
{
    float pc[4], pr[4], pu[4], cr[3] = { c[0] + r[0], c[1] + r[1], c[2] + r[2] },
        cu[3] = { c[0] + u[0], c[1] + u[1], c[2] + u[2] };
    project(c, pc); project(cr, pr); project(cu, pu);
    if (pc[3] <= 0) return false;                            // behind the camera
    if (pr[3] > 0 && pr[0] / pr[3] < pc[0] / pc[3]) { r[0] = -r[0]; r[1] = -r[1]; r[2] = -r[2]; }
    if (pu[3] > 0 && pu[1] / pu[3] < pc[1] / pc[3]) { u[0] = -u[0]; u[1] = -u[1]; u[2] = -u[2]; }
    return true;
}

// "Stays in the world": the line's spot in world blocks, worldDistance ahead of where you look
// (to the side per Placement) when the line starts. g_camW comes from the sky's uCameraPosition;
// the sky space has the world's axes (only scaled), so world offsets map straight into it.
static void anchor_place(void)
{
    float d = (float)S.worldDistance, h = S.worldHeight / 10.0f;
    float pa[3] = { g_camX * d, h, g_camZ * d }, ra[3] = { -g_camZ, 0, g_camX }, ua[3] = { 0, 1, 0 };
    float sR = 1;
    if (orient(pa, ra, ua)) sR = (ra[2] * g_camX - ra[0] * g_camZ) > 0 ? 1.0f : -1.0f;
    float yaw = atan2f(g_camZ, g_camX) + sR * (g_lineSide * S.worldSpread * 0.017453f + g_lineJit);
    g_anc[0] = g_camW[0] + cosf(yaw) * d;
    g_anc[1] = g_camW[1] + h;
    g_anc[2] = g_camW[2] + sinf(yaw) * d;
    g_ancOk = true;
}

// A world spot -> a basis in sky space (cam = camera in sky space, s = sky scale) facing the player.
static bool world_basis(const float *spot, float hh, float hw, float lift, const float *cam, float s, Basis *b)
{
    float p[3] = { spot[0] - g_camW[0], spot[1] - g_camW[1] + lift, spot[2] - g_camW[2] };
    float l = sqrtf(p[0] * p[0] + p[2] * p[2]);
    if (l < 0.5f) return false;
    float r[3] = { -p[2] / l, 0, p[0] / l }, u[3] = { 0, 1, 0 };
    if (!orient(p, r, u)) return false;
    float is = 1.0f / s;
    *b = (Basis){ { cam[0] + p[0] * is, cam[1] + p[1] * is, cam[2] + p[2] * is },
                  { r[0] * is, r[1] * is, r[2] * is }, { u[0] * is, u[1] * is, u[2] * is }, hw, hh };
    return true;
}

static void world_anchored(const float *cam, float s)
{
    if (!g_ancOk) anchor_place();
    float dx = g_anc[0] - g_camW[0], dz = g_anc[2] - g_camW[2];
    if (dx * dx + dz * dz > 48.0f * 48.0f) anchor_place();   // far away (teleport, long walk): comes along
    float lift = S.worldFloat ? 0.08f * sinf((float)(g_lastMs * 0.0013)) : 0.0f;
    GlState st;
    state_save(&st);
    GLboolean depth = glIsEnabled_(GL_DEPTH_TEST);
    if (S.worldWalls) glDisable_(GL_DEPTH_TEST);
    glUseProgram_(g_prog);
    glUniformMatrix4fv_(u_mvp, 1, 0, g_mvp);
    draw_setup(3, 0, 0.35f, S.skyBrightness / 100.0f);
    Basis b;
    if (prev_visible()) {
        double age = g_lastMs - g_prevStart;
        float a = 0.8f * (1.0f - clamp01((float)((age - S.worldOld) / PREV_FADE_MS)));
        float hw = g_prevHH * (float)g_prevW / (float)g_prevH;
        if (world_basis(g_prevAnc, g_prevHH, hw, lift, cam, s, &b)) draw_prev(&b, a);
    }
    if (g_textW && g_alpha > 0) {
        float d = (float)S.worldDistance;
        float hh = 0.35f * S.worldSize / 100.0f * g_rowsK, hw = hh * (float)g_textW / (float)g_textH;
        if (hw > d * 1.2f) { hh *= d * 1.2f / hw; hw = d * 1.2f; }
        g_curHH = hh;
        if (world_basis(g_anc, hh, hw, lift, cam, s, &b)) draw_text(&b);
    }
    if (depth) glEnable_(GL_DEPTH_TEST);
    state_restore(&st);
}

// "In front of you": a sign standing worldDistance blocks ahead (slowly following the heading),
// drawn as a real point (w = 1) so nearer terrain and mobs cover it. The sky MVP may carry the
// dome's own scale and offset: the camera is the point MVP maps to x = y = w = 0, and the scale
// is the length of the w row (perspective: w = -view z).
static void world_draw(void)
{
    const float *m = g_mvp;
    float s = sqrtf(m[3] * m[3] + m[7] * m[7] + m[11] * m[11]);
    // Solve rows 0, 1, 3 of MVP * (cam, 1) = 0 (Cramer).
    float a[3][3] = { { m[0], m[4], m[8] }, { m[1], m[5], m[9] }, { m[3], m[7], m[11] } },
        bb[3] = { -m[12], -m[13], -m[15] };
    float det = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
        a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
    if (s < 1e-6f || fabsf(det) < 1e-12f) return;
    float cam[3];
    for (int k = 0; k < 3; k++) {
        float t[3][3];
        memcpy(t, a, sizeof t);
        for (int i = 0; i < 3; i++) t[i][k] = bb[i];
        cam[k] = (t[0][0] * (t[1][1] * t[2][2] - t[1][2] * t[2][1]) - t[0][1] * (t[1][0] * t[2][2] - t[1][2] * t[2][0]) +
            t[0][2] * (t[1][0] * t[2][1] - t[1][1] * t[2][0])) / det;
    }
    if (S.worldFollow == FOLLOW_WORLD && g_haveCamW) { world_anchored(cam, s); return; }
    static bool noCam;
    if (S.worldFollow == FOLLOW_WORLD && !noCam) { noCam = true; sl_log("world anchor: no camera position from the sky, gliding instead"); }
    if (!g_textW && !exit_visible()) return;
    float d = (float)S.worldDistance, h = S.worldHeight / 10.0f;
    // Which way is screen-right in sky space: orient() flips r to point right on screen.
    float pa[3] = { g_ancX * d, h, g_ancZ * d }, ra[3] = { -g_ancZ, 0, g_ancX }, ua[3] = { 0, 1, 0 };
    if (!orient(pa, ra, ua)) {   // anchor behind the camera: use the view itself
        pa[0] = g_camX * d; pa[2] = g_camZ * d;
        ra[0] = -g_camZ; ra[1] = 0; ra[2] = g_camX; ua[0] = 0; ua[1] = 1; ua[2] = 0;
        if (!orient(pa, ra, ua)) return;
    }
    float sR = (ra[2] * g_ancX - ra[0] * g_ancZ) > 0 ? 1.0f : -1.0f;   // +yaw = right on screen?
    // A new line slides out from the middle to its side.
    float t = fminf(1.0f, (float)(g_lastMs - g_fadeStart) / 450.0f), ease = t * t * (3 - 2 * t);
    float off = (g_lineSide * S.worldSpread * 0.017453f + g_lineJit) * ease;
    float yaw = atan2f(g_ancZ, g_ancX) + sR * off;
    if (S.worldKeep) {   // never further than 40 degrees from where you look
        float cy = atan2f(g_camZ, g_camX), dy = yaw - cy;
        while (dy > 3.14159f) dy -= 6.28318f;
        while (dy < -3.14159f) dy += 6.28318f;
        if (dy > 0.70f) dy = 0.70f;
        if (dy < -0.70f) dy = -0.70f;
        yaw = cy + dy;
    }
    float dx = cosf(yaw), dz = sinf(yaw);
    if (S.worldFloat) h += 0.08f * sinf((float)(g_lastMs * 0.0013));
    float p[3] = { dx * d, h, dz * d };                      // camera-relative, blocks
    float r[3] = { -dz, 0, dx }, u[3] = { 0, 1, 0 };          // faces the player
    if (!orient(p, r, u)) return;
    float hh = 0.35f * S.worldSize / 100.0f * line_rows(), hw = hh * line_aspect();
    if (hw > d * 1.2f) { hh *= d * 1.2f / hw; hw = d * 1.2f; }

    GlState st;
    state_save(&st);
    GLboolean depth = glIsEnabled_(GL_DEPTH_TEST);
    if (S.worldWalls) glDisable_(GL_DEPTH_TEST);
    glUseProgram_(g_prog);
    glUniformMatrix4fv_(u_mvp, 1, 0, g_mvp);
    draw_setup(3, 0, 0.35f, S.skyBrightness / 100.0f);
    float is = 1.0f / s;
    Basis b = { { cam[0] + p[0] * is, cam[1] + p[1] * is, cam[2] + p[2] * is },
                { r[0] * is, r[1] * is, r[2] * is }, { u[0] * is, u[1] * is, u[2] * is }, hw, hh };
    draw_text(&b);
    if (depth) glEnable_(GL_DEPTH_TEST);
    state_restore(&st);
}

static void sky_text(void);

// Aurora Shaders' opengl32.dll is loaded from the game folder instead of System32.
static bool aurora_in(void)
{
#ifdef _WIN32
    static int known = -1;
    if (known < 0) {
        wchar_t mod[MAX_PATH], sys[MAX_PATH];
        HMODULE gl = GetModuleHandleW(L"opengl32.dll");
        UINT n = GetSystemDirectoryW(sys, MAX_PATH);
        known = gl && n && GetModuleFileNameW(gl, mod, MAX_PATH) && _wcsnicmp(mod, sys, n) != 0;
        sl_log("Aurora Shaders %s", known ? "found" : "not found");
    }
    return known > 0;
#else
    return false;   // shortcut: SkyLyrics on Linux refuses to run next to Aurora
#endif
}

// Text near you (Around you) always goes over the far clouds; the sky text follows the setting.
static bool text_over_clouds(void)
{
    return S.mode == MODE_WORLD || S.clouds == 2 || (S.clouds == 0 && aurora_in());
}

static void sky_after_draw(void)
{
    g_skyFrame = g_frame;
    // Clouds were drawn after the sky last frame: wait for them, then draw on top.
    if (g_ready && text_over_clouds() && g_frame - g_cloudFrame <= 1) { g_skyPending = true; return; }
    sky_text();
}

static void cloud_after_draw(void)
{
    if (g_skyFrame != g_frame) return;   // clouds before the sky: keep drawing at the sky
    g_cloudFrame = g_frame;
    if (g_skyPending) { g_skyPending = false; sky_text(); }
}

static void sky_text(void)
{
    static bool logged;
    if (!logged && g_ready) {
        logged = true;
        GLint fn = 0, fb = 0;
        glGetIntegerv_(GL_DEPTH_FUNC, &fn);
        glGetIntegerv_(GL_DRAW_FRAMEBUFFER_BINDING, &fb);
        sl_log("first sky draw: depth test %d, func 0x%x, framebuffer %d, mvp %s",
            glIsEnabled_(GL_DEPTH_TEST), fn, fb, g_haveMvp ? "captured" : "missing");
    }
    if (!g_ready || !g_haveMvp || (S.mode != MODE_SKY && S.mode != MODE_WORLD) ||
        ((g_alpha <= 0 || !g_textW) && !prev_visible() && !exit_visible()) || g_toastUntil > g_lastMs) return;
    if (S.mode == MODE_WORLD) { world_draw(); return; }

    float elev = (float)S.skyElevation * 3.14159265f / 180.0f;
    float c[3] = { g_fwdX * cosf(elev), sinf(elev), g_fwdZ * cosf(elev) };
    float r[3] = { -c[2], 0, c[0] };                       // c x up
    float rl = sqrtf(r[0] * r[0] + r[2] * r[2]);
    if (rl < 1e-4f) return;
    r[0] /= rl; r[2] /= rl;
    float u[3] = { r[1] * c[2] - r[2] * c[1], r[2] * c[0] - r[0] * c[2], r[0] * c[1] - r[1] * c[0] };
    if (!orient(c, r, u)) return;

    float hh = 0.055f * S.skySize / 100.0f * line_rows(), hw = hh * line_aspect();
    if (hw > 0.9f) { hh *= 0.9f / hw; hw = 0.9f; }
    GLint depthFunc = 0;
    glGetIntegerv_(GL_DEPTH_FUNC, &depthFunc);
    bool reversed = depthFunc == GL_GREATER || depthFunc == GL_GEQUAL;

    GlState st;
    state_save(&st);
    glUseProgram_(g_prog);
    glUniformMatrix4fv_(u_mvp, 1, 0, g_mvp);
    glUniform1f_(u_z, reversed ? 0.00001f : 0.99999f);      // just in front of the far plane
    draw_setup(1, 0, 0.35f, S.skyBrightness / 100.0f);
    Basis b = { { c[0], c[1], c[2] }, { r[0], r[1], r[2] }, { u[0], u[1], u[2] }, hw, hh };
    draw_text(&b);
    state_restore(&st);
}

// A panel texture (menu / widget) in rect (NDC x0, y0, x1, y1); bars = equaliser rect in panel
// space (0 = none), level = how much the bars move.
typedef struct { GLuint tex; float rect[4]; float alpha; float bars[4]; float level; float uv[2]; float prog[4]; float progVal; float barC[3]; float spin[4]; float spinA; } Overlay;   // uv = used part of tex

// At framebuffer 0: the text on a screen basis (b), or a panel (ov).
// clip = optional scissor box in pixels (x, y from the bottom, w, h), for the menu preview.
static void draw_screen(int sw, int sh, const Basis *b, const Overlay *ov, const int *clip)
{
    GlState st;
    state_save(&st);
    GLint fb = 0, vp[4], box[4];
    glGetIntegerv_(GL_DRAW_FRAMEBUFFER_BINDING, &fb);
    glGetIntegerv_(GL_SCISSOR_BOX, box);
    glGetIntegerv_(GL_VIEWPORT, vp);
    GLboolean depth = glIsEnabled_(GL_DEPTH_TEST), stencil = glIsEnabled_(GL_STENCIL_TEST),
        scissor = glIsEnabled_(GL_SCISSOR_TEST);
    glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, 0);
    glViewport_(0, 0, sw, sh);
    glDisable_(GL_DEPTH_TEST);
    glDisable_(GL_STENCIL_TEST);
    if (clip) { glEnable_(GL_SCISSOR_TEST); glScissor_(clip[0], clip[1], clip[2], clip[3]); }
    else glDisable_(GL_SCISSOR_TEST);
    glUseProgram_(g_prog);
    draw_setup(ov ? 0 : 2, ov ? ov->tex : 0, 0.85f, 1.0f);
    if (ov) {
        glUniform4f_(u_rect, ov->rect[0], ov->rect[1], ov->rect[2], ov->rect[3]);
        glUniform1f_(u_alpha, ov->alpha);
        glUniform4f_(u_bars, ov->bars[0], ov->bars[1], ov->bars[2], ov->bars[3]);
        glUniform1f_(u_progress, ov->level);
        glUniform2f_(u_uvmax, ov->uv[0], ov->uv[1]);
        glUniform4f_(u_prect, ov->prog[0], ov->prog[1], ov->prog[2], ov->prog[3]);
        glUniform1f_(u_pval, ov->progVal);
        glUniform3f_(u_colA, ov->barC[0], ov->barC[1], ov->barC[2]);
        glUniform4f_(u_spin, ov->spin[0], ov->spin[1], ov->spin[2], ov->spin[3]);
        glUniform1f_(u_spina, ov->spinA);
        quad();
    } else draw_text(b);
    glScissor_(box[0], box[1], box[2], box[3]);
    if (scissor) glEnable_(GL_SCISSOR_TEST); else glDisable_(GL_SCISSOR_TEST);
    if (stencil) glEnable_(GL_STENCIL_TEST);
    if (depth) glEnable_(GL_DEPTH_TEST);
    glViewport_(vp[0], vp[1], vp[2], vp[3]);
    glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, (GLuint)fb);
    state_restore(&st);
}

// ---------------------------------------------------------------- per frame, at SwapWindow
static bool g_down[256];
static double g_repeatAt[256];

static bool game_in_front(void)
{
#ifdef _WIN32
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
#else
    return in_focused();
#endif
}

// Edge-triggered key; with repeat, held keys fire again after 400 ms, then every 70 ms.
static bool key_hit(int vk, bool front, bool repeat, double now, int *held)
{
    if (vk <= 0 || vk > 255) return false;
    bool down = front && (GetAsyncKeyState(vk) & 0x8000);
    bool hit = false;
    if (down && !g_down[vk]) { hit = true; g_repeatAt[vk] = now + 400; if (held) *held = 1; }
    else if (down && repeat && now >= g_repeatAt[vk]) { hit = true; g_repeatAt[vk] = now + 70; if (held) *held = 4; }
    g_down[vk] = down;
    return hit;
}

static void toast(const wchar_t *text, double now)
{
    upload_text(text);
    g_toastUntil = now + 1500;
    g_fadeStart = now - 1000;
    g_shownIdx = -2;   // re-upload the lyric line when the toast ends
}

static void keys(double now)
{
    bool front = game_in_front();
    if (key_hit(S.menuKey, front, false, now, NULL)) {
        if (g_menuOpen) menu_close();
        else { g_menuOpen = true; g_menuDirty = true; g_shownIdx = -2; news_opened(); }
    }
    in_capture(g_menuOpen);
    InEvent ev[64];
    int n = in_drain(ev, 64);   // events left over after closing are dropped
    for (int i = 0; i < n && g_menuOpen; i++) {
        if (ev[i].type == IN_KEY && ev[i].key == 25 && (ev[i].ch & 0x00C0) && g_textFocus == &g_codeRow) code_field_paste();   // Ctrl+V
        else if (ev[i].type == IN_KEY) menu_key(ev[i].key, 1, now);
        else if (ev[i].type == IN_CHAR) menu_char(ev[i].ch);
        else menu_mouse(&ev[i], now);
    }
    if (g_menuOpen && !in_captured()) {   // SDL input not taken (yet): arrow keys still work
        int held = 1;
        bool esc = key_hit(VK_ESCAPE, front, false, now, NULL), up = key_hit(VK_UP, front, true, now, NULL),
            down = key_hit(VK_DOWN, front, true, now, NULL), left = key_hit(VK_LEFT, front, true, now, &held),
            right = key_hit(VK_RIGHT, front, true, now, &held);
        if (esc) menu_key(41, 1, now);
        else if (up) menu_key(82, 1, now);
        else if (down) menu_key(81, 1, now);
        else if (left) menu_key(80, held, now);
        else if (right) menu_key(79, held, now);
    }
    if (key_hit(S.toggleKey, front, false, now, NULL)) {
        S.mode = (S.mode + 1) % MODE_COUNT;
        settings_save();
        wchar_t m[64];
        _snwprintf(m, 64, L"SkyLyrics: %ls", TR(MODE_EN, MODE_PL)[S.mode]);
        m[63] = 0;
        toast(m, now);
    }
    int d = key_hit(S.earlierKey, front, true, now, NULL) ? 1 : key_hit(S.laterKey, front, true, now, NULL) ? -1 : 0;
    if (d) {
        S.offsetMs = clampi(S.offsetMs + d * 250, -5000, 5000);
        settings_save();
        wchar_t m[64];
        _snwprintf(m, 64, L"SkyLyrics: %+d ms", S.offsetMs);
        m[63] = 0;
        toast(m, now);
    }
    // News from the update check (once per game start at most).
    wchar_t ver[16];
    int upd = np_update(ver, 16);
    if (upd >= 1 && upd <= 3) {
        static const wchar_t *MSG_EN[3] = {
            L"SkyLyrics %ls is out: run SkyLyrics.cmd to update",
            L"SkyLyrics %ls installed, it starts next time",
            L"SkyLyrics %ls does not fit this game version yet" };
        static const wchar_t *MSG_PL[3] = {
            L"Jest SkyLyrics %ls: uruchom SkyLyrics.cmd, by zaktualizować",
            L"Zainstalowano SkyLyrics %ls, zadziała przy następnym starcie",
            L"SkyLyrics %ls jeszcze nie pasuje do tej wersji gry" };
        wchar_t m[128];
        _snwprintf(m, 128, TR(MSG_EN, MSG_PL)[upd - 1], ver);
        m[127] = 0;
        toast(m, now);
        g_toastUntil = now + 8000;   // longer than a key toast: it is news
    }
}

static void frame(SDL_Window *win)
{
    double now = now_ms(), dt = g_lastMs ? (now - g_lastMs) / 1000.0 : 0.0;
    g_lastMs = now;

    keys(now);
    np_pulse(S.pulse > 0);
    g_pulse = S.pulse ? np_beat() * S.pulse / 100.0f : 0;
    static bool hueHeld;   // Rainbow: a strong beat moves the colours on
    if (g_pulse > 0.5f && !hueHeld) { hueHeld = true; g_hueBeat = fmodf(g_hueBeat + 0.18f, 1.0f); }
    else if (g_pulse < 0.25f) hueHeld = false;

    bool toasting = g_toastUntil > now, newLine = false;
    if (!toasting) {
        unsigned serial = 0;
        float progress = 0, since = 0, dur = 0;
        int idx = S.mode == MODE_OFF ? -1 : np_current(S.offsetMs + g_songOff, S.pauseShow, &serial, &progress, &since, &dur);
        int playing = 0;
        if (idx >= 0 && S.pauseShow) np_info_serial(&playing);
        g_paused = idx >= 0 && S.pauseShow && !playing;
        if (S.mode != MODE_OFF && (S.breaks || S.titleCard)) {
            int intro;
            float bs, br = np_break(S.offsetMs + g_songOff, &intro, &bs);
            if (br >= 0 && intro && S.titleCard && bs < 4500) { idx = -5; since = bs; dur = 4500; progress = bs / 4500; }
            else if (br >= 0 && S.breaks && (!intro || !S.titleCard || bs >= 4500)) { idx = -4; since = bs; progress = br; }
        }
        if (idx < 0 && g_menuOpen) {
            // Preview while choosing a style: a sample line with a 4 s fake timeline.
            idx = -3;
            serial = 0;
            since = (float)fmod(now - g_startMs, 4000.0);
            progress = since / 4000.0f;
            dur = 4000;
        }
        g_progress = progress;
        g_since = since;
        if (idx != g_shownIdx || serial != g_shownSerial) {
            bool anchored = S.mode == MODE_WORLD && S.worldFollow == FOLLOW_WORLD && g_haveCamW;
            if (anchored && S.worldOld > 0 && g_textW && g_ancOk && g_shownIdx >= 0 && g_curHH > 0) {
                // the line that was shown stays at its spot: its pixels go to the "previous" rows
                upload_at(g_tex, PREV_ROW, g_textW, g_textH, GL_RG, g_mask);
                g_prevW = g_textW; g_prevH = g_textH; g_prevHH = g_curHH;
                memcpy(g_prevAnc, g_anc, sizeof g_anc);
                g_prevStart = now;
                g_prevOk = true;
            } else if (S.exitFx && g_textW && (g_shownIdx >= 0 || g_shownIdx == -5) &&
                       !(S.mode == MODE_WORLD && S.worldFollow == FOLLOW_WORLD)) {
                upload_at(g_tex, PREV_ROW, g_textW, g_textH, GL_RG, g_mask);   // Exit: the old line leaves from there
                g_exW = g_textW; g_exH = g_textH; g_exRowsK = g_rowsK;
                g_exStart = now;
                memcpy(g_exPal, pal_now(), sizeof g_exPal);   // before g_lineHue steps below
                g_exitKind = S.exitFx == EXIT_COUNT - 1 ? 1 + (int)(rnd01() * (EXIT_COUNT - 2.001f)) : S.exitFx;
            }
            g_enterPick = 1 + (int)(rnd01() * (ENTER_COUNT - 2.001f));
            g_lineHue = fmodf(g_lineHue + 0.618034f, 1.0f);
            g_exScrX = g_scrX;   // where the old line was on the screen (its Exit stays there)
            if (idx >= 0) g_scrTurn++;   // golden ratio: next colour far from the last
            newLine = idx >= 0 || idx <= -3;
            wchar_t text[512];
            if (idx == -3) wcscpy(text, TR(L"SkyLyrics ♪ a sample line of lyrics", L"SkyLyrics ♪ przykładowa linijka tekstu"));
            else if (idx == -4) wcscpy(text, L"•  •  •");
            else if (idx == -5) {
                wchar_t t[MAX_PATH], a[MAX_PATH], art[MAX_PATH];
                unsigned is;
                int pl;
                np_info(t, a, art, MAX_PATH, &is, &pl);
                _snwprintf(text, 512, a[0] ? L"%ls – %ls" : L"%ls%ls", a, t);
                text[511] = 0;
            } else np_text(serial, idx, text, 512);
            if (S.caps) CharUpperBuffW(text, (DWORD)wcslen(text));
            upload_text(idx >= 0 || idx <= -3 ? text : NULL);
            wchar_t nextText[512];
            nextText[0] = 0;
            if (idx == -3) wcscpy(nextText, TR(L"and the next line below it", L"a pod spodem następna linijka"));
            else if (idx >= 0) np_text(serial, idx + 1, nextText, 512);
            if (S.caps) CharUpperBuffW(nextText, (DWORD)wcslen(nextText));
            upload_next(nextText[0] ? nextText : NULL);
            g_shownIdx = idx;
            g_shownSerial = serial;
            g_fadeStart = now;
            if (idx >= 0 || idx <= -3) {   // "around you": where the new line hangs
                g_rng = g_rng * 1664525u + 1013904223u;
                float rnd = (float)(g_rng >> 8) / 16777216.0f;   // 0..1
                static int run, step;   // lines in this place so far (Lines per side), places passed
                if (++run >= S.worldRun) { run = 0; step++; }
                static const float LCR[3] = { -1.0f, 0.0f, 1.0f };   // left, ahead, right
                g_lineSide = S.worldPlace == 0 ? 0.0f : S.worldPlace == 2 ? -1.0f : S.worldPlace == 3 ? 1.0f :
                    S.worldPlace == 1 ? (step & 1 ? -1.0f : 1.0f) : S.worldPlace == 5 ? LCR[step % 3] : (rnd < 0.5f ? -1.0f : 1.0f);
                g_lineJit = S.worldPlace == 0 ? 0.0f : (rnd - 0.5f) * (S.worldPlace == 4 ? 0.35f : 0.18f);
                if (S.worldFollow == 2) { g_ancX = g_camX; g_ancZ = g_camZ; }   // shows up where you look now
                if (anchored && idx != -3) anchor_place();
            }
            int ms[MAX_WORDS];
            int n = idx >= 0 ? np_words(serial, idx, ms, MAX_WORDS) : 0;
            g_wordTimes = n > 0 && n == g_nw;
            for (int i = 0; g_wordTimes && i < n; i++) g_w[i].at = (float)ms[i];
        }
        if (!g_wordTimes && g_nw > 0) {
            // No word timing: spread the words over 80% of the line, longer words take longer.
            // dur grows only until the next line is known, so this runs each frame (cheap).
            float total = 0, span = fminf(dur > 0 ? dur : 3000, 8000) * 0.8f, acc = 0;
            for (int i = 0; i < g_nw; i++) total += g_w[i].len + 2;
            for (int i = 0; i < g_nw; i++) { g_w[i].at = span * acc / total; acc += g_w[i].len + 2; }
        }
        if (idx == -3) g_fadeStart = now - 1000;   // preview never fades in again
    }
    g_alpha = g_textW ? (float)fmin(1.0, (now - g_fadeStart) / 250.0) : 0.0f;
    {   // When the music pauses: Keep it, dimmed (eased, so pause / play does not jump)
        static float dim = 1;
        float want = g_paused && S.pauseShow == 2 ? 0.4f : 1.0f;
        dim += (want - dim) * (float)fmin(1.0, dt * 6);
        g_alpha *= dim;
    }
    particles_update((float)fmin(dt, 0.1), now, !toasting && !g_paused && g_textW && (g_shownIdx >= 0 || g_shownIdx == -3), newLine);

    if (g_haveMvp) {   // follow the camera's heading slowly, so the text drifts into view
        float fx = g_mvp[3], fz = g_mvp[11], l = sqrtf(fx * fx + fz * fz);
        if (l > 1e-4f) {
            fx /= l; fz /= l;
            float k = (float)(1.0 - exp(-dt * 1.5));
            if (fx * g_fwdX + fz * g_fwdZ < -0.95f) k = 1.0f;   // turned around: snap
            g_fwdX += (fx - g_fwdX) * k;
            g_fwdZ += (fz - g_fwdZ) * k;
            l = sqrtf(g_fwdX * g_fwdX + g_fwdZ * g_fwdZ);
            if (l > 1e-4f) { g_fwdX /= l; g_fwdZ /= l; }
            g_camX = fx;
            g_camZ = fz;
            // Locked: always the view. Glides: eases after the view. Stays: holds still until the
            // line is well out of view (about 60 degrees), then glides back quickly.
            float dot = fx * g_ancX + fz * g_ancZ, ka;
            if (S.worldFollow == 0 || dot < -0.95f) ka = 1.0f;
            else if (S.worldFollow == 1) ka = (float)(1.0 - exp(-dt * (0.3 + S.worldFollowSpeed * 0.05)));
            else ka = dot < 0.5f ? (float)(1.0 - exp(-dt * 3.0)) : 0.0f;
            g_ancX += (fx - g_ancX) * ka;
            g_ancZ += (fz - g_ancZ) * ka;
            l = sqrtf(g_ancX * g_ancX + g_ancZ * g_ancZ);
            if (l > 1e-4f) { g_ancX /= l; g_ancZ /= l; }
        }
    }

    if (!g_ready) return;
    int sw = 0, sh = 0;
    if (!r_GetWindowSizeInPixels || !r_GetWindowSizeInPixels(win, &sw, &sh) || sw <= 0 || sh <= 0) return;

    // No sky drawn lately = not in a world (main menu, loading): lyrics only if MenuLyrics is on,
    // in their own look (the look settings are swapped in for this one draw).
    bool inWorld = g_frame - g_skyFrame < 60 && g_haveMvp;
    bool lobby = !toasting && !inWorld && S.lobby && S.mode != MODE_OFF;
    if (((g_alpha > 0 && g_textW) || exit_visible()) && (toasting || lobby || (inWorld && S.mode == MODE_SCREEN))) {
        const int *lk = LOBBY[S.lobbyLook];
        bool own = lobby && lk[0] >= 0;
        int keep[4] = { S.style, S.nextLine, S.background, S.bgOpacity };
        if (own) { S.style = lk[0]; S.nextLine = lk[1]; S.background = lk[2]; S.bgOpacity = lk[3]; }
        float size = own ? lk[5] : S.screenSize, y = own ? lk[4] : S.screenY;
        float hpx = 0.05f * sh * size / 100.0f * line_rows(), wpx = hpx * line_aspect();
        if (wpx > sw * 0.85f) { hpx *= sw * 0.85f / wpx; wpx = sw * 0.85f; }
        float cy = 1.0f - 2.0f * y / 100.0f, cx = 0;
        int side = toasting || own ? 0 : S.screenSide == 1 ? (g_scrTurn & 1 ? -1 : 1) : S.screenSide == 2 ? -1 : S.screenSide == 3 ? 1 : 0;
        if (side) {   // the line's edge 6 % from the screen edge, never past the middle
            float x = fminf(sw * 0.06f + wpx / 2, sw / 2.0f);
            cx = side * (1.0f - 2.0f * x / sw);
        }
        g_scrX = cx;
        Basis b = { { cx, cy, 0 }, { 2.0f / sw, 0, 0 }, { 0, 2.0f / sh, 0 }, wpx / 2, hpx / 2 };
        g_screenDraw = true;
        draw_screen(sw, sh, &b, NULL, NULL);
        g_screenDraw = false;
        if (own) { S.style = keep[0]; S.nextLine = keep[1]; S.background = keep[2]; S.bgOpacity = keep[3]; }
    }
    {   // colours from the album cover, when the cover changes
        static unsigned albumSerial = ~0u;
        int pl = 0;
        unsigned ser = np_info_serial(&pl);
        if (ser != albumSerial) {
            wchar_t t[MAX_PATH], a[MAX_PATH], art[MAX_PATH];
            np_info(t, a, art, MAX_PATH, &ser, &pl);
            album_update(art);
            albumSerial = ser;
            np_track(t, MAX_PATH);
            song_track(t);
        }
    }
    if (S.widget) {   // what is playing: cover, title, artist, equaliser bars
        static unsigned widSerial = ~0u;
        static int widCover = -1;
        static bool widHas;
        static float widAlpha;
        int playing = 0;
        unsigned ser = np_info_serial(&playing);
        static int widStyle = -1;
        static float widScale;
        static bool widMenu;
        static wchar_t widTitle[256];
        static double widIn = -1e9;   // when the current song's panel came in
        static float widSpin;
        float ws = fminf(4.0f, (float)sh / 1080.0f * S.widgetSize / 100.0f);
        g_scrW = (float)sw;
        g_scrH = (float)sh;
        if (ser != widSerial || widCover != S.widgetCover || widStyle != S.widgetLayout * 100 + S.widgetBg * 10 + S.widgetShape || ws != widScale || widMenu != g_menuOpen) {
            wchar_t t[256], a[256], art[256];
            np_info(t, a, art, 256, &ser, &playing);
            widHas = t[0] != 0;
            if (!widHas) widTitle[0] = 0;
            if (widHas && wcscmp(t, widTitle)) { wcscpy(widTitle, t); widIn = g_lastMs; }
            widMenu = g_menuOpen;
            if (widHas) widget_render(t, a, art, ws);
            else if (g_menuOpen) {   // nothing playing: a sample panel, so it can still be placed
                widget_render(L"SkyLyrics", TR(L"Drag me with the mouse", L"Przeciągnij mnie myszką"), L"", ws);
                widHas = true;
            }
            widScale = ws;
            widSerial = ser;
            widCover = S.widgetCover;
            widStyle = S.widgetLayout * 100 + S.widgetBg * 10 + S.widgetShape;
        }
        bool brief = S.widgetShow == 1 && !g_menuOpen && g_lastMs - widIn > WSHOW_MS;
        float target = widHas && (playing || g_menuOpen) && !brief ? 1.0f : 0.0f;
        widAlpha += (target - widAlpha) * (float)fmin(1.0, dt * 6.0);
        if (playing) widSpin = (float)fmod(widSpin + dt * 1.2, 6.2831853);   // vinyl: about 11 turns a minute
        g_wW = 0;
        if (widAlpha > 0.01f && g_widPW) {   // drawn 1:1 on whole pixels, so it stays sharp
            int lay = S.widgetLayout;
            float w = (float)g_widPW, h = (float)g_widPH, m = floorf(24.0f * sh / 1080.0f), uw = g_widUW;
            float x0 = (S.widgetCorner & 1) ? sw - w - m : m, y0 = (S.widgetCorner & 2) ? sh - h - m : m;
            if (S.widgetCorner == 4) { x0 = floorf((sw - w) * S.widgetX / 1000.0f); y0 = floorf((sh - h) * S.widgetY / 1000.0f); }
            g_wX0 = x0; g_wY0 = y0; g_wW = w; g_wH = h;
            // New song: fade, slide in from the nearer side edge, or pop up from the middle.
            float k = (float)fmin(1.0, fmax(0.0, (g_lastMs - widIn) / 500.0)), e = 1 - (1 - k) * (1 - k) * (1 - k), a = widAlpha;
            float x1 = x0 + w, y1 = y0 + h;
            if (S.widgetAnim == 1) a *= e;
            if (S.widgetAnim == 2) {
                float off = floorf((1 - fminf(e, widAlpha)) * (w + m)) * (x0 + w / 2 < sw / 2.0f ? -1 : 1);
                x0 += off; x1 += off;
            }
            if (S.widgetAnim == 3 && k < 1) {
                float q = k - 1, sc = 1 + 2.70158f * q * q * q + 1.70158f * q * q, mx = (x0 + x1) / 2, my = (y0 + y1) / 2;
                x0 = mx - w / 2 * sc; x1 = mx + w / 2 * sc; y0 = my - h / 2 * sc; y1 = my + h / 2 * sc;
                a *= fminf(1.0f, k * 3);
            }
            const float *ac = g_album + 3;
            float eq[3] = { 0.36f, 0.86f, 0.45f };
            if (S.widgetEq == 2) { eq[0] = ac[0]; eq[1] = ac[1]; eq[2] = ac[2]; }
            if (S.widgetEq == 3) eq[0] = eq[1] = eq[2] = 0.95f;
            bool bars = S.widgetEq && lay != WLAY_COVER;
            Overlay ov = { g_widTex, { x0 / sw * 2 - 1, 1 - y1 / sh * 2, x1 / sw * 2 - 1, 1 - y0 / sh * 2 }, a,
                { (uw - 56.0f) / uw, (lay == WLAY_LINE ? 41.0f : 24.0f) / WID_H, (uw - 20.0f) / uw,
                  (lay == WLAY_LINE ? 63.0f : 46.0f) / WID_H }, playing ? 1.0f : 0.1f, { w / UI_MAX_W, h / WID_TEX_H },
                { 0, 0, 0, 0 }, 0, { eq[0], eq[1], eq[2] }, { 0, 0, 0, 0 }, widSpin };
            if (!bars) ov.bars[0] = ov.bars[2] = 0;
            if (g_widCov[2] > 0) {   // vinyl: the cover circle turns
                ov.spin[0] = g_widCov[0] / uw; ov.spin[1] = g_widCov[1] / WID_H; ov.spin[2] = g_widCov[2] / uw; ov.spin[3] = g_widCov[2] / WID_H;
            }
            float prog = S.widgetProgress ? np_song_progress() : -1;
            if (prog >= 0) {   // thin line under the text (under the cover in Cover only)
                float py = lay == WLAY_LINE ? 80.0f : lay == WLAY_COVER ? 96.0f : 92.0f;
                float px0 = lay == WLAY_COVER ? 16.0f : g_widTX, px1 = lay == WLAY_LINE ? uw - 66.0f : lay == WLAY_COVER ? 88.0f : uw - 22.0f;
                float t = fmaxf(1.0f / h, 3.0f / WID_H);   // at least one pixel
                ov.prog[0] = px0 / uw; ov.prog[2] = px1 / uw;
                ov.prog[1] = py / WID_H; ov.prog[3] = py / WID_H + t;
                ov.progVal = prog;
            }
            draw_screen(sw, sh, NULL, &ov, NULL);
        }
    }
    else g_wW = 0;
    if (g_menuOpen) {
        float scale = fminf(2.0f, fmaxf(0.6f, fminf((float)sh / 1080.0f, sw * 0.96f / MENU_W)));
        static float menuScale;
        if (scale != menuScale) { menuScale = scale; g_menuDirty = true; }
        if (g_menuDirty) { menu_render(scale); g_menuDirty = false; }
        float w = (float)g_menuPW, h = (float)g_menuPH;
        if (g_menuPX < 0) { g_menuPX = floorf(40 * scale); g_menuPY = floorf((sh - h) / 2); }
        float x0 = floorf(fmaxf(0, fminf(g_menuPX, sw - w))), y0 = floorf(fmaxf(0, fminf(g_menuPY, sh - h)));
        g_mX0 = x0; g_mY0 = y0; g_mScale = w / MENU_W;
        Overlay ov = { g_menuTex, { x0 / sw * 2 - 1, 1 - (y0 + h) / sh * 2, (x0 + w) / sw * 2 - 1, 1 - y0 / sh * 2 }, 1.0f,
            { 0, 0, 0, 0 }, 0, { w / UI_MAX_W, h / UI_MAX_H } };
        draw_screen(sw, sh, NULL, &ov, NULL);
        if (g_alpha > 0 && g_textW) {   // live preview of the style inside the box
            float bx0 = x0 + (SIDE_X0 + 10) * scale, bx1 = x0 + (SIDE_X1 - 10) * scale,
                by0 = y0 + (PV_Y0 + 36) * scale, by1 = y0 + (PV_Y1 - 10) * scale;
            float hpx = fminf((by1 - by0) * (S.nextLine ? 0.24f : 0.3f) * g_rowsK, (by1 - by0) * 0.6f), wpx = hpx * g_textW / g_textH;
            if (wpx > (bx1 - bx0) * 0.8f) { hpx *= (bx1 - bx0) * 0.8f / wpx; wpx = (bx1 - bx0) * 0.8f; }
            float midY = (by0 + by1) / 2 - (S.nextLine && g_nextW ? hpx * 0.45f : 0);
            float cx = (bx0 + bx1) / 2 / sw * 2 - 1, cy = 1 - midY / sh * 2;
            Basis pb = { { cx, cy, 0 }, { 2.0f / sw, 0, 0 }, { 0, 2.0f / sh, 0 }, wpx / 2, hpx / 2 };
            int clip[4] = { (int)bx0, (int)(sh - by1), (int)(bx1 - bx0), (int)(by1 - by0) };
            draw_screen(sw, sh, &pb, NULL, clip);
        }
    }
    static unsigned lastSerial;
    if (g_menuOpen && g_shownSerial != lastSerial) g_menuDirty = true;
    lastSerial = g_shownSerial;
}

// ---------------------------------------------------------------- exports
// Never called from DllMain (loader lock): the first hooked call loads the real SDL.
static bool resolve(void)
{
    if (g_real) return r_SwapWindow && r_GetProcAddress;
    wchar_t path[MAX_PATH];
    sl_path(path, SL_REAL_FILE);
#ifdef _WIN32
    g_real = LoadLibraryW(path);
#else
    char p8[MAX_PATH * 4];
    sl_utf8(path, -1, p8, sizeof p8);
    g_real = dlopen(p8, RTLD_NOW | RTLD_LOCAL);   // already loaded as our DT_NEEDED: same handle
#endif
    if (!g_real) { sl_log("cannot load the game's SDL3 (%ls)", SL_REAL_FILE); return false; }
    HMODULE m = g_real;
    g_real = NULL;
    sl_set_real(m);
    return r_SwapWindow && r_GetProcAddress;
}

// The game's SDL3: loaded by resolve() (SDL3.dll proxy), or handed over by the version.dll shim
// when the game asks it for a hooked SDL function.
void sl_set_real(HMODULE m)
{
    if (g_real || !m) return;
    g_real = m;
    r_SwapWindow = (PFN_SwapWindow)GetProcAddress(g_real, "SDL_GL_SwapWindow");
    r_GetProcAddress = (PFN_GetProcAddress)GetProcAddress(g_real, "SDL_GL_GetProcAddress");
    r_GetWindowSizeInPixels = (PFN_GetWindowSizeInPixels)GetProcAddress(g_real, "SDL_GetWindowSizeInPixels");
    sl_log("SkyLyrics " SL_VERSION ": game SDL3 found");
}

const char *sl_version(void) { return SL_VERSION; }

HMODULE sl_real_module(void)
{
    resolve();
    return g_real;
}

bool SDL_GL_SwapWindow(SDL_Window *window)
{
    if (!resolve()) return false;
    if (!g_glTried) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        g_qpcToMs = 1000.0 / (double)f.QuadPart;
        g_startMs = now_ms();
#ifdef _WIN32
        g_pl = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_POLISH;
#else
        const char *lang = getenv("LC_ALL");
        if (!lang || !lang[0]) lang = getenv("LC_MESSAGES");
        if (!lang || !lang[0]) lang = getenv("LANG");
        g_pl = lang && !strncmp(lang, "pl", 2);
#endif
        g_sysPl = g_pl;
#ifdef _WIN32
        sl_shim_start();   // version.dll status; the old SDL3.dll proxy moves itself to version.dll
#endif
        settings_load();
        lang_apply();
        gl_init();
        np_start(S.updates, SL_VERSION);
    }
    frame(window);
    g_skyPending = false;   // no cloud draw came this frame
    g_frame++;
    return r_SwapWindow(window);
}

SDL_FunctionPointer SDL_GL_GetProcAddress(const char *proc)
{
    if (!resolve()) return NULL;
    SDL_FunctionPointer fn = r_GetProcAddress(proc);
    if (!fn || !proc) return fn;
#define WRAP(name) if (!strcmp(proc, #name)) { name##_ = (PFN_##name)fn; return (SDL_FunctionPointer)hk_##name; }
    WRAP(glShaderSource)
    WRAP(glAttachShader)
    WRAP(glGetUniformLocation)
    WRAP(glProgramUniformMatrix4fv)
    WRAP(glUniformMatrix4fv)
    WRAP(glUseProgram)
    WRAP(glDrawElements)
    WRAP(glDrawArrays)
    WRAP(glProgramUniform3fv)
    WRAP(glProgramUniform3f)
    WRAP(glUniform3fv)
    WRAP(glUniform3f)
    return fn;
}

#ifdef _WIN32
BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) { g_self = inst; DisableThreadLibraryCalls(inst); sl_shim_attach(); }
    return TRUE;
}
#endif
