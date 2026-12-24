// ---- menu input (render thread; events come from input.c)
static double g_hotAt;       // when the thing pointed at changed
static const Row *g_held;    // Later / Earlier kept pressed by the mouse
static int g_heldBy;
static double g_heldAt;

static void menu_open(void)
{
    g_menuOpen = g_menuDirty = true;
    g_hot = g_focus = (CellId){ 0 };
    g_keys = false;
    g_ringUntil = g_fadeUntil = g_noteUntil = 0;
    g_seen = 1;
    g_shownIdx = -2;
    news_opened();
}

static void text_leave(void);
static void menu_close(void)
{
    try_off(g_lastMs);
    text_leave();
    g_menuOpen = g_dragWid = g_dragWin = g_searchFocus = false;
    g_textFocus = NULL;
    g_drag = g_held = NULL;
    g_saveAt = 0;
    settings_save();
    song_flush();
    g_shownIdx = -2;
}

static const Cell *cell_at(float x, float y)
{
    for (int i = g_cells - 1; i >= 0; i--) {
        const Cell *c = &g_cell[i];
        if (c->kind >= C_TAB && x >= c->x0 && x < c->x1 && y >= c->y0 && y < c->y1) return c;
    }
    return NULL;
}

static void point_at(CellId *id, const Cell *c, double now)
{
    CellId to = { 0 };
    if (c) to = (CellId){ c->kind, c->opt, c->r };
    if (to.kind == id->kind && to.opt == id->opt && to.r == id->r) return;
    *id = to;
    g_hotAt = now;
    g_menuDirty = true;
}

static void open_tab(int tab, int sub)   // sub: the page of Look, -1 = the one seen last
{
    g_menuTab = tab;
    if (sub >= 0) g_lookTab = sub;
    g_search[0] = 0;
    g_searchFocus = false;
    g_drag = NULL;
    g_menuDirty = true;
    layout();
}

static void search_changed(double now)
{
    g_scroll = 0;
    g_drag = NULL;
    layout();
    const Cell *first = NULL;
    for (int i = 0; i < g_cells && !first; i++) if (g_cell[i].kind == C_RESULT) first = &g_cell[i];
    point_at(&g_focus, first, now);   // Enter opens it
    g_keys = first != NULL;
    g_menuDirty = true;
}

static const Cell *cell_with(const Row *r)   // where a setting stands on the open page: on its choice if it has several
{
    const Cell *hit = NULL;
    for (int i = 0; i < g_cells; i++) {
        const Cell *c = &g_cell[i];
        if (c->r == r && c->kind >= C_TAB && (!hit || ((c->kind == C_TILE || c->kind == C_SEG) && c->opt == *r->v))) hit = c;
    }
    return hit;
}

// A search result was picked: opens its page and rings it for a moment. A setting that is not there now
// (of another place, say) rings the choice that brings it.
static void row_show(const Row *r, double now)
{
    open_tab(r->v == &g_songOff ? g_menuTab : row_tab(r), r->tab == 1 ? row_sub(r) : -1);
    const Cell *c = cell_with(r);
    CellId other = { C_TILE, r->tab - 2, row_for(&S.mode) };
    if (!c && S.mode == MODE_WORLD && r->tab == 3)
        other = (CellId){ C_TILE, r->v == &S.worldOld ? FOLLOW_WORLD : 1, row_for(&S.worldFollow) };
    if (!c) c = cell_of(&other);
    point_at(&g_focus, c, now);
    g_keys = false;
    g_ringUntil = now + 2500;
}

static void lang_apply(void) { g_pl = S.lang == 0 ? g_sysPl : S.lang == 2; }

static void text_focus(int *field)
{
    g_textFocus = field;
    g_searchFocus = false;
    if (field == &g_hexRow) {   // start from the colour in use
        _snwprintf(g_hexBuf, 8, L"#%06X", S.ownRgb < 0 ? hue_rgb(S.hue) : S.ownRgb);
        g_hexBuf[7] = 0;
        g_hexFresh = true;
        g_hexOld[0] = S.palette; g_hexOld[1] = S.hue; g_hexOld[2] = S.ownRgb;
    }
}

