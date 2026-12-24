// SkyLyrics: SDL3 proxy that shows the lyrics of the song playing on the PC in the sky,
// around the player or as a line on screen, with styles, colour palettes and an in-game menu (Insert).
//
// Hytale takes all OpenGL through SDL3. On Windows this DLL sits in the Client folder as version.dll
// and hands the game our SDL_GL_SwapWindow, SDL_GL_GetProcAddress and input functions (vershim.c);
// as SDL3.dll (installs up to 0.1.5) and on Linux it stands in for SDL itself, every other export
// goes on to the real one (SDL3.def, tools/gen_exports.py). Aurora Shaders' opengl32.dll sits below
// SDL, so both work together; every GL pointer we use comes from SDL, i.e. through Aurora when it
// is installed.
//
// Sky: the game's sky program is found by its fragment shader source (uStarsTexture);
// its uMVPMatrix is captured from glProgramUniformMatrix4fv or glUniformMatrix4fv, and right after each sky
// draw we draw one textured quad as a direction (w = 0), so it sits on the sky dome and
// is covered by terrain exactly like the sky. Screen line and menu: drawn at SwapWindow.
#include "skylyrics.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

#define SL_VERSION "0.3.0"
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
    L"Unoszące się słowa", L"Słowo po słowie", L"Spadające słowa", L"Rozsypane", L"Skaczące słowa",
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
    L"Lavender", L"Rose", L"Ice", L"Lime", L"Album cover", L"Rainbow words", L"Synthwave", L"Forest", L"Own colour" };
static const wchar_t *PALETTE_PL[PAL_TOTAL] = {
    L"Biały", L"Zachód słońca", L"Ocean", L"Zorza", L"Ogień", L"Cukierek", L"Złoty", L"Miętowy",
    L"Lawenda", L"Róża", L"Lód", L"Limonka", L"Z okładki", L"Tęcza słów", L"Synthwave", L"Las", L"Własny kolor" };
static float g_album[6] = { 1, 1, 1, 0.70f, 0.82f, 1 };   // filled from the cover (album_update)

// Lyric fonts (Windows 10 / 11 ones, plus Hytale's Lexend / Noto Sans) and weights.
#define FONT_COUNT 20
#define FONT_PIXEL 13   // "Pixel": Lexend drawn PIXK times smaller without smoothing, then blown up into blocks
#define PIXK 6
static const wchar_t *FONTS[FONT_COUNT] = { L"Segoe UI", L"Bahnschrift", L"Georgia", L"Trebuchet MS", L"Arial",
    L"Impact", L"Segoe Print", L"Segoe Script", L"Comic Sans MS", L"Consolas", L"Gabriola",
    L"Lexend", L"Noto Sans", L"Pixel",   // Lexend / Noto Sans: Hytale's own, see fonts_load
    L"Ink Free", L"Lucida Handwriting", L"Palatino Linotype", L"Candara", L"Franklin Gothic Medium", L"Segoe UI Black" };
#define WEIGHT_COUNT 3   // no "extra bold": none of the fonts has one, it looked the same as bold
static const int WEIGHTS[WEIGHT_COUNT] = { FW_NORMAL, FW_SEMIBOLD, FW_BOLD };
static const wchar_t *WEIGHT_EN[WEIGHT_COUNT] = { L"Normal", L"Semibold", L"Bold" };
static const wchar_t *WEIGHT_PL[WEIGHT_COUNT] = { L"Normalna", L"Półgruba", L"Pogrubiona" };

// Now-playing widget looks.
// Panel = layout x background x cover shape, each its own setting (old WidgetStyle is migrated).
enum { WLAY_TWO, WLAY_LINE, WLAY_COVER, WLAY_COUNT };
static const wchar_t *WLAY_EN[WLAY_COUNT] = { L"Title and artist", L"One line", L"Cover only" };
static const wchar_t *WLAY_PL[WLAY_COUNT] = { L"Tytuł i wykonawca", L"Jedna linijka", L"Sama okładka" };
enum { WBG_NONE, WBG_GLASS, WBG_CARD, WBG_COUNT };
static const wchar_t *WBG_EN[WBG_COUNT] = { L"None", L"Glass", L"Card" };
static const wchar_t *WBG_PL[WBG_COUNT] = { L"Brak", L"Szkło", L"Karta" };
enum { WSHAPE_SQUARE, WSHAPE_ROUND, WSHAPE_VINYL, WSHAPE_COUNT };
static const wchar_t *WSHAPE_EN[WSHAPE_COUNT] = { L"Square", L"Circle", L"Vinyl" };
static const wchar_t *WSHAPE_PL[WSHAPE_COUNT] = { L"Kwadrat", L"Koło", L"Winyl" };
#define WEQ_COUNT 4   // equaliser bars
static const wchar_t *WEQ_EN[WEQ_COUNT] = { L"Off", L"Green", L"Cover colour", L"White" };
static const wchar_t *WEQ_PL[WEQ_COUNT] = { L"Brak", L"Zielone", L"Kolor okładki", L"Białe" };
#define WANIM_COUNT 4   // how the panel comes in when a song starts
static const wchar_t *WANIM_EN[WANIM_COUNT] = { L"None", L"Fade in", L"Slide in", L"Pop" };
static const wchar_t *WANIM_PL[WANIM_COUNT] = { L"Brak", L"Pojawia się", L"Wjeżdża", L"Wyskakuje" };
#define WSHOW_COUNT 2
#define WSHOW_MS 8000.0
static const wchar_t *WSHOW_EN[WSHOW_COUNT] = { L"Always", L"First 8 s of a song" };
static const wchar_t *WSHOW_PL[WSHOW_COUNT] = { L"Zawsze", L"Po starcie utworu" };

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
static const wchar_t *UPDATE_PL[UPDATE_COUNT] = { L"Wył.", L"Tylko powiadom", L"Instaluj automatycznie" };
static const wchar_t *LOBBY_PL[LOBBY_COUNT] = { L"Napisy na dole", L"Karaoke", L"Duży, na środku", L"Neon", L"Jak w grze" };

// "Around you" placement and how the line follows the view.
#define PLACE_COUNT 6
static const wchar_t *PLACE_EN[PLACE_COUNT] = { L"Ahead", L"Left and right", L"Left", L"Right", L"Random side", L"Left, ahead, right" };
static const wchar_t *PLACE_PL[PLACE_COUNT] = { L"Na wprost", L"Lewo i prawo", L"Po lewej", L"Po prawej", L"Losowo", L"Lewo, środek, prawo" };
#define FOLLOW_COUNT 4
#define FOLLOW_WORLD 3   // each line stays where it appeared; you can walk past it
static const wchar_t *FOLLOW_EN[FOLLOW_COUNT] = { L"Locked in view", L"Glides after you", L"Until you look away",
    L"Stays in the world" };
static const wchar_t *FOLLOW_PL[FOLLOW_COUNT] = { L"Przyklejony do widoku", L"Płynie za tobą", L"Aż się odwrócisz",
    L"Zostaje w świecie" };

// Long lines: one row, or broken into rows under each other (narrow / wide rows).
#define WRAP_COUNT 3
static const wchar_t *WRAP_EN[WRAP_COUNT] = { L"One line", L"Rows, narrow", L"Rows, wide" };
static const wchar_t *WRAP_PL[WRAP_COUNT] = { L"Jedna linijka", L"Wiersze, wąskie", L"Wiersze, szerokie" };
// Particles rising around the text.
#define PARTS_COUNT 9
static const wchar_t *PARTS_EN[PARTS_COUNT] = { L"Off", L"Notes", L"Stars", L"Notes and stars", L"Hearts",
    L"Sparkles", L"Confetti", L"Snow", L"Everything" };
static const wchar_t *PARTS_PL[PARTS_COUNT] = { L"Brak", L"Nutki", L"Gwiazdki", L"Nutki i gwiazdki", L"Serduszka",
    L"Iskierki", L"Konfetti", L"Śnieg", L"Wszystko" };
// Line animation: how a line comes in, goes out and moves while it shows. 0 = as before.
#define ENTER_COUNT 9
#define ENTER_LETTERS 7
static const wchar_t *ENTER_EN[ENTER_COUNT] = { L"Style's own", L"Fade up", L"Pop", L"Zoom in", L"Drop", L"Swirl",
    L"Slide in", L"Letter by letter", L"Random" };
