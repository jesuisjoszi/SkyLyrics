// ---------------------------------------------------------------- menu
// One window: on top a stage where the player's own line is sung, under it tabs and pages made of
// tiles that show what they do, and a help bar. Nothing scrolls but the search results.
// rows.inc = every setting, pages.inc = where it stands, draw.inc = how it looks, input.inc = mouse
// and keys. While the menu is open, input.c takes the SDL input away from the game.
#include "rows.inc"

#define ROW_COUNT ((int)(sizeof ROWS / sizeof ROWS[0]))
enum { HOME, LOOK, POSITION, PLAYER, OPTIONS, TAB_COUNT };
static const wchar_t *TAB_EN[] = { L"Start", L"Look", L"Position", L"Song panel", L"Settings" };
static const wchar_t *TAB_PL[] = { L"Start", L"Wygląd", L"Położenie", L"Panel piosenki", L"Ustawienia" };
static const wchar_t *TAB_ICON[] = { L"\xE80F", L"\xE790", L"\xE707", L"\xE8D6", L"\xE713" };
enum { PRESETS_PAGE, STYLE_PAGE, COLOUR_PAGE, LETTERS_PAGE, GLOW_PAGE, MOVE_PAGE, EXTRAS_PAGE, SUB_COUNT };   // of Look, named by the headers in ROWS
static const wchar_t *UPDATE_SHORT_EN[UPDATE_COUNT] = { L"Off", L"Tell me", L"Install" };
static const wchar_t *UPDATE_SHORT_PL[UPDATE_COUNT] = { L"Wył.", L"Powiadom", L"Instaluj" };
static const wchar_t *CORNER_EN[5] = { L"Top left", L"Top right", L"Bottom left", L"Bottom right", L"Your spot (dragged)" };
static const wchar_t *CORNER_PL[5] = { L"Lewy górny róg", L"Prawy górny róg", L"Lewy dolny róg", L"Prawy dolny róg", L"Własne (przeciągnięte)" };

static int g_menuTab, g_lookTab = STYLE_PAGE;
static wchar_t g_note[128];                  // a message shown on top of the window
static double g_noteUntil;
static wchar_t g_search[40];
static bool g_searchFocus, g_dragWin;
static int g_scroll;                         // first search result shown
static const Row *g_drag;                    // the slider held by the mouse
static float g_menuPX = -1, g_menuPY = -1;   // top-left in pixels, -1 = the middle of the screen
static float g_mX0, g_mY0, g_mScale = 1;     // where the menu was drawn last frame
static int g_menuPW, g_menuPH, g_widPW, g_widPH;   // panel sizes in pixels (last render)
static float g_wX0, g_wY0, g_wW, g_wH;              // where the widget was drawn (pixels), w = 0: not shown
static float g_scrW = 1, g_scrH = 1;                // window size in pixels
static bool g_dragWid;
static float g_wDX, g_wDY;
static float g_dragDX, g_dragDY;

static void fold(wchar_t *s)   // small letters without Polish accents: "swiat" finds "Świat"
{
    static const wchar_t FROM[] = L"ąćęłńóśźż", TO[] = L"acelnoszz";
    CharLowerBuffW(s, (DWORD)wcslen(s));
    for (; *s; s++) {
        const wchar_t *p = wcschr(FROM, *s);
        if (p) *s = TO[p - FROM];
    }
}

static bool contains_ci(const wchar_t *hay, const wchar_t *needle)
{
    wchar_t h[256], n[40];
    wcsncpy(h, hay, 255); h[255] = 0;
    wcsncpy(n, needle, 39); n[39] = 0;
    fold(h);
    fold(n);
    if (wcsstr(h, n)) return true;
    wchar_t *u = wcsstr(h, L"colour");   // "color" finds it too
    if (!u) return false;
    memmove(u + 4, u + 5, (wcslen(u + 5) + 1) * sizeof *u);
    return wcsstr(h, n) != NULL;
}