static void hex_undo(void) { S.palette = g_hexOld[0]; S.hue = g_hexOld[1]; S.ownRgb = g_hexOld[2]; }

static void hex_commit(void)   // Enter in the colour code field
{
    int c = parse_hex(g_hexBuf);
    if (c < 0) {
        hex_undo();
        toast(TR(L"Not a colour code: use #RRGGBB", L"To nie kod koloru: użyj #RRGGBB"), g_lastMs);
        return;
    }
    S.ownRgb = c;
    S.hue = rgb_hue(c);
    S.palette = PAL_OWN;
    by_hand(true);
    settings_save();
}

static void name_commit(void)   // Enter in the name field: renames the picked preset of yours
{
    if (g_pick < 0 || g_pick >= MYPRESET_COUNT) return;
    g_nameTyped = false;
    if (!wcscmp(g_nameBuf, g_presetName[g_pick])) return;
    my_preset_name(g_pick, g_nameBuf);
    toast(TR(L"Preset renamed", L"Zmieniono nazwę presetu"), g_lastMs);
}

static void text_commit(void)
{
    int *f = g_textFocus;
    g_textFocus = NULL;
    if (f == &g_hexRow) hex_commit(); else if (f == &g_nameRow) name_commit(); else if (f == &g_codeRow) code_field_apply();
}

static void text_leave(void)   // a click somewhere else, or the menu closes
{
    if (g_textFocus == &g_codeRow || (g_textFocus == &g_hexRow && g_hexFresh)) g_textFocus = NULL;   // a code waits for Enter or its button; a colour only looked at stays
    else text_commit();
}

// What a click or Enter does. Sliders are dragged or moved with the arrows instead.
static void cell_press(const Cell *c, double now)
{
    static double lastLink = -1e9, lastAct = -1e9;   // one browser tab per click, not one per double click
    const Row *r = c->r;
    try_off(now);   // a switch turns the player's own value, not the one tried on
    g_menuDirty = true;
    switch (c->kind) {
    case C_TAB: open_tab(c->opt, -1); break;
    case C_SUB: open_tab(LOOK, c->opt); break;
    case C_LINK: open_tab(c->opt / 16, c->opt % 16); break;
    case C_RESULT: row_show(r, now); break;
    case C_SEARCH: g_searchFocus = true; break;
    case C_CLOSE: menu_close(); break;
    case C_DISCORD: if (now - lastLink > 2000) { lastLink = now; np_open_url(HELP_URL); } break;
    case C_TILE: case C_SEG: pick(r, c->opt, now); break;
    case C_TOGGLE: row_set(r, !*r->v, now); break;
    case C_STEP: if (!row_idle(r)) row_step(r, c->opt, now); break;
    case C_FIELD: if (g_textFocus != r->v) text_focus(r->v); break;
    case C_BUTTON:
        if (r->v == &g_saveTo) row_set(r, c->opt, now);
        else if (now - lastAct > 600) { lastAct = now; row_action(r); }
        break;
    }
}

// The nearest thing to click that way: the gap along it, and three times the way across.
static const Cell *cell_next(const Cell *from, int dx, int dy)
{
    const Cell *best = NULL;
    float low = 1e9f, fx = (from->x0 + from->x1) / 2, fy = (from->y0 + from->y1) / 2;
    for (int i = 0; i < g_cells; i++) {
        const Cell *c = &g_cell[i];
        float cx = (c->x0 + c->x1) / 2 - fx, cy = (c->y0 + c->y1) / 2 - fy;
        if (c->kind < C_TAB || dx * cx + dy * cy < 2) continue;
        float gx = fmaxf(0, fmaxf(c->x0 - from->x1, from->x0 - c->x1)), gy = fmaxf(0, fmaxf(c->y0 - from->y1, from->y0 - c->y1));
        float d = (dx ? gx + 3 * gy : gy + 3 * gx) + 0.02f * (fabsf(cx) + fabsf(cy));
        if (d < low) { low = d; best = c; }
    }
    return best;
}

