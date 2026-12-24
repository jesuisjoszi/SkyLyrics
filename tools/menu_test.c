// The in-game menu: what a player does with the mouse and the keys, and what the window looks like.
// Needs no game, GL or player. Runs in a fresh folder, never with the player's settings.
#include "../src/skylyrics.h"
static void text_seen(HFONT f, const wchar_t *t, float room);
#define UI_CUT(f, t, room) text_seen(f, t, room)

static char g_clip[700];   // the clipboard
static char *clip_get(void) { return g_clip; }
static bool clip_set(const char *t) { return strcpy(g_clip, t) != NULL; }
static void clip_free(void *p) { (void)p; }
static FARPROC sdl_proc(HMODULE m, const char *name)
{
    (void)m;
    return !strcmp(name, "SDL_GetClipboardText") ? (FARPROC)(void *)clip_get : !strcmp(name, "SDL_SetClipboardText") ? (FARPROC)(void *)clip_set :
        !strcmp(name, "SDL_free") ? (FARPROC)(void *)clip_free : NULL;
}
#define GetProcAddress sdl_proc
#include "../src/proxy.c"
#undef GetProcAddress
#undef NDEBUG
#include <assert.h>

// ---- helpers
static int g_cut;
static void text_seen(HFONT f, const wchar_t *t, float room)
{
    static wchar_t told[64][128];
    if (ui_textw(f, t) > room + 0.01f) {
        int i = 0;
        while (i < g_cut && i < 64 && wcsncmp(told[i], t, 127)) i++;
        if (i == g_cut && i < 64) {
            char s[700];
            wcsncpy(told[g_cut++], t, 127);
            WideCharToMultiByte(CP_UTF8, 0, t, -1, s, sizeof s, NULL, NULL);
            printf("does not fit (%.0f in %.0f, scale %.2f, tab %d/%d): %s\n", ui_textw(f, t), room, U.s, g_menuTab, g_lookTab, s);
        }
    }
}

static bool same(Settings a, Settings b)   // what stands behind the end of the font's name does not count
{
    size_t n = wcslen(a.font);
    if (wcscmp(a.font, b.font)) return false;
    memset(a.font + n, 0, sizeof a.font - n * sizeof *a.font);
    memset(b.font + n, 0, sizeof b.font - n * sizeof *b.font);
    return !memcmp(&a, &b, sizeof a);
}

enum { ANY = -99 };
static const Cell *find(int kind, const int *v, int opt)
{
    layout();
    for (int i = 0; i < g_cells; i++) {
        const Cell *c = &g_cell[i];
        if (c->kind == kind && (c->r ? c->r->v : NULL) == v && (opt == ANY || c->opt == opt)) return c;
    }
    return NULL;
}

static void mouse(int type, float x, float y)   // in menu units
{
    InEvent e = { type, g_mX0 + x * g_mScale, g_mY0 + y * g_mScale, 1 };
    menu_mouse(&e, g_lastMs);
}

static void wait(double ms)   // the menu goes on for that long, 60 frames a second
{
    for (double end = g_lastMs + ms; g_lastMs < end;) { g_lastMs += 16; menu_tick(g_lastMs, 0.016); }
}

static void point(int kind, const int *v, int opt)
{
    const Cell *c = find(kind, v, opt);
    assert(c);
    mouse(IN_MOVE, (c->x0 + c->x1) / 2, (c->y0 + c->y1) / 2);
}

static void press(int kind, const int *v, int opt)   // at once
{
    point(kind, v, opt);
    const Cell *c = find(kind, v, opt);
    float x = (c->x0 + c->x1) / 2, y = (c->y0 + c->y1) / 2;
    mouse(IN_DOWN, x, y);
    mouse(IN_UP, x, y);
}

static void click(int kind, const int *v, int opt) { g_lastMs += 1000; press(kind, v, opt); }
static void set(int *v, int to) { row_set(row_for(v), to, g_lastMs); }

static void type(const wchar_t *t) { for (; *t; t++) menu_char(*t); }
static void key(int sc) { g_lastMs += 100; menu_key(sc, 1, g_lastMs); }
enum { ENTER = 40, ESC = 41, BACK = 42, RIGHT = 79, LEFT, DOWN, UP };

static void open_page(int tab, int sub) { open_tab(tab, sub); g_hot = g_focus = (CellId){ 0 }; g_keys = false; }