static const wchar_t *ENTER_PL[ENTER_COUNT] = { L"Jak w stylu", L"Wyłonienie z dołu", L"Wyskok", L"Przybliżenie", L"Spadanie",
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
static const wchar_t *SIDE_EN[SIDE_COUNT] = { L"Centre", L"Left and right", L"Left", L"Right" };
static const wchar_t *SIDE_PL[SIDE_COUNT] = { L"Na środku", L"Lewo i prawo", L"Po lewej", L"Po prawej" };
// Sky text and the game's cloud pass: Auto = in front when Aurora Shaders' volumetric clouds are in.
#define CLOUDS_COUNT 3
static const wchar_t *CLOUDS_EN[CLOUDS_COUNT] = { L"Auto", L"Behind the clouds", L"In front of the clouds" };
static const wchar_t *CLOUDS_PL[CLOUDS_COUNT] = { L"Automatycznie", L"Za chmurami", L"Przed chmurami" };
// Moment effects: one-off bursts when a word is sung or a new line starts.
#define MOMENT_COUNT 6
static const wchar_t *MOMENT_EN[MOMENT_COUNT] = { L"Off", L"Word sparks", L"Note burst", L"Shooting star", L"Firework", L"All of them" };
static const wchar_t *MOMENT_PL[MOMENT_COUNT] = { L"Brak", L"Iskry ze słów", L"Wybuch nutek", L"Spadająca gwiazda", L"Fajerwerk", L"Wszystkie" };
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
    { 15, 0, 0, 1, 60, 120, 0, 2, 1 },    // Music video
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

#include "config/settings.inc"

// ---------------------------------------------------------------- GL
typedef unsigned int GLenum, GLuint, GLbitfield;
typedef int GLint, GLsizei;
typedef unsigned char GLboolean;
typedef float GLfloat;
typedef char GLchar;
typedef ptrdiff_t GLintptr, GLsizeiptr;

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
#define GL_UNIFORM_BUFFER 0x8A11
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
    X(void, glBufferData, (GLenum, GLsizeiptr, const void *, GLenum)) \
    X(void, glBufferSubData, (GLenum, GLintptr, GLsizeiptr, const void *)) \
    X(void *, glMapBufferRange, (GLenum, GLintptr, GLsizeiptr, GLbitfield)) \
    X(GLboolean, glUnmapBuffer, (GLenum)) \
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
        g_haveMvp = false;
        sl_log("sky program found: %u", prog);
    }
    glAttachShader_(prog, sh);
}

static GLint APIENTRY hk_glGetUniformLocation(GLuint prog, const GLchar *name)
{
    GLint loc = glGetUniformLocation_(prog, name);
    if (prog && prog == g_skyProg && name && !strcmp(name, "uMVPMatrix")) g_skyMvpLoc = loc;
    return loc;
}

// The eye in world blocks, for "Stays in the world" only. The game writes its scene block
// (uboSceneDataBlock, std140) every frame; in floats: the w row of ViewProjection = where that
// camera looks at 67, 71, 75, CameraPosition at 132, the viewport size at 140, the near plane at 144.
// Other cameras (item previews) use the same block, so cam_find takes the one that looks the way the
// sky was drawn. (The sky program has uCameraPosition too, but only while the game's mood fog is on.)
#define SCENE_BYTES 608
typedef struct { float fwd[3], pos[3]; unsigned frame; } SceneCam;
static SceneCam g_cams[4];
static unsigned g_camNext, g_camFrame = 0xFFFFFF00u;   // g_camFrame: last frame g_camW was found
static const float *g_sceneMap;   // the scene block while the game has it mapped for writing
static float g_camW[3];

static bool follow_world(void) { return S.mode == MODE_WORLD && S.worldFollow == FOLLOW_WORLD; }
static bool anchor_on(void) { return follow_world() && g_frame - g_camFrame < 60; }

static void scene_seen(const float *f)
{
    float x = f[67], y = f[71], z = f[75], l = sqrtf(x * x + y * y + z * z);
    if (!(l > 1e-6f && f[140] >= 16 && f[140] < 32768 && f[141] >= 16 && f[141] < 32768 && f[144] > 0)) return;
    SceneCam *c = &g_cams[g_camNext++ % 4];
    c->fwd[0] = x / l; c->fwd[1] = y / l; c->fwd[2] = z / l;
    memcpy(c->pos, f + 132, sizeof c->pos);
    c->frame = g_frame;
}

static void cam_find(void)   // at the sky draw: this frame's camera, else the last frame's
{
    float x = g_mvp[3], y = g_mvp[7], z = g_mvp[11], l = sqrtf(x * x + y * y + z * z);
    for (unsigned age = 0; age < 2; age++) {
        const SceneCam *hit = NULL;
        float best = 0.99f * l;
        for (int i = 0; i < 4; i++) {
            const SceneCam *c = &g_cams[i];
            float dot = c->fwd[0] * x + c->fwd[1] * y + c->fwd[2] * z;
            if (g_frame - c->frame == age && dot > best) { best = dot; hit = c; }
        }
        if (!hit) continue;
        memcpy(g_camW, hit->pos, sizeof g_camW);
        g_camFrame = g_frame;
        return;
    }
}

static void APIENTRY hk_glBufferData(GLenum target, GLsizeiptr size, const void *data, GLenum usage)
{
    if (target == GL_UNIFORM_BUFFER) {
        g_sceneMap = NULL;
        if (data && size >= SCENE_BYTES && follow_world()) scene_seen(data);
    }
    glBufferData_(target, size, data, usage);
}

static void APIENTRY hk_glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void *data)
{
    if (target == GL_UNIFORM_BUFFER && data && !offset && size >= SCENE_BYTES && follow_world()) scene_seen(data);
    glBufferSubData_(target, offset, size, data);
}

static void *APIENTRY hk_glMapBufferRange(GLenum target, GLintptr offset, GLsizeiptr size, GLbitfield access)
{
    void *p = glMapBufferRange_(target, offset, size, access);
    if (target == GL_UNIFORM_BUFFER) g_sceneMap = !offset && size >= SCENE_BYTES && follow_world() ? p : NULL;
    return p;
}