static void focus_move(int dx, int dy, int boost, double now)
{
    const CellId tab = { C_TAB, g_menuTab, NULL }, search = { C_SEARCH, 0, NULL };
    const Cell *from = pointed(), *to = NULL;
    if (!from) from = cell_of(&tab);
    if (dx && from->kind == C_SLIDER) {
        row_step(from->r, dx * boost, now);
        if (from->r->tab >= 2 && from->r->tab <= 4) g_fadeUntil = now + 700;
        return;
    }
    if (dy && from->kind == C_RESULT) {   // the list scrolls along
        const Row *rows[ROW_COUNT];
        int n = search_rows(rows), i = from->opt + dy;
        if (i >= n) return;
        if (i >= 0) {
            g_scroll = clampi(g_scroll, i - RESULTS_SEEN + 1, i);
            layout();
            const CellId id = { C_RESULT, i, rows[i] };
            to = cell_of(&id);
        } else to = cell_of(&search);
    }
    if (!to) to = cell_next(from, dx, dy);
    if (!to) return;
    const bool tabs = to->kind == C_TAB || to->kind == C_SUB, along = to->kind == from->kind;
    if (tabs && !along) {   // into a row of tabs: to the open one
        const CellId id = { to->kind, to->kind == C_TAB ? g_menuTab : g_lookTab, NULL };
        to = cell_of(&id);
    }
    const int kind = to->kind, opt = to->opt;
    point_at(&g_focus, to, now);
    g_keys = g_menuDirty = true;
    if (tabs && along) open_tab(kind == C_TAB ? opt : LOOK, kind == C_TAB ? -1 : opt);
}

// An emoji is two characters on Windows: both go in, or none, and both go out.
#define HALF1(c) (((c) & ~0x3FF) == 0xD800)
#define HALF2(c) (((c) & ~0x3FF) == 0xDC00)
static void cut_last(wchar_t *s)
{
    size_t n = wcslen(s);
    s[n - 1] = 0;
    if (n > 1 && HALF1(s[n - 2])) s[n - 2] = 0;
}
static bool put_last(wchar_t *s, size_t max, wchar_t ch)
{
    size_t n = wcslen(s);
    if (n + HALF1(ch) >= max || (HALF2(ch) && !(n && HALF1(s[n - 1])))) return false;
    s[n] = ch;
    s[n + 1] = 0;
    return true;
}

// SDL scancodes: Right 79, Left 80, Down 81, Up 82, Enter 40 / 88, Esc 41, Backspace 42.
static void menu_key(int sc, int boost, double now)
{
    const bool enter = sc == 40 || sc == 88;
    g_drag = NULL;
    layout();
    if (g_textFocus) {
        bool hex = g_textFocus == &g_hexRow;
        wchar_t *buf = hex ? g_hexBuf : g_textFocus == &g_codeRow ? g_codeBuf : g_nameBuf;
        try_off(now);
        if (sc == 42 && buf[0]) {
            cut_last(buf);
            if (hex) g_hexFresh = false;
            else if (buf == g_nameBuf) g_nameTyped = true;
        }
        else if (enter) text_commit();
        else if (sc == 41) {
            if (hex) hex_undo();
            g_textFocus = NULL;
        }
        else return;
        g_menuDirty = true;
        return;
    }
    if (sc >= 79 && sc <= 82) focus_move(sc == 79 ? 1 : sc == 80 ? -1 : 0, sc == 81 ? 1 : sc == 82 ? -1 : 0, boost, now);
    else if (enter) {
        const Cell *c = g_search[0] && g_focus.kind ? cell_of(&g_focus) : pointed();
        const bool found = c && c->kind == C_RESULT;
        if (c) cell_press(c, now);
        if (found) g_keys = true;   // the arrows go on from the setting that was found
    } else if (sc == 42 && g_search[0]) {
        cut_last(g_search);
        search_changed(now);
    } else if (sc == 41) {
        if (g_search[0]) { g_search[0] = 0; search_changed(now); }
        else if (g_searchFocus) g_searchFocus = false;
        else { menu_close(); return; }
        g_menuDirty = true;
    }
}