// Every page there is; false after the last one.
#define PAGES 16
static bool page(int i)
{
    static const wchar_t *const FIND[2] = { L"a", L"qqq" };
    if (i >= PAGES) return false;
    open_page(i < 1 ? HOME : i < 8 ? LOOK : i < 12 ? POSITION : i < 13 ? PLAYER : OPTIONS, i > 0 && i < 8 ? i - 1 : -1);
    if (i > 7 && i < 12) S.mode = i - 8;
    if (i > 13) wcscpy(g_search, FIND[i - 14]);
    layout();
    return true;
}

// ---- the mouse
static void hands(void)
{
    int n = 0;
    open_page(HOME, -1);
    for (S.mode = 0; S.mode < MODE_COUNT; S.mode++) {   // no holes in Start: every place has the same things there
        layout();
        assert(!n || n == g_cells);
        n = g_cells;
    }
    S.mode = MODE_SKY;

    const Cell *c = find(C_SLIDER, &S.offsetMs, ANY);
    S.offsetMs = 0;
    mouse(IN_DOWN, c->x1 - 5, c->y0 + 8);     // the number beside the slider is not the slider
    mouse(IN_UP, c->x1 - 5, c->y0 + 8);
    assert(S.offsetMs == 0);
    mouse(IN_DOWN, c->x1 - 5, c->y0 + 33);
    assert(S.offsetMs == 5000);
    mouse(IN_MOVE, (c->x0 + c->x1) / 2, 5);   // it goes along while the button is down, also outside of it
    assert(S.offsetMs == 0);
    mouse(IN_UP, (c->x0 + c->x1) / 2, 5);
    mouse(IN_MOVE, c->x0 + 20, c->y0 + 33);
    assert(S.offsetMs == 0);

    click(C_TOGGLE, &S.widget, ANY);
    int panel = S.widget;
    click(C_TOGGLE, &S.widget, ANY);
    assert(S.widget == !panel);
    click(C_TILE, &S.mode, MODE_WORLD);
    assert(S.mode == MODE_WORLD);
    click(C_TILE, &S.mode, MODE_SKY);

    click(C_STEP, &g_songOff, -1);            // no song: nothing to remember
    assert(!g_songOff);
    wcscpy(g_songKey, L"s1");
    click(C_STEP, &g_songOff, 1);
    assert(g_songOff == 50);
    c = find(C_STEP, &g_songOff, 1);          // held down it goes on by itself
    mouse(IN_DOWN, c->x0 + 9, c->y0 + 9);
    wait(1100);
    mouse(IN_UP, c->x0 + 9, c->y0 + 9);
    int off = g_songOff;
    assert(off >= 400 && off <= 700);
    wait(500);
    assert(g_songOff == off);
    g_songOff = 0;

    c = find(C_CLOSE, NULL, ANY);             // the window goes with the mouse, held at its top
    mouse(IN_DOWN, 300, 100);
    InEvent e = { IN_MOVE, g_mX0 + 340 * g_mScale, g_mY0 + 130 * g_mScale, 0 };
    menu_mouse(&e, g_lastMs);
    assert(g_dragWin && fabsf(g_menuPX - (g_mX0 + 40 * g_mScale)) < 1 && fabsf(g_menuPY - (g_mY0 + 30 * g_mScale)) < 1);
    mouse(IN_UP, 340, 130);
    assert(!g_dragWin);

    open_page(PLAYER, -1);                    // the song panel: where it was dragged stays a place to come back to
    S.widgetCorner = 1; S.widgetX = S.widgetY = 0;
    assert(!find(C_TILE, &S.widgetCorner, 4));
    g_wW = 200; g_wH = 80; g_wX0 = 1700; g_wY0 = 20; g_scrW = 1920; g_scrH = 1080;
    S.preset = 0; g_pick = 2;
    InEvent w = { IN_DOWN, 1710, 30, 1 };
    menu_mouse(&w, g_lastMs);
    w.type = IN_MOVE; w.x = 1610; w.y = 230;
    menu_mouse(&w, g_lastMs);
    assert(S.widgetCorner == 4 && S.widgetX == 930 && S.widgetY == 220 && g_pick == -1 && g_saveAt > g_lastMs);   // no saved preset any more
    w.type = IN_UP;
    menu_mouse(&w, g_lastMs);
    assert(!g_dragWid && !find(C_TILE, &S.widgetCorner, 4));
    click(C_TILE, &S.widgetCorner, 0);
    assert(S.widgetCorner == 0);
    click(C_TILE, &S.widgetCorner, 4);
    assert(S.widgetCorner == 4 && S.widgetX == 930);
    S.widgetCorner = 0; S.widgetX = S.widgetY = 0; g_wW = 0;
}

