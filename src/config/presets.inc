static void my_preset_save(int slot)
{
    wchar_t dir[MAX_PATH], keep[MAX_PATH];
    _snwprintf(dir, MAX_PATH, L"%ls" SL_SEP L"presets", g_dir);
    dir[MAX_PATH - 1] = 0;
    make_dir(dir);
    wcscpy(keep, g_ini);
    my_preset_path(g_ini, slot);
    settings_write(NULL, 0);   // the same keys as settings.ini, into the preset file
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
    settings_write(NULL, 0);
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