static void menu_char(wchar_t ch)
{
    if (g_textFocus) {
        try_off(g_lastMs);
        g_menuDirty = true;
    }
    if (g_textFocus == &g_hexRow) {   // # and hex digits only; a whole code shows at once
        size_t n = g_hexFresh ? 0 : wcslen(g_hexBuf);
        bool ok = (ch == L'#' && n == 0) || (ch >= L'0' && ch <= L'9') || (ch >= L'a' && ch <= L'f') || (ch >= L'A' && ch <= L'F');
        if (ok && n < 7) {
            g_hexFresh = false;
            g_hexBuf[n] = ch;
            g_hexBuf[n + 1] = 0;
            int c = wcslen(g_hexBuf) == (g_hexBuf[0] == L'#' ? 7u : 6u) ? parse_hex(g_hexBuf) : -1;
            if (c >= 0) { S.ownRgb = c; S.hue = rgb_hue(c); S.palette = PAL_OWN; }
        }
        return;
    }
    if (g_textFocus == &g_codeRow) {
        size_t n = wcslen(g_codeBuf);
        if ((ch > 32 || (ch == 32 && n)) && ch < 127 && n < CODE_FIELD) { g_codeBuf[n] = ch; g_codeBuf[n + 1] = 0; }
        return;
    }
    if (g_textFocus) {
        if (ch >= 32 && ch != 127 && put_last(g_nameBuf, NAME_MAX, ch)) g_nameTyped = true;
        return;
    }
    if ((!g_search[0] && ch == L' ') || !put_last(g_search, sizeof g_search / sizeof g_search[0] - 1, ch)) return;
    g_searchFocus = true;
    search_changed(g_lastMs);
}

static void slide_to(float x, double now)   // the held slider follows the mouse
{
    const CellId id = { C_SLIDER, 0, g_drag };
    const Cell *c = cell_of(&id);
    if (!c) { g_drag = NULL; return; }
    int v = slide_v(g_drag, (x - c->x0 - 10) / (c->x1 - c->x0 - 20));
    if (v != *g_drag->v) row_set(g_drag, v, now);
}