// ---- looks: trying on, the own look, presets, colour codes
static void looks(void)
{
    Settings own;
    open_page(HOME, -1);
    S.style = 16; S.palette = PAL_OWN; S.ownRgb = 0x123456; S.glow = 40; S.fontId = 3; S.preset = 0;   // an own look
    wcscpy(S.font, FONTS[3]);
    g_pick = -1;
    own = S;

    const int neon = MYPRESET_COUNT + 1, video = neon + 1;
    point(C_TILE, &g_pick, neon);             // pointed at: tried on after a moment, away: gone again
    assert(!g_tryRow);
    wait(150);
    assert(g_tryRow && S.style != 16);
    point(C_TILE, &g_pick, video);
    wait(150);
    assert(S.preset == 3 && g_pick == video);
    mouse(IN_MOVE, 5, 400);
    wait(150);
    assert(!g_tryRow && g_pick == -1 && same(own, S));
    point(C_TILE, &g_pick, neon);
    wait(150);
    menu_close();                             // closed while trying: only the own look is saved
    settings_read();
    assert(same(own, S));
    menu_open();

    click(C_TILE, &g_pick, neon);             // two ready-made looks, then the own one again
    click(C_TILE, &g_pick, video);
    assert(g_pick == video && S.preset == 3 && S.style != 16 && !S.glow);
    point(C_TILE, &g_pick, -1);
    wait(150);
    assert(S.style == 16 && g_tryRow);
    click(C_TILE, &g_pick, -1);
    assert(g_pick == -1 && !S.preset && S.style == 16 && S.palette == PAL_OWN && S.ownRgb == 0x123456 && S.glow == 40 && S.fontId == 3);

    click(C_TILE, &g_pick, neon);             // the own look comes back after a new start of the game too
    memset(g_ownLook, 0, sizeof g_ownLook);
    g_ownKept = false;
    settings_save();
    settings_read();
    own_look_read();
    assert(S.preset == 2 && g_pick == neon && g_ownKept && !pick_empty(-1));
    set(&S.particles, 3);                     // what is not the look leaves the ready-made one on, the look itself does not
    set(&S.enterFx, 2);
    set(&S.skyElevation, 40);
    assert(S.preset == 2 && g_pick == neon);
    click(C_TILE, &g_pick, -1);
    assert(g_pick == -1 && S.style == 16 && S.ownRgb == 0x123456 && S.glow == 40);
    click(C_TILE, &g_pick, neon);
    set(&S.italic, 1);
    assert(!S.preset && g_pick == -1);
    WritePrivateProfileStringW(L"SkyLyrics", L"OwnLook", L"3,2,1", g_ini);   // cut short: not used
    g_ownKept = false;
    own_look_read();
    assert(!g_ownKept);

    int no = 1;                               // a switch turns the player's own value, not the one that is being tried on
    while (PRESETS[no][2]) no++;
    S.nextLine = 1;
    point(C_TILE, &g_pick, MYPRESET_COUNT + no - 1);
    wait(150);
    assert(g_tryRow && !S.nextLine);
    press(C_TOGGLE, &S.nextLine, ANY);
    assert(!g_tryRow && !S.nextLine);
    look_set((int[TRY_N]){ 0 });
    S.style = 16;

    open_page(LOOK, PRESETS_PAGE);
    click(C_FIELD, &g_nameRow, ANY);
    type(L"Wieczór");
    click(C_BUTTON, &g_saveTo, 1);            // an empty place: saved at once
    assert(g_slotUsed[1] && !wcscmp(g_presetName[1], L"Wieczór") && g_pick == 1);
    S.style = 5;
    g_nameBuf[0] = 0;                         // as after a new start of the game
    g_lastMs += 10000;
    click(C_BUTTON, &g_saveTo, 1);            // a used one asks first, a double click too
    g_lastMs += 200;
    press(C_BUTTON, &g_saveTo, 1);
    assert(my_preset_load(1) && S.style == 16);
    S.style = 5;
    click(C_BUTTON, &g_saveTo, 1);
    assert(my_preset_load(1) && S.style == 5 && !wcscmp(g_presetName[1], L"Wieczór"));
    click(C_FIELD, &g_nameRow, ANY);
    type(L"2");
    click(C_BUTTON, &g_saveTo, 2);            // saving under a new name leaves the other one's name alone
    assert(!wcscmp(g_presetName[2], L"Wieczór2") && !wcscmp(g_presetName[1], L"Wieczór"));
    S.style = 9;
    click(C_TILE, &g_pick, 1);
    assert(g_pick == 1 && S.style == 5);
    click(C_BUTTON, &g_saveTo, 3);
    click(C_BUTTON, &g_saveTo, 0);
    click(C_BUTTON, &g_saveTo, 4);            // all full: every one can be put on and replaced
    for (int i = 0; i < MYPRESET_COUNT; i++) {
        click(C_TILE, &g_pick, i);
        assert(g_pick == i && find(C_BUTTON, &g_saveTo, i));
    }

    char code[CODE_TEXT];                     // a code pasted into the field
    S.style = 21;
    S.mode = MODE_SCREEN;
    preset_code_make(code);
    S.style = 2;
    S.mode = MODE_SKY;
    click(C_FIELD, &g_codeRow, ANY);
    for (const char *p = code; *p; p++) menu_char((wchar_t)*p);
    key(ENTER);
    assert(S.style == 21 && S.mode == MODE_SCREEN && !g_codeBuf[0]);
    S.style = 2;
    S.mode = MODE_SKY;
    click(C_FIELD, &g_codeRow, ANY);
    for (const char *p = code; *p; p++) menu_char((wchar_t)*p);
    click(C_SUB, NULL, STYLE_PAGE);           // looking around first changes nothing
    click(C_SUB, NULL, PRESETS_PAGE);
    assert(S.style == 2 && S.mode == MODE_SKY && g_codeBuf[0]);
    click(C_BUTTON, &g_codeRow, ANY);         // Use code
    assert(S.style == 21 && S.mode == MODE_SCREEN && !g_codeBuf[0]);
    S.style = 2;
    S.mode = MODE_SKY;
    strcpy(g_clip, "something else");         // Use code takes the clipboard, each time again
    click(C_BUTTON, &g_codeRow, ANY);
    strcpy(g_clip, "SL1-only-half-of-a-code");
    click(C_BUTTON, &g_codeRow, ANY);
    assert(S.style == 2 && !g_codeBuf[0]);
    snprintf(g_clip, sizeof g_clip, "my new look: %s\nhave fun with it", code);   // a whole message
    click(C_TILE, &g_pick, 1);
    settings_save();
    g_saveAt = 0;
    click(C_BUTTON, &g_codeRow, ANY);
    assert(S.style == 21 && S.mode == MODE_SCREEN && g_pick == -1 && g_saveAt);   // and settings.ini hears that my preset is off
    click(C_FIELD, &g_codeRow, ANY);
    type(L"left behind");
    field_paste();                            // Ctrl+V: in place of what was there
    assert(!wcsncmp(g_codeBuf, L"SL1-", 4) && !wcsncmp(g_codeBuf + strlen(code), L" have", 5));
    g_codeBuf[0] = 0;
    S.style = 2;
    snprintf(g_clip, sizeof g_clip, "%.30s\r\n%s", code, code + 30);   // broken into two rows on its way
    click(C_BUTTON, &g_codeRow, ANY);
    assert(S.style == 21 && !g_codeBuf[0]);
    S.style = 2;
    snprintf(g_clip, sizeof g_clip, "%s", code);
    click(C_FIELD, &g_codeRow, ANY);
    type(L"  ");                              // a field that only looks empty
    click(C_BUTTON, &g_codeRow, ANY);
    assert(S.style == 21);
    click(C_FIELD, &g_codeRow, ANY);
    field_paste();
    g_clip[0] = 0;
    field_paste();                            // a picture on the clipboard: what was pasted stays
    assert(wcslen(g_codeBuf) == strlen(code));
    g_codeBuf[0] = 0;
    snprintf(g_clip, sizeof g_clip, "%s", code);
    S.style = 2;
    g_clip[12] ^= 1;                          // one letter wrong
    click(C_BUTTON, &g_codeRow, ANY);
    assert(S.style == 2);
    S.mode = MODE_SKY;

    click(C_TILE, &g_pick, 2);
    click(C_FIELD, &g_nameRow, ANY);
    while (g_nameBuf[0]) key(BACK);
    type(L"\xDFB5x\xD83C\xDFB5");            // an emoji goes in and out in one piece, half of one never
    assert(!wcscmp(g_nameBuf, L"x\xD83C\xDFB5"));
    key(BACK);
    assert(!wcscmp(g_nameBuf, L"x"));
    for (int i = 1; i < NAME_MAX - 1; i++) menu_char(L'x');
    type(L"\xD83C\xDFB5");
    assert(wcslen(g_nameBuf) == NAME_MAX - 1);
    menu_close();                             // a name typed and not confirmed counts
    assert(wcslen(g_presetName[2]) == NAME_MAX - 1);
    my_preset_name(2, L"Trzeci");
    menu_open();

    open_page(LOOK, LETTERS_PAGE);            // a font that is not on this PC: neither tried on nor kept, and it says why
    set(&S.fontId, 1);
    g_has[15] = -1;
    point(C_TILE, &S.fontId, 15);
    wait(500);
    assert(!g_tryRow && cell_idle(find(C_TILE, &S.fontId, 15)) && !cell_idle(find(C_TILE, &S.fontId, 14)));
    click(C_TILE, &S.fontId, 15);
    assert(S.fontId == 1);
    g_has[15] = 0;

    open_page(PLAYER, -1);                    // the mark of a panel dragged by hand lies over the corners, not under them
    S.widgetCorner = 4;
    assert(find(C_SCREEN, &S.widgetCorner, 1) > find(C_TILE, &S.widgetCorner, 3) && !find(C_TILE, &S.widgetCorner, 4));
    S.widgetCorner = 0;
    assert(!find(C_SCREEN, &S.widgetCorner, 1));

    open_page(LOOK, COLOUR_PAGE);
    S.style = 0; S.palette = 3; S.fill = 0; S.ownRgb = 0x112233;
    click(C_FIELD, &g_hexRow, ANY);           // only looked at
    click(C_SUB, NULL, STYLE_PAGE);
    assert(S.palette == 3 && !g_textFocus);
    click(C_SUB, NULL, COLOUR_PAGE);
    click(C_FIELD, &g_hexRow, ANY);
    type(L"#ff8800");
    assert(S.palette == PAL_OWN && S.ownRgb == 0xFF8800);
    key(ESC);                                 // the old colour again
    assert(S.palette == 3 && S.ownRgb == 0x112233 && g_menuOpen);
    click(C_FIELD, &g_hexRow, ANY);
    type(L"#ff8800");
    key(ENTER);
    assert(S.palette == PAL_OWN && S.ownRgb == 0xFF8800 && !g_textFocus);
    click(C_FIELD, &g_hexRow, ANY);
    type(L"#ff");
    key(ENTER);                               // half a code
    assert(S.palette == PAL_OWN && S.ownRgb == 0xFF8800);
    click(C_FIELD, &g_hexRow, ANY);
    type(L"#00aa55");
    menu_close();                             // closed without Enter: the colour stays
    S.ownRgb = 0;
    settings_read();
    assert(S.palette == PAL_OWN && S.ownRgb == 0x00AA55);
    menu_open();
    S.palette = 0;
}