static const Row *row_for(const int *field)
{
    for (int i = 0; i < ROW_COUNT; ++i) if (ROWS[i].v == field) return ROWS + i;
    return NULL;
}

// The menu lyrics look "Like in the game" takes its size and place from the Screen settings.
static bool menu_uses_screen(void) { return S.lobby && S.lobbyLook == LOBBY_COUNT - 1 && S.mode != MODE_OFF; }

static void row_value(const Row *r, wchar_t *out, int cap)
{
    int v = *r->v;
    if (r->v == &S.mode) _snwprintf(out, cap, L"%ls", TR(MODE_EN, MODE_PL)[v]);
    else if (r->v == &S.style) _snwprintf(out, cap, L"%ls", TR(STYLE_EN, STYLE_PL)[v]);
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
        if (v < 0) _snwprintf(out, cap, L"%ls", TR(L"Custom", L"Własny"));
        else if (v < MYPRESET_COUNT)
        {
            if (g_slotUsed[v] && g_presetName[v][0]) _snwprintf(out, cap, L"%d · %ls", v + 1, g_presetName[v]);
            else _snwprintf(out, cap, g_slotUsed[v] ? TR(L"My preset %d", L"Mój preset %d") : TR(L"My preset %d (empty)", L"Mój preset %d (pusty)"), v + 1);
        }
        else _snwprintf(out, cap, L"%ls", TR(PRESET_EN, PRESET_PL)[v - MYPRESET_COUNT + 1]);
    }
    else if (r->kind == K_TOGGLE) _snwprintf(out, cap, L"%ls", v ? TR(L"On", L"Wł.") : TR(L"Off", L"Wył."));
    else if (r->v == &S.worldHeight) _snwprintf(out, cap, L"%ls%d%ls%d%ls", v < 0 ? L"-" : L"+", abs(v) / 10, TR(L".", L","), abs(v) % 10, TR(r->unitEn, r->unitPl));
    else if (r->v == &S.worldOld) _snwprintf(out, cap, L"%d%ls%02d s", v / 1000, TR(L".", L","), (v % 1000) / 10);
    else if (r->v == &S.offsetMs || r->v == &g_songOff) _snwprintf(out, cap, v ? L"%+d%ls" : L"%d%ls", v, TR(r->unitEn, r->unitPl));
    else if (r->v == &g_actLyrics) _snwprintf(out, cap, L"%ls", TR(L"Open", L"Otwórz"));
    else if (r->v == &g_actSite) _snwprintf(out, cap, L"%ls", TR(L"Visit josza.eu", L"Odwiedź josza.eu"));
    else if (r->v == &g_actCopy) _snwprintf(out, cap, L"%ls", TR(L"Copy code", L"Kopiuj kod"));
    else _snwprintf(out, cap, L"%d%ls", v, TR(r->unitEn, r->unitPl));
    out[cap - 1] = 0;
}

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

// Something was changed by hand. A saved preset is then no longer what is on; a ready-made look only
// when the look itself changed.
static void by_hand(bool look)
{
    if (look) S.preset = 0;
    g_pick = S.preset ? S.preset + MYPRESET_COUNT - 1 : -1;
}

#include "../config/presets.inc"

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
    else if (r->v == &g_codeRow) {
        g_textFocus = &g_codeRow;
        if (!g_codeBuf[0]) field_paste();   // nothing typed: straight from the clipboard
        g_textFocus = NULL;
        code_field_apply();
    }
}

// What a ready-made look sets (the first nine as in PRESETS), the own colour, and what only a tile
// in the menu can try on. The own look is kept in g_ownLook while others are tried.
static int *const LOOK_INTS[] = { &S.style, &S.palette, &S.nextLine, &S.background, &S.bgOpacity, &S.skyBrightness, &S.fontId,
    &S.fontWeight, &S.caps, &S.italic, &S.spacing, &S.glow, &S.glowCol, &S.outline, &S.outlineCol, &S.fill,
    &S.hue, &S.ownRgb,
    &S.enterFx, &S.exitFx, &S.motion, &S.motionAmt, &S.particles, &S.moment, &S.preset, &g_pick };
