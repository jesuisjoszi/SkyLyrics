// ---------------------------------------------------------------- menu
// Window with a search box, tabs (rounded tiles), a scrolling list of settings (sliders,
// switches, choices) and a live preview box (the text is drawn into it by the shader).
// Mouse and keyboard: while it is open, input.c takes the SDL input away from the game.
#include "rows.inc"

#define ROW_COUNT ((int)(sizeof ROWS / sizeof ROWS[0]))
// Source groups keep their original IDs for preset rules and global search.
static const wchar_t *GROUP_EN[] = { L"Settings", L"Look", L"Sky", L"Around you", L"Screen", L"Player" };
static const wchar_t *GROUP_PL[] = { L"Ustawienia", L"Wygląd", L"Niebo", L"Przy graczu", L"Ekran", L"Odtwarzacz" };
enum { HOME, LOOK, POSITION, PLAYER, OPTIONS, TAB_COUNT };
static const wchar_t *TAB_EN[] = { L"Start", L"Look", L"Position", L"Player", L"Settings" };
static const wchar_t *TAB_PL[] = { L"Start", L"Wygląd", L"Położenie", L"Odtwarzacz", L"Ustawienia" };
static const wchar_t *TAB_ICON[] = { L"\xE80F", L"\xE790", L"\xE707", L"\xE8D6", L"\xE713" };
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

static const wchar_t *row_idle(const Row *r);
static const Row *g_section;
static const Row *row_for(const int *field)
{
    for (int i = 0; i < ROW_COUNT; ++i) if (ROWS[i].v == field) return ROWS + i;
    return NULL;
}

static int menu_items(const Row **out)
{
    int n = 0;
    if (!g_search[0] && g_menuTab == HOME) {
        out[n++] = row_for(&S.mode);
        out[n++] = row_for(&g_pick);
        if (S.mode != MODE_OFF) {
            out[n++] = row_for(S.mode == MODE_SKY ? &S.skySize : S.mode == MODE_WORLD ? &S.worldSize : &S.screenSize);
            out[n++] = row_for(&S.offsetMs);
            out[n++] = row_for(&S.nextLine);
        }
        out[n++] = row_for(&S.widget);
        return n;
    }
    if (!g_search[0] && g_menuTab == POSITION) out[n++] = row_for(&S.mode);
    const Row *section = NULL;
    for (int i = 0; i < ROW_COUNT; i++) {
        const Row *r = ROWS + i;
        bool head = r->kind == K_HEADER;
        if (head) section = r;
        if (g_search[0]) {
            if (!head && (contains_ci(r->pl, g_search) || contains_ci(r->en, g_search) ||
                contains_ci(GROUP_PL[r->tab], g_search) || contains_ci(GROUP_EN[r->tab], g_search) ||
                (section && (contains_ci(section->pl, g_search) || contains_ci(section->en, g_search))) ||
                (r->tab >= 2 && r->tab <= 4 && (contains_ci(TAB_PL[POSITION], g_search) || contains_ci(TAB_EN[POSITION], g_search)))))
                out[n++] = r;
            continue;
        }
        if (g_menuTab == LOOK && r->tab == 1) {
            // Neon supplies its own glow and outline. Skip the entire empty group.
            if (section && section + 1 < ROWS + ROW_COUNT && section[1].v == &S.glow && S.style == 7) continue;
            if (head || (section == g_section && (!row_idle(r) || r->v == &S.fill))) out[n++] = r;
        } else if (g_menuTab == POSITION && r->tab >= 2 && r->tab <= 4 && r->tab == S.mode + 2) {
            if (head || !row_idle(r)) out[n++] = r;
        } else if (g_menuTab == PLAYER && r->tab == 5) {
            if (head ? (S.widget || !n) : !row_idle(r)) out[n++] = r;
        } else if (g_menuTab == OPTIONS && r->tab == 0 && r->v != &S.mode && r->v != &S.offsetMs) {
            if (head || !row_idle(r)) out[n++] = r;
        }
    }
    return n;
}

