// ---- How the cells look. The picture is kept in g_menuPix; only what changed since the last one is
// painted again and sent to the card, so pointing at things costs a few milliseconds at most.
typedef struct { int kind, opt; const Row *r; } CellId;
static CellId g_hot, g_focus;     // pointed at by the mouse / chosen with the keys; kind 0 = nothing
static bool g_keys;               // the keys were used last: the focus shows
static double g_ringUntil;        // the setting found by the search shows its ring till then
static int g_faces;               // Letters: fonts loaded so far, one a frame (all at once would stop the game)
static float g_seen = 1;          // how much of the window shows: it fades while a place slider is held
static double g_fadeUntil;
static const float *pal_now(void);
static void hue3(float h, float *c);
static const float *pal_plain(void)   // the palette alone, whatever Colour fill is
{
    int keep = S.fill;
    S.fill = 0;
    const float *p = pal_now();
    S.fill = keep;
    return p;
}

static HFONT F_TEXT, F_BOLD, F_SMALL, F_SMALLB, F_HEAD, F_TITLE, F_ICON, F_ICONS, F_ICONT, g_face[FONT_COUNT];
static float g_fontScale;

static const COLORREF CREAM = RGB(244, 236, 222), SUB = RGB(204, 190, 172), MUTED = RGB(172, 158, 140), HONEY = RGB(230, 181, 102),
    HONEY_INK = RGB(42, 29, 12), GLASS = RGB(255, 238, 214), AMBER = RGB(242, 198, 134);

static void ui_fonts(float s)
{
    if (F_TEXT && s == g_fontScale) return;
    // Hytale's Nunito Sans: GDI lists the weights of the variable file as families of their own.
    static const wchar_t *const GAME[3] = { L"Nunito Sans Normal Medium", L"Nunito Sans Normal SemiBold", L"Nunito Sans Normal ExtraBold" };
    static const int GAME_W[3] = { 500, 600, 800 }, OWN_W[3] = { FW_NORMAL, FW_SEMIBOLD, FW_BOLD };
    struct { HFONT *f; float px; int kind; } T[] = { { &F_TEXT, 15, 0 }, { &F_BOLD, 15, 1 }, { &F_SMALL, 13, 0 }, { &F_SMALLB, 13.5f, 1 },
        { &F_HEAD, 15.5f, 2 }, { &F_TITLE, 17, 3 }, { &F_ICON, 16, 4 }, { &F_ICONS, 12, 4 }, { &F_ICONT, 18, 4 } };
    for (size_t i = 0; i < sizeof T / sizeof T[0]; i++) {
        if (*T[i].f) DeleteObject(*T[i].f);
        int k = T[i].kind, px = (int)(T[i].px * s + 0.5f);
        *T[i].f = k == 3 ? ui_font(px, FW_BOLD, g_gameFonts ? L"Lexend" : L"Segoe UI") : k == 4 ? ui_font(px, FW_NORMAL, L"Segoe MDL2 Assets") :
            g_gameFonts ? ui_font(px, GAME_W[k], GAME[k]) : ui_font(px, OWN_W[k], L"Segoe UI");
    }
    for (int i = 0; i < FONT_COUNT; i++) if (g_face[i]) { DeleteObject(g_face[i]); g_face[i] = NULL; }
    g_faces = 0;
    g_fontScale = s;
}

// Text broken into lines between x0 and x1; at most max lines. Returns the y under it.
static float ui_wrap(HFONT f, const wchar_t *t, float x0, float y0, float x1, float line, int max, COLORREF col, int a, UINT align)
{
    wchar_t buf[256];
    while (*t && max-- > 0) {
        int n = 0, cut = 0;
        for (;;) {
            while (t[n] && t[n] != L' ') n++;
            if (n > 255) break;
            wcsncpy(buf, t, n);
            buf[n] = 0;
            if (max >= 0 && ui_textw(f, buf) > x1 - x0) break;
            cut = n;
            if (!t[n]) break;
            n++;
        }
        if (!cut) cut = n < 255 ? n : 255;
        if (!max) cut = (int)wcslen(t) < 255 ? (int)wcslen(t) : 255;   // the last line takes the rest, cut with "..."
        wcsncpy(buf, t, cut);
        buf[cut] = 0;
        ui_text(f, buf, x0, y0, x1, y0 + line, col, a, align | DT_VCENTER);
        y0 += line;
        t += cut;
        while (*t == L' ') t++;
    }
    return y0;
}

// A short name in the middle of a box: one line, or two when it does not fit.
static void ui_name(HFONT f, const wchar_t *t, float x0, float y0, float x1, float y1, COLORREF col, int a)
{
    const float line = 16;
    int n = ui_textw(f, t) > x1 - x0 ? 2 : 1;
    float y = (y0 + y1 - n * line) / 2;
    ui_wrap(f, t, x0, y, x1, line, n, col, a, DT_CENTER);
}

static unsigned hash_add(unsigned h, const void *p, size_t n)
{
    for (const unsigned char *b = p; n--; b++) h = (h ^ *b) * 16777619u;
    return h;
}
static unsigned hash_int(unsigned h, int v) { return hash_add(h, &v, sizeof v); }
static unsigned hash_str(unsigned h, const wchar_t *s) { return hash_add(h, s, wcslen(s) * sizeof *s); }

static bool cell_is(const Cell *c, const CellId *id) { return id->kind && id->kind == c->kind && id->opt == c->opt && id->r == c->r; }
static const Cell *cell_of(const CellId *id)
{
    for (int i = g_cells - 1; i >= 0; i--) if (cell_is(&g_cell[i], id)) return &g_cell[i];
    return NULL;
}
static bool ring_on(const Cell *c)
{
    return (g_keys || g_lastMs < g_ringUntil) && cell_is(c, &g_focus) && !(c->kind == C_FIELD && g_textFocus) && !(c->kind == C_SEARCH && g_searchFocus);
}
static bool hot_on(const Cell *c) { return cell_is(c, g_keys ? &g_focus : &g_hot) || ring_on(c); }
static const Cell *pointed(void) { return cell_of(g_keys ? &g_focus : &g_hot); }