// ---- the keys
static void reach(const char *name)   // the arrows get to everything on the open page
{
    bool seen[CELL_MAX] = { false };
    int queue[CELL_MAX], n = 0;
    const Settings was = S;
    const int tab = g_menuTab, sub = g_lookTab;
    for (int i = 0; i < g_cells; i++) if (g_cell[i].kind == C_TAB && g_cell[i].opt == tab) { seen[i] = true; queue[n++] = i; }
    for (int head = 0; head < n; head++)
        for (int d = 0; d < 4; d++) {
            const Cell c = g_cell[queue[head]];
            if (d < 2 && (c.kind == C_TAB || c.kind == C_SUB || c.kind == C_SLIDER)) continue;   // there Left and Right do something else
            g_focus = (CellId){ c.kind, c.opt, c.r };
            g_keys = true;
            focus_move(d == 0 ? -1 : d == 1, d == 2 ? -1 : d == 3, 1, g_lastMs);
            assert(g_menuTab == tab && g_lookTab == sub && same(was, S));
            const Cell *to = cell_of(&g_focus);
            if (!to) printf("%s: lost from kind %d, opt %d, way %d\n", name, c.kind, c.opt, d);
            assert(to);
            if (!seen[to - g_cell]) { seen[to - g_cell] = true; queue[n++] = (int)(to - g_cell); }
        }
    for (int i = 0; i < g_cells; i++) {
        const Cell *c = &g_cell[i];
        if (seen[i] || c->kind <= C_SUB) continue;
        printf("%s: the arrows do not get to kind %d, opt %d at %.0f, %.0f\n", name, c->kind, c->opt, c->x0, c->y0);
        assert(!"out of reach");
    }
}