static void menu_mouse(const InEvent *e, double now)
{
    static float lastX = -1, lastY = -1;
    float x = (e->x - g_mX0) / g_mScale, y = (e->y - g_mY0) / g_mScale;
    bool inside = x >= 0 && y >= 0 && x < MENU_W && y < MENU_H;
    switch (e->type) {
    case IN_WHEEL:
        if (!g_search[0] || !inside) return;
        g_scroll -= e->key;   // layout() keeps it in range
        layout();
        g_keys = false;
        g_menuDirty = true;
        break;
    case IN_MOVE:
        if (e->x == lastX && e->y == lastY) return;   // the window moved or was drawn anew, not the mouse
        lastX = e->x; lastY = e->y;
        if (g_dragWid) {   // the widget follows the mouse; stored as a share of the free space
            float fw = g_scrW - g_wW, fh = g_scrH - g_wH;
            float nx = fmaxf(0, fminf(e->x - g_wDX, fw)), ny = fmaxf(0, fminf(e->y - g_wDY, fh));
            S.widgetX = fw > 0 ? (int)(nx / fw * 1000 + 0.5f) : 0;
            S.widgetY = fh > 0 ? (int)(ny / fh * 1000 + 0.5f) : 0;
            S.widgetCorner = 4;
            by_hand(false);
            g_saveAt = now + 1000;
            g_menuDirty = true;
            return;
        }
        if (g_dragWin) { g_menuPX = fmaxf(0, e->x - g_dragDX); g_menuPY = fmaxf(0, e->y - g_dragDY); return; }   // below 0 = the default place
        if (g_drag) { slide_to(x, now); return; }
        if (g_keys) { g_keys = false; g_menuDirty = true; }
        break;
    case IN_UP:
        g_drag = g_held = NULL;
        g_dragWin = g_dragWid = false;
        g_menuDirty = true;
        break;
    case IN_DOWN: {
        if (e->key == 1 && !inside && g_wW > 0 && e->x >= g_wX0 && e->x < g_wX0 + g_wW && e->y >= g_wY0 && e->y < g_wY0 + g_wH) {
            g_dragWid = true;
            g_wDX = e->x - g_wX0;
            g_wDY = e->y - g_wY0;
            return;
        }
        if (e->key != 1 || !inside) return;
        layout();
        const Cell *c = cell_at(x, y);
        g_keys = false;
        g_ringUntil = 0;
        g_menuDirty = true;
        point_at(&g_hot, c, now);
        if (g_textFocus && !(c && c->r && (c->r->v == g_textFocus || (g_textFocus == &g_nameRow && c->r->v == &g_saveTo)))) {
            try_off(now);
            text_leave();
        }
        if (!c || c->kind != C_SEARCH) g_searchFocus = false;
        if (!c) {
            if (y < STAGE_H) { g_dragWin = true; g_dragDX = e->x - g_mX0; g_dragDY = e->y - g_mY0; }
            return;
        }
        if (c->kind == C_SLIDER) {   // not on its name or number
            if (y >= c->y0 + 20) { try_off(now); g_drag = c->r; slide_to(x, now); }
            return;
        }
        if (c->kind == C_STEP) { g_held = c->r; g_heldBy = c->opt; g_heldAt = now + 400; }
        cell_press(c, now);
        return; }
    default: return;
    }
    point_at(&g_hot, inside ? cell_at(x, y) : NULL, now);
}

// Once a frame while the menu is open: trying looks on, a button kept pressed, the clock of the song.
static void menu_tick(double now, double dt)
{
    const Cell *p = pointed();
    look_swap();
    bool other = p && (p->kind == C_TILE || p->kind == C_SEG) && *p->r->v != p->opt;   // the one that is set needs no trying
    look_swap();
    if (now - g_hotAt >= 80) {
        if (other && !g_textFocus && can_try(p->r, p->opt)) try_on(p->r, p->opt, now); else try_off(now);
    }
    if (g_held && now >= g_heldAt) {
        g_heldAt = now + 70;
        if (!row_idle(g_held)) row_step(g_held, g_heldBy, now);
    }
    if (g_menuTab == LOOK && g_lookTab == LETTERS_PAGE && g_faces <= FONT_COUNT) { g_faces++; g_menuDirty = true; }   // once more after the last: it may be missing

    int playing, at = 0, len = 0, found = np_found();
    unsigned serial = np_info_serial(&playing);
    if (serial != g_npSerial) {
        np_info(g_npTitle, g_npArtist, g_npArt, 256, &g_npSerial, &playing);
        g_npSerial = serial;
        g_menuDirty = true;
    }
    if (np_song_progress(&at, &len) < 0) at = len = 0;
    if (at / 1000 != g_npSec || len / 1000 != g_npLen || found != g_npFound) g_menuDirty = true;
    g_npSec = at / 1000; g_npLen = len / 1000; g_npFound = found;

    static bool ring;
    bool on = now < g_ringUntil;
    if (ring && !on) g_menuDirty = true;
    ring = on;
    if (g_noteUntil && now >= g_noteUntil) { g_noteUntil = 0; g_menuDirty = true; }
    float seen = (g_drag && g_drag->tab >= 2 && g_drag->tab <= 4) || now < g_fadeUntil ? 0.25f : 1;   // the lyrics behind the window have to be seen
    g_seen += (seen - g_seen) * (float)fmin(1.0, dt * 12);
    if (fabsf(seen - g_seen) < 0.01f) g_seen = seen;
}