// The song playing now, read again when it changes.
static wchar_t g_npTitle[256], g_npArtist[256], g_npArt[MAX_PATH];
static unsigned g_npSerial;
static int g_npFound, g_npSec, g_npLen;   // np_found, seconds played, length in seconds

static wchar_t *field_buf(const Row *r) { return r->v == &g_hexRow ? g_hexBuf : r->v == &g_codeRow ? g_codeBuf : g_nameBuf; }

static const wchar_t *cell_idle(const Cell *c)   // why it does nothing now, NULL when it does something
{
    if (!c->r) return NULL;
    if (c->kind == C_TILE && c->r->v == &g_pick && pick_empty(c->opt))
        return TR(L"You have no look of your own yet. Change the style, the colours or the font and it becomes yours.",
                  L"Nie masz jeszcze własnego wyglądu. Zmień styl, kolory albo czcionkę, a będzie twój.");
    if (c->kind == C_TILE && font_gone(c->r, c->opt))
        return TR(L"This font is not on this PC.", L"Tej czcionki nie ma na tym komputerze.");
    return row_idle(c->r);
}

static unsigned cell_key(const Cell *c)   // changes when the cell has to be painted again
{
    unsigned h = hash_add(2166136261u, c, sizeof *c);
    h = hash_int(h, g_pl | hot_on(c) << 1 | ring_on(c) << 2 | (g_drag && g_drag == c->r) << 3);
    if (c->r) {
        const wchar_t *idle = cell_idle(c);
        h = hash_int(hash_add(h, &idle, sizeof idle), row_new(c->r));
        h = hash_int(h, c->kind == C_TILE || c->kind == C_SEG ? *c->r->v == c->opt : *c->r->v);   // a choice shows only whether it is the one
    }
    switch (c->kind) {
    case C_TILE:
        if (c->r->v == &S.glowCol || c->r->v == &S.outlineCol) h = hash_add(h, pal_now(), 6 * sizeof(float));
        if (c->r->v == &S.fill) h = hash_add(h, pal_plain(), 6 * sizeof(float));
        if ((c->r->v == &S.palette && c->opt == PAL_ALBUM) || (c->r->v == &S.widgetEq && c->opt == 2)) h = hash_add(h, g_album, sizeof g_album);
        if (c->r->v == &S.palette && c->opt == PAL_OWN) h = hash_int(hash_int(h, S.hue), S.ownRgb);
        if (c->r->v == &S.fontId) h = hash_int(h, c->opt < g_faces);
        if (c->r->v == &g_pick && c->opt >= 0 && c->opt < MYPRESET_COUNT) h = hash_str(h, g_presetName[c->opt]);
        break;
    case C_SCREEN: h = hash_int(hash_int(h, S.widgetX), S.widgetY); break;
    case C_FIELD:
        h = hash_int(hash_str(h, field_buf(c->r)), g_textFocus == c->r->v);
        h = hash_int(hash_int(h, S.ownRgb), S.hue);
        break;
    case C_SEARCH: h = hash_int(hash_str(h, g_search), g_searchFocus); break;
    case C_BAR: h = hash_int(h, g_scroll); break;
    case C_TAB: h = hash_int(h, (g_menuTab == c->opt && !g_search[0]) | tab_new(c->opt) << 1); break;
    case C_SUB: h = hash_int(h, g_lookTab == c->opt); break;
    case C_SONG: h = hash_int(hash_int(h, (int)g_npSerial), g_npFound); break;
    case C_TIME: h = hash_int(hash_int(h, g_npSec), g_npLen); break;
    case C_CHIP: h = g_noteUntil ? hash_str(h, g_note) : hash_int(hash_int(h, g_tryRow ? (int)(g_tryRow - ROWS) : -1), g_tryVal); break;
    case C_HELP: {
        const Cell *p = pointed();
        if (p) {
            const wchar_t *idle = cell_idle(p);
            h = hash_add(hash_int(hash_add(h, p, 2 * sizeof(int)), p->r ? (int)(p->r - ROWS) : -1), &idle, sizeof idle);
            if (p->r && p->r->v == &g_pick && p->opt >= 0 && p->opt < MYPRESET_COUNT) h = hash_str(h, g_presetName[p->opt]);
        }
        break; }
    }
    return h;
}

// ---- parts of cells
static void plate(const Cell *c, float rad, bool on, bool hot, int a)
{
    if (on) ui_rect(c->x0, c->y0, c->x1, c->y1, rad, 0, HONEY, hot ? 58 : 44);
    else ui_rect(c->x0, c->y0, c->x1, c->y1, rad, 0, GLASS, hot ? 40 : 21);
    if (on) ui_rect(c->x0, c->y0, c->x1, c->y1, rad, 2, HONEY, a);
    else ui_rect(c->x0, c->y0, c->x1, c->y1, rad, 1, GLASS, hot ? 110 : 22);
}

static void round_dot(float x, float y, float r, COLORREF col, int a) { ui_rect(x - r, y - r, x + r, y + r, r, 0, col, a); }

static COLORREF rgbf(const float *c, float k)
{
    return RGB((int)(clamp01(c[0] * k) * 255 + 0.5f), (int)(clamp01(c[1] * k) * 255 + 0.5f), (int)(clamp01(c[2] * k) * 255 + 0.5f));
}

static void fill_sample(int v, float x0, float y0, float x1, float y1)   // Colour fill: a bar painted that way
{
    const float *p = pal_plain();
    float h = (y1 - y0) / 2;
    if (v == 0) ui_rect(x0, y0, x1, y1, h, 0, rgbf(p, 1), 255);
    else if (v == 2) { Stop st[2] = { { 0, rgbf(p, 1), 255 }, { 1, rgbf(p + 3, 1), 255 } }; ui_grad(x0, y0, x1, y1, h, st, 2); }
    else {
        const int n = 48;
        ui_mask(x0, y0, x1, y1, h);
        for (int i = 0; i < n; i++) {
            float k = i / (n - 1.0f), c[3];
            if (v == FILL_LINE) hue3((i * 4 / n) * 0.27f + 0.02f, c);
            else for (int j = 0; j < 3; j++) c[j] = p[j] + (p[j + 3] - p[j]) * k;
            float a = x0 + (x1 - x0) * i / n, b = x0 + (x1 - x0) * (i + 1) / n;
            ui_rect(floorf(a * U.s) / U.s, y0, floorf(b * U.s) / U.s, y1, 0, 0, rgbf(c, 1), 255);
        }
        ui_mask(0, 0, 0, 0, -1);
    }
}