static void keyboard(void)
{
    open_page(HOME, -1);
    key(RIGHT);                               // Right on the tabs opens the next one
    assert(g_menuTab == LOOK);
    key(DOWN);
    key(RIGHT);
    assert(g_focus.kind == C_SUB && g_focus.opt == g_lookTab);
    open_page(HOME, -1);
    key(DOWN);
    assert(g_focus.kind == C_TILE && g_focus.r->v == &S.mode);
    int to = g_focus.opt;
    key(ENTER);
    assert(S.mode == to);
    S.mode = MODE_SKY;

    S.style = 16; S.preset = 0; g_pick = -1;   // Right goes through the ready-made looks, Enter puts one on
    const Cell *c = find(C_TILE, &g_pick, MYPRESET_COUNT);
    point_at(&g_focus, c, g_lastMs);
    g_keys = true;
    for (int i = 0; i < 6; i++) { key(RIGHT); wait(100); assert(S.preset == i + 2); }
    key(ENTER);
    assert(!g_tryRow && S.preset == 7 && g_pick == MYPRESET_COUNT + 6);

    c = find(C_SLIDER, &S.skySize, ANY);
    point_at(&g_focus, c, g_lastMs);
    int size = S.skySize;
    key(RIGHT);
    assert(S.skySize == size + 5);
    key(LEFT);
    assert(S.skySize == size);
    c = find(C_TOGGLE, &S.nextLine, ANY);
    point_at(&g_focus, c, g_lastMs);
    int next = S.nextLine;
    key(ENTER);
    assert(S.nextLine == !next);
    S.nextLine = 1;

    menu_char(L' ');                          // Space is no search
    assert(!g_search[0]);
    type(L"tek");
    assert(!wcscmp(g_search, L"tek") && find(C_RESULT, &S.mode, ANY));
    key(BACK);
    assert(!wcscmp(g_search, L"te"));
    key(ESC);                                 // first the search goes, then the window
    assert(!g_search[0] && g_menuOpen);
    key(ESC);
    if (g_menuOpen) key(ESC);
    assert(!g_menuOpen);
    menu_open();
}

