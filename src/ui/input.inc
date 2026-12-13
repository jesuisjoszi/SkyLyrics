// ---- menu input (render thread; events come from input.c)
static void menu_close(void)
{
    g_menuOpen = false;
    g_hover = -1;
    g_dragWid = false;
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
    focus_row(r);
    if (S.style != oldStyle) g_fadeStart = now;   // replay entry effects of the new style
}

static void search_changed(void)
{
    g_dragRow = g_hover = -1;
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
    g_hover = g_dragRow = -1;
    const Row *items[ROW_COUNT];
    int n = menu_items(items);
    if (g_menuSel >= n) g_menuSel = n - 1;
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
        do g_menuSel = g_menuSel < 0 ? n - 1 : g_menuSel - 1; while (g_menuSel >= 0 && !selectable(items[g_menuSel]));
        break;
    case 81:
        do g_menuSel = g_menuSel >= n - 1 ? -1 : g_menuSel + 1; while (g_menuSel >= 0 && !selectable(items[g_menuSel]));
        break;
    case 80: case 79: case 40: case 88: {
        int dir = sc == 80 ? -1 : 1;
        if (g_menuSel >= 0 && g_menuSel < n && items[g_menuSel]->kind == K_HEADER) {
            const Row *r = items[g_menuSel];
            if (sc == 40 || sc == 88 || (sc == 79 && r != g_section) || (sc == 80 && r == g_section))
                toggle_section(r);
            break;
        }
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
    if (g_drop >= n) g_drop = -1;
    switch (e->type) {
    case IN_WHEEL:
        if (g_drop >= 0 && g_drop < n) {
            const Row *r = items[g_drop];
            int cnt = r->hi - r->lo + 1, vis = cnt < DROP_VIS ? cnt : DROP_VIS;
            g_dropTop = clampi(g_dropTop - e->key, 0, cnt - vis);
            float left, top, right, bottom;
            drop_box(r, g_drop, &left, &top, &right, &bottom);
            if (x >= left && x < right && y >= top + 4 && y < bottom - 4)
                g_dropHi = g_dropTop + (int)((y - top - 4) / OPT_H);
            else g_dropHi = clampi(g_dropHi, g_dropTop, g_dropTop + vis - 1);
            g_menuDirty = true;
            return;
        }
        if (x >= 0 && x < MENU_W && y >= 0 && y < MENU_H) {
            int old = g_scroll;
            g_scroll -= e->key * ROW_H;
            clamp_scroll(n);
            int next = inList ? (int)((y - LIST_Y + g_scroll) / ROW_H) : -1;
            if (next >= n) next = -1;
            if (old != g_scroll || next != g_hover) g_menuDirty = true;
            g_hover = next;
        }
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
        if (g_dragRow >= 0 && g_dragRow < n && items[g_dragRow]->kind == K_SLIDER)
            slider_set(items[g_dragRow], x);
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
                if (x >= g_tabX0[i] && x < g_tabX1[i]) { g_hover = g_dragRow = g_drop = -1; g_menuTab = i; g_search[0] = 0; g_menuSel = -1; g_scroll = 0; }
            return;
        }
        if (g_menuTab == HOME && !g_search[0] && inList && y >= 476 && x >= COL_X0 && x < COL_X1) {
            int dx = (int)x - COL_X0, dy = (int)y - 476;
            int j = dy / 57 * 4 + dx / 152;
            if (j < PRESET_COUNT - 1 && dx % 152 < 145 && dy % 57 < 49) {
                g_menuSel = 1;
                drop_pick(row_for(&g_pick), MYPRESET_COUNT + j, now);
            }
            return;
        }
        if (at >= 0) {
            const Row *r = items[at];
            if (r->kind == K_HEADER) { if (selectable(r)) toggle_section(r); return; }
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