static void colour_dot(const Row *r, int v, float x, float y)   // Glow colour / Outline colour
{
    const float *p = pal_now();
    static const float WHITE[3] = { 1, 1, 1 }, BLACK[3] = { 0.03f, 0.03f, 0.05f };
    const float *c = r->v == &S.glowCol ? v == 0 ? p + 3 : v == 1 ? p : v == 2 ? WHITE : BLACK : v == 0 ? BLACK : v == 1 ? WHITE : v == 2 ? p + 3 : p;
    round_dot(x, y, 10, rgbf(c, r->v == &S.outlineCol && v == 3 ? 0.35f : 1), 255);
    ui_rect(x - 10, y - 10, x + 10, y + 10, 10, 1, GLASS, 90);
}

static void font_tile(const Cell *c, COLORREF ink, int a)   // the font's name written in it
{
    int v = c->opt;
    if (v < g_faces && !g_face[v]) {
        static const signed char SIZE[FONT_COUNT] = { [2] = 21, [5] = 23, [6] = 20, [7] = 19, [8] = 19, [9] = 19, [10] = 27, [14] = 22, [15] = 18, [19] = 19 };
        const wchar_t *face = v == FONT_PIXEL ? L"Lexend" : FONTS[v];
        int px = (int)((SIZE[v] ? SIZE[v] : 21) * U.s + 0.5f), weight = v == 5 || v == 19 ? FW_NORMAL : FW_SEMIBOLD;
        g_face[v] = ui_font(px, weight, face);
        float w = ui_textw(g_face[v], FONTS[v]), room = c->x1 - c->x0 - 24;
        if (w > room) {   // a long name gets smaller letters
            DeleteObject(g_face[v]);
            g_face[v] = ui_font((int)(px * room / w), weight, face);
        }
#ifdef _WIN32
        wchar_t got[64];
        SelectObject(g_uiCanvas.dc, g_face[v]);
        g_has[v] = GetTextFaceW(g_uiCanvas.dc, 64, got) && _wcsnicmp(got, face, wcslen(face)) ? -1 : 1;
#else
        g_has[v] = 1;
#endif
    }
    if (!g_face[v]) { ui_name(F_BOLD, FONTS[v], c->x0 + 8, c->y0, c->x1 - 8, c->y1, ink, a); return; }
    if (g_has[v] > 0) { ui_text(g_face[v], FONTS[v], c->x0 + 10, c->y0 + 2, c->x1 - 10, c->y1 - 2, ink, a, DT_CENTER | DT_VCENTER); return; }
    wchar_t t[64];
    _snwprintf(t, 64, TR(L"%ls (not on this PC)", L"%ls (brak na tym PC)"), FONTS[v]);
    t[63] = 0;
    ui_name(F_SMALLB, t, c->x0 + 8, c->y0, c->x1 - 8, c->y1, ink, a);
}