// ---- the search
static int results(const wchar_t *word)
{
    const Row *rows[ROW_COUNT];
    wcscpy(g_search, word);
    int n = search_rows(rows);
    g_search[0] = 0;
    return n;
}

static void finding(void)
{
    assert(contains_ci(L"Zostaje w Świecie", L"swiecie") && contains_ci(L"Żółty łuk", L"zolty l"));
    assert(results(L"Rozmiar") == 4 && results(L"qqq") == 0 && results(L"wielkosc tekstu") >= 3);   // the last one: only in descriptions
    assert(results(L"color") == results(L"colour") && results(L"color") > 3);
    wchar_t v[40];
    S.offsetMs = 0;
    row_value(row_for(&S.offsetMs), v, 40);
    assert(!wcscmp(v, L"0 ms"));

    // Whatever the search finds opens where it stands, with a ring around it.
    for (S.mode = 0; S.mode < MODE_COUNT; S.mode++)
        for (S.worldFollow = 0; S.worldFollow < FOLLOW_COUNT; S.worldFollow++)
            for (S.lobby = 0; S.lobby < 2; S.lobby++) {
                S.lobbyLook = LOBBY_COUNT - 1;
                for (int i = 0; i < ROW_COUNT; i++) {
                    if (ROWS[i].kind == K_HEADER) continue;
                    open_page(HOME, -1);
                    row_show(&ROWS[i], g_lastMs);
                    const Cell *c = cell_of(&g_focus);
                    assert(c && ring_on(c));
                    assert(c->r == &ROWS[i] || (ROWS[i].tab >= 2 && ROWS[i].tab <= 4 && c->r->v == &S.mode) || (ROWS[i].tab == 3 && c->r->v == &S.worldFollow));
                }
            }
    S.mode = MODE_SKY; S.worldFollow = 1; S.lobby = 0;

    open_page(HOME, -1);
    type(L"rozmiar");
    key(DOWN);
    key(ENTER);                               // the second one
    assert(!g_search[0] && g_menuTab != HOME);
    const Row *found = g_focus.r;
    key(DOWN);                                // the arrows go on from there
    assert(found && g_focus.kind && g_focus.r != found);
    open_page(HOME, -1);
    wcscpy(g_search, L"e");                   // a long list: the wheel and the keys scroll it
    search_changed(g_lastMs);
    InEvent e = { IN_WHEEL, g_mX0 + 300 * g_mScale, g_mY0 + 500 * g_mScale, -2 };
    menu_mouse(&e, g_lastMs);
    assert(g_scroll == 2);
    for (int i = 0; i < 100; i++) key(DOWN);
    const Row *rows[ROW_COUNT];
    int n = search_rows(rows);
    assert(g_scroll == n - RESULTS_SEEN && g_focus.opt == n - 1);
    for (int i = 0; i < 100; i++) key(UP);
    assert(g_scroll == 0);
    key(ESC);
}

