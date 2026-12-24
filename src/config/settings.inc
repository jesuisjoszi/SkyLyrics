// ---------------------------------------------------------------- settings
typedef struct {
    int mode, style, palette, menuKey, toggleKey, earlierKey, laterKey, offsetMs;
    int skyElevation, skySize, skyBrightness, screenY, screenSize;
    int worldDistance, worldHeight, worldSize, worldWalls;   // height in 0.1 blocks
    int nextLine, background, bgOpacity, widget, widgetCorner, widgetSize, widgetCover;
    int fontId, fontWeight, caps, widgetProgress, widgetX, widgetY, lobby, lobbyLook, widgetLayout, widgetBg, widgetShape, preset, worldPlace, worldSpread, worldFollow, worldFollowSpeed, worldFloat, worldKeep, wrap, particles, worldOld, updates, pulse, lang, breaks, titleCard, hue, ownRgb, worldRun;
    int enterFx, exitFx, motion, motionAmt, moment, italic, spacing, glow, glowCol, outline, outlineCol, fill, pauseShow, screenSide, clouds, widgetEq, widgetAnim, widgetShow;
    wchar_t font[64];
} Settings;
static Settings S;
static int g_quality = 2, g_zoom = 100;
static wchar_t g_ini[MAX_PATH];
// Preset list: 0..4 = my presets (whole settings, presets\presetN.ini), 5.. = ready-made looks
// (PRESETS[1..]), -1 = changed by hand since. g_saveTo: the save row (-1 = nothing pressed).
static int g_pick = -1, g_saveTo = -1;
#define NAME_MAX 24
static wchar_t g_presetName[5][NAME_MAX + 1];   // own names of my presets ("" = "My preset N")
static wchar_t g_nameBuf[NAME_MAX + 1];         // the name field in the menu
static int *g_textFocus;                        // text field being typed in (&g_nameRow / &g_hexRow), NULL = none
static bool g_nameTyped;                        // the name was typed, not just shown for the picked preset
static wchar_t g_hexBuf[8];                     // the colour code field while typing ("#RRGGBB")
static bool g_hexFresh;                         // it still shows the colour in use: typing replaces it
static int g_hexOld[3];                         // palette, hue and own colour from before typing, for Esc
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
static float clamp01(float k) { return k < 0 ? 0 : k > 1 ? 1 : k; }

static int ini_int(const wchar_t *key, int def, int lo, int hi)
{
    wchar_t s[24];   // read as text: GetPrivateProfileInt may turn negative values into 0
    GetPrivateProfileStringW(L"SkyLyrics", key, L"", s, 24, g_ini);
    return clampi(s[0] ? (int)wcstol(s, NULL, 10) : def, lo, hi);
}

// A key of ours. 0 = none, 1 and 2 = the left and right mouse button, a word reads as 0: the default instead.
static int ini_key(const wchar_t *key, int def)
{
    int v = ini_int(key, def, 0, 254);
    return v < 3 ? def : v;
}

static bool g_writeFailed;
static void ini_put(const wchar_t *key, int v)
{
    wchar_t s[16];
    _snwprintf(s, 16, L"%d", v);
    s[15] = 0;
    if (!WritePrivateProfileStringW(L"SkyLyrics", key, s, g_ini)) g_writeFailed = true;
}