#define LOOK_N 18   // the look: without the last ones
#define TRY_N (int)(sizeof LOOK_INTS / sizeof *LOOK_INTS)
static int g_ownLook[LOOK_N];
static bool g_ownKept;

static void look_get(int *out) { for (int i = 0; i < TRY_N; i++) out[i] = *LOOK_INTS[i]; }
static void look_set(const int *in) { for (int i = 0; i < TRY_N; i++) *LOOK_INTS[i] = in[i]; }

// Puts one choice of a look setting on, nothing more: no save, no new font.
static void look_put(const Row *r, int v)
{
    *r->v = v;
    if (r->v != &g_pick) return;
    if (v < 0) {
        for (int i = 0; g_ownKept && i < LOOK_N; i++) *LOOK_INTS[i] = g_ownLook[i];
        S.preset = 0;
    } else if (v >= MYPRESET_COUNT) {
        S.preset = v - MYPRESET_COUNT + 1;
        for (int i = 0; i < LOOK_N - 2; i++) *LOOK_INTS[i] = i < 9 ? PRESETS[S.preset][i] : 0;
        S.outline = 2;
    }
}

static void own_look_keep(void)   // in settings.ini too, so it comes back after a restart
{
    if (S.preset) return;   // a ready-made one is on
    wchar_t t[LOOK_N * 12] = L"";
    bool same = g_ownKept;
    for (int i = 0; i < LOOK_N; i++) {
        same &= g_ownLook[i] == *LOOK_INTS[i];
        g_ownLook[i] = *LOOK_INTS[i];
        _snwprintf(t + wcslen(t), 12, i ? L",%d" : L"%d", g_ownLook[i]);
    }
    g_ownKept = true;
    if (!same) WritePrivateProfileStringW(L"SkyLyrics", L"OwnLook", t, g_ini);
}

static void own_look_read(void)   // once, at the start
{
    wchar_t t[LOOK_N * 12], *p = t, *end;
    GetPrivateProfileStringW(L"SkyLyrics", L"OwnLook", L"", t, LOOK_N * 12, g_ini);
    for (int i = 0; i < LOOK_N; i++, p = end + (*end == L',')) {
        const Row *r = row_for(LOOK_INTS[i]);
        int v = (int)wcstol(p, &end, 10);
        if (end == p) return;   // none, or cut short
        g_ownLook[i] = clampi(v, r ? r->lo : -1, r ? r->hi : 0xFFFFFF);   // no row: S.ownRgb
    }
    g_ownKept = true;
}

// Preset list entry that would do nothing: an empty slot, or "Custom" with no own look to go back to.
static bool pick_empty(int v) { return v < 0 ? S.preset && !g_ownKept : v < MYPRESET_COUNT && !g_slotUsed[v]; }

static signed char g_has[FONT_COUNT];   // 1 = the font is on this PC, -1 = it is not, 0 = not looked up yet
static bool font_gone(const Row *r, int v) { return r->v == &S.fontId && g_has[v] < 0; }