static void tile_draw(const Cell *c, bool on, bool hot, int a)
{
    static const wchar_t *const PLACE_NOTE_EN[MODE_COUNT] = { L"High above the horizon", L"Next to you, in the world", L"Like subtitles in a film", L"No lyrics" },
        *const PLACE_NOTE_PL[MODE_COUNT] = { L"Wysoko nad horyzontem", L"Obok ciebie, w świecie", L"Jak napisy w filmie", L"Bez tekstu" };
    const Row *r = c->r;
    const int *v = r->v;
    float x0 = c->x0, y0 = c->y0, x1 = c->x1, y1 = c->y1, h = y1 - y0;
    COLORREF ink = on ? HONEY : CREAM;
    wchar_t t[80];
    int two = v == &S.worldPlace || v == &S.particles || v == &S.widgetLayout || v == &S.widgetEq ? 32 : 20;   // room for the name
    void (*pic)(int, float, float, float, float) = v == &S.worldPlace ? pic_side : v == &S.worldFollow ? pic_follow : v == &S.clouds ? pic_clouds :
        v == &S.screenSide ? pic_side_screen : v == &S.particles ? pic_part : v == &S.moment ? pic_moment : v == &S.widgetLayout ? pic_layout :
        v == &S.widgetBg ? pic_wbg : v == &S.widgetShape ? pic_shape : v == &S.widgetEq ? pic_eq : NULL;
    choice_label(r, c->opt, t, 80);
    if (v == &S.widgetCorner) {   // a corner of the small screen
        ui_rect(x0, y0, x1, y1, 9, 0, on ? RGB(66, 48, 24) : RGB(26, 24, 30), on || hot ? 240 : 190);
        ui_rect(x0, y0, x1, y1, 9, on ? 2 : 1, on ? HONEY : GLASS, on ? 255 : hot ? 200 : 80);
        if (c->opt == 4) ui_name(F_SMALLB, TR(L"Your spot", L"Twoje miejsce"), x0 + 4, y0, x1 - 4, y1, ink, a);
        else {
            ui_rect(x0 + 8, y0 + 9, x0 + 36, y1 - 9, 6, 0, on ? HONEY : GLASS, on ? 230 : hot ? 170 : 110);
            ui_rect(x0 + 44, y0 + 14, x1 - 14, y0 + 20, 3, 0, GLASS, on || hot ? 230 : 130);
            ui_rect(x0 + 44, y0 + 26, x1 - 32, y0 + 31, 2.5f, 0, GLASS, on || hot ? 130 : 80);
        }
        if (a < 255) ui_rect(x0, y0, x1, y1, 9, 0, RGB(34, 27, 22), 110);
        return;
    }
    plate(c, 14, on, hot, a);
    float side = x1, under = y1;   // where the picture ends and the name begins
    if (v == &S.mode) {
        pic_place(c->opt, x0 + 7, y0 + 7, x1 - 7, y1 - 41);
        ui_text(F_BOLD, t, x0 + 13, y1 - 39, x1 - 13, y1 - 20, ink, a, DT_VCENTER);
        ui_text(F_SMALL, TR(PLACE_NOTE_EN, PLACE_NOTE_PL)[c->opt], x0 + 13, y1 - 23, x1 - 13, y1 - 6, SUB, a, DT_VCENTER);
    } else if (v == &g_pick && c->opt >= 0 && c->opt < MYPRESET_COUNT) {
        wchar_t n[4] = { (wchar_t)(L'1' + c->opt), 0 };
        round_dot(x0 + 24, y0 + 23, 12, on ? HONEY : GLASS, on ? 255 : 46);
        ui_text(F_SMALLB, n, x0 + 12, y0 + 11, x0 + 36, y0 + 35, on ? HONEY_INK : CREAM, a, DT_CENTER | DT_VCENTER);
        ui_text(F_BOLD, g_presetName[c->opt][0] ? g_presetName[c->opt] : TR(L"No name", L"Bez nazwy"), x0 + 44, y0 + 12, x1 - 12, y0 + 34, ink, a, DT_VCENTER);
    } else if (v == &S.style || v == &g_pick) ui_name(F_SMALLB, t, x0 + 8, y1 - 23, x1 - 8, y1 - 5, ink, a);   // the sample above it: samples_draw
    else if (v == &S.palette) {
        pic_swatch(c->opt, x0 + 10, y0 + 10, x1 - 10, under = y1 - 28, 8);
        ui_name(F_SMALLB, t, x0 + 5, y1 - 25, x1 - 5, y1 - 5, ink, a);
    } else if (v == &S.fontId) font_tile(c, ink, a);
    else if (v == &S.fill) {
        fill_sample(c->opt, x0 + 14, y0 + 13, x1 - 14, under = y1 - 31);
        ui_name(F_SMALLB, t, x0 + 8, y1 - 26, x1 - 8, y1 - 6, ink, a);
    } else if (v == &S.glowCol || v == &S.outlineCol) {
        colour_dot(r, c->opt, x0 + 26, y0 + h / 2);
        side = x0 + 40;
        ui_text(F_SMALLB, t, x0 + 48, y0, x1 - 10, y1, ink, a, DT_VCENTER);
    } else if (v == &S.widgetAnim) {
        pic_anim(c->opt, x0 + 8, y0 + 7, side = x0 + 58, y1 - 7);
        float y = ui_textw(F_SMALLB, t) > x1 - x0 - 72 ? y0 + h / 2 - 16 : y0 + h / 2 - 8;
        ui_wrap(F_SMALLB, t, x0 + 64, y, x1 - 8, 16, 2, ink, a, 0);
    } else if (pic) {
        pic(c->opt, x0 + 8, y0 + 7, x1 - 8, under = y1 - two - 4);
        ui_name(F_SMALLB, t, x0 + 6, y1 - two - 3, x1 - 6, y1 - 3, ink, a);
    } else ui_name(F_SMALLB, t, x0 + 6, y0, x1 - 6, y1, ink, a);
    if (a < 255 && (side < x1 || under < y1))   // no effect now: the picture steps back too, its name stays readable
        ui_rect(x0 + 2, y0 + 2, fminf(side + 1, x1 - 2), fminf(under + 1, y1 - 2), 12, 0, RGB(34, 27, 22), 110);
}

static void new_dot(const Row *r, HFONT f, const wchar_t *name, float x, float y)   // behind the name of a setting added lately
{
    if (row_new(r)) round_dot(x + ui_textw(f, name) + 9, y, 4, NEW_DOT, 255);
}

static void slider_draw(const Cell *c, const wchar_t *name, bool hot, int a)
{
    const Row *r = c->r;
    wchar_t t[80];
    float x0 = c->x0, x1 = c->x1, y = c->y0 + 33, x = x0 + 10 + slide_k(r) * (x1 - x0 - 20);
    row_value(r, t, 80);
    float w = ui_textw(F_BOLD, t) + 4;
    ui_text(F_BOLD, name, x0, c->y0, x1 - w - 12, c->y0 + 20, CREAM, a, DT_VCENTER);
    new_dot(r, F_BOLD, name, x0, c->y0 + 8);
    ui_text(F_BOLD, t, x1 - w, c->y0, x1, c->y0 + 20, CREAM, a, DT_RIGHT | DT_VCENTER);
    if (r->v == &S.hue) pic_hue(x0, y - 5, x1, y + 5, 5);
    else {
        float from = slide_curved(r) ? (x0 + x1) / 2 : x0;   // timing: from the middle to the knob
        ui_rect(x0, y - 2.5f, x1, y + 2.5f, 2.5f, 0, GLASS, 40);
        ui_rect(fminf(from, x), y - 2.5f, fmaxf(from, x), y + 2.5f, 2.5f, 0, HONEY, a);
    }
    if (g_drag == r) round_dot(x, y, 14, HONEY, 60);
    round_dot(x, y + 1, 10.5f, RGB(0, 0, 0), 70);
    round_dot(x, y, hot || g_drag == r ? 10 : 9, CREAM, a < 255 ? 150 : 255);
}

static void switch_draw(float x1, float y, bool on, bool hot, int a)   // right edge, middle
{
    ui_rect(x1 - 44, y - 12, x1, y + 12, 12, 0, on ? HONEY : GLASS, on ? a : hot ? 66 : 46);
    if (!on) ui_rect(x1 - 44, y - 12, x1, y + 12, 12, 1, GLASS, 60);
    round_dot(on ? x1 - 12 : x1 - 32, y, 8.5f, on ? HONEY_INK : CREAM, a);
}