// NULL requests a complete snapshot for a new profile, preset or share code.
static void settings_write(const Settings *previous, int previousPick)
{
#define SAVE_INT(key, field) do { if (!previous || previous->field != S.field) ini_put(key, S.field); } while (0)
    if ((!previous || previous->mode != S.mode) &&
        !WritePrivateProfileStringW(L"SkyLyrics", L"Mode", MODE_IDS[S.mode], g_ini)) g_writeFailed = true;
    SAVE_INT(L"Style", style);
    SAVE_INT(L"Palette", palette);
    SAVE_INT(L"OffsetMs", offsetMs);
    SAVE_INT(L"SkyElevation", skyElevation);
    SAVE_INT(L"SkySize", skySize);
    SAVE_INT(L"SkyBrightness", skyBrightness);
    SAVE_INT(L"ScreenY", screenY);
    SAVE_INT(L"ScreenSize", screenSize);
    SAVE_INT(L"WorldDistance", worldDistance);
    SAVE_INT(L"WorldHeight", worldHeight);
    SAVE_INT(L"WorldSize", worldSize);
    SAVE_INT(L"WorldThroughWalls", worldWalls);
    SAVE_INT(L"NextLine", nextLine);
    SAVE_INT(L"Background", background);
    SAVE_INT(L"BackgroundOpacity", bgOpacity);
    SAVE_INT(L"Widget", widget);
    SAVE_INT(L"WidgetCorner", widgetCorner);
    SAVE_INT(L"WidgetX", widgetX);
    SAVE_INT(L"FontWeight", fontWeight);
    SAVE_INT(L"Capitals", caps);
    SAVE_INT(L"WidgetProgress", widgetProgress);
    SAVE_INT(L"WidgetY", widgetY);
    SAVE_INT(L"WidgetSize", widgetSize);
    SAVE_INT(L"WidgetCover", widgetCover);
    SAVE_INT(L"WidgetLayout", widgetLayout);
    SAVE_INT(L"WidgetBackground", widgetBg);
    SAVE_INT(L"WidgetCoverShape", widgetShape);
    SAVE_INT(L"WidgetEqualiser", widgetEq);
    SAVE_INT(L"WidgetAnimation", widgetAnim);
    SAVE_INT(L"WidgetShow", widgetShow);
    SAVE_INT(L"MenuLyrics", lobby);
    SAVE_INT(L"MenuLyricsLook", lobbyLook);
    SAVE_INT(L"Preset", preset);
    SAVE_INT(L"WorldPlacement", worldPlace);
    SAVE_INT(L"WorldSideAngle", worldSpread);
    SAVE_INT(L"WorldSideLines", worldRun);
    SAVE_INT(L"WorldFollow", worldFollow);
    SAVE_INT(L"WorldFollowSpeed", worldFollowSpeed);
    SAVE_INT(L"WorldFloat", worldFloat);
    SAVE_INT(L"WorldKeepInView", worldKeep);
    SAVE_INT(L"LineWrap", wrap);
    SAVE_INT(L"Particles", particles);
    SAVE_INT(L"WorldOldLineMs", worldOld);
    SAVE_INT(L"AutoUpdate", updates);
    SAVE_INT(L"MusicPulse", pulse);
    SAVE_INT(L"Language", lang);
    SAVE_INT(L"BreakCountdown", breaks);
    SAVE_INT(L"SongTitle", titleCard);
    SAVE_INT(L"OwnColourHue", hue);
    SAVE_INT(L"OwnColour", ownRgb);
    SAVE_INT(L"Entrance", enterFx);
    SAVE_INT(L"Exit", exitFx);
    SAVE_INT(L"Motion", motion);
    SAVE_INT(L"MotionStrength", motionAmt);
    SAVE_INT(L"MomentEffect", moment);
    SAVE_INT(L"Italic", italic);
    SAVE_INT(L"LetterSpacing", spacing);
    SAVE_INT(L"Glow", glow);
    SAVE_INT(L"GlowColour", glowCol);
    SAVE_INT(L"Outline", outline);
    SAVE_INT(L"OutlineColour", outlineCol);
    SAVE_INT(L"ColourFill", fill);
    SAVE_INT(L"WhenPaused", pauseShow);
    SAVE_INT(L"ScreenSide", screenSide);
    SAVE_INT(L"SkyClouds", clouds);
    if (!previous || previousPick != g_pick) ini_put(L"PresetPick", g_pick);
    SAVE_INT(L"MenuKey", menuKey);
    SAVE_INT(L"ToggleKey", toggleKey);
    SAVE_INT(L"EarlierKey", earlierKey);
    SAVE_INT(L"LaterKey", laterKey);
#undef SAVE_INT
    if ((!previous || wcscmp(previous->font, S.font)) &&
        !WritePrivateProfileStringW(L"SkyLyrics", L"Font", S.font, g_ini)) g_writeFailed = true;
    if (!previous) ini_put(L"Version", SETTINGS_VERSION);
}