// Choosing a preset puts its look on; changing a look row by hand makes it "own settings".
static void row_changed(const Row *r)
{
    wchar_t m[96];
    g_saveAt = g_lastMs + 1000;
    if (r->v == &g_saveTo) {   // save everything as my preset N
        static int asked = -1;
        static double askedAt;
        int i = g_saveTo;
        g_saveTo = -1;
        if (i < 0) return;
        if (g_slotUsed[i] && (asked != i || g_lastMs - askedAt < 500 || g_lastMs - askedAt > 4000)) {   // a double click only asks
            asked = i;
            askedAt = g_lastMs;
            _snwprintf(m, 96, TR(L"Click Replace once more to overwrite preset %d", L"Kliknij „Zastąp” jeszcze raz, aby nadpisać preset %d"), i + 1);
            m[95] = 0;
            toast(m, g_lastMs);
            return;
        }
        asked = -1;
        if (!g_nameTyped) wcscpy(g_nameBuf, g_presetName[i]);   // no new name: it keeps its own
        g_nameTyped = false;
        if (g_pick < 0) own_look_keep();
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
        g_slotUsed[i] = my_preset_load(i);
        _snwprintf(m, 96, g_slotUsed[i] ? TR(L"My preset %d is on", L"Mój preset %d włączony") : TR(L"My preset %d is empty", L"Mój preset %d jest pusty"), i + 1);
        g_pick = g_slotUsed[i] ? i : S.preset ? S.preset + MYPRESET_COUNT - 1 : -1;
        if (g_slotUsed[i]) { wcscpy(g_nameBuf, g_presetName[i]); g_nameTyped = false; }
        m[95] = 0;
        toast(m, g_lastMs);
        return;
    }
    if (r->v == &g_pick) {   // a ready-made look, or back to the own one: only the look changes
        look_put(r, g_pick);
        return;
    }
    if (r->v == &g_nameRow || r->v == &g_hexRow) return;
    if (r->v == &g_quality || r->v == &g_zoom) return;
    if (r->v == &S.lang) { lang_apply(); g_shownIdx = -2; return; }
    if (r->v == &S.hue) { S.palette = PAL_OWN; S.ownRgb = hue_rgb(S.hue); }
    bool look = false;
    for (int i = 0; i < LOOK_N; i++) look |= LOOK_INTS[i] == r->v;
    if (r->v != &g_songOff && r->v != &S.offsetMs && r->v != &S.updates) by_hand(look);   // these three are in no preset
    if (r->v == &S.worldFollow || r->v == &S.worldDistance || r->v == &S.worldHeight ||
               r->v == &S.worldPlace || r->v == &S.worldSpread || r->v == &S.worldRun) {
        g_ancOk = false;   // "Stays in the world": placed again where you look now
        if (r->v == &S.worldFollow) g_prevOk = false;
        if (r->v == &S.worldPlace) g_shownIdx = g_lineIdx = -9;   // hung again, on its new side
    } else if (r->v == &S.wrap) {
        g_shownIdx = -2;   // draw the line again
    } else if (r->v == &g_songOff) {
        if (g_songKey[0]) g_songDirty = true; else g_songOff = 0;   // nothing playing: nothing to remember
    }
}

#include "controls.inc"

static void choice_label(const Row *r, int v, wchar_t *out, int cap)
{
    int i = v;
    if (r->v == &g_quality) _snwprintf(out, cap, L"%ls", i == 0 ? L"24" : i == 1 ? L"64" : L"128");
    else if (r->v == &S.updates) _snwprintf(out, cap, L"%ls", TR(UPDATE_SHORT_EN, UPDATE_SHORT_PL)[i]);
    else if (r->v == &S.lang) _snwprintf(out, cap, L"%ls", i == 0 ? L"Auto" : i == 1 ? TR(L"English", L"Angielski") : TR(L"Polish", L"Polski"));
    else {
        int keep = *r->v;   // row_value reads the setting's own int
        *r->v = v;
        row_value(r, out, cap);
        *r->v = keep;
    }
    out[cap - 1] = 0;
}

static const int *const NEW_ROWS[] = { &g_quality, &g_zoom };

static bool row_new(const Row *r)
{
    if (g_newsOpens > NEWS_OPENS || !r->v) return false;
    for (size_t i = 0; i < sizeof NEW_ROWS / sizeof *NEW_ROWS; i++) if (NEW_ROWS[i] == r->v) return true;
    return false;
}