static GLboolean APIENTRY hk_glUnmapBuffer(GLenum target)
{
    if (target == GL_UNIFORM_BUFFER && g_sceneMap) {
        scene_seen(g_sceneMap);   // filled by now, and still mapped
        g_sceneMap = NULL;
    }
    return glUnmapBuffer_(target);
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
    "uniform vec3 uRows;\n"   // rows of the text, and uv.y -> row: y * .y - .z
    "in vec2 vUV; layout(location = 0) out vec4 oColor;\n"
    // Half a texel inside: the texels around the line can hold pixels of an earlier, longer one.
    "vec2 T(vec2 uv) { return uUVOff + clamp(uv, 0.5 * uTexel, 1.0 - 0.5 * uTexel) * uUVMax; }\n"
    "float S(vec2 uv) {\n"
    "  if (uv.x < uSub.x || uv.y < 0.0 || uv.x > uSub.y || uv.y > 1.0) return 0.0;\n"
    "  return texture(uTex, T(uv)).r;\n"
    "}\n"
    "float B(vec2 uv) {\n"   // soft blurred copy of the text (green channel, made on the CPU)
    "  if (uv.x < uSub.x || uv.y < 0.0 || uv.x > uSub.y || uv.y > 1.0) return 0.0;\n"
    "  return texture(uTex, T(uv)).g;\n"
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
    "      m = vec4(mix(m.rgb, uBars.z > uBars.x ? vec3(1.0) : uColA, a), max(m.a, a));\n"
    "    }\n"
    "    oColor = vec4(m.rgb * m.a, m.a) * uAlpha; return;\n"
    "  }\n"
    "  if (uMenu == 2) {\n"   // rounded dark box behind the text; uAspect = box width / height, uGlow = corner radius / height
    "    vec2 p = (vUV - 0.5) * vec2(uAspect, 1.0), q = abs(p) - (vec2(uAspect, 1.0) * 0.5 - uGlow);\n"
    "    float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - uGlow;\n"
    "    float al = (1.0 - smoothstep(-0.1 * uGlow, 0.1 * uGlow, d)) * uAlpha;\n"
    "    oColor = vec4(vec3(0.02, 0.02, 0.035) * al, al); return;\n"
    "  }\n"
    "  vec2 uv = vUV; float t = uTime; float appear = 1.0;\n"
    "  if (uStyle == 3) uv.y += sin(uv.x * uAspect * 1.3 - t * 3.0) * 0.09;\n"            // wave
    "  if (uStyle == 9) uv.y -= (uv.x - 0.5) * (uv.x - 0.5) * 0.9 - 0.11;\n"              // arc
    "  if (uStyle == 10) uv = (uv - 0.5) / (1.0 + 0.06 * sin(t * 6.2832)) + 0.5;\n"     // pulse
    "  if (uStyle == 11) { float k = clamp(uSince / 450.0, 0.0, 1.0);\n"                 // rise
    "    uv.y -= (1.0 - k) * (1.0 - k) * 0.45; appear = k; }\n"
    "  if (uWave > 0.0) uv.y += sin(uv.x * uAspect * 1.3 - t * 3.0) * uWave;\n"          // Motion: wave
    "  float x = uv.x, rx = (clamp(floor(uv.y * uRows.y - uRows.z), 0.0, uRows.x - 1.0) + x) / uRows.x;\n"   // rx: 0..1 through the text, row after row
    "  if (uStyle == 4) { float r = clamp(uSince / 900.0, 0.0, 1.0) * 1.08;\n"            // typewriter
    "    appear = 1.0 - smoothstep(r - 0.06 / uRows.x, r, rx); }\n"
    "  if (uFx == 1) { float k = clamp((uFxK * 1.4 - rx) / 0.4, 0.0, 1.0);\n"           // in letter by letter
    "    uv.y -= (1.0 - k) * (1.0 - k) * 0.35 / uRows.x; appear *= k; }\n"
    "  if (uFx == 2) appear *= 1.0 - smoothstep(0.97 - uFxK, 1.0 - uFxK, rx);\n"         // out: backspace
    "  if (uFx == 3) { vec2 q = floor(uv / (uTexel * 4.0));\n"                           // out: dissolve
    "    appear *= step(uFxK, fract(sin(dot(q, vec2(12.9898, 78.233))) * 43758.5453)); }\n"
    "  float a = S(uv);\n"
    "  float o = 0.0;\n"
    "  if (uStyle == 7 || (uOutline > 0.0 && uStyle != 12)) for (int i = 0; i < 8; i++) { float an = float(i) * 0.7853982;\n"
    "    o = max(o, S(uv + vec2(cos(an), sin(an)) * uTexel * uOutW)); }\n"
    "  vec3 base = uColA;\n"
    "  if (uGrad > 0) base = mix(uColA, uColB, clamp(uGrad == 1 ? x : uv.y, 0.0, 1.0));\n"   // Colour fill
    "  if (uStyle == 2) base = rx < uProgress ? uColB : uColA * 0.6;\n"                   // karaoke
    "  if (uStyle == 5) base = hue(x * 0.8 - t * 0.15);\n"                               // rainbow
    "  if (uStyle == 6) base = mix(uColA, uColB, x);\n"                                  // gradient
    "  if (uStyle == 8) base = uColA + vec3(0.9) * (1.0 - smoothstep(0.0, 0.12, abs(x - (fract(t * 0.35) * 1.6 - 0.3))));\n"
    "  if (uStyle == 13) base = mix(vec3(0.2, 1.0, 0.6), vec3(0.65, 0.35, 1.0), 0.5 + 0.5 * sin(x * 6.0 - t * 1.5 + uv.y * 2.0));\n"
    // Rainbow colours, whole lines only (a single word has another uSub). uWordX = borders between
    // words as rx; uWordN < 0: no borders, flow by x.
    "  if (uRainbow == 1 && uSub == vec2(0.0, 1.0)) {\n"
    "    float k = 0.0;\n"
    "    for (int i = 0; i < 32; i++) { if (i >= uWordN) break; if (rx > uWordX[i]) k += 1.0; }\n"
    "    vec3 h = 0.15 + 0.85 * hue(uWordN >= 0 ? k * 0.137 + uHueOff : x * 0.8 + uHueOff);\n"
    "    base = uStyle == 2 && rx >= uProgress ? h * 0.6 : h;\n"
    "  }\n"
    "  float al; vec3 col;\n"
    "  if (uStyle == 7) {\n"                                                              // neon tube
    "    float g = B(uv) * (0.95 + 0.05 * sin(t * 23.0) * sin(t * 7.0)) * 0.6, rim = o * 0.8;\n"
    "    vec3 core = mix(base, vec3(1.0), smoothstep(0.6, 1.0, a));\n"
    "    float h = max(rim, g);\n"
    "    al = max(a, h);\n"
    "    col = (core * a + base * h * (1.0 - a)) / max(al, 1e-4);\n"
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
#define MENU_W 1180.0f      // the menu window in menu units (x scale = pixels); its cells are in ui/pages.inc
#define MENU_H 780.0f
#define STAGE_H 240.0f      // its top part: the line is sung there
#define LINE_Y0 54.0f       // between the header and the song
#define LINE_Y1 180.0f
#define HELP_URL L"https://discord.com/invite/6cmUR94bhA"
#define SITE_URL L"https://josza.eu/"
#define WID_W 460
#define WID_H 104
#define UI_MAX_W 2360       // panel textures hold the menu up to scale 2, the widget up to 4
#define UI_MAX_H 1560
#define WID_TEX_H 448
static bool g_glTried, g_ready;
static GLuint g_prog, g_vao, g_tex, g_menuTex, g_widTex;
static GLint u_rainbow, u_wordn, u_wordx, u_hueoff, u_fx, u_fxk, u_wave, u_glowc, u_outc, u_outw, u_grad, u_rows;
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
static float g_exRowsK = 1, g_exRowFit[3] = { 1, 1, 0 }, g_exPal[6];   // the old line keeps its rows and colours
static float g_glowBase, g_lineHue = 0.55f;   // g_lineHue: Colour fill, new colour every line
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
static float g_beat, g_pulse;         // 0..1: the beat now (0 = off / no sound), and the beat x Pulse with the music
static int g_songOff;                 // "This song only" timing of the track playing now
static wchar_t g_songKey[12];         // its key in song-timing.ini, "" = nothing playing
static bool g_songDirty;
static bool g_menuOpen, g_menuDirty;
static double g_saveAt;               // settings are saved a second after the last change, 0 = nothing to save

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
    LOC(u_fx, "uFx") LOC(u_fxk, "uFxK") LOC(u_wave, "uWave") LOC(u_glowc, "uGlowC") LOC(u_outc, "uOutC") LOC(u_outw, "uOutW") LOC(u_grad, "uGrad") LOC(u_rows, "uRows")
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
#ifdef _WIN32   // semi-bold Segoe UI is a family of its own; asked for by weight, GDI smears the regular one
    if (weight == FW_SEMIBOLD && !wcscmp(face, L"Segoe UI")) face = L"Segoe UI Semibold";
#endif
    return CreateFontW(-px, 0, 0, 0, weight, italic, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS,
        CLIP_DEFAULT_PRECIS, quality, DEFAULT_PITCH, face);
}

static HFONT font(int px, int weight, const wchar_t *face) { return font_q(px, weight, face, ANTIALIASED_QUALITY, 0); }
// Menu / widget text: ClearType natural widths. Plain antialiasing snaps Segoe UI advances to
// whole pixels, which opens gaps ("W m enu") at some scales; ui_text averages the channels to grey.
static HFONT ui_font(int px, int weight, const wchar_t *face) { return font_q(px, weight, face, CLEARTYPE_NATURAL_QUALITY, 0); }

static Canvas g_textCanvas;
static HFONT g_lyricFont;
static _Alignas(2) unsigned char g_mask[TEX_W * TEX_H * 2], g_nmask[TEX_W * NEXT_H * 2];
static int g_linePx = 78, g_lineW = TEX_W;   // letter size and widest line of draw_line; the menu's samples are smaller
static int g_pixK = 1, g_org = PAD;   // pixel look: drawn g_pixK times smaller; g_org = left edge of the text in those pixels
static int g_rowN, g_rowS[4], g_rowE[4];   // the shown line's rows: first letter, end
static float g_rowFit[3] = { 1, 1, 0 };    // the shader's uRows
static float g_rowsK = 1;             // text height / one row's height: sizes keep one row the same size
static HFONT g_fitFont;               // smaller lyric font for a line too long for one canvas row
static bool g_prevOk, g_ancOk;        // "Stays in the world": previous line kept / anchor placed
static unsigned short g_blurA[TEX_W * TEX_H], g_blurB[TEX_W * TEX_H];

// Box blur (radius BLUR_R) of one row, and of all columns at once: whole rows at a time, so the
// compiler vectorises both and the columns cost no cache misses.
#define BLUR_R 5
#define DIV11(s) (unsigned short)((unsigned)(s) * 5958u >> 16)   // s / (2 * BLUR_R + 1), exact for 11 bytes
static void box_h(const unsigned short *restrict s, unsigned short *restrict d, int n)
{
    for (int i = 0; i < n; i++) {
        if (i == BLUR_R)
            for (; i < n - BLUR_R; i++)
                d[i] = DIV11(s[i - 5] + s[i - 4] + s[i - 3] + s[i - 2] + s[i - 1] + s[i] + s[i + 1] + s[i + 2] + s[i + 3] + s[i + 4] + s[i + 5]);
        if (i >= n) return;
        unsigned sum = 0;
        for (int k = i - BLUR_R; k <= i + BLUR_R; k++) if (k >= 0 && k < n) sum += s[k];
        d[i] = DIV11(sum);
    }
}