// Only the live profile participates in change detection. Preset exports always
// write their own file and never override machine-specific UI preferences.
static void settings_save(void)
{
    static Settings saved;
    static int pick, quality, zoom;
    static bool valid;
    if (valid && !memcmp(&saved, &S, sizeof S) && pick == g_pick &&
        quality == g_quality && zoom == g_zoom) return;
    g_writeFailed = false;
    settings_write(valid ? &saved : NULL, pick);
    if (!valid || quality != g_quality) ini_put(L"EffectQuality", g_quality);
    if (!valid || zoom != g_zoom) ini_put(L"MenuZoom", g_zoom);
    if (g_writeFailed) { valid = false; sl_log("settings write failed"); return; }
    saved = S;
    pick = g_pick;
    quality = g_quality;
    zoom = g_zoom;
    valid = true;
}

// Lexend, Noto Sans and Nunito Sans come with the game (Client/Data/Shared/UI/Fonts): used from
// there, private to this process, never copied.
static bool g_gameFonts;   // Lexend and Nunito Sans are in: the menu uses them, else Segoe UI
static void fonts_load(void)
{
#ifdef _WIN32
#define SL_FONT_DIR L"Data\\Shared\\UI\\Fonts\\"
#else
#define SL_FONT_DIR L"Data/Shared/UI/Fonts/"
#endif
    static const wchar_t *const FILES[3] = { SL_FONT_DIR L"Lexend-Bold.ttf",
        SL_FONT_DIR L"NunitoSans-VariableFont_YTLC,opsz,wdth,wght.ttf", SL_FONT_DIR L"NotoSans-Bold.ttf" };
    bool ok[3];
    for (int i = 0; i < 3; i++) {
        wchar_t path[MAX_PATH];
        sl_path(path, FILES[i]);
        ok[i] = AddFontResourceExW(path, FR_PRIVATE, 0) > 0;
    }
    g_gameFonts = ok[0] && ok[1];
    sl_log("game fonts loaded: %d of 3", ok[0] + ok[1] + ok[2]);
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
#define NEWS_ID 5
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
    g_quality = ini_int(L"EffectQuality", 2, 0, 2);
    g_zoom = ini_int(L"MenuZoom", 100, 85, 140);
    g_pick = ini_int(L"PresetPick", -1, -1, MYPRESET_COUNT + PRESET_COUNT - 2);
    for (int i = 0; i < MYPRESET_COUNT; i++) {
        g_slotUsed[i] = my_preset_exists(i);
        wchar_t path[MAX_PATH];
        my_preset_path(path, i);
        GetPrivateProfileStringW(L"SkyLyrics", L"PresetName", L"", g_presetName[i], NAME_MAX + 1, path);
#ifdef _WIN32
        wchar_t raw[NAME_MAX + 1];   // not in presets saved before 0.3.0
        if (GetPrivateProfileStructW(L"SkyLyrics", L"PresetNameRaw", raw, sizeof raw, path)) { raw[NAME_MAX] = 0; wcscpy(g_presetName[i], raw); }
#endif
    }
    if (g_pick < 0 || g_pick >= MYPRESET_COUNT || !g_slotUsed[g_pick]) g_pick = S.preset ? S.preset + MYPRESET_COUNT - 1 : -1;   // the mark = the look that is on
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
    S.menuKey = ini_key(L"MenuKey", VK_INSERT);
    // Virtual-key codes; 0 = off. v1 (0.1.0) bound F7/F8/F9, which Hytale uses itself.
    S.toggleKey = version < 2 ? 0 : ini_key(L"ToggleKey", 0);
    S.earlierKey = version < 2 ? 0 : ini_key(L"EarlierKey", 0);
    S.laterKey = version < 2 ? 0 : ini_key(L"LaterKey", 0);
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
