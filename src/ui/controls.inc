// ---- UI renderer (menu, widget): antialiased rounded shapes, gradients and text with real alpha,
// drawn at the screen's own pixel scale so nothing is stretched. Coordinates are in menu units (x U.s).
// GDI only rasterises text: white on black into g_uiCanvas, read back as coverage. Runs only when
// something changed, never per frame.

static unsigned char g_menuPix[UI_MAX_W * UI_MAX_H * 4];        // straight-alpha BGRA, row stride = U.w
static unsigned char g_widPix[4 * WID_W * WID_TEX_H * 4];       // the song panel up to scale 4
static Canvas g_uiCanvas;
// Where the drawing goes: pixels, size, scale, clip box, and a rounded mask (mrad < 0 = none), all in pixels.
static struct { unsigned char *px; int w, h; float s; int x0, y0, x1, y1; float mx, my, mhx, mhy, mrad; } U;

static void ui_begin(unsigned char *px, int w, int h, float s)
{
    U.px = px;
    U.w = w < UI_MAX_W ? w : UI_MAX_W;
    U.h = h < UI_MAX_H ? h : UI_MAX_H;
    U.s = s;
    U.x0 = U.y0 = 0;
    U.x1 = U.w;
    U.y1 = U.h;
    U.mrad = -1;
}

static void ui_clip(float x0, float y0, float x1, float y1)
{
    U.x0 = clampi((int)floorf(x0 * U.s), 0, U.w);
    U.y0 = clampi((int)floorf(y0 * U.s), 0, U.h);
    U.x1 = clampi((int)ceilf(x1 * U.s), U.x0, U.w);
    U.y1 = clampi((int)ceilf(y1 * U.s), U.y0, U.h);
}

// What is drawn next shows only inside this rounded box; rad < 0 = everywhere again.
static void ui_mask(float x0, float y0, float x1, float y1, float rad)
{
    U.mx = (x0 + x1) / 2 * U.s;
    U.my = (y0 + y1) / 2 * U.s;
    U.mhx = (x1 - x0) / 2 * U.s;
    U.mhy = (y1 - y0) / 2 * U.s;
    U.mrad = rad * U.s;
}

static void ui_px(int i, int b, int g, int r, int a)   // "over", a = 0..255
{
    if (a <= 0) return;
    unsigned char *d = U.px + i * 4;
    if (a >= 255 || !d[3]) { d[0] = (unsigned char)b; d[1] = (unsigned char)g; d[2] = (unsigned char)r; d[3] = (unsigned char)(a > 255 ? 255 : a); return; }
    int da = d[3] * (255 - a) / 255, oa = a + da;
    d[0] = (unsigned char)((b * a + d[0] * da) / oa);
    d[1] = (unsigned char)((g * a + d[1] * da) / oa);
    d[2] = (unsigned char)((r * a + d[2] * da) / oa);
    d[3] = (unsigned char)oa;
}