static void field_draw(const Cell *c, bool hot, int a)
{
    bool focus = g_textFocus == c->r->v, hex = c->r->v == &g_hexRow;
    wchar_t t[CODE_FIELD + 16];
    const wchar_t *b = field_buf(c->r);
    int own = S.ownRgb < 0 ? hue_rgb(S.hue) : S.ownRgb;
    if (hex && !focus) _snwprintf(t, CODE_FIELD + 16, L"#%06X", own);
    else {
        size_t n = wcslen(b), fit = 42;   // a long code: its end, where the typing is
        _snwprintf(t, CODE_FIELD + 16, focus ? L"%ls%ls|" : L"%ls%ls", n > fit ? L"…" : L"", n > fit ? b + n - fit : b);
    }
    t[CODE_FIELD + 15] = 0;
    ui_rect(c->x0, c->y0, c->x1, c->y1, 12, 0, RGB(0, 0, 0), focus ? 120 : 84);
    ui_rect(c->x0, c->y0, c->x1, c->y1, 12, focus ? 1.6f : 1, focus ? HONEY : GLASS, focus ? 255 : hot ? 110 : 40);
    float x = c->x0 + 14;
    if (hex) {
        ui_rect(x, c->y0 + 9, x + 20, c->y1 - 9, 6, 0, RGB(own >> 16 & 255, own >> 8 & 255, own & 255), 255);
        x += 30;
    }
    ui_text(F_TEXT, t[0] ? t : c->text, x, c->y0, c->x1 - 12, c->y1, t[0] ? CREAM : MUTED, a, DT_VCENTER);
}

static const wchar_t *found_text(void)
{
    if (!g_npTitle[0]) return TR(L"Play something in any player", L"Włącz muzykę w dowolnym odtwarzaczu");
    return g_npFound > 0 ? NULL : g_npFound < 0 ? TR(L"looking for the lyrics...", L"szukam tekstu...") : TR(L"no timed lyrics found", L"brak zsynchronizowanego tekstu");
}

static void help_draw(const Cell *c)
{
    const Cell *p = pointed();
    const wchar_t *name, *text, *idle = NULL;
    wchar_t t[96], pick[80] = L"";
    ui_rect(c->x0, c->y0 - 1, c->x1, c->y0, 0, 0, GLASS, 26);
    if (p && p->r) {
        name = TR(p->r->en, p->r->pl);
        text = TR(p->r->hintEn, p->r->hintPl);
        idle = cell_idle(p);
        if (p->kind == C_TILE || p->kind == C_SEG) choice_label(p->r, p->opt, pick, 80);
        if (p->r->v == &g_pick && p->kind == C_TILE && p->opt >= 0 && p->opt < MYPRESET_COUNT)
            text = TR(L"Your saved preset. A click brings back the look, the place of the lyrics and the song panel. Timing, language, keys and updates stay as they are now.",
                L"Twój zapisany preset. Kliknięcie przywraca wygląd, położenie tekstu i panel piosenki. Synchronizacja, język, klawisze i aktualizacje zostają takie, jakie są.");
        else if (p->kind == C_LINK) text = TR(L"Save your own look here and put it back with one click.", L"Tu zapiszesz swój wygląd i przywrócisz go jednym kliknięciem.");
    } else if (p && p->kind == C_DISCORD) {
        name = p->text;
        text = TR(L"Opens the author's Discord in your browser: questions, ideas, preset codes from others.", L"Otwiera Discord autora w przeglądarce: pytania, pomysły i kody presetów od innych.");
    } else {
        name = TR(L"SkyLyrics", L"SkyLyrics");
        text = TR(L"Point at anything to see what it does. Looks show on the line at the top before you click them. "
            L"You can also type to search, use the arrows and Enter, and close the window with Esc.",
            L"Wskaż cokolwiek, a zobaczysz, co robi. Wygląd widać na linijce u góry, zanim go klikniesz. "
            L"Możesz też pisać, aby szukać, używać strzałek i Enter, a okno zamknąć klawiszem Esc.");
    }
    ui_text(F_HEAD, name, c->x0, c->y0 + 6, c->x0 + 280, c->y0 + 25, CREAM, 255, DT_VCENTER);
    if (pick[0]) ui_text(F_SMALL, pick, c->x0, c->y0 + 24, c->x0 + 280, c->y0 + 42, HONEY, 255, DT_VCENTER);
    else if (p && p->kind == C_SLIDER) {
        wchar_t lo[32], hi[32];
        int keep = *p->r->v;
        *p->r->v = p->r->lo; row_value(p->r, lo, 32);
        *p->r->v = p->r->hi; row_value(p->r, hi, 32);
        *p->r->v = keep;
        _snwprintf(t, 96, TR(L"from %ls to %ls", L"od %ls do %ls"), lo, hi);
        t[95] = 0;
        ui_text(F_SMALL, t, c->x0, c->y0 + 24, c->x0 + 280, c->y0 + 42, MUTED, 255, DT_VCENTER);
    }
    float x = c->x0 + 296, y = c->y0 + 7;
    if (idle) {   // why it does nothing now, then as many whole sentences as one line holds
        wchar_t b[256];
        wcsncpy(b, text, 255);
        b[255] = 0;
        while (ui_textw(F_SMALL, b) > c->x1 - x) {
            wchar_t *p = b + wcslen(b) - 1;
            while (p > b && !(p[0] == L'.' && p[1] == L' ')) p--;
            if (p == b) break;
            p[1] = 0;
        }
        ui_text(F_SMALLB, idle, x, y, c->x1, y + 18, AMBER, 255, DT_VCENTER);
        ui_wrap(F_SMALL, b, x, y + 18, c->x1, 18, 1, SUB, 255, 0);
    } else ui_wrap(F_SMALL, text, x, y, c->x1, 18, 2, SUB, 255, 0);
}