static bool selectable(const Row *r) { return r->kind != K_HEADER || g_menuTab == LOOK; }
static void clamp_scroll(int n);
static void ensure_visible(int n);
static void focus_row(const Row *r)
{
    const Row *items[ROW_COUNT];
    int n = menu_items(items);
    int previous = g_menuSel;
    g_menuSel = -1;
    for (int i = 0; i < n; ++i) if (items[i] == r) { g_menuSel = i; break; }
    if (previous != g_menuSel) g_hover = -1;
    ensure_visible(n);
}

static void toggle_section(const Row *r)
{
    g_section = g_section == r ? NULL : r;
    const Row *items[ROW_COUNT];
    int n = menu_items(items);
    g_hover = g_dragRow = g_drop = -1;
    for (int i = 0; i < n; ++i) if (items[i] == r) {
        g_menuSel = i;
        g_scroll = i * ROW_H;
        break;
    }
    clamp_scroll(n);
    g_menuDirty = true;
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
        if (v < 0) _snwprintf(out, cap, L"%ls", TR(L"Custom", L"Własny"));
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
    if (r->v == &g_quality || r->v == &g_zoom) return;
    if (r->v == &S.lang) { lang_apply(); g_shownIdx = -2; return; }
    if (r->v == &S.hue) { S.palette = PAL_OWN; S.ownRgb = hue_rgb(S.hue); }
    if (r->v != &g_songOff && r->v != &S.offsetMs && r->v != &S.updates &&
        (g_pick < MYPRESET_COUNT || r->tab == 1)) g_pick = -1;   // changed by hand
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
    if (v != *r->v) { *r->v = v; row_changed(r); g_menuDirty = true; }
}

#include "controls.inc"

static void seg_label(const Row *r, int i, wchar_t *out, int cap)
{
    if (r->v == &g_quality) _snwprintf(out, cap, L"%ls", i == 0 ? L"24" : i == 1 ? L"64" : L"128");
    else if (r->v == &S.updates) _snwprintf(out, cap, L"%ls", TR(UPDATE_SHORT_EN, UPDATE_SHORT_PL)[i]);
    else if (r->v == &S.lang) _snwprintf(out, cap, L"%ls", i == 0 ? L"Auto" : i == 1 ? TR(L"English", L"Angielski") : TR(L"Polish", L"Polski"));
    else _snwprintf(out, cap, L"%d", i + 1);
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
    if (r->tab == 2 && r->kind != K_HEADER && S.mode != MODE_SKY)
        return TR(L"Used only when Show lyrics is In the sky.", L"Działa tylko, gdy Położenie tekstu = Na niebie.");
    if (r->tab == 3 && r->kind != K_HEADER && S.mode != MODE_WORLD)
        return TR(L"Used only when Show lyrics is Around you.", L"Działa tylko, gdy Położenie tekstu = Przy graczu.");
    if (r->tab == 4 && r->kind != K_HEADER && S.mode != MODE_SCREEN && !S.lobby)
        return TR(L"Used only when Show lyrics is On screen, and in the main menu.", L"Działa tylko, gdy Położenie tekstu = Na ekranie, oraz w menu głównym.");
    if (r->tab == 5 && r->kind != K_HEADER && r->v != &S.widget && !S.widget)
        return TR(L"Enable the player first.", L"Najpierw włącz odtwarzacz.");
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
    focus_row(r);
    if (S.style != oldStyle) g_fadeStart = now;   // replay entry effects of the new style
}