static bool tab_new(int tab)
{
    for (size_t i = 0; i < sizeof ROWS / sizeof *ROWS; i++) if (tab == OPTIONS && ROWS[i].tab == 0 && row_new(&ROWS[i])) return true;
    return false;
}

#define NEW_DOT RGB(232, 72, 64)

// A row that has no effect with the other settings as they are: shown dimmed, with the reason.
static const wchar_t *row_idle(const Row *r)
{
    if (S.mode == MODE_OFF && (r->v == &S.lobby || r->v == &S.lobbyLook || r->v == &S.offsetMs ||
        ((r->v == &S.nextLine || r->v == &S.screenSize) && g_menuTab == HOME && !g_search[0])))
        return TR(L"Lyrics are off.", L"Tekst jest wyłączony.");
    if (r->tab == 2 && r->kind != K_HEADER && S.mode != MODE_SKY)
        return TR(L"Works only when the lyrics are In the sky.", L"Działa tylko, gdy tekst jest Na niebie.");
    if (r->tab == 3 && r->kind != K_HEADER && S.mode != MODE_WORLD)
        return TR(L"Works only when the lyrics are Around you.", L"Działa tylko, gdy tekst jest Przy graczu.");
    if (r->tab == 4 && r->kind != K_HEADER && S.mode != MODE_SCREEN && !menu_uses_screen())
        return TR(L"Works only when the lyrics are On screen, or Look in the main menu is Like in the game.",
                  L"Działa tylko, gdy tekst jest Na ekranie albo Wygląd w menu głównym to Jak w grze.");
    if (r->v == &g_songOff && !g_songKey[0])
        return TR(L"Nothing is playing now.", L"Teraz nic nie gra.");
    if (r->tab == 5 && r->kind != K_HEADER && r->v != &S.widget && !S.widget)
        return TR(L"Turn on the song panel first.", L"Najpierw włącz panel piosenki.");
    if (r->v == &S.widgetCover && S.widgetLayout == WLAY_COVER)
        return TR(L"Cover only always shows the cover.", L"Sama okładka zawsze ją pokazuje.");
    if (r->v == &S.widgetShape && !S.widgetCover && S.widgetLayout != WLAY_COVER)
        return TR(L"Turn on Album cover first.", L"Najpierw włącz Okładkę.");
    if (r->v == &S.widgetEq && S.widgetLayout == WLAY_COVER)
        return TR(L"Cover only has no equaliser.", L"Sama okładka nie ma słupków.");
    if (r->v == &S.lobbyLook && !S.lobby)
        return TR(L"First turn on Lyrics in the main menu too.", L"Najpierw włącz Tekst także w menu głównym.");
    if (r->v == &S.bgOpacity && !S.background)
        return TR(L"Turn on Background behind the text first.", L"Najpierw włącz Tło za tekstem.");
    if (r->v == &S.wrap && S.style >= WORD_FIRST)
        return TR(L"Word styles always keep one row.", L"Style słów zawsze mają jeden wiersz.");
    if (r->v == &S.skyBrightness && S.mode == MODE_SCREEN)
        return TR(L"Not used on the screen.", L"Nie dotyczy ekranu.");
    if (r->v == &S.worldRun && S.worldPlace != 1 && S.worldPlace != 5)
        return TR(L"Only when the sides take turns.", L"Tylko gdy strony się zmieniają.");
    if (r->v == &S.fontWeight && ((S.fontId >= 11 && S.fontId <= FONT_PIXEL) || S.fontId == FONT_COUNT - 1))
        return TR(L"This font has one weight.", L"Ta czcionka ma jedną grubość.");   // Lexend, Noto Sans, Pixel, Segoe UI Black
    if ((r->v == &S.palette || r->v == &S.hue || r->v == &g_hexRow) && (S.style == 5 || S.style == 13))
        return TR(L"This style colours the line itself. Colours still change the next line, the glow and the particles.",
                  L"Ten styl sam koloruje linijkę. Kolory zmieniają tu następną linijkę, poświatę i cząsteczki.");
    if ((r->v == &S.palette || r->v == &S.hue || r->v == &g_hexRow) && S.fill == FILL_LINE)
        return TR(L"Colour fill: New colour every line picks the colours.", L"Rozłożenie koloru: Nowy kolor co linijkę wybiera kolory.");
    if (r->v == &S.motionAmt && !S.motion)
        return TR(L"Pick a Motion first.", L"Najpierw wybierz Ruch.");
    if ((r->v == &S.motion || r->v == &S.motionAmt) && S.motion == MOTION_WAVE && S.style == 3)
        return TR(L"The Wave style already waves.", L"Styl Fala już faluje.");
    if (r->v == &S.exitFx && (S.style == 14 || (S.style >= 19 && S.style <= 22)))   // as in frame()
        return TR(L"This style changes its lines in its own way.", L"Ten styl sam zmienia linijki.");
    if ((r->v == &S.outline || r->v == &S.outlineCol) && S.style == 12)
        return TR(L"The Shadow style has no outline.", L"Styl Cień nie ma obrysu.");
    if ((r->v == &S.glow || r->v == &S.glowCol || r->v == &S.outline || r->v == &S.outlineCol) && S.style == 7)
        return TR(L"The Neon style has its own glow and edge.", L"Styl Neon ma własną poświatę i krawędź.");
    if (r->v == &S.glow && S.style == 1)
        return TR(L"The Glow style always glows fully.", L"Styl Poświata zawsze świeci w pełni.");
    if (r->v == &S.glowCol && !S.glow && S.style != 1)
        return TR(L"Turn up Glow first.", L"Najpierw zwiększ Poświatę.");
    if (r->v == &S.outlineCol && !S.outline)
        return TR(L"Outline is off.", L"Obrys jest wyłączony.");
    if (r->v == &S.fill && S.fill && (S.style == 5 || S.style == 13 || (S.fill != FILL_LINE &&
        (S.palette == PAL_RAINBOW || S.style == 2 || S.style == 6 || S.style == 8))))
        return TR(L"This style or Rainbow words paint the text themselves; the gradient shows with the others.",
                  L"Ten styl albo Tęcza słów malują tekst po swojemu; gradient widać przy innych.");
    if (r->v == &S.exitFx && S.mode == MODE_WORLD && S.worldFollow == FOLLOW_WORLD)
        return TR(L"Stays in the world: the old line fades at its own spot.", L"Zostaje w świecie: stara linijka gaśnie na swoim miejscu.");
    if (r->v == &S.worldSpread && S.worldPlace == 0)
        return TR(L"Only for placements to the side.", L"Tylko dla tekstu z boku.");
    if (r->v == &S.worldFollowSpeed && S.worldFollow != 1)
        return TR(L"Only for Glides after you.", L"Tylko dla: Płynie za tobą.");
    if (r->v == &S.worldOld && S.worldFollow != FOLLOW_WORLD)
        return TR(L"Only for Stays in the world.", L"Tylko dla: Zostaje w świecie.");
    if (r->v == &S.worldKeep && (S.worldFollow == 0 || S.worldFollow == FOLLOW_WORLD))
        return TR(L"Not used with this way of following.", L"Nie działa przy tym sposobie podążania.");
    return NULL;
}