static void chip_draw(const Cell *c)   // a message, or what is being tried on
{
    if (!g_tryRow && !g_noteUntil) return;
    wchar_t t[128], v[80];
    if (g_noteUntil) wcscpy(t, g_note);
    else {
        choice_label(g_tryRow, g_tryVal, v, 80);
        _snwprintf(t, 128, TR(L"Trying on: %ls. Click to keep it", L"Przymierzasz: %ls. Kliknij, aby zostawić"), v);
        t[127] = 0;
    }
    float w = fminf(ui_textw(F_SMALLB, t) + 32, c->x1 - c->x0), x = (c->x0 + c->x1 - w) / 2;
    ui_rect(x, c->y0, x + w, c->y1, 16, 0, RGB(20, 18, 24), 150);
    ui_rect(x, c->y0, x + w, c->y1, 16, 1, HONEY, 150);
    ui_text(F_SMALLB, t, x + 12, c->y0, x + w - 12, c->y1, CREAM, 255, DT_CENTER | DT_VCENTER);
}

static void cell_draw(const Cell *c)
{
    const Row *r = c->r;
    bool hot = hot_on(c), on = r && *r->v == c->opt;
    int a = !cell_idle(c) ? 255 : on && (c->kind == C_TILE || c->kind == C_SEG) ? 230 : c->kind == C_LABEL ? 200 : 170;   // dimmed, but what is set stays easy to read
    float x0 = c->x0, y0 = c->y0, x1 = c->x1, y1 = c->y1, my = (y0 + y1) / 2;
    const wchar_t *name = c->text ? c->text : r ? TR(r->en, r->pl) : L"";
    wchar_t t[160];
    switch (c->kind) {
    case C_CARD:
        ui_rect(x0, y0, x1, y1, 18, 0, GLASS, 12);
        ui_rect(x0, y0, x1, y1, 18, 1, GLASS, 20);
        break;
    case C_HEAD: ui_text(F_HEAD, name, x0, y0, x1, y1, CREAM, 255, DT_VCENTER); break;
    case C_LABEL:
        ui_text(F_SMALLB, name, x0, y0, x1, y1, c->opt ? CREAM : SUB, a, (c->opt ? DT_RIGHT : 0) | DT_VCENTER);
        new_dot(r, F_SMALLB, name, x0, y0 + 7);
        break;
    case C_NOTE:
        if (c->opt) ui_text(F_SMALL, name, x0, y0, x1, y1, MUTED, 255, (c->opt == 2 ? DT_CENTER : DT_RIGHT) | DT_VCENTER);
        else ui_wrap(F_SMALL, name, x0, y0, x1, 18, (int)((y1 - y0) / 18), MUTED, 255, 0);
        break;
    case C_VALUE:
        row_value(r, t, 160);
        ui_text(F_BOLD, t, x0, y0, x1, y1, CREAM, a, DT_CENTER | DT_VCENTER);
        break;
    case C_SONG: {
        ui_cover(g_npTitle[0] ? g_npArt : L"", x0, y0 + 1, 42, 9, F_ICONT, L"\xE8D6", 255);   // the note of the icon font
        const wchar_t *f = found_text();
        _snwprintf(t, 160, f && g_npArtist[0] ? L"%.90ls  ·  %ls" : L"%.150ls%ls", g_npArtist, f ? f : L"");
        t[159] = 0;
        ui_text(F_BOLD, g_npTitle[0] ? g_npTitle : TR(L"Nothing is playing", L"Nic teraz nie gra"), x0 + 54, y0 + 3, x1, y0 + 23, CREAM, 255, DT_VCENTER);
        ui_text(F_SMALL, t, x0 + 54, y0 + 22, x1, y0 + 41, SUB, 255, DT_VCENTER);
        break; }
    case C_TIME:
        if (!g_npLen) break;
        _snwprintf(t, 160, L"%d:%02d / %d:%02d", g_npSec / 60, g_npSec % 60, g_npLen / 60, g_npLen % 60);
        ui_text(F_SMALL, t, x0, y0, x1, y1, SUB, 255, DT_VCENTER);
        break;
    case C_CHIP: chip_draw(c); break;
    case C_SCREEN:
        if (!c->opt) pic_screen(x0, y0, x1, y1);
        else {   // where the panel was dragged to, over the tiles of the corners
            float x = x0 + 8 + (x1 - x0 - 108) * S.widgetX / 1000, y = y0 + 8 + (y1 - y0 - 54) * S.widgetY / 1000;
            ui_rect(x, y, x + 92, y + 38, 8, 0, HONEY, a < 255 ? 40 : 90);
            ui_rect(x, y, x + 92, y + 38, 8, 2, HONEY, a);
        }
        break;
    case C_BAR: {
        float h = (y1 - y0) * RESULTS_SEEN / c->opt, y = y0 + (y1 - y0 - h) * g_scroll / (c->opt - RESULTS_SEEN);
        ui_rect(x0, y0, x1, y1, 3, 0, GLASS, 20);
        ui_rect(x0, y, x1, y + h, 3, 0, GLASS, 110);
        break; }
    case C_HELP: help_draw(c); break;
    case C_TAB: {
        bool sel = g_menuTab == c->opt && !g_search[0];
        if (sel) ui_rect(x0, y0, x1, y1, 20, 0, HONEY, 255);
        else if (hot) ui_rect(x0, y0, x1, y1, 20, 0, GLASS, 34);
        ui_text(F_ICON, TAB_ICON[c->opt], x0 + 14, y0, x0 + 34, y1, sel ? HONEY_INK : SUB, 255, DT_CENTER | DT_VCENTER);
        ui_text(F_BOLD, name, x0 + 40, y0, x1, y1, sel ? HONEY_INK : CREAM, 255, DT_VCENTER);
        if (tab_new(c->opt)) round_dot(x1 - 8, y0 + 8, 4, NEW_DOT, 255);
        break; }
    case C_SUB: {
        bool sel = g_lookTab == c->opt;
        ui_text(F_BOLD, name, x0 + 10, y0, x1, y1 - 2, sel ? CREAM : hot ? CREAM : MUTED, 255, DT_VCENTER);
        if (sel || hot) ui_rect(x0 + 10, y1 - 4, x1 - 10, y1 - 1, 1.5f, 0, sel ? HONEY : GLASS, sel ? 255 : 60);
        break; }
    case C_SEARCH: {
        bool f = g_searchFocus || g_search[0];
        ui_rect(x0, y0, x1, y1, 18, 0, RGB(0, 0, 0), f ? 110 : 76);
        ui_rect(x0, y0, x1, y1, 18, f ? 1.6f : 1, f ? HONEY : GLASS, f ? 255 : hot ? 110 : 40);
        ui_text(F_ICON, L"\xE721", x0 + 10, y0, x0 + 34, y1, f ? HONEY : SUB, 255, DT_CENTER | DT_VCENTER);
        _snwprintf(t, 160, f ? L"%ls|" : L"%ls", g_search[0] || f ? g_search : TR(L"Search settings", L"Szukaj ustawień"));
        ui_text(F_TEXT, t, x0 + 42, y0, x1 - 14, y1, f ? CREAM : MUTED, 255, DT_VCENTER);
        break; }
    case C_DISCORD:
        ui_rect(x0, y0, x1, y1, 18, 0, RGB(16, 18, 30), hot ? 170 : 110);
        ui_rect(x0, y0, x1, y1, 18, 1, GLASS, hot ? 150 : 60);
        ui_text(F_ICON, L"\xE8BD", x0 + 12, y0, x0 + 34, y1, CREAM, 255, DT_CENTER | DT_VCENTER);
        ui_text(F_SMALLB, name, x0 + 40, y0, x1 - 8, y1, CREAM, 255, DT_VCENTER);
        break;
    case C_CLOSE:
        ui_rect(x0, y0, x1, y1, 18, 0, hot ? RGB(196, 74, 58) : RGB(16, 18, 30), hot ? 255 : 110);
        ui_rect(x0, y0, x1, y1, 18, 1, GLASS, hot ? 120 : 60);
        ui_text(F_ICONS, L"\xE8BB", x0, y0, x1, y1, CREAM, 255, DT_CENTER | DT_VCENTER);
        break;
    case C_TILE: tile_draw(c, on, hot, a); break;
    case C_SEG: {
        int n = r->hi - r->lo + 1, i = c->opt - r->lo;
        float w = x1 - x0;
        if (!i) {   // the shared trough, drawn by the first one
            ui_rect(x0, y0, x0 + w * n, y1, 12, 0, GLASS, 20);
            ui_rect(x0, y0, x0 + w * n, y1, 12, 1, GLASS, 26);
        }
        if (on) { ui_rect(x0 + 3, y0 + 3, x1 - 3, y1 - 3, 9, 0, HONEY, a < 255 ? 34 : 54); ui_rect(x0 + 3, y0 + 3, x1 - 3, y1 - 3, 9, 1.5f, HONEY, a); }
        else if (hot) ui_rect(x0 + 3, y0 + 3, x1 - 3, y1 - 3, 9, 0, GLASS, 30);
        choice_label(r, c->opt, t, 160);
        ui_text(F_SMALLB, t, x0 + 6, y0, x1 - 6, y1, on ? HONEY : CREAM, a, DT_CENTER | DT_VCENTER);
        break; }
    case C_SLIDER: slider_draw(c, name, hot, a); break;
    case C_TOGGLE:
        ui_text(F_BOLD, name, x0, y0, x1 - 56, y1, CREAM, a, DT_VCENTER);
        switch_draw(x1, my, *r->v != 0, hot, a);
        break;
    case C_BUTTON:
        if (r->v == &g_saveTo && y1 - y0 > 50) {   // an empty place for a preset
            ui_rect(x0, y0, x1, y1, 14, 0, GLASS, hot ? 30 : 8);
            ui_rect(x0, y0, x1, y1, 14, 1.2f, GLASS, hot ? 130 : 46);
            float x = (x0 + x1 - ui_textw(F_SMALLB, name) - 30) / 2;
            ui_text(F_ICON, L"\xE710", x, y0, x + 24, y1, SUB, 255, DT_CENTER | DT_VCENTER);
            ui_text(F_SMALLB, name, x + 30, y0, x1 - 8, y1, CREAM, 255, DT_VCENTER);
            break;
        }
        if (r->v == &g_actLyrics || r->v == &g_actSite || r->v == &g_actCopy) { row_value(r, t, 160); name = t; }
        ui_rect(x0, y0, x1, y1, 12, 0, GLASS, hot ? 56 : 32);
        ui_rect(x0, y0, x1, y1, 12, 1, GLASS, hot ? 130 : 44);
        ui_text(F_SMALLB, name, x0 + 8, y0, x1 - 8, y1, CREAM, 255, DT_CENTER | DT_VCENTER);
        break;
    case C_FIELD: field_draw(c, hot, a); break;
    case C_STEP:
        ui_rect(x0, y0, x1, y1, 12, 0, RGB(20, 18, 24), hot && a == 255 ? 190 : 120);
        ui_rect(x0, y0, x1, y1, 12, 1, GLASS, hot && a == 255 ? 160 : 56);
        ui_text(F_SMALLB, name, x0 + 4, y0, x1 - 4, y1, CREAM, a, DT_CENTER | DT_VCENTER);
        break;
    case C_LINK:
        if (r) {   // as a tile among the looks, marked while one of the player's presets is on
            on = *r->v >= 0 && *r->v < MYPRESET_COUNT;
            plate(c, 14, on, hot, 255);
            ui_name(F_SMALLB, name, x0 + 8, y1 - 23, x1 - 8, y1 - 5, on ? HONEY : CREAM, 255);
            ui_text(F_ICONT, L"\xE728", x0, y0 + 4, x1, y1 - 22, HONEY, 255, DT_CENTER | DT_VCENTER);
            break;
        }
        ui_text(F_SMALLB, name, x0, y0, x1 - 20, y1, hot ? CREAM : HONEY, 255, DT_RIGHT | DT_VCENTER);
        ui_text(F_ICONS, L"\xE76C", x1 - 16, y0 + 1, x1, y1 + 1, hot ? CREAM : HONEY, 255, DT_CENTER | DT_VCENTER);
        break;
    case C_RESULT:
        plate(c, 12, false, hot, 255);
        ui_text(F_BOLD, name, x0 + 16, y0, x0 + 380, y1, CREAM, a, DT_VCENTER);
        row_path(r, t, 160);
        ui_text(F_SMALL, t, x0 + 396, y0, x0 + 720, y1, SUB, 255, DT_VCENTER);
        if (r->kind != K_TEXT && r->v != &g_saveTo) {
            choice_label(r, *r->v, t, 160);
            ui_text(F_SMALLB, t, x0 + 736, y0, x1 - 16, y1, HONEY, a, DT_RIGHT | DT_VCENTER);
        }
        break;
    }
    if (ring_on(c)) ui_rect(x0 - 3, y0 - 3, x1 + 3, y1 + 3, c->kind == C_TAB || c->kind == C_SEARCH || c->kind == C_CLOSE || c->kind == C_DISCORD ? 23 : 15, 2, CREAM, 235);
}