// n pixels in a row, one colour and alpha. Flat backgrounds repeat: the last blend is used again.
static void ui_run(int i, int n, int b, int g, int r, int a)
{
    unsigned *d = (unsigned *)U.px + i, in = 0, out = 0;
    for (int k = 0; k < n; k++) {
        if (k && d[k] == in) { d[k] = out; continue; }
        in = d[k];
        ui_px(i + k, b, g, r, a);
        out = d[k];
    }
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

static float mask_cov(int x, int y) { return U.mrad < 0 ? 1 : rr_cov(x + 0.5f, y + 0.5f, U.mx, U.my, U.mhx, U.mhy, U.mrad, 0); }

static void ui_rect(float x0, float y0, float x1, float y1, float rad, float stroke, COLORREF col, int a)
{
    float s = U.s;
    x0 *= s; y0 *= s; x1 *= s; y1 *= s; rad *= s; stroke *= s;
    float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hx = (x1 - x0) / 2, hy = (y1 - y0) / 2;
    if (hx <= 0 || hy <= 0) return;
    rad = fminf(rad, fminf(hx, hy));
    int ix0 = clampi((int)floorf(x0), U.x0, U.x1), ix1 = clampi((int)ceilf(x1), U.x0, U.x1);
    int iy0 = clampi((int)floorf(y0), U.y0, U.y1), iy1 = clampi((int)ceilf(y1), U.y0, U.y1);
    // Between the rounded ends the coverage is the same along a whole row: one distance per row.
    float inset = fmaxf(rad, stroke) + 1;
    int left = clampi((int)ceilf(x0 + inset), ix0, ix1), right = clampi((int)floorf(x1 - inset), left, ix1);
    if (U.mrad >= 0) right = left;
    int b = GetBValue(col), g = GetGValue(col), r = GetRValue(col);
    for (int y = iy0; y < iy1; y++)
        for (int x = ix0, n; x < ix1; x += n) {
            n = x == left && right > left ? right - left : 1;
            float c = rr_cov(x + 0.5f, y + 0.5f, cx, cy, hx, hy, rad, stroke);
            if (c > 0 && U.mrad >= 0) c *= mask_cov(x, y);
            if (c > 0) ui_run(y * U.w + x, n, b, g, r, (int)(a * c + 0.5f));
        }
}

// Colours from top to bottom in a rounded box, dithered so that dark ones show no bands.
typedef struct { float at; COLORREF c; int a; } Stop;   // at: 0 = top, 1 = bottom
static void ui_grad(float x0, float y0, float x1, float y1, float rad, const Stop *st, int n)
{
    static const unsigned char BAYER[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    float s = U.s;
    x0 *= s; y0 *= s; x1 *= s; y1 *= s; rad *= s;
    float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hx = (x1 - x0) / 2, hy = (y1 - y0) / 2;
    if (hx <= 0 || hy <= 0) return;
    int ix0 = clampi((int)floorf(x0), U.x0, U.x1), ix1 = clampi((int)ceilf(x1), U.x0, U.x1);
    int iy0 = clampi((int)floorf(y0), U.y0, U.y1), iy1 = clampi((int)ceilf(y1), U.y0, U.y1);
    int left = (int)ceilf(x0 + rad + 1), right = (int)floorf(x1 - rad - 1);
    for (int y = iy0; y < iy1; y++) {
        float t = clamp01((y + 0.5f - y0) / (y1 - y0));
        int k = 0;
        while (k < n - 2 && t > st[k + 1].at) k++;
        const Stop *p = &st[k], *q = n > 1 ? p + 1 : p;
        float f = q->at > p->at ? clamp01((t - p->at) / (q->at - p->at)) : 0;
        float b = GetBValue(p->c) + (GetBValue(q->c) - GetBValue(p->c)) * f, g = GetGValue(p->c) + (GetGValue(q->c) - GetGValue(p->c)) * f,
            r = GetRValue(p->c) + (GetRValue(q->c) - GetRValue(p->c)) * f, a = p->a + (q->a - p->a) * f;
        unsigned char px[4][4];   // the row repeats every four pixels
        for (int i = 0; i < 4; i++) {
            float d = (BAYER[(y & 3) * 4 + i] + 0.5f) / 16;
            px[i][0] = (unsigned char)(b + d); px[i][1] = (unsigned char)(g + d); px[i][2] = (unsigned char)(r + d); px[i][3] = (unsigned char)(a + 0.5f);
        }
        for (int x = ix0; x < ix1; x++) {
            const unsigned char *v = px[x & 3];
            int i = y * U.w + x;
            bool flat = x >= left && x < right && U.mrad < 0;
            if (flat && !((unsigned *)U.px)[i]) { memcpy(U.px + i * 4, v, 4); continue; }
            float c = flat ? 1 : rr_cov(x + 0.5f, y + 0.5f, cx, cy, hx, hy, rad, 0) * mask_cov(x, y);
            if (c > 0) ui_px(i, v[0], v[1], v[2], (int)(v[3] * c + 0.5f));
        }
    }
}

static float ui_textw(HFONT f, const wchar_t *t)
{
    SIZE e = { 0, 0 };
    SelectObject(g_uiCanvas.dc, f);
    GetTextExtentPoint32W(g_uiCanvas.dc, t, (int)wcslen(t), &e);
    return e.cx / U.s;
}

#ifndef UI_CUT
#define UI_CUT(f, t, room)   // tools/menu_test.c counts the texts that do not fit
#endif
static void ui_text(HFONT f, const wchar_t *t, float x0, float y0, float x1, float y1, COLORREF col, int a, UINT fmt)
{
    Canvas *cv = &g_uiCanvas;
    float s = U.s;
    RECT r = { (LONG)(x0 * s), (LONG)(y0 * s), (LONG)(x1 * s + 0.5f), (LONG)(y1 * s + 0.5f) };
    RECT c = { clampi(r.left, U.x0, U.x1), clampi(r.top, U.y0, U.y1), clampi(r.right, U.x0, U.x1), clampi(r.bottom, U.y0, U.y1) };
    UI_CUT(f, t, (r.right - r.left) / s);
    if (c.right <= c.left || c.bottom <= c.top || !t[0]) return;
    FillRect(cv->dc, &c, (HBRUSH)GetStockObject(BLACK_BRUSH));
    SelectObject(cv->dc, f);
    SetTextColor(cv->dc, RGB(255, 255, 255));
    DrawTextW(cv->dc, t, -1, &r, fmt | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    GdiFlush();
    int cb = GetBValue(col), cg = GetGValue(col), cr = GetRValue(col);
    for (int y = c.top; y < c.bottom; y++) {
        const unsigned char *p = cv->bits + (y * cv->w + c.left) * 4;
        for (int x = c.left; x < c.right; x++, p += 4) {
            if (!*(const unsigned *)p) continue;   // most of the box is empty
            int cov = (p[0] + p[1] + p[2]) / 3;
            if (cov) ui_px(y * U.w + x, cb, cg, cr, cov * a / 255);
        }
    }
}

// The album cover, or a note (sign, in the font note) on brown when there is none, as a rounded square.
static void ui_cover(const wchar_t *art, float x, float y, float size, float rad, HFONT note, const wchar_t *sign, int a)
{
    HDC dc = g_uiCanvas.dc;
    float s = U.s;
    int px0 = (int)(x * s), py0 = (int)(y * s), pw = (int)(size * s + 0.5f);
#ifdef _WIN32
    HBITMAP bmp = art[0] ? (HBITMAP)LoadImageW(NULL, art, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION) : NULL;
    if (bmp) {
        BITMAP bi;
        GetObject(bmp, sizeof bi, &bi);
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ old = SelectObject(m, bmp);
        SetStretchBltMode(dc, HALFTONE);
        SetBrushOrgEx(dc, 0, 0, NULL);
        StretchBlt(dc, px0, py0, pw, pw, m, 0, 0, bi.bmWidth, bi.bmHeight, SRCCOPY);
        SelectObject(m, old);
        DeleteDC(m);
        DeleteObject(bmp);
    } else
#else
    (void)art;   // no covers on Linux yet: the note
#endif
    {
        RECT r = { px0, py0, px0 + pw, py0 + pw };
        HBRUSH br = CreateSolidBrush(RGB(58, 43, 29));
        FillRect(dc, &r, br);
        DeleteObject(br);
        SelectObject(dc, note);
        SetTextColor(dc, RGB(242, 192, 102));
        DrawTextW(dc, sign, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    GdiFlush();
    float h = pw / 2.0f;
    for (int iy = py0 > U.y0 ? py0 : U.y0; iy < py0 + pw && iy < U.y1; iy++)
        for (int ix = px0 > U.x0 ? px0 : U.x0; ix < px0 + pw && ix < U.x1; ix++) {
            float k = rr_cov(ix + 0.5f, iy + 0.5f, px0 + h, py0 + h, h, h, rad * s, 0);
            const unsigned char *p = g_uiCanvas.bits + (iy * g_uiCanvas.w + ix) * 4;
            if (k > 0) ui_px(iy * U.w + ix, p[0], p[1], p[2], (int)(k * a));
        }
}