static void box_v(const unsigned short *restrict s, unsigned short *restrict d, int w, int h)
{
    static unsigned short sum[TEX_W];
    memset(sum, 0, sizeof sum);
    for (int y = 0; y < BLUR_R && y < h; y++) for (int x = 0; x < w; x++) sum[x] += s[y * w + x];
    for (int y = 0; y < h; y++) {
        const unsigned short *add = s + (y + BLUR_R) * w, *sub = s + (y - BLUR_R - 1) * w;
        if (y + BLUR_R < h) for (int x = 0; x < w; x++) sum[x] += add[x];
        if (y - BLUR_R - 1 >= 0) for (int x = 0; x < w; x++) sum[x] -= sub[x];
        for (int x = 0; x < w; x++) d[y * w + x] = DIV11(sum[x]);
    }
}

// Words of the shown line: pixel span in the text texture, start ms after the line start, row.
#define MAX_WORDS 64
typedef struct { float x0, x1, at, len; int row; } Word;
static Word g_w[MAX_WORDS];
static int g_nw;
static bool g_wordTimes;   // false = g_w[].at still needs the even spread (no word timing)
static int g_shownIdx = -2;   // -2 = toast / nothing, -3 = menu preview
static int g_lineIdx = -9;    // the line hung last: shown again after a message or in another font it is not a new one
static unsigned g_lineSerial;
static unsigned g_shownSerial;

static void fit_font(Canvas *c, int px, int weight)   // the lyric font in another size or weight, for this line only
{
    SelectObject(c->dc, g_lyricFont);
    if (g_fitFont) DeleteObject(g_fitFont);
    g_fitFont = font_q(px, weight, FONTS[S.fontId], ANTIALIASED_QUALITY, S.italic);
    SelectObject(c->dc, g_fitFont);
    SetTextCharacterExtra(c->dc, (int)lroundf(px * S.spacing / 100.0f));
}

// Draws one line into the text canvas; returns false when there is nothing to draw.
// Long lines (wrap on, line styles: word styles need one row) are broken at spaces into up to 4
// rows of about the same width, centred under each other; what still does not fit gets smaller
// letters. rowsK (the shown line only): text height / one row's height, and g_row* are filled.
static bool draw_line(const wchar_t *text, bool wrap, int *pw, int *ph, float *rowsK)
{
    if (!text || !text[0] || !g_ready || !canvas_init(&g_textCanvas, TEX_W, TEX_H)) return false;
    Canvas *c = &g_textCanvas;
    bool pixel = S.fontId == FONT_PIXEL;
    int P = pixel ? PIXK * g_linePx / 78 : 1, px = g_linePx, weight = WEIGHTS[S.fontWeight], cap = 1 << 30;
    if (!g_lyricFont)
        g_lyricFont = pixel ? font_q(78 / PIXK, WEIGHTS[S.fontWeight], L"Lexend", NONANTIALIASED_QUALITY, S.italic)
                            : font_q(px, WEIGHTS[S.fontWeight], FONTS[S.fontId], ANTIALIASED_QUALITY, S.italic);
    SelectObject(c->dc, g_lyricFont);   // the particle atlas may have used the canvas
    SetTextCharacterExtra(c->dc, (int)lroundf((pixel ? 78 / PIXK : px) * S.spacing / 100.0f));
    SetTextColor(c->dc, RGB(255, 255, 255));
    // The stand-in letters Windows takes for Japanese and Chinese in "Segoe UI Semibold" are a third wider
    // than those for plain Segoe UI: one step off the weight keeps the plain one (see font_q).
    if (weight == FW_SEMIBOLD && !S.fontId)
        for (const wchar_t *t = text; *t; t++) if (*t >= 0x2E80 && *t < 0xA000) { fit_font(c, px, ++weight); break; }
    int len = (int)wcslen(text), org, ox, avail, lineH, maxRows = 1;
    SIZE full = { 0, 0 };
again:
    for (;;) {
        org = pixel ? (11 + P) / P : PAD;
        ox = org + (S.italic ? (pixel ? 3 : 26) : 0);   // slanted letters lean out of their place
        avail = g_lineW / P - 2 * ox;
        GetTextExtentPoint32W(c->dc, text, len, &full);
        lineH = full.cy > 0 ? full.cy : 1;
        if (wrap && S.style < WORD_FIRST) maxRows = clampi((TEX_H / P - 2 * org) / lineH, 1, 4);
        int room = maxRows > 1 ? avail * maxRows * 8 / 10 : avail;   // rows never come out all equally long
        if (room > cap) room = cap;
        if (full.cx <= room || (pixel ? P <= 1 : px <= 6)) break;
        if (pixel) { P--; continue; }   // smaller blocks: with fewer of them the letters would not read
        px = clampi((int)((float)px * room / full.cx * 0.97f), 6, px - 1);
        fit_font(c, px, weight);
    }
    g_pixK = P;
    g_org = ox;
    // rows: when Long lines asks for them, and always when the line does not fit in one row
    int rs[4] = { 0 }, re[4] = { len }, n = 1, maxW = S.wrap ? (S.wrap == 2 ? 1150 : 760) / P : avail;
    if (maxRows > 1 && full.cx > maxW) {
        int want = (full.cx + maxW - 1) / maxW;
        if (want > maxRows) want = maxRows;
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
    if (rowW > avail && (pixel ? P > 1 : px > 6)) { cap = (int)((float)full.cx * avail / rowW); goto again; }   // long words: still too wide
    int w = clampi(rowW + 2 * ox, 1, TEX_W / P), h = clampi(n * lineH + 2 * org, 1, TEX_H / P);
    for (int y = 0; y < h * P; y++) memset(c->bits + (size_t)y * TEX_W * 4, 0, (size_t)w * P * 4);
    for (int k = 0; k < n; k++) {
        RECT r = { ox - 4, org + k * lineH, w - ox + 4, org + (k + 1) * lineH };   // 4 px spare: DrawText measures a hair wider
        DrawTextW(c->dc, text + rs[k], re[k] - rs[k], &r, DT_CENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS | DT_NOCLIP);
    }
    GdiFlush();
    if (P > 1)   // blow the small text up into blocks, in place: back to front, sources are read first
        for (int y = h * P - 1; y >= 0; y--)
            for (int x = w * P - 1; x >= 0; x--)
                c->bits[(y * TEX_W + x) * 4 + 2] = c->bits[((y / P) * TEX_W + x / P) * 4 + 2];
    *pw = w * P;
    *ph = h * P;
    if (rowsK) {
        *rowsK = (float)(n * lineH + 2 * org) / (float)(lineH + 2 * org);
        g_rowFit[0] = (float)n; g_rowFit[1] = (float)(n * lineH + 2 * org) / lineH; g_rowFit[2] = (float)org / lineH;
        g_rowN = n;
        memcpy(g_rowS, rs, sizeof rs);
        memcpy(g_rowE, re, sizeof re);
    }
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

// The line's pixels (text + halo) into mask, its size into g_textW / g_textH, its words into g_w.
static bool text_mask(const wchar_t *text, bool wrap, unsigned char *mask)
{
    int w, h;
    g_textW = g_nw = 0;
    if (!draw_line(text, wrap, &w, &h, &g_rowsK)) return false;
    Canvas *c = &g_textCanvas;
    const unsigned *px = (const unsigned *)c->bits;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) g_blurA[y * w + x] = (unsigned short)(px[y * TEX_W + x] >> 16 & 255);
    // Two box passes each way ~ a soft Gaussian halo for glow / neon (only when the line changes).
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < h; y++) box_h(g_blurA + y * w, g_blurB + y * w, w);
        box_v(g_blurB, g_blurA, w, h);
    }
    unsigned short *m = (unsigned short *)mask;   // low byte = text, high byte = halo
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            unsigned v = g_blurA[y * w + x] * 2u;
            m[y * w + x] = (unsigned short)((px[y * TEX_W + x] >> 16 & 255) | (v > 255 ? 255 : v) << 8);
        }
    g_textW = w;
    g_textH = h;

    // Word spans, row by row (the canvas still has the font the line was drawn with).
    for (int k = 0; k < g_rowN; k++) {
        const wchar_t *t = text + g_rowS[k];
        int len = g_rowE[k] - g_rowS[k], end = w / g_pixK - g_org;
        SIZE a = { 0, 0 }, b = { 0, 0 };
        GetTextExtentPoint32W(c->dc, t, len, &a);
        int x0 = g_org + (w / g_pixK - 2 * g_org - a.cx) / 2;   // rows are centred
        if (x0 < g_org) x0 = g_org;
        for (int i = 0; i < len && g_nw < MAX_WORDS;) {
            if (t[i] == L' ') { i++; continue; }
            int j = i;
            while (j < len && t[j] != L' ') j++;
            a.cx = 0;
            if (i) GetTextExtentPoint32W(c->dc, t, i, &a);
            GetTextExtentPoint32W(c->dc, t, j, &b);
            if (x0 + b.cx > end) break;   // cut off by the ellipsis
            g_w[g_nw++] = (Word){ (float)((x0 + a.cx) * g_pixK), (float)((x0 + b.cx) * g_pixK), 0, (float)(j - i), k };
            i = j;
        }
    }
    return true;
}