// Everything that touches the box (menu units), from the window's own background up.
static void paint(float x0, float y0, float x1, float y1)
{
    static const Stop BODY[2] = { { 0, RGB(48, 38, 31), 232 }, { 1, RGB(28, 23, 19), 238 } }, SHADE[2] = { { 0, RGB(18, 15, 16), 0 }, { 1, RGB(18, 15, 16), 200 } };
    ui_clip(x0, y0, x1, y1);
    for (int y = U.y0; y < U.y1; y++) memset(U.px + (y * U.w + U.x0) * 4, 0, (size_t)(U.x1 - U.x0) * 4);
    if (y1 > STAGE_H) {
        ui_clip(x0, fmaxf(y0, STAGE_H), x1, y1);
        ui_grad(0, 0, MENU_W, MENU_H, 28, BODY, 2);
    }
    if (y0 < STAGE_H) {
        ui_clip(x0, y0, x1, fminf(y1, STAGE_H));
        pic_stage(0, 0, MENU_W, STAGE_H, 28);
        ui_grad(0, 150, MENU_W, STAGE_H, 0, SHADE, 2);
        ui_rect(36, 20, 64, 48, 8, 0, HONEY, 255);
        ui_text(F_ICON, L"\xEC4F", 36, 20, 64, 48, HONEY_INK, 255, DT_CENTER | DT_VCENTER);
        ui_text(F_TITLE, L"SkyLyrics", 76, 20, 176, 48, CREAM, 255, DT_VCENTER);
        ui_text(F_SMALL, L"v" SL_VERSION, 176, 22, 300, 50, SUB, 255, DT_VCENTER);
    }
    ui_clip(x0, y0, x1, y1);
    ui_rect(0, 0, MENU_W, MENU_H, 28, 1, GLASS, 36);
    for (int i = 0; i < g_cells; i++) {
        const Cell *c = &g_cell[i];
        float right = c->kind == C_SEG && c->opt == c->r->lo ? c->x0 + (c->x1 - c->x0) * (c->r->hi - c->r->lo + 1) : c->x1;
        if (c->x0 - 4 < x1 && right + 4 > x0 && c->y0 - 4 < y1 && c->y1 + 4 > y0) cell_draw(c);
    }
}