static void menu_render(float s)
{
    if (!g_ready || !canvas_init(&g_uiCanvas, UI_MAX_W, UI_MAX_H)) return;
    ui_fonts(s);
    ui_begin((int)(MENU_W * s + 0.5f), (int)(MENU_H * s + 0.5f), s);
    const COLORREF GOLD = RGB(230, 181, 102), INK = RGB(36, 26, 16), WHITE = RGB(255, 255, 255), BLACK = RGB(0, 0, 0),
        TEXT = RGB(244, 236, 222), SUB = RGB(186, 174, 158), MUTED = RGB(169, 158, 143), WARM = RGB(255, 214, 150);

    // Nearly opaque so world lyrics cannot compete with the controls
    ui_box(0, 0, MENU_W, MENU_H, 20, 0, RGB(23, 21, 19), 246, true);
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
        COLORREF c = on ? GOLD : TEXT;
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
    clamp_scroll(n);
    if (g_menuSel >= n) g_menuSel = n - 1;
    COLORREF tc = GOLD;
    ui_clip(LIST_Y, LIST_Y + LIST_H);
    if (!n) ui_text(F_ROW, TR(L"Nothing matches", L"Brak wyników"), COL_X0, LIST_Y, COL_X1, LIST_Y + ROW_H, MUTED, 255,
        DT_CENTER | DT_VCENTER);
    for (int i = 0; i < n; i++) {
        const Row *r = rows[i];
        float y0 = LIST_Y + i * ROW_H - g_scroll, y1 = y0 + ROW_H - 4, my = (y0 + y1) / 2;
        if (y1 < LIST_Y || y0 > LIST_Y + LIST_H) continue;
        if (r->kind == K_HEADER && g_menuTab == LOOK) {
            bool open = r == g_section, active = i == g_menuSel || i == g_hover;
            ui_rect(COL_X0, y0, COL_X1, y1, 9, 0, open ? GOLD : WHITE, active ? 30 : open ? 22 : 9);
            if (i == g_menuSel) ui_rect(COL_X0, y0, COL_X1, y1, 9, 1, GOLD, 200);
            ui_text(F_ROWB, TR(r->en, r->pl), COL_X0 + 16, y0, CTRL_X1 - 36, y1, open ? GOLD : TEXT, 255, DT_VCENTER);
            ui_text(F_ICONS, open ? L"\xE70E" : L"\xE70D", CTRL_X1 - 34, y0, CTRL_X1 - 6, y1, GOLD, 255, DT_CENTER | DT_VCENTER);
            continue;
        }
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
            _snwprintf(pre, 48, L"%ls  ›  ", TR(GROUP_EN, GROUP_PL)[r->tab]);
            pre[47] = 0;
            ui_text(F_ROW, pre, lx, y0, CTRL_X0 - 12, y1, GOLD, 220, DT_VCENTER);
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
    if (g_menuTab == HOME && !g_search[0]) {
        ui_text(F_HEAD, TR(L"Quick looks", L"Szybki wybór wyglądu"), COL_X0 + 12, 439, COL_X1, 472, GOLD, 255, DT_VCENTER);
        for (int j = 0; j < PRESET_COUNT - 1; ++j) {
            float x = COL_X0 + (j % 4) * 152, y = 476 + (j / 4) * 57;
            const float *pal = PALETTES[PRESETS[j + 1][1]];
            bool active = g_pick == MYPRESET_COUNT + j;
            ui_rect(x, y, x + 145, y + 49, 10, 0, active ? GOLD : WHITE, active ? 30 : 12);
            if (active) ui_rect(x, y, x + 145, y + 49, 10, 1, GOLD, 220);
            for (int k = 0; k < 2; ++k, pal += 3) {
                COLORREF color = RGB((int)(255 * pal[0]), (int)(255 * pal[1]), (int)(255 * pal[2]));
                ui_rect(x + 11, y + 12 + k * 14, x + 27, y + 23 + k * 14, 4, 0, color, 255);
            }
            ui_text(F_SMALLB, TR(PRESET_EN, PRESET_PL)[j + 1], x + 34, y, x + 141, y + 49, TEXT, 255, DT_VCENTER);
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
        const wchar_t *tip = TR(L"Point at a setting for help. Type to search all settings.",
                                L"Wskaż opcję, aby zobaczyć opis. Zacznij pisać, aby przeszukać wszystkie ustawienia.");
        if (!g_search[0] && g_menuTab == LOOK)
            tip = TR(L"Click a section or press Enter to expand it. Search also finds hidden options.",
                     L"Kliknij sekcję lub naciśnij Enter, aby ją rozwinąć. Wyszukiwarka znajdzie też ukryte opcje.");
        else if (!g_search[0] && g_menuTab == HOME)
            tip = TR(L"Choose where the lyrics appear, then try a colour card. Fine-tune the result in Look and Position.",
                     L"Wybierz położenie tekstu i kliknij kartę z kolorami. Szczegóły dopracujesz w zakładkach Wygląd i Położenie.");
        ui_wrap(F_SMALL, tip,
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

#include "input.inc"
