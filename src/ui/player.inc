// ---------------------------------------------------------------- now-playing widget
// Built with the UI renderer at its on-screen size (ws = pixels per widget unit).
static HFONT g_widTitleFont, g_widArtistFont;
static float g_widFontScale, g_widTX = 22;   // g_widTX: where the text starts (widget units)
static float g_widUW = WID_W;                // panel width in widget units (Cover only is square)
static float g_widCov[3];                    // cover centre x, y and radius (widget units), for the vinyl spin
static unsigned char g_shA[UI_MAX_W * WID_TEX_H], g_shB[UI_MAX_W * WID_TEX_H];

static void widget_render(const wchar_t *title, const wchar_t *artist, const wchar_t *art, float ws)
{
    if (!g_ready || !canvas_init(&g_uiCanvas, UI_MAX_W, UI_MAX_H)) return;
    if (ws > 4.0f) ws = 4.0f;
    Canvas *c = &g_uiCanvas;
    HDC dc = c->dc;
    int bgs = S.widgetBg;
    if (ws != g_widFontScale) {
        if (g_widTitleFont) { DeleteObject(g_widTitleFont); DeleteObject(g_widArtistFont); }
        g_widTitleFont = ui_font((int)(27 * ws + 0.5f), FW_BOLD, L"Segoe UI");
        g_widArtistFont = ui_font((int)(20 * ws + 0.5f), FW_SEMIBOLD, L"Segoe UI");
        g_widFontScale = ws;
    }
    bool only = S.widgetLayout == WLAY_COVER, disc = S.widgetShape == WSHAPE_VINYL, round = S.widgetShape != WSHAPE_SQUARE;
    g_widUW = only ? WID_H : WID_W;
    ui_begin(g_widPix, (int)(g_widUW * ws + 0.5f), (int)(WID_H * ws + 0.5f), ws);
    memset(g_widPix, 0, (size_t)U.w * U.h * 4);
    if (bgs == WBG_GLASS) ui_rect(0, 0, g_widUW, WID_H, 30, 0, RGB(8, 8, 12), 110);
    if (bgs == WBG_CARD) {
        ui_rect(0, 0, g_widUW, WID_H, 26, 0, RGB(18, 15, 13), 228);
        ui_rect(0, 0, g_widUW, WID_H, 26, 1.2f, RGB(255, 214, 150), 54);
    }
    bool line = S.widgetLayout == WLAY_LINE;
    float cs = line ? 52 : WID_H - 24, cy = (WID_H - cs) / 2, tx = line ? 14 : 22;
    RECT all = { 0, 0, U.w, U.h };
    g_widCov[2] = 0;
    if (S.widgetCover || only) {
        float cx = line ? 8 : 12, rad = round ? cs / 2 : line ? 10 : 14;
        if (disc) { g_widCov[0] = cx + cs / 2; g_widCov[1] = cy + cs / 2; g_widCov[2] = cs / 2; }
        ui_cover(art, cx, cy, cs, rad, g_widTitleFont, L"♪", bgs == WBG_NONE ? 240 : 255);
        if (disc) {   // grooves and the centre hole (they turn with the cover in the shader); sizes for an 80-unit cover
            float k = cs / 80, mx = cx + cs / 2, my = cy + cs / 2;
            ui_rect(cx + 7 * k, cy + 7 * k, cx + cs - 7 * k, cy + cs - 7 * k, cs / 2, 0.8f, RGB(0, 0, 0), 70);
            ui_rect(cx + 17 * k, cy + 17 * k, cx + cs - 17 * k, cy + cs - 17 * k, cs / 2, 0.8f, RGB(0, 0, 0), 55);
            ui_rect(mx - 8 * k, my - 8 * k, mx + 8 * k, my + 8 * k, 8 * k, 0, RGB(20, 18, 22), 255);
            ui_rect(mx - 2.5f * k, my - 2.5f * k, mx + 2.5f * k, my + 2.5f * k, 2.5f * k, 0, RGB(230, 224, 210), 255);
        }
        if (only && bgs == WBG_NONE) ui_rect(cx, cy, cx + cs, cy + cs, rad, 1.0f, RGB(255, 255, 255), 40);
        tx = cx + cs + 14;
    }
    g_widTX = tx;
    if (only) {   // no text: just the cover
        upload(g_widTex, U.w, U.h, GL_BGRA, g_widPix);
        g_widPW = U.w;
        g_widPH = U.h;
        return;
    }
    // Text: title in the red channel, artist in the green one, one GDI pass for both.
    FillRect(dc, &all, (HBRUSH)GetStockObject(BLACK_BRUSH));
    float tr = WID_W - 66;
    if (line) {
        SelectObject(dc, g_widTitleFont);
        RECT m = { 0, 0, 0, 0 };   // DrawText's own width: GetTextExtent runs short and the title lost letters to "..."
        DrawTextW(dc, title, -1, &m, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        float tw = fminf(m.right / ws + 1, tr - tx);
        RECT r1 = { (LONG)(tx * ws), 0, (LONG)((tx + tw) * ws + 1), U.h };
        SetTextColor(dc, RGB(255, 0, 0));
        DrawTextW(dc, title, -1, &r1, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (artist[0] && tx + tw + 30 < tr) {
            SelectObject(dc, g_widArtistFont);
            SetTextColor(dc, RGB(0, 255, 0));
            RECT r2 = { (LONG)((tx + tw + 6) * ws), 0, (LONG)((tx + tw + 24) * ws), U.h };
            DrawTextW(dc, L"·", -1, &r2, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            RECT r3 = { (LONG)((tx + tw + 26) * ws), (LONG)(2 * ws), (LONG)(tr * ws), U.h };
            DrawTextW(dc, artist, -1, &r3, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
    } else {
        SelectObject(dc, g_widTitleFont);
        SetTextColor(dc, RGB(255, 0, 0));
        RECT r1 = { (LONG)(tx * ws), (LONG)(14 * ws), (LONG)(tr * ws), (LONG)(52 * ws) };
        DrawTextW(dc, title, -1, &r1, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, g_widArtistFont);
        SetTextColor(dc, RGB(0, 255, 0));
        RECT r2 = { (LONG)(tx * ws), (LONG)(52 * ws), (LONG)((WID_W - 20) * ws), (LONG)(88 * ws) };
        DrawTextW(dc, artist, -1, &r2, DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
    GdiFlush();
    int W = U.w, H = U.h < WID_TEX_H ? U.h : WID_TEX_H;
    if (bgs == WBG_NONE) {
        // Soft shadow so the text reads without a background: separable box blur of the coverage.
        int rad = (int)(2 * ws + 0.5f), ox = (int)(1 * ws + 0.5f), oy = (int)(2 * ws + 0.5f), win = 2 * rad + 1;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                const unsigned char *p = c->bits + (y * c->w + x) * 4;
                g_shA[y * W + x] = p[2] > p[1] ? p[2] : p[1];
            }
        for (int y = 0; y < H; y++) {
            int sum = 0;
            for (int x = -rad; x <= rad; x++) sum += x >= 0 && x < W ? g_shA[y * W + x] : 0;
            for (int x = 0; x < W; x++) {
                g_shB[y * W + x] = (unsigned char)(sum / win);
                int add = x + rad + 1, sub = x - rad;
                sum += (add < W ? g_shA[y * W + add] : 0) - (sub >= 0 ? g_shA[y * W + sub] : 0);
            }
        }
        for (int x = 0; x < W; x++) {
            int sum = 0;
            for (int y = -rad; y <= rad; y++) sum += y >= 0 && y < H ? g_shB[y * W + x] : 0;
            for (int y = 0; y < H; y++) {
                g_shA[y * W + x] = (unsigned char)(sum / win);
                int add = y + rad + 1, sub = y - rad;
                sum += (add < H ? g_shB[add * W + x] : 0) - (sub >= 0 ? g_shB[sub * W + x] : 0);
            }
        }
        for (int y = oy; y < H; y++)
            for (int x = ox; x < W; x++) ui_px(y * W + x, 0, 0, 0, g_shA[(y - oy) * W + x - ox] * 170 / 255);
    }
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const unsigned char *p = c->bits + (y * c->w + x) * 4;
            if (p[1]) ui_px(y * W + x, 208, 216, 226, p[1] * 235 / 255);   // artist: soft light grey
            if (p[2]) ui_px(y * W + x, 255, 255, 255, p[2]);               // title: white
        }
    upload(g_widTex, U.w, U.h, GL_BGRA, g_widPix);
    g_widPW = U.w;
    g_widPH = U.h;
}

// The most vivid colour of the cover (hue buckets weighted by saturation x brightness) becomes the
// accent, a lighter version the main text colour. Grey covers keep white / light blue.