// ---- how it looks
static void inside(void)   // the open page: nothing outside the window, nothing clickable under something else
{
    assert(g_cells < CELL_MAX);
    for (int i = 0; i < g_cells; i++) {
        const Cell *a = &g_cell[i];
        bool in = a->x0 >= 0 && a->y0 >= 0 && a->x1 <= MENU_W && a->y1 <= MENU_H && a->x0 < a->x1 && a->y0 < a->y1;
        if (!in) printf("tab %d/%d: kind %d, opt %d at %.0f, %.0f - %.0f, %.0f\n", g_menuTab, g_lookTab, a->kind, a->opt, a->x0, a->y0, a->x1, a->y1);
        assert(in);
        for (int k = i + 1; k < g_cells && a->kind >= C_TAB; k++) {
            const Cell *b = &g_cell[k];
            if (b->kind < C_TAB || b->x0 >= a->x1 - 0.1f || b->x1 <= a->x0 + 0.1f || b->y0 >= a->y1 || b->y1 <= a->y0) continue;
            assert(b->x0 >= a->x0 && b->x1 <= a->x1 && b->y0 >= a->y0 && b->y1 <= a->y1);   // "Replace" on its preset
        }
    }
}

static unsigned g_seed = 7;
static int dice(int lo, int hi) { g_seed = g_seed * 1664525u + 1013904223u; return lo + (int)((g_seed >> 8) % (unsigned)(hi - lo + 1)); }

static void any_settings(void)
{
    for (int i = 0; i < ROW_COUNT; i++) {
        const Row *r = &ROWS[i];
        if (r->kind == K_HEADER || r->kind == K_TEXT || r->kind == K_BUTTON || r->v == &g_saveTo || r->v == &g_pick || r->v == &S.lang) continue;
        *r->v = r->lo + dice(0, (r->hi - r->lo) / r->step) * r->step;
    }
    g_pick = -1;
}

// Every text on every page, and the help for everything that can be pointed at, has room for its words.
static void texts(float scale, int rounds)
{
    for (int pl = 0; pl < 2; pl++) {
        g_pl = pl;
        menu_render(scale);                   // makes the fonts, measures the tabs
        for (int round = 0; round < rounds; round++) {
            any_settings();
            for (const Row *r = ROWS; r < ROWS + ROW_COUNT; r++) {   // as a search result shows it
                wchar_t v[160] = L"";
                if (r->kind != K_HEADER && r->kind != K_TEXT && r->v != &g_saveTo) choice_label(r, *r->v, v, 160);
                assert(!wcsstr(v, L"(null)"));
            }
            g_songKey[0] = round & 1 ? L's' : 0;
            for (int i = 0; page(i); i++) {
                inside();
                ui_clip(0, 0, 0, 0);          // nothing is painted, the words are only measured
                for (int k = 0; k < g_cells; k++) cell_draw(&g_cell[k]);
                const Cell *help = &g_cell[g_cells - 1];
                assert(help->kind == C_HELP);
                for (int k = 0; k < g_cells; k++) {
                    if (g_cell[k].kind < C_TAB) continue;
                    g_hot = (CellId){ g_cell[k].kind, g_cell[k].opt, g_cell[k].r };
                    help_draw(help);
                    const int *v = g_cell[k].r ? g_cell[k].r->v : NULL;
                    if (g_cell[k].kind == C_TILE && (v == &S.style || v == &S.palette || v == &S.fill || v == &S.worldFollow || (v == &g_pick && (g_cell[k].opt < 0 || g_cell[k].opt >= MYPRESET_COUNT)))) {
                        wchar_t name[80];         // the sample stands above it: no room for a second line
                        choice_label(g_cell[k].r, g_cell[k].opt, name, 80);
                        text_seen(F_SMALLB, name, g_cell[k].x1 - g_cell[k].x0 - (v == &S.palette ? 10 : 16));
                    }
                    if (!g_cell[k].r || !can_try(g_cell[k].r, g_cell[k].opt)) continue;
                    g_tryRow = g_cell[k].r;
                    g_tryVal = g_cell[k].opt;
                    chip_draw(&g_cell[0]);
                    g_tryRow = NULL;
                }
                g_hot = (CellId){ 0 };
            }
        }
    }
}