// ---- Trying on: a look tile that is pointed at shows on the line at once and goes away with the
// pointer. Nothing is saved: the player's own values wait in g_tryKeep.
static const Row *g_tryRow;
static int g_tryVal, g_tryKeep[TRY_N];
static wchar_t g_tryFont[64];

// The look changed: other letters are drawn again; play = a new style, entrance, exit or moment shows at once.
static void line_leaves(double now);
static bool g_burst;   // the moment effect plays in this frame
static void look_shown(const int *was, bool play, double now)
{
    static int *const LETTERS[] = { &S.style, &S.fontId, &S.fontWeight, &S.caps, &S.italic, &S.spacing };
    bool letters = false;
    for (int i = 0; i < TRY_N; i++) {
        const int *v = LOOK_INTS[i];
        if (*v == was[i]) continue;
        for (int k = 0; k < 6; k++) letters |= LETTERS[k] == v;
        if (play && v == &S.exitFx) line_leaves(now);
        if (play && (v == &S.style || v == &S.enterFx || v == &S.exitFx)) g_fadeStart = now;
        if (play && v == &S.moment) g_burst = true;
    }
    if (letters) font_reset();
}

static bool can_try(const Row *r, int v)
{
    if (r->v == &g_pick) return (v < 0 || v >= MYPRESET_COUNT) && !pick_empty(v);   // a saved one is a whole file
    if (font_gone(r, v)) return false;
    for (int i = 0; i < TRY_N; i++) if (LOOK_INTS[i] == r->v) return true;
    return false;
}

