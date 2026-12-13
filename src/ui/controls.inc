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

static void ui_box(float x0, float y0, float x1, float y1, float rad, float stroke, COLORREF col, int a, bool clearBase)
{
    float s = U.s;
    x0 *= s; y0 *= s; x1 *= s; y1 *= s; rad *= s; stroke *= s;
    float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hx = (x1 - x0) / 2, hy = (y1 - y0) / 2;
    if (hx <= 0 || hy <= 0) return;
    rad = fminf(rad, fminf(hx, hy));
    int ix0 = clampi((int)floorf(x0), 0, U.w), ix1 = clampi((int)ceilf(x1), 0, U.w);
    int iy0 = clampi((int)floorf(y0), U.clipY0, U.clipY1), iy1 = clampi((int)ceilf(y1), U.clipY0, U.clipY1);
    // Only the rounded edges need a distance calculation. Inside the inset the
    // fill has full coverage and a stroke is transparent, even at fractional zoom.
    float inset = fmaxf(rad, stroke) + 1;
    int left = clampi((int)ceilf(x0 + inset), ix0, ix1);
    int right = clampi((int)floorf(x1 - inset), left, ix1);
    int b = GetBValue(col), g = GetGValue(col), r = GetRValue(col);
    for (int y = iy0; y < iy1; y++) {
        bool inner = y >= y0 + inset && y + 1 <= y1 - inset && right > left;
        int x = ix0;
        while (x < ix1) {
            if (inner && x == left) {
                if (stroke > 0) x = right;
                else if (clearBase) {
                    for (; x < right; ++x) {
                        unsigned char *d = g_uiPix + 4 * (y * U.w + x);
                        d[0] = b; d[1] = g; d[2] = r; d[3] = a;
                    }
                } else for (; x < right; ++x) ui_px(y * U.w + x, b, g, r, a);
                continue;
            }
            float c = rr_cov(x + 0.5f, y + 0.5f, cx, cy, hx, hy, rad, stroke);
            if (c > 0) ui_px(y * U.w + x, b, g, r, (int)(a * c + 0.5f));
            ++x;
        }
    }
}

static void ui_rect(float x0, float y0, float x1, float y1, float rad, float stroke, COLORREF col, int a)
{
    ui_box(x0, y0, x1, y1, rad, stroke, col, a, false);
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
    F_ROW = ui_font((int)(16 * s + 0.5f), FW_NORMAL, L"Segoe UI");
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