static void whole_picture(float s)   // what is painted piece by piece is the same as painted at once
{
    static unsigned char kept[sizeof g_menuPix];
    size_t size = (size_t)U.w * U.h * 4;
    menu_render(s);
    size = (size_t)U.w * U.h * 4;
    memcpy(kept, g_menuPix, size);
    menu_render(s == 1 ? 0.9f : 1);
    menu_render(s);
    g_faces = FONT_COUNT;                     // the fonts were let go with the other size
    menu_render(s);
    if (!memcmp(kept, g_menuPix, size)) return;
    int n = 0, x0 = U.w, y0 = U.h, x1 = 0, y1 = 0, most = 0;
    for (int i = 0; i < (int)size; i++) if (kept[i] != g_menuPix[i]) {
        int x = i / 4 % U.w, y = i / 4 / U.w, by = abs(kept[i] - g_menuPix[i]);
        n++;
        if (x < x0) x0 = x;
        if (x > x1) x1 = x;
        if (y < y0) y0 = y;
        if (y > y1) y1 = y;
        if (by > most) most = by;
    }
    printf("tab %d/%d: %d values differ in %d, %d - %d, %d, by %d at most\n", g_menuTab, g_lookTab, n, x0, y0, x1, y1, most);
    assert(!"a part was not painted again");
}

static void pictures(float s)
{
    for (int i = 0; page(i); i++) {
        menu_render(s);
        assert(U.w == (int)(MENU_W * s + 0.5f) && U.h == (int)(MENU_H * s + 0.5f));
        g_faces = FONT_COUNT;
        for (int k = 0; k < g_cells; k++) {   // point at everything, one after the other
            if (g_cell[k].kind < C_TAB) continue;
            static unsigned key[CELL_MAX];
            int again = 0;
            g_hot = (CellId){ 0 };
            for (int c = 0; c < g_cells; c++) key[c] = cell_key(&g_cell[c]);
            g_hot = (CellId){ g_cell[k].kind, g_cell[k].opt, g_cell[k].r };
            for (int c = 0; c < g_cells; c++) again += cell_key(&g_cell[c]) != key[c];
            assert(again <= 2);               // painted again: only itself and the help
            menu_render(s);
        }
        whole_picture(s);
    }
}

int main(int argc, char **argv)
{
    const char *only = argc > 1 ? argv[1] : "";
    setvbuf(stdout, NULL, _IONBF, 0);
    assert(GetCurrentDirectoryW(MAX_PATH, g_dir) < MAX_PATH - 48);   // a fresh folder: never the player's settings
    _snwprintf(g_ini, MAX_PATH, L"%ls\\settings.ini", g_dir);
    _snwprintf(g_songIni, MAX_PATH, L"%ls\\song-timing.ini", g_dir);
    settings_read();
    g_ready = g_pl = true;
    g_lastMs = 10000;
    g_mX0 = 100; g_mY0 = 60; g_mScale = 1.25f;
    menu_open();
    S.widget = S.nextLine = 1;
    if (!only[0] || strstr(only, "hands")) { hands(); looks(); keyboard(); finding(); for (int i = 0; page(i); i++) { char n[16]; sprintf(n, "page %d", i); inside(); if (i < 14) reach(n); } }
    S.mode = MODE_SKY;
    if (!only[0] || strstr(only, "pictures")) pictures(1);
    const wchar_t *fonts = _wgetenv(L"SL_TEST_FONTS");
    for (int game = 0; game < (fonts ? 2 : 1) && (!only[0] || strstr(only, "texts")); game++) {   // without the game's fonts, then with them
        static const wchar_t *const FILES[] = { L"Lexend-Bold.ttf", L"NunitoSans-VariableFont_YTLC,opsz,wdth,wght.ttf" };
        for (int i = 0; game && i < 2; i++) {
            wchar_t p[MAX_PATH];
            _snwprintf(p, MAX_PATH, L"%ls\\%ls", fonts, FILES[i]);
            g_gameFonts = AddFontResourceExW(p, FR_PRIVATE, 0) > 0;
        }
        static const float SCALE[] = { 0.77f, 0.9f, 1, 1.15f, 4 / 3.0f, 1.6f, 2 };
        for (int i = 0; i < 7; i++) texts(SCALE[i], 3);
    }
    assert(!g_cut);
    puts("menu tests ok");
    return 0;
}