static void try_off(double now)
{
    if (!g_tryRow) return;
    int was[TRY_N];
    look_get(was);
    look_set(g_tryKeep);
    g_tryRow = NULL;
    look_shown(was, false, now);
    wcscpy(S.font, g_tryFont);   // the ini may name a font that is not on the list
    g_menuDirty = true;
}

static void try_on(const Row *r, int v, double now)
{
    if (g_tryRow == r && g_tryVal == v) return;
    int was[TRY_N];
    look_get(was);
    if (g_tryRow) look_set(g_tryKeep);
    else { look_get(g_tryKeep); wcscpy(g_tryFont, S.font); }
    g_tryRow = r;
    g_tryVal = v;
    look_put(r, v);
    look_shown(was, true, now);
    g_menuDirty = true;
}

static void look_swap(void)   // the player's own values in, and out again: the tiles show what is really set
{
    for (int i = 0; g_tryRow && i < TRY_N; i++) { int v = *LOOK_INTS[i]; *LOOK_INTS[i] = g_tryKeep[i]; g_tryKeep[i] = v; }
}

// ---- Every change the player makes goes through here.
static void row_set(const Row *r, int v, double now)
{
    int was[TRY_N];
    try_off(now);
    if (r->v == &g_pick && g_pick < 0) own_look_keep();
    look_get(was);
    *r->v = v;
    row_changed(r);
    look_shown(was, true, now);
    g_menuDirty = true;
}

static void pick(const Row *r, int v, double now)   // one of the choices
{
    try_off(now);
    if (font_gone(r, v) || (r->v == &g_pick && pick_empty(v))) return;
    if (v != *r->v || (r->v == &g_pick && v >= 0 && v < MYPRESET_COUNT)) row_set(r, v, now);   // a saved preset is always put on again: a key may have changed something
}

// Where a value stands on its slider, 0..1, and back. Timing: fine steps in the middle, big ones at the ends.
static bool slide_curved(const Row *r) { return r->v == &S.offsetMs || r->v == &g_songOff; }
static float slide_k(const Row *r)
{
    if (!slide_curved(r)) return (*r->v - r->lo) / (float)(r->hi - r->lo);
    float t = sqrtf(abs(*r->v) / (float)r->hi) / 2;
    return *r->v < 0 ? 0.5f - t : 0.5f + t;
}

static int slide_v(const Row *r, float k)
{
    float t = 2 * clamp01(k) - 1, v = slide_curved(r) ? t * fabsf(t) * r->hi : r->lo + clamp01(k) * (r->hi - r->lo);
    return clampi(r->lo + (int)((v - r->lo) / r->step + 0.5f) * r->step, r->lo, r->hi);
}

static void row_step(const Row *r, int by, double now)   // by = steps, + or -
{
    try_off(now);
    int v = clampi(*r->v + by * r->step, r->lo, r->hi);
    if (v != *r->v) row_set(r, v, now);
}

#include "pictures.inc"
#include "pages.inc"
#include "draw.inc"
#include "input.inc"