static void menu_render(float s)
{
    if (!g_ready || !canvas_init(&g_uiCanvas, UI_MAX_W, UI_MAX_H)) return;
    static float scale;
    static bool pl;
    static struct { unsigned key; float x0, y0, x1, y1; } was[CELL_MAX];
    static int wasN;
    bool all = s != scale || pl != g_pl || !wasN;
    ui_fonts(s);
    ui_begin(g_menuPix, (int)(MENU_W * s + 0.5f), (int)(MENU_H * s + 0.5f), s);
    if (all) {
        int sub = 0;
        for (int i = 0; i < TAB_COUNT; i++) g_tabW[i] = ceilf(ui_textw(F_BOLD, TR(TAB_EN, TAB_PL)[i])) + 58;
        for (const Row *r = ROWS; r < ROWS + ROW_COUNT; r++) if (r->tab == 1 && r->kind == K_HEADER) g_subW[sub++] = ceilf(ui_textw(F_BOLD, TR(r->en, r->pl))) + 1;
        g_discordW = ceilf(ui_textw(F_SMALLB, TR(L"Help on Discord", L"Pomoc na Discordzie"))) + 60;
    }
    layout();
    look_swap();   // the tiles show what is set, not what is being tried on
    int changed = 0, n = g_cells > wasN ? g_cells : wasN;
    static unsigned key[CELL_MAX];
    for (int i = 0; i < n; i++) {
        key[i] = i < g_cells ? cell_key(&g_cell[i]) : 0;
        changed += i >= wasN || key[i] != was[i].key;
    }
    all |= changed > 10;
    if (all) {
        paint(0, 0, MENU_W, MENU_H);
        upload(g_menuTex, U.w, U.h, GL_BGRA, g_menuPix);
    }
    for (int i = 0; i < n; i++) {
        if (i < wasN && key[i] == was[i].key) continue;
        const Cell *c = &g_cell[i];
        if (!all) {   // where it was, and where it is now
            float b[4] = { 1e9f, 1e9f, -1e9f, -1e9f };
            if (i < wasN) { b[0] = was[i].x0; b[1] = was[i].y0; b[2] = was[i].x1; b[3] = was[i].y1; }
            if (i < g_cells) { b[0] = fminf(b[0], c->x0); b[1] = fminf(b[1], c->y0); b[2] = fmaxf(b[2], c->x1); b[3] = fmaxf(b[3], c->y1); }
            paint(b[0] - 5, b[1] - 5, b[2] + 5, b[3] + 5);
            upload_at(g_menuTex, U.y0, U.w, U.y1 - U.y0, GL_BGRA, g_menuPix + (size_t)U.y0 * U.w * 4);
        }
        if (i < g_cells) { was[i].key = key[i]; was[i].x0 = c->x0; was[i].y0 = c->y0; was[i].x1 = c->x1; was[i].y1 = c->y1; }
    }
    wasN = g_cells;
    scale = s;
    pl = g_pl;
    look_swap();
    g_menuPW = U.w;
    g_menuPH = U.h;
}