static void upload_text(const wchar_t *text)
{
    particles_atlas();
    if (text_mask(text, true, g_mask)) upload(g_tex, g_textW, g_textH, GL_RG, g_mask);
}

// Karaoke with word timing: how far the sung words reach through the text (the shader's rx).
static float sung_part(void)
{
    int i = g_nw - 1;
    while (i > 0 && g_since < g_w[i].at) i--;
    const Word *w = &g_w[i], *n = i + 1 < g_nw ? w + 1 : NULL;
    float from = (w->row + w->x0 / g_textW) / g_rowN, to = n ? (n->row + n->x0 / g_textW) / g_rowN : (w->row + w->x1 / g_textW) / g_rowN;
    float ms = n ? n->at - w->at : 600.0f, k = ms > 1 ? (g_since - w->at) / ms : 1;
    return from + (to - from) * (k < 0 ? 0 : k > 1 ? 1 : k);
}

#include "ui/menu.inc"

#include "ui/player.inc"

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

static void put3(GLint loc, const float *v, float k) { glUniform3f_(loc, v[0] * k, v[1] * k, v[2] * k); }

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
    glUniform3f_(u_colB, pal[3], pal[4], pal[5]);
    glUniform1f_(u_alpha, g_alpha);
    glUniform1f_(u_aspect, g_textH ? (float)g_textW / g_textH : 1.0f);
    put3(u_rows, g_rowFit, 1);
    glUniform1i_(u_grad, S.fill == 1 || S.fill == 2 ? S.fill : 0);
    glUniform1i_(u_rainbow, S.palette == PAL_RAINBOW && S.fill != FILL_LINE);
    if (S.palette == PAL_RAINBOW && S.fill != FILL_LINE) {
        float bx[32];
        int n = g_nw > 1 ? g_nw - 1 : 0;
        if (n > 32) n = 32;
        for (int i = 0; i < n; i++)
            bx[i] = (g_w[i].row != g_w[i + 1].row ? g_w[i + 1].row :
                     g_w[i].row + (g_w[i].x1 + g_w[i + 1].x0) * 0.5f / (float)(g_textW ? g_textW : 1)) / g_rowFit[0];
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
    glUniform1f_(u_bright, brightness);
    static const float white[3] = { 1, 1, 1 }, black[3] = { 0, 0, 0 };
    const float *gc = S.glowCol == 0 ? pal + 3 : S.glowCol == 1 ? pal : S.glowCol == 2 ? white : black;
    const float *oc = S.outlineCol == 0 ? black : S.outlineCol == 1 ? white : S.outlineCol == 2 ? pal + 3 : pal;
    float ok = S.outlineCol == 3 ? 0.35f : 1.0f;
    glUniform3f_(u_glowc, gc[0], gc[1], gc[2]);
    glUniform3f_(u_outc, oc[0] * ok, oc[1] * ok, oc[2] * ok);
    glUniform1f_(u_outline, S.outline ? outline : 0.0f);
    glUniform1f_(u_outw, S.style == 7 ? 3.0f : OUTLINE_W[S.outline]);   // Neon has an edge of its own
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

// The next / previous line and particles: one plain colour, whatever the style and Colour fill.
static void plain_uniforms(void)
{
    glUniform1i_(u_style, 0);
    glUniform1f_(u_glow, 0.0f);
    glUniform1i_(u_grad, 0);
    glUniform1i_(u_rainbow, 0);
}

// Where the text goes: centre, unit right / up vectors (sky: directions; screen: NDC per
// pixel, so rotation keeps its shape), half width / height of the whole line in those units.
typedef struct { float c[3], r[3], u[3], hw, hh; } Basis;

static float hash01(unsigned n)
{
    n = (n << 13) ^ n;
    n = n * (n * n * 15731u + 789221u) + 1376312589u;
    return (float)(n & 0x7fffffffu) / 2147483647.0f;
}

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
    float room = 12;   // px for outline / glow; less when the letter spacing brings the next word closer
    if (w > g_w) room = fminf(room, (w->x0 - w[-1].x1) / 2);
    if (w < g_w + g_nw - 1) room = fminf(room, (w[1].x0 - w->x1) / 2);
    room = fmaxf(room, 0);
    put3(u_c, c, 1);
    put3(u_r, r, ((w->x1 - w->x0) / 2 + room) * k * scale);
    put3(u_u, u, b->hh * scale);
    glUniform2f_(u_sub, (w->x0 - room) / g_textW, (w->x1 + room) / g_textW);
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

// Floating words: scattered spots, in line heights (H), that do not cover each other.
// Worked out once per line (seeded tries, first free one wins), not per frame.
static float g_fx[MAX_WORDS], g_fy[MAX_WORDS], g_fa[MAX_WORDS];
static unsigned g_fKey = ~0u;

static void float_layout(unsigned seed)
{
    // the text width is in the key: a font change remakes the word spans for the same line
    unsigned key = seed ^ (unsigned)g_nw * 2654435761u ^ (unsigned)g_textW * 40503u;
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

static float g_spiral = 1, g_spreadY = 1;   // the menu has little room: tighter spiral, words stray less far up and down
static unsigned line_seed(void) { return g_shownSerial * 7919u + (unsigned)(g_shownIdx + 3) * 104729u; }   // the random places of a line's words
// Spiral, how much further out each word is (half heights): a long line winds tighter, else its lower words are under the horizon.
static float spiral_step(void) { return fminf(0.9f, fmaxf(0.5f, 4.0f / (g_nw > 1 ? g_nw - 1 : 1))); }

static float line_rows(void) { return g_textW ? g_rowsK : g_exRowsK; }
static float line_aspect(void) { return g_textW ? (float)g_textW / g_textH : (float)g_exW / g_exH; }

// The room the line needs, in its half heights: over and under its middle, to each side (see draw_words).
// The next line, the background box and the place on the screen go by it.
static void words_room(float *up, float *down, float *side)
{
    float line = line_aspect(), wide = 0, r;
    *up = *down = 1;
    *side = line;
    if (!g_nw || S.style < WORD_FIRST || g_shownIdx == -2 || g_shownIdx == -4) return;   // a message, the dots of a break
    for (int i = 0; i < g_nw; i++) wide = fmaxf(wide, (float)(g_w[i].x1 - g_w[i].x0) / g_textH);   // half of the widest word
    switch (S.style) {
    case 14:   // floating
        float_layout(line_seed());
        *side = 0;
        for (int i = 0; i < g_nw; i++) {
            float half = (float)(g_w[i].x1 - g_w[i].x0) / g_textH * 1.15f, tall = 1.2f + half * fabsf(g_fa[i]);   // it is tilted
            *up = fmaxf(*up, g_fy[i] + tall);
            *down = fmaxf(*down, tall - g_fy[i]);
            *side = fmaxf(*side, fabsf(g_fx[i]) + half);
        }
        break;
    case 18: *up = 1.6f; break;                          // bouncing
    case 23: *up = *down = 1.1f + 0.08f * wide; break;   // shaking
    case 24: *up = *down = 1.3f; break;                  // wavy
    case 26: *up = *down = 1.1f + 0.22f * wide; break;   // swinging
    case 19:   // spiral
        r = (2 + spiral_step() * (g_nw - 1)) * g_spiral;
        *up = *down = 1 + r * g_spreadY;
        *side = r * 1.6f + wide;
        break;
    case 20:   // stairs
        *up = *down = 1 + (g_nw - 1) / 2.0f * fminf(1.1f, 8.0f / g_nw) * g_spreadY;
        break;
    case 21:   // one word, twice as big
        *up = *down = 2;
        *side = fminf(2 * wide, line + 4);
        break;
    case 22:   // stack
        stack_layout(line_seed());
        *side = 0;
        for (int i = 0; i < g_nw; i++) {
            *up = fmaxf(*up, g_ky[i] + g_ks[i]);
            *side = fmaxf(*side, fabsf(g_kx[i]) + (float)(g_w[i].x1 - g_w[i].x0) / g_textH * g_ks[i]);
        }
    }
}

static void draw_words(const Basis *b)
{
    float k = 2.0f * b->hh / g_textH, H = b->hh, lineW = g_textW * k, since = g_since;
    float t = (float)fmod((g_lastMs - g_startMs) / 1000.0, 3600.0);
    unsigned seed = line_seed();
    int cur = -1, st = S.style - WORD_FIRST;
    if (st == 0) float_layout(seed);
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
            float rad = H * (2.0f + i * spiral_step()) * g_spiral;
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
        if (alpha > 0.01f) put_word(b, w, dx, dy * g_spreadY, scale, ang, alpha, state);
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
#include "render/particles.inc"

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
    put3(u_c, e.c, 1);
    put3(u_r, e.r, e.hw);
    put3(u_u, e.u, e.hh);
    glUniform2f_(u_uvoff, 0.0f, (float)PREV_ROW / TEX_ROWS);
    glUniform2f_(u_uvmax, (float)g_exW / TEX_W, (float)g_exH / TEX_ROWS);
    glUniform2f_(u_texel, 1.0f / g_exW, 1.0f / g_exH);
    glUniform1f_(u_aspect, (float)g_exW / g_exH);
    glUniform1i_(u_style, S.style < WORD_FIRST ? S.style : 0);
    put3(u_colA, g_exPal, 1);
    put3(u_colB, g_exPal + 3, 1);
    put3(u_rows, g_exRowFit, 1);
    glUniform1i_(u_wordn, -1);        // its word places are gone: Rainbow flows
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
    put3(u_c, b->c, 1);
    put3(u_r, b->r, b->hw);
    put3(u_u, b->u, b->hh);
    glUniform2f_(u_uvoff, 0.0f, (float)PREV_ROW / TEX_ROWS);
    glUniform2f_(u_uvmax, (float)g_prevW / TEX_W, (float)g_prevH / TEX_ROWS);
    glUniform2f_(u_texel, 1.0f / g_prevW, 1.0f / g_prevH);
    glUniform2f_(u_sub, 0.0f, 1.0f);
    glUniform2f_(u_expand, 1.05f, 1.15f);
    plain_uniforms();
    put3(u_colA, g_exPal, 0.8f);
    glUniform1f_(u_alpha, alpha);
    quad();
    text_uniforms();
}

// Background box, the line (line styles) or every word (word styles), then the next line,
// smaller and dimmer below it. State already set by draw_setup.
static void draw_text(const Basis *b)
{
    bool toast = g_shownIdx == -2, next = S.nextLine && g_nextW > 0 && !toast;
    float rowsK = line_rows(), up, down, side;
    words_room(&up, &down, &side);
    Basis pb = *b;
    if (g_pulse > 0.01f && !toast) {   // Pulse with the music: the whole block grows a little on a beat
        pb.hw *= 1 + 0.14f * g_pulse;
        pb.hh *= 1 + 0.14f * g_pulse;
    }
    if (S.motion && !toast) motion_apply(&pb, pb.hh / rowsK);
    b = &pb;
    float row = b->hh / rowsK;   // sizes and margins go by one row, however many the line has
    float nh = row * NEXT_SCALE, nw = next ? nh * g_nextW / g_nextH : 0, nwMax = fmaxf(b->hw, row * 8);
    if (nw > nwMax) { nh *= nwMax / nw; nw = nwMax; }
    float ny = -(down * b->hh - row * 0.08f + nh * 0.92f);   // centre of the next line
    if (S.background && !toast) {
        float top = up * b->hh - row * 0.18f, bottom = next ? ny - nh * 1.05f : row * 0.18f - down * b->hh;
        float half = fmaxf(side * b->hh, nw) + row * 0.4f, cy = (top + bottom) / 2, hy = (top - bottom) / 2, c[3];
        for (int a = 0; a < 3; a++) c[a] = b->c[a] + b->u[a] * cy;
        put3(u_c, c, 1);
        put3(u_r, b->r, half);
        put3(u_u, b->u, hy);
        glUniform1i_(u_menu, 2);
        glUniform2f_(u_expand, 1.0f, 1.0f);
        glUniform1f_(u_aspect, half / hy);
        glUniform1f_(u_glow, fminf(0.3f, 0.42f * row / hy));   // a tall box keeps the corners of one row
        glUniform1f_(u_alpha, g_alpha * S.bgOpacity / 100.0f);
        quad();
        text_uniforms();
    }
    if (!toast && exit_visible()) draw_exit(b, rowsK);
    Basis eb = *b;   // the line itself, with its Entrance
    float keepA = g_alpha;
    if (!toast && g_textW && S.enterFx) {
        float tin = (float)(g_lastMs - g_fadeStart);
        int kind = S.enterFx == ENTER_COUNT - 1 ? g_enterPick : S.enterFx;
        if (kind == ENTER_LETTERS) {
            glUniform1i_(u_fx, 1);
            glUniform1f_(u_fxk, clamp01(tin / 900.0f));
        } else g_alpha *= enter_apply(&eb, b->hh / rowsK, tin, kind);
        glUniform1f_(u_alpha, g_alpha);
    }
    if (g_shownIdx == -4 && g_nw > 0) break_dots(&eb);
    else if (S.style >= WORD_FIRST && g_nw > 0 && !toast)
        draw_words(&eb);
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
        plain_uniforms();
        put3(u_colA, pal, 0.85f);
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
// (to the side per Placement) when the line starts. The sky space has the world's axes (only
// scaled), so world offsets from g_camW map straight into it.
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
    if (S.worldFollow == FOLLOW_WORLD) {
        static int tries;   // logged once: the camera, or that none came for 300 frames
        cam_find();
        if (anchor_on()) {
            if (tries >= 0) { tries = -1; sl_log("world anchor: camera at %.1f %.1f %.1f", g_camW[0], g_camW[1], g_camW[2]); }
            world_anchored(cam, s);
            return;
        }
        if (tries >= 0 && ++tries == 300) sl_log("world anchor: no camera position from the game, gliding instead");
    }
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
    if (S.worldKeep && S.worldFollow) {   // never further than 40 degrees from where you look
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

#include "render/glass.inc"
#include "render/samples.inc"

static float menu_scale(int sw, int sh)
{
    return fminf(fminf(sw * 0.97f / MENU_W, sh * 0.98f / MENU_H), fminf(2.0f, fmaxf(0.90f, sh / 1080.0f) * g_zoom / 100.0f));
}

// The menu window: frosted glass, the panel, the live samples on its tiles, the line on its stage.
static void menu_draw(int sw, int sh, double now)
{
    static float held;
    float k = menu_scale(sw, sh);
    if (g_drag && held > 0) k = held;   // Menu scale: the slider stays under the mouse
    if (k <= 0) return;
    if (k != held) { held = k; g_menuDirty = true; }
    if (g_menuDirty) { g_menuDirty = false; menu_render(k); }
    float w = (float)g_menuPW, h = (float)g_menuPH;
    if (w <= 0) return;
    const bool middle = g_menuPX < 0;   // never dragged
    float x0 = floorf(fmaxf(0, fminf(middle ? (sw - w) / 2 : g_menuPX, sw - w))), y0 = floorf(fmaxf(0, fminf(middle ? (sh - h) / 2 : g_menuPY, sh - h)));
    g_mX0 = x0; g_mY0 = y0; g_mScale = w / MENU_W;

    float rect[4] = { x0, y0, w, h };
    glass_draw(sw, sh, rect, 28 * k, g_seen);
    int at, len;
    float sung = np_song_progress(&at, &len);
    Overlay ov = { g_menuTex, { x0 / sw * 2 - 1, 1 - (y0 + h) / sh * 2, (x0 + w) / sw * 2 - 1, 1 - y0 / sh * 2 }, g_seen,
        { 0, 0, 0, 0 }, 0, { w / UI_MAX_W, h / UI_MAX_H }, { 0, (STAGE_H - 3) / MENU_H, sung < 0 ? 0 : 1, STAGE_H / MENU_H }, sung,
        { 0.90f, 0.71f, 0.40f } };
    draw_screen(sw, sh, NULL, &ov, NULL);
    if (g_seen < 1) return;   // a place slider is held: only the lyrics in the world count now

    static Sample list[CELL_MAX];
    int n = 0;
    look_swap();   // the tiles show what is set, not what is being tried on
    for (int i = 0; i < g_cells; i++) {
        const Cell *c = &g_cell[i];
        if (c->kind != C_TILE || (c->r->v != &S.style && c->r->v != &g_pick) || (c->r->v == &g_pick && c->opt >= 0 && c->opt < MYPRESET_COUNT)) continue;
        Sample s = { c->r->v == &g_pick, c->opt - MYPRESET_COUNT + 1, x0 + (c->x0 + 6) * k, y0 + (c->y0 + 5) * k, x0 + (c->x1 - 6) * k, y0 + (c->y1 - 24) * k };
        if (!s.look) s.v = c->opt;
        else if (c->opt < 0) {   // Custom: the player's own look, also while a ready-made one is on
            if (pick_empty(-1)) continue;
            int was[TRY_N];
            look_get(was);
            if (S.preset) look_put(c->r, -1);   // else it is on, and may have changed since it was kept
            s.look = 0;
            s.v = S.style;
            samples_draw(sw, sh, &s, 1, NULL, now);
            look_set(was);
            continue;
        }
        list[n++] = s;
    }
    samples_draw(sw, sh, list, n, NULL, now);
    look_swap();

    if (g_alpha <= 0 || !g_textW) return;
    // Word styles spread their words around the line: smaller or flatter, so all of them stay on the stage.
    static const float SPREAD[STYLE_COUNT] = { [14] = 0.5f, [17] = 0.8f, [18] = 0.85f, [19] = 0.45f, [20] = 0.6f, [21] = 0.6f, [22] = 0.55f };
    const int style = g_shownIdx != -2 && g_nw > 0 ? S.style : 0;
    float zone = (LINE_Y1 - LINE_Y0) * k, size = SPREAD[style] > 0 ? SPREAD[style] : 1, most = (MENU_W - 120) * k;
    float under = S.nextLine && g_nextW ? (NEXT_SCALE * 1.92f - 0.08f) / 2 / g_rowsK : 0;   // room of the next line, see draw_text
    float up, down, side, reach = 0;   // how far it all reaches from the middle of the line, in half lines
    words_room(&up, &down, &side);
    if (style == 19 || style == 20) { reach = up - 1; up = down = 1; }   // these two get flatter
    down += 2 * under;
    float hpx = fminf(74 * k * g_rowsK * size, zone * 2 / (up + down)), wpx = hpx * g_textW / g_textH;
    if (wpx > most) { hpx *= most / wpx; wpx = most; }
    float mid = y0 + (LINE_Y0 + LINE_Y1) / 2 * k + hpx * (up - down) / 4;
    if (style == 19) { g_spiral = fminf(1, (most / hpx - 3) / (1.6f * reach)); reach *= g_spiral; }
    if (reach > 0) g_spreadY = clamp01((zone / hpx - under - 1) / reach);
    Basis b = { { (x0 + w / 2) / sw * 2 - 1, 1 - mid / sh * 2, 0 }, { 2.0f / sw, 0, 0 }, { 0, 2.0f / sh, 0 }, wpx / 2, hpx / 2 };
    float top = g_tryRow || g_noteUntil ? LINE_Y0 : 0;   // effects may go over the header, not over a message there
    int clip[4] = { (int)(x0 + 28 * k), (int)(sh - y0 - (LINE_Y1 + 4) * k), (int)(w - 56 * k), (int)((LINE_Y1 + 4 - top) * k) };
    draw_screen(sw, sh, &b, NULL, clip);
    g_spiral = g_spreadY = 1;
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
    double until = now + clampi(1000 + 50 * (int)wcslen(text), 1500, 6000);   // long enough to read
    if (g_menuOpen) {   // in the window, the line on its stage goes on
        wcsncpy(g_note, text, 127);
        g_noteUntil = until;
        g_menuDirty = true;
        return;
    }
    upload_text(text);
    g_toastUntil = until;
    g_fadeStart = now - 1000;
    g_shownIdx = -2;   // re-upload the lyric line when the toast ends
}

static void keys(double now)
{
    bool front = game_in_front();
    bool menuKey = key_hit(S.menuKey, front, false, now, NULL) && g_ready;   // no renderer: a menu nobody sees must not take the input
#ifndef _WIN32
    static double turned = -1e9;   // SDL_ResetKeyboard lets go of a key that is still held: its next repeat is no new press
    if (now - turned < 1000) menuKey = false;
    if (menuKey) turned = now;
#endif
    if (menuKey) {
        if (g_menuOpen) menu_close(); else menu_open();
    }
    if (!front) { g_drag = g_held = NULL; g_dragWin = g_dragWid = false; }   // the button is let go over another program
    in_capture(g_menuOpen);
    InEvent ev[64];
    int n = in_drain(ev, 64);   // events left over after closing are dropped
    for (int i = 0; i < n && g_menuOpen; i++) {
        if (ev[i].type == IN_KEY && ev[i].key == 25 && (ev[i].ch & 0x00C0) &&
            (g_textFocus == &g_codeRow || g_textFocus == &g_hexRow)) field_paste();   // Ctrl+V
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
    static int shown = MODE_SKY;   // shortcut: after a start with lyrics off the key brings them back in the sky; an ini key if anyone minds
    if (S.mode != MODE_OFF) shown = S.mode;
    if (key_hit(S.toggleKey, front, false, now, NULL)) {
        try_off(now);
        if (S.mode != MODE_OFF) { shown = S.mode; S.mode = MODE_OFF; } else S.mode = shown;
        settings_save();
        g_menuDirty = true;
        wchar_t m[64];
        _snwprintf(m, 64, L"SkyLyrics: %ls", TR(MODE_EN, MODE_PL)[S.mode]);
        m[63] = 0;
        toast(m, now);
    }
    int d = key_hit(S.earlierKey, front, true, now, NULL) ? 1 : key_hit(S.laterKey, front, true, now, NULL) ? -1 : 0;
    if (d) {
        try_off(now);
        S.offsetMs = clampi(S.offsetMs + d * 250, -5000, 5000);
        settings_save();
        g_menuDirty = true;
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
#ifdef _WIN32
            L"SkyLyrics %ls is out: run SkyLyrics.cmd to update",
#else
            L"SkyLyrics %ls is out: get it on GitHub",
#endif
            L"SkyLyrics %ls installed, it starts next time",
            L"SkyLyrics %ls does not fit this game version yet" };
        static const wchar_t *MSG_PL[3] = {
#ifdef _WIN32
            L"Jest SkyLyrics %ls: uruchom SkyLyrics.cmd, by zaktualizować",
#else
            L"Jest SkyLyrics %ls: pobierz go z GitHuba",
#endif
            L"Zainstalowano SkyLyrics %ls, zadziała przy następnym starcie",
            L"SkyLyrics %ls jeszcze nie pasuje do tej wersji gry" };
        wchar_t m[128];
        _snwprintf(m, 128, TR(MSG_EN, MSG_PL)[upd - 1], ver);
        m[127] = 0;
        toast(m, now);
        *(g_menuOpen ? &g_noteUntil : &g_toastUntil) = now + 8000;   // longer than a key toast: it is news
    }
}

// Exit: the shown line's pixels go to the "previous" rows and leave from there.
static void line_leaves(double now)
{
    if (!S.exitFx || !g_textW || anchor_on() || S.style == 14 || (S.style >= 19 && S.style <= 22)) return;   // scattered words never were one line
    upload_at(g_tex, PREV_ROW, g_textW, g_textH, GL_RG, g_mask);
    g_exW = g_textW; g_exH = g_textH; g_exRowsK = g_rowsK;
    memcpy(g_exRowFit, g_rowFit, sizeof g_rowFit);
    g_exStart = now;
    memcpy(g_exPal, pal_now(), sizeof g_exPal);
    g_exitKind = S.exitFx == EXIT_COUNT - 1 ? 1 + (int)(rnd01() * (EXIT_COUNT - 2.001f)) : S.exitFx;
}

static void frame(SDL_Window *win)
{
    double now = now_ms(), dt = g_lastMs ? (now - g_lastMs) / 1000.0 : 0.0;
    g_lastMs = now;

    keys(now);
    if (g_menuOpen) menu_tick(now, dt);
    if (g_saveAt && now >= g_saveAt && !g_tryRow) { g_saveAt = 0; settings_save(); song_flush(); }   // a look only tried on is never saved
    np_pulse(S.pulse > 0);
    g_beat = S.pulse ? np_beat() : 0;
    g_pulse = g_beat * S.pulse / 100.0f;
    static bool hueHeld;   // Rainbow: a strong beat moves the colours on
    if (g_beat > 0.5f && !hueHeld) { hueHeld = true; g_hueBeat = fmodf(g_hueBeat + 0.18f, 1.0f); }
    else if (g_beat < 0.25f) hueHeld = false;

    bool toasting = g_toastUntil > now, newLine = g_burst;
    g_burst = false;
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
        if (idx < 0 && g_menuOpen) {   // no line to show the look on: two sample lines, 4 s each
            idx = -3;
            serial = (unsigned)((now - g_startMs) / 4000.0);
            since = (float)fmod(now - g_startMs, 4000.0);
            progress = since / 4000.0f;
            dur = 4000;
        }
        g_progress = progress;
        g_since = since;
        if (idx != g_shownIdx || serial != g_shownSerial) {
            bool anchored = anchor_on(), again = idx == g_lineIdx && serial == g_lineSerial;
            g_lineIdx = idx;
            g_lineSerial = serial;
            if (again) {}
            else if (anchored && S.worldOld > 0 && g_textW && g_ancOk && (g_shownIdx >= 0 || g_shownIdx == -3) && g_curHH > 0) {
                // the line that was shown stays at its spot: its pixels go to the "previous" rows
                upload_at(g_tex, PREV_ROW, g_textW, g_textH, GL_RG, g_mask);
                g_prevW = g_textW; g_prevH = g_textH; g_prevHH = g_curHH;
                memcpy(g_prevAnc, g_anc, sizeof g_anc);
                g_prevStart = now;
                g_prevOk = true;
                memcpy(g_exPal, pal_now(), sizeof g_exPal);
            } else if (g_shownIdx >= 0 || g_shownIdx == -5 || g_shownIdx == -3) line_leaves(now);   // before g_lineHue steps below
            if (!again) {
                g_enterPick = 1 + (int)(rnd01() * (ENTER_COUNT - 2.001f));
                g_lineHue = fmodf(g_lineHue + 0.618034f, 1.0f);   // golden ratio: next colour far from the last
                if (S.fill == FILL_LINE) g_menuDirty = true;   // Glow colour / Outline colour show it
                g_exScrX = g_scrX;   // where the old line was on the screen (its Exit stays there)
                if (idx >= 0 || idx == -3) g_scrTurn++;
                newLine |= idx >= 0 || idx <= -3;
                g_fadeStart = now;
            }
            static const wchar_t *const SAMPLE_EN[2] = { L"this is how your lyrics look", L"every line sings with the music" },
                *const SAMPLE_PL[2] = { L"tak wygląda tekst twojej piosenki", L"każda linijka śpiewa z muzyką" };
            wchar_t text[512];
            if (idx == -3) wcscpy(text, TR(SAMPLE_EN, SAMPLE_PL)[serial & 1]);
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
            if (idx == -3) wcscpy(nextText, TR(SAMPLE_EN, SAMPLE_PL)[~serial & 1]);
            else if (idx >= 0) np_text(serial, idx + 1, nextText, 512);
            if (S.caps) CharUpperBuffW(nextText, (DWORD)wcslen(nextText));
            // opening the menu shows the line anew, so a next line switched on there is never missing
            upload_next(nextText[0] && (S.nextLine || S.lobby || g_menuOpen) ? nextText : NULL);
            g_shownIdx = idx;
            g_shownSerial = serial;
            if (!again && (idx >= 0 || idx <= -3)) {   // "around you": where the new line hangs
                g_rng = g_rng * 1664525u + 1013904223u;
                float rnd = (float)(g_rng >> 8) / 16777216.0f;   // 0..1
                static int run, step;   // lines in this place so far (Lines per side), places passed
                if (++run >= S.worldRun) { run = 0; step++; }
                static const float LCR[3] = { -1.0f, 0.0f, 1.0f };   // left, ahead, right
                g_lineSide = S.worldPlace == 0 ? 0.0f : S.worldPlace == 2 ? -1.0f : S.worldPlace == 3 ? 1.0f :
                    S.worldPlace == 1 ? (step & 1 ? -1.0f : 1.0f) : S.worldPlace == 5 ? LCR[step % 3] : (rnd < 0.5f ? -1.0f : 1.0f);
                g_lineJit = S.worldPlace == 0 ? 0.0f : (rnd - 0.5f) * (S.worldPlace == 4 ? 0.35f : 0.18f);
                if (S.worldFollow == 2) { g_ancX = g_camX; g_ancZ = g_camZ; }   // shows up where you look now
                if (anchored) anchor_place();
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
        if (g_wordTimes) g_progress = sung_part();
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
        float half = 0.025f * sh * size / 100.0f * line_rows(), up, down, wide;   // half: of the line's height, in pixels
        words_room(&up, &down, &wide);
        if (S.nextLine && g_nextW && !toasting) down += 1.07f / line_rows();
        half = fminf(half, fminf(sw * 0.425f / wide, sh * 0.98f / (up + down)));   // big or many rows: the whole text stays on the screen
        float py = fmaxf(fminf(sh * y / 100.0f, sh * 0.99f - down * half), sh * 0.01f + up * half);
        float cy = 1.0f - 2.0f * py / sh, cx = 0;
        int side = toasting || own ? 0 : S.screenSide == 1 ? (g_scrTurn & 1 ? -1 : 1) : S.screenSide == 2 ? -1 : S.screenSide == 3 ? 1 : 0;
        if (side) {   // the line's edge 6 % from the screen edge, never past the middle
            float x = fminf(sw * 0.06f + wide * half, sw / 2.0f);
            cx = side * (1.0f - 2.0f * x / sw);
        }
        g_scrX = cx;
        Basis b = { { cx, cy, 0 }, { 2.0f / sw, 0, 0 }, { 0, 2.0f / sh, 0 }, half * line_aspect(), half };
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
        static int widMenu;   // 0 = the menu is closed, else 1 + its language
        static wchar_t widTitle[256];
        static double widIn = -1e9;   // when the current song's panel came in
        static float widSpin;
        float ws = fminf(4.0f, (float)sh / 1080.0f * S.widgetSize / 100.0f);
        g_scrW = (float)sw;
        g_scrH = (float)sh;
        if (ser != widSerial || widCover != S.widgetCover || widStyle != S.widgetLayout * 100 + S.widgetBg * 10 + S.widgetShape || ws != widScale ||
            (widMenu != (g_menuOpen ? 1 + g_pl : 0) && !widTitle[0])) {   // only the sample panel depends on the menu
            wchar_t t[256], a[256], art[256];
            np_info(t, a, art, 256, &ser, &playing);
            widHas = t[0] != 0;
            if (!widHas) widTitle[0] = 0;
            if (widHas && wcscmp(t, widTitle)) { wcscpy(widTitle, t); widIn = g_lastMs; }
            widMenu = g_menuOpen ? 1 + g_pl : 0;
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
            if (!bars) eq[0] = eq[1] = eq[2] = 1;   // the shader paints the progress line with it
            Overlay ov = { g_widTex, { x0 / sw * 2 - 1, 1 - y1 / sh * 2, x1 / sw * 2 - 1, 1 - y0 / sh * 2 }, a,
                { (uw - 56.0f) / uw, (lay == WLAY_LINE ? 41.0f : 24.0f) / WID_H, (uw - 20.0f) / uw,
                  (lay == WLAY_LINE ? 63.0f : 46.0f) / WID_H }, playing ? 1.0f : 0.1f, { w / UI_MAX_W, h / WID_TEX_H },
                { 0, 0, 0, 0 }, 0, { eq[0], eq[1], eq[2] }, { 0, 0, 0, 0 }, widSpin };
            if (!bars) ov.bars[0] = ov.bars[2] = 0;
            if (g_widCov[2] > 0) {   // vinyl: the cover circle turns
                ov.spin[0] = g_widCov[0] / uw; ov.spin[1] = g_widCov[1] / WID_H; ov.spin[2] = g_widCov[2] / uw; ov.spin[3] = g_widCov[2] / WID_H;
            }
            int at, len;
            float prog = S.widgetProgress ? np_song_progress(&at, &len) : -1;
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
    if (g_menuOpen) menu_draw(sw, sh, now);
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
        own_look_read();
        lang_apply();
        gl_init();
        if (g_ready) {   // font, canvas and particle glyphs now, not in the frame of the first line
            int sw = 0, sh = 0;
            upload_text(L"SkyLyrics");
            g_textW = g_nw = 0;
            if (r_GetWindowSizeInPixels && r_GetWindowSizeInPixels(window, &sw, &sh) && menu_scale(sw, sh) > 0)
                menu_render(menu_scale(sw, sh));   // its fonts load slowly the first time: not in the frame that opens it
        }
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
    WRAP(glBufferData)
    WRAP(glBufferSubData)
    WRAP(glMapBufferRange)
    WRAP(glUnmapBuffer)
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
