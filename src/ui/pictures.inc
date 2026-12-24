// ---- Small pictures of the menu: the stage, the tiles and the colour samples. They all share one evening:
// a dusk sky, two hills, cream bars for text, a honey dot for the player. Sizes come from the box only.

#define PC_CREAM RGB(244, 236, 222)
#define PC_HONEY RGB(230, 181, 102)
#define PC_BLUE RGB(150, 178, 210)
#define PC_ROSE RGB(222, 132, 108)
#define PC_FAR RGB(37, 44, 60)
#define PC_NEAR RGB(22, 23, 28)

static COLORREF pic_mix(COLORREF a, COLORREF b, float k)
{
    int q = (int)(clamp01(k) * 256), r = GetRValue(a), g = GetGValue(a), l = GetBValue(a);
    return RGB(r + (GetRValue(b) - r) * q / 256, g + (GetGValue(b) - g) * q / 256, l + (GetBValue(b) - l) * q / 256);
}

static COLORREF pic_rgb(const float *c)
{
    return RGB((int)(clamp01(c[0]) * 255 + 0.5f), (int)(clamp01(c[1]) * 255 + 0.5f), (int)(clamp01(c[2]) * 255 + 0.5f));
}

static float pic_snap(float v) { return roundf(v * U.s) / U.s; }   // a scene starts and ends on whole pixels

static float pic_len(float x, float y) { return sqrtf(x * x + y * y); }   // the C library's hypotf is slow

static void pic_dot(float cx, float cy, float r, COLORREF c, int a) { ui_rect(cx - r, cy - r, cx + r, cy + r, r, 0, c, a); }

// A line with round ends; thickness and opacity change along the way (text in perspective, tails, rays).
static void pic_stroke(float x0, float y0, float x1, float y1, float w0, float w1, COLORREF col, int a0, int a1)
{
    float s = U.s, dx = (x1 - x0) * s, dy = (y1 - y0) * s, l = dx * dx + dy * dy, m = fmaxf(w0, w1) * s / 2 + 1;
    x0 *= s; y0 *= s; w0 *= s / 2; w1 *= s / 2;
    int ix0 = clampi((int)floorf(fminf(x0, x0 + dx) - m), U.x0, U.x1), ix1 = clampi((int)ceilf(fmaxf(x0, x0 + dx) + m), U.x0, U.x1);
    int iy0 = clampi((int)floorf(fminf(y0, y0 + dy) - m), U.y0, U.y1), iy1 = clampi((int)ceilf(fmaxf(y0, y0 + dy) + m), U.y0, U.y1);
    int b = GetBValue(col), g = GetGValue(col), r = GetRValue(col);
    for (int y = iy0; y < iy1; y++)
        for (int x = ix0; x < ix1; x++) {
            float px = x + 0.5f - x0, py = y + 0.5f - y0, t = l > 0 ? clamp01((px * dx + py * dy) / l) : 0;
            float ex = px - dx * t, ey = py - dy * t, c = w0 + (w1 - w0) * t + 0.5f - sqrtf(ex * ex + ey * ey);
            if (c > 0) ui_px(y * U.w + x, b, g, r, (int)((a0 + (a1 - a0) * t) * fminf(c, 1) + 0.5f));
        }
}

// A line of text: a long word and a short one, h0 thick on the left and h1 on the right.
static void pic_text(float x0, float y0, float x1, float y1, float h0, float h1, int a)
{
    float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy), e = (h0 + h1) / 4 / l;   // e: the round ends stay inside
    float at[4] = { e, 0.63f - e, 0.70f + e, 1 - e };
    for (int i = 0; i < 4; i += 2)
        pic_stroke(x0 + dx * at[i], y0 + dy * at[i], x0 + dx * at[i + 1], y0 + dy * at[i + 1], h0 + (h1 - h0) * at[i],
            h0 + (h1 - h0) * at[i + 1], PC_CREAM, a, a);
}

static void pic_glow(float cx, float cy, float rx, float ry, COLORREF col, int a)   // soft light, nothing left at its edge
{
    float s = U.s;
    cx *= s; cy *= s; rx *= s; ry *= s;
    int ix0 = clampi((int)floorf(cx - rx), U.x0, U.x1), ix1 = clampi((int)ceilf(cx + rx), U.x0, U.x1);
    int iy0 = clampi((int)floorf(cy - ry), U.y0, U.y1), iy1 = clampi((int)ceilf(cy + ry), U.y0, U.y1);
    int b = GetBValue(col), g = GetGValue(col), r = GetRValue(col);
    for (int y = iy0; y < iy1; y++)
        for (int x = ix0; x < ix1; x++) {
            float dx = (x + 0.5f - cx) / rx, dy = (y + 0.5f - cy) / ry, d = 1 - dx * dx - dy * dy;
            if (d > 0) ui_px(y * U.w + x, b, g, r, (int)(a * d * d + 0.5f));
        }
}

// The sky, opaque and dithered. light 1 = dusk with a warm horizon, 0 = late at night; rt, rb = upper and lower corners.
static void pic_sky(float x0, float y0, float x1, float y1, float rt, float rb, float light)
{
    static const float ST[5][7] = {   // height, dusk, night; blue turns to amber through a plain grey, never through violet
        { 0, 20, 28, 52, 15, 21, 38 }, { 0.62f, 52, 64, 95, 29, 38, 58 }, { 0.76f, 82, 90, 98, 36, 46, 65 },
        { 0.88f, 136, 108, 86, 42, 51, 68 }, { 1, 176, 112, 76, 46, 54, 68 } };
    static const unsigned char BAYER[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    static float across[UI_MAX_W], grain[4][UI_MAX_W];
    float s = U.s;
    x0 *= s; y0 *= s; x1 *= s; y1 *= s; rt *= s; rb *= s;
    float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hx = (x1 - x0) / 2, hy = (y1 - y0) / 2, in = fmaxf(rt, rb) + 1;
    int ix0 = clampi((int)floorf(x0), U.x0, U.x1), ix1 = clampi((int)ceilf(x1), U.x0, U.x1);
    int iy0 = clampi((int)floorf(y0), U.y0, U.y1), iy1 = clampi((int)ceilf(y1), U.y0, U.y1);
    int left = clampi((int)ceilf(x0 + in), ix0, ix1), right = clampi((int)floorf(x1 - in), left, ix1);
    for (int x = ix0; x < ix1; x++) {
        float d = (x + 0.5f - cx) / hx, k = 1 - d * d;
        across[x] = 0.25f + 0.75f * k * k;
        for (int i = 0; i < 4; i++) grain[i][x] = (BAYER[i * 4 + (x & 3)] + 0.5f) / 16;
    }
    for (int y = iy0; y < iy1; y++) {
        float t = clamp01((y + 0.5f - y0) / (y1 - y0)), h = clamp01((t - 0.44f) / 0.42f), v = 0.72f * h * h * light;
        float c[3], rad = y + 0.5f < cy ? rt : rb;
        int k = 0;
        while (k < 3 && t > ST[k + 1][0]) k++;
        float f = (t - ST[k][0]) / (ST[k + 1][0] - ST[k][0]);
        for (int i = 0; i < 3; i++) {
            float dusk = ST[k][1 + i] + (ST[k + 1][1 + i] - ST[k][1 + i]) * f;
            float night = ST[k][4 + i] + (ST[k + 1][4 + i] - ST[k][4 + i]) * f;
            c[i] = night + (dusk - night) * light;
        }
        if (t > 0.94f) c[0] = c[1] = c[2] = 24, v = 0;   // under the hills: dark, or their round corners get a bright rim
        float mid = rr_cov(cx, y + 0.5f, cx, cy, hx, hy, rad, 0);   // coverage between the round corners
        float wr = (236 - c[0]) * v, wg = (178 - 16 * v - c[1]) * v, wb = (104 - c[2]) * v;
        const float *n = grain[y & 3];
        unsigned *row = (unsigned *)U.px + y * U.w;
        for (int x = ix0; x < ix1; x++) {
            if (x == left && mid >= 1) {   // the plain middle: simple enough for the compiler to do four pixels at once
                for (; x < right; x++) row[x] = 255u << 24 | (unsigned)(int)(c[0] + wr * across[x] + n[x]) << 16 |
                    (unsigned)(int)(c[1] + wg * across[x] + n[x]) << 8 | (unsigned)(int)(c[2] + wb * across[x] + n[x]);
                if (x >= ix1) break;
            }
            float w = across[x], e = n[x], q = x >= left && x < right ? mid : rr_cov(x + 0.5f, y + 0.5f, cx, cy, hx, hy, rad, 0);
            if (q > 0) ui_px(y * U.w + x, (int)(c[2] + wb * w + e), (int)(c[1] + wg * w + e), (int)(c[0] + wr * w + e),
                (int)(q * 255 + 0.5f));
        }
    }
}

// Everything under a gentle curve of two sines: a hill, c at its top and foot at the lower edge of the box.
// top and amp are parts of the box height, waves = how many of them fit across, rad = the lower corners.
static void pic_hill(float x0, float y0, float x1, float y1, float rad, float top, float amp, float waves, float phase,
                     COLORREF c, COLORREF foot)
{
    static float edge[UI_MAX_W];
    float s = U.s;
    x0 *= s; y0 *= s; x1 *= s; y1 *= s; rad *= s;
    const float lo = y0 + (y1 - y0) * (top - amp);   // nothing is higher; the same whatever part of it is painted
    float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hx = (x1 - x0) / 2, hy = (y1 - y0) / 2;
    int ix0 = clampi((int)floorf(x0), U.x0, U.x1), ix1 = clampi((int)ceilf(x1), U.x0, U.x1);
    int iy1 = clampi((int)ceilf(y1), U.y0, U.y1);
    for (int x = ix0; x < ix1; x++) {
        float t = ((x + 0.5f - x0) / (x1 - x0) * waves + phase) * 6.2832f;
        edge[x] = y0 + (y1 - y0) * (top - amp * (0.7f * sinf(t) + 0.3f * sinf(t * 2.3f + 1.1f)));
    }
    for (int y = clampi((int)lo, U.y0, U.y1); y < iy1; y++) {
        COLORREF k = pic_mix(c, foot, (y - lo) / (y1 - lo));
        int b = GetBValue(k), g = GetGValue(k), r = GetRValue(k);
        for (int x = ix0; x < ix1; x++) {
            float e = fminf(1, y + 1 - edge[x]);
            if (e <= 0) continue;
            if (y > y1 - rad - 2 || x < x0 + 1 || x > x1 - 2) e *= rr_cov(x + 0.5f, y + 0.5f, cx, cy, hx, hy, rad, 0);
            ui_px(y * U.w + x, b, g, r, (int)(255 * e + 0.5f));
        }
    }
}

// n small stars in the upper part, none in the middle, where the text is drawn. The seeds are picked: no two stars touch.
static void pic_stars(float x0, float y0, float x1, float y1, int n, float r, unsigned seed)
{
    for (int i = 0; n > 0 && i < 400; i++) {
        seed = seed * 1664525u + 1013904223u;
        float u = 0.015f + 0.97f * (seed >> 22) / 1023, v = 0.05f + 0.53f * (seed >> 12 & 1023) / 1023;
        int a = 60 + (int)(seed >> 7 & 31) * 5;
        if (u > 0.19f && u < 0.81f && v > 0.205f) continue;
        pic_dot(x0 + (x1 - x0) * u, y0 + (y1 - y0) * v, r * (0.55f + a / 300.0f), n % 3 ? RGB(214, 224, 240) : PC_CREAM, a);
        n--;
    }
}

static void pic_stage(float x0, float y0, float x1, float y1, float rad)
{
    pic_sky(x0, y0, x1, y1, rad, 0, 1);
    pic_stars(x0, y0, x1, y1, 26, (y1 - y0) / 240, 1088);
    pic_hill(x0, y0, x1, y1, 0, 0.80f, 0.06f, 1.25f, 0.62f, PC_FAR, RGB(52, 59, 72));
    pic_hill(x0, y0, x1, y1, 0, 0.905f, 0.05f, 0.95f, 0.08f, PC_NEAR, RGB(27, 25, 26));
}

// The same evening for a tile.
static void pic_land(float x0, float y0, float x1, float y1, float rad, float light, float phase, unsigned seed)
{
    float k = 0.55f + 0.45f * light;   // the hills get darker with the sky
    x0 = pic_snap(x0); y0 = pic_snap(y0); x1 = pic_snap(x1); y1 = pic_snap(y1);
    pic_sky(x0, y0, x1, y1, rad, rad, light);
    pic_stars(x0, y0, x1, y1, (int)(4 + (x1 - x0) / 24), (y1 - y0) > 100 ? 0.8f : 0.6f, seed);
    pic_hill(x0, y0, x1, y1, rad, 0.74f, 0.09f, 1.15f, phase, pic_mix(RGB(14, 17, 28), PC_FAR, k),
        pic_mix(RGB(20, 25, 36), RGB(52, 59, 72), k));
    pic_hill(x0, y0, x1, y1, rad, 0.89f, 0.07f, 0.85f, phase + 0.45f, pic_mix(RGB(10, 11, 16), PC_NEAR, k), PC_NEAR);
}

static void pic_person(float cx, float foot, float h, COLORREF c)   // seen from behind
{
    for (float k = -h; k <= h; k += 2 * h) {   // left, right: a leg and an arm
        pic_stroke(cx + 0.055f * k, foot - 0.42f * h, cx + 0.075f * k, foot - 0.04f * h, 0.115f * h, 0.085f * h, c, 255, 255);
        pic_stroke(cx + 0.145f * k, foot - 0.69f * h, cx + 0.185f * k, foot - 0.42f * h, 0.085f * h, 0.065f * h, c, 255, 255);
    }
    pic_stroke(cx, foot - 0.67f * h, cx, foot - 0.46f * h, 0.29f * h, 0.22f * h, c, 255, 255);
    pic_dot(cx, foot - 0.88f * h, 0.115f * h, c, 255);
}

static void pic_place(int mode, float x0, float y0, float x1, float y1)
{
    float w = x1 - x0, h = y1 - y0, cx = (x0 + x1) / 2;
    if (mode == MODE_SKY) {
        pic_land(x0, y0, x1, y1, 10, 0.45f, 0.30f, 2781);
        pic_glow(cx, y0 + 0.36f * h, 0.27f * w, 0.36f * h, RGB(255, 226, 176), 84);
        pic_text(cx - 0.15f * w, y0 + 0.36f * h, cx + 0.15f * w, y0 + 0.36f * h, 0.12f * h, 0.12f * h, 255);
    } else if (mode == MODE_WORLD) {
        pic_land(x0, y0, x1, y1, 10, 1, 0.05f, 1150);
        pic_person(cx, y1 - 0.07f * h, 0.64f * h, RGB(16, 16, 21));
        pic_text(x0 + 0.09f * w, y0 + 0.24f * h, x0 + 0.33f * w, y0 + 0.41f * h, 0.145f * h, 0.085f * h, 255);
        pic_text(x0 + 0.67f * w, y0 + 0.44f * h, x0 + 0.91f * w, y0 + 0.28f * h, 0.085f * h, 0.145f * h, 200);
        pic_text(x0 + 0.17f * w, y0 + 0.73f * h, x0 + 0.34f * w, y0 + 0.66f * h, 0.10f * h, 0.075f * h, 120);
    } else if (mode == MODE_SCREEN) {
        static const Stop ROOM[2] = { { 0, RGB(47, 40, 35), 255 }, { 1, RGB(28, 24, 21), 255 } };
        float mw = 0.40f * w, my0 = y0 + 0.07f * h, my1 = y0 + 0.81f * h, ty = my1 - 0.15f * h;
        ui_grad(x0, y0, x1, y1, 10, ROOM, 2);
        pic_glow(cx, y0 + 0.46f * h, 0.44f * w, 0.46f * h, RGB(128, 146, 172), 80);
        ui_rect(cx - 0.02f * w, my1 - 1, cx + 0.02f * w, y0 + 0.92f * h, 0, 0, RGB(12, 12, 14), 255);
        ui_rect(cx - 0.075f * w, y0 + 0.90f * h, cx + 0.075f * w, y0 + 0.95f * h, 2, 0, RGB(12, 12, 14), 255);
        ui_rect(cx - mw / 2, my0, cx + mw / 2, my1, 4, 0, RGB(12, 12, 14), 255);
        pic_land(cx - mw / 2 + 2, my0 + 2, cx + mw / 2 - 2, my1 - 2, 2.5f, 1, 0.35f, 246);
        ui_rect(cx - 0.29f * mw, ty - 0.085f * h, cx + 0.29f * mw, ty + 0.085f * h, 0.085f * h, 0, RGB(8, 8, 10), 150);
        pic_text(cx - 0.25f * mw, ty, cx + 0.25f * mw, ty, 0.085f * h, 0.085f * h, 255);
    } else {
        pic_land(x0, y0, x1, y1, 10, 0, 0.62f, 1150);
        pic_text(cx - 0.13f * w, y0 + 0.38f * h, cx + 0.13f * w, y0 + 0.38f * h, 0.10f * h, 0.10f * h, 60);
        pic_stroke(cx - 0.16f * w, y0 + 0.38f * h, cx + 0.16f * w, y0 + 0.38f * h, 1.4f, 1.4f, PC_CREAM, 170, 170);
    }
}

// Seen from above: the player and what they look at. turn in radians, 0 = up, right is positive.
static void pic_player(float cx, float cy, float len, float turn, float r)
{
    float s = U.s, L = len * s, ux = sinf(turn), uy = -cosf(turn), X = cx * s, Y = cy * s;
    int ix0 = clampi((int)floorf(X - L), U.x0, U.x1), ix1 = clampi((int)ceilf(X + L), U.x0, U.x1);
    int iy0 = clampi((int)floorf(Y - L), U.y0, U.y1), iy1 = clampi((int)ceilf(Y + L), U.y0, U.y1);
    for (int y = iy0; y < iy1; y++)
        for (int x = ix0; x < ix1; x++) {
            float px = x + 0.5f - X, py = y + 0.5f - Y, f = px * ux + py * uy, side = fabsf(px * uy - py * ux);
            float e = clamp01((f * 0.62f - side) * 0.85f + 0.5f), d = 1 - (px * px + py * py) / (L * L);
            if (f > 0 && d > 0) ui_px(y * U.w + x, 170, 206, 244, (int)(74 * d * e + 0.5f));
        }
    pic_dot(cx, cy, r + 1.4f, RGB(24, 21, 20), 150);
    pic_dot(cx, cy, r, PC_HONEY, 255);
}

// A place around the player where a line stands, turned towards them. deg: 0 = ahead, right is positive.
typedef struct { float cx, cy, rx, ry, len, th; } PicRing;
static void pic_spot(const PicRing *o, float deg, int a)
{
    float t = deg * 0.017453f, x = o->cx + o->rx * sinf(t), y = o->cy - o->ry * cosf(t), dx = o->rx * cosf(t), dy = o->ry * sinf(t);
    float k = (o->len - o->th) / 2 / sqrtf(dx * dx + dy * dy);
    pic_stroke(x - dx * k, y - dy * k, x + dx * k, y + dy * k, o->th, o->th, PC_CREAM, a, a);
}

static void pic_dots(const PicRing *o, float from, float to, int n, float r, int a)   // n dots along the ring
{
    for (int i = 0; i < n; i++) {
        float t = (from + (to - from) * i / (n - 1)) * 0.017453f;
        pic_dot(o->cx + o->rx * sinf(t), o->cy - o->ry * cosf(t), r, PC_CREAM, a);
    }
}

static void pic_side(int place, float x0, float y0, float x1, float y1)
{
    float w = x1 - x0, h = y1 - y0, dot = 0.02f * h;
    PicRing o = { (x0 + x1) / 2, y1 - 0.15f * h, 0.36f * w, 0.70f * h, 0.21f * w, 0.105f * h };
    pic_player(o.cx, o.cy, 0.80f * h, 0, 0.075f * h);
    switch (place) {
    case 0: pic_spot(&o, 0, 255); break;
    case 1: pic_dots(&o, -32, 32, 9, dot, 130); pic_spot(&o, -54, 255); pic_spot(&o, 54, 130); break;
    case 2: pic_spot(&o, -54, 255); break;
    case 3: pic_spot(&o, 54, 255); break;
    case 4: o.len *= 0.8f; pic_spot(&o, -66, 70); pic_spot(&o, -23, 70); pic_spot(&o, 23, 255); pic_spot(&o, 66, 70); break;
    default:
        pic_dots(&o, -37, -19, 3, dot, 130); pic_dots(&o, 19, 37, 3, dot, 130);
        pic_spot(&o, -57, 255); pic_spot(&o, 0, 160); pic_spot(&o, 57, 85);
    }
}

static void pic_follow(int mode, float x0, float y0, float x1, float y1)
{
    float w = x1 - x0, h = y1 - y0, dot = 0.024f * h;
    PicRing o = { (x0 + x1) / 2, y1 - 0.16f * h, 0.34f * w, 0.68f * h, 0.20f * w, 0.115f * h };
    if (mode == FOLLOW_WORLD) {   // walked past three lines, each one still where it came up
        float y = y0 + 0.65f * h, px = x0 + 0.76f * w;
        pic_player(px, y, 0.23f * w, 1.5708f, 0.085f * h);
        for (int i = 0; i < 12; i++) pic_dot(x0 + (0.05f + 0.052f * i) * w, y, dot, PC_CREAM, 50 + i * 9);
        for (int i = 0; i < 3; i++) {
            float bx = x0 + (0.13f + 0.235f * i) * w, by = y0 + (i == 1 ? 0.20f : 0.30f) * h, tilt = (i - 1) * 0.07f * h;
            pic_stroke(bx - 0.075f * w, by + tilt, bx + 0.075f * w, by - tilt, o.th, o.th, PC_CREAM, 85 + i * 85, 85 + i * 85);
        }
        return;
    }
    float view = 40;
    pic_player(o.cx, o.cy, 0.84f * h, atan2f(o.rx * sinf(view * 0.017453f), o.ry * cosf(view * 0.017453f)), 0.085f * h);
    if (mode == 0) {   // tied to the view: the frame turns as one piece
        for (int g = 0; g < 2; g++)
            for (int i = -1; i < 2; i += 2) {
                float t = ((g ? view : -view) + i * 15) * 0.017453f, u = o.rx * sinf(t), v = -o.ry * cosf(t);
                pic_stroke(o.cx + 0.24f * u, o.cy + 0.24f * v, o.cx + 0.93f * u, o.cy + 0.93f * v, 1, 1, PC_CREAM,
                    g ? 150 : 48, g ? 150 : 48);
            }
        pic_spot(&o, -view, 60);
        pic_spot(&o, view, 255);
    } else if (mode == 1) {   // on its way: a tail behind, the rest of the way as dots
        for (int i = 0; i < 24; i++) {
            float t = (-62 + i * 2.6f) * 0.017453f;
            pic_dot(o.cx + o.rx * sinf(t), o.cy - o.ry * cosf(t), o.th * (0.12f + 0.38f * i / 24), PC_CREAM, 6 + i * 3);
        }
        pic_spot(&o, 0, 255);
        pic_dots(&o, 21, 45, 4, dot, 170);
    } else {   // left where it was, then a jump to where you look
        pic_spot(&o, -50, 255);
        pic_dots(&o, -28, 22, 7, dot, 150);
        pic_spot(&o, view + 2, 90);
    }
}

static void pic_cloud(float cx, float cy, float w, int a)   // one shape, so its see-through parts do not add up
{
    static const float PUFF[4][3] = { { -0.46f, 0.04f, 0.27f }, { -0.08f, -0.14f, 0.40f }, { 0.40f, -0.01f, 0.30f },
        { 0.66f, 0.13f, 0.19f } };
    float R = w * U.s / 2;
    cx *= U.s; cy *= U.s;
    int ix0 = clampi((int)floorf(cx - R), U.x0, U.x1), ix1 = clampi((int)ceilf(cx + R), U.x0, U.x1);
    int iy0 = clampi((int)floorf(cy - 0.56f * R), U.y0, U.y1), iy1 = clampi((int)ceilf(cy + 0.36f * R), U.y0, U.y1);
    for (int y = iy0; y < iy1; y++)
        for (int x = ix0; x < ix1; x++) {
            float u = (x + 0.5f - cx) / R, v = (y + 0.5f - cy) / R;
            float d = pic_len(fmaxf(fabsf(u - 0.03f) - 0.68f, 0), v - 0.17f) - 0.15f;   // the flat base
            for (int i = 0; i < 4; i++) d = fminf(d, pic_len(u - PUFF[i][0], v - PUFF[i][1]) - PUFF[i][2]);
            float c = 0.5f - d * R;
            if (c <= 0) continue;
            COLORREF k = pic_mix(RGB(172, 185, 204), RGB(98, 113, 138), (v + 0.5f) / 0.82f);
            ui_px(y * U.w + x, GetBValue(k), GetGValue(k), GetRValue(k), (int)(a * fminf(c, 1) + 0.5f));
        }
}

static void pic_clouds(int v, float x0, float y0, float x1, float y1)
{
    float w = x1 - x0, h = y1 - y0, cx = (x0 + x1) / 2, ty = y0 + 0.54f * h, th = 0.075f * h;
    if (v == 0) pic_cloud(x0 + 0.29f * w, y0 + 0.50f * h, 0.42f * w, 255);
    if (v == 2) pic_cloud(cx, y0 + 0.55f * h, 0.62f * w, 255);
    ui_rect(x0 + 0.06f * w, ty - th, x1 - 0.06f * w, ty + th, th, 0, PC_CREAM, 255);
    if (v == 0) pic_cloud(x0 + 0.68f * w, y0 + 0.58f * h, 0.40f * w, 250);
    if (v == 1) pic_cloud(cx, y0 + 0.55f * h, 0.62f * w, 250);
}

static void pic_side_screen(int v, float x0, float y0, float x1, float y1)
{
    float h = y1 - y0, w = fminf(x1 - x0, h * 1.9f), cx = (x0 + x1) / 2;
    float ty = y0 + 0.72f * h, th = 0.115f * h, len = 0.34f * w, off = 0.25f * w;
    x0 = pic_snap(cx - w / 2); y0 = pic_snap(y0); x1 = pic_snap(cx + w / 2); y1 = pic_snap(y1);
    pic_land(x0, y0, x1, y1, 5, 0.5f, 0.35f, 699);
    ui_rect(x0, y0, x1, y1, 5, 1.2f, PC_CREAM, 96);
    if (v == 1) {
        for (int i = 0; i < 3; i++) pic_dot(cx + (i - 1) * 0.045f * w, ty, 0.02f * h, PC_CREAM, 150);
        pic_text(cx + off - len / 2, ty, cx + off + len / 2, ty, th, th, 120);
    }
    if (v) cx += v == 3 ? off : -off;
    pic_text(cx - len / 2, ty, cx + len / 2, ty, th, th, 255);
}

static float pic_seg(float x, float y, float ax, float ay, float bx, float by, float ra, float rb)   // distance to a tapered line
{
    float dx = bx - ax, dy = by - ay, t = clamp01(((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy));
    return pic_len(x - ax - dx * t, y - ay - dy * t) - ra - (rb - ra) * t;
}

static float pic_head(float x, float y, float a, float b)   // the tilted oval of a note
{
    float u = (x * 0.94f - y * 0.34f) / a, v = (y * 0.94f + x * 0.34f) / b;
    return (sqrtf(u * u + v * v) - 1) * b;
}

// Distance to a glyph that fills about -1..1 (y down): n / m = one / two notes, s star, k spark, h heart, f flake,
// c confetti, o dot.
static float pic_sdf(char g, float x, float y)
{
    if (g == 'n') {
        float head = pic_head(x + 0.27f, y - 0.66f, 0.35f, 0.25f), stem = pic_seg(x, y, 0.05f, 0.60f, 0.05f, -0.85f, 0.06f, 0.06f);
        float flag = fminf(pic_seg(x, y, 0.07f, -0.80f, 0.42f, -0.38f, 0.11f, 0.08f),
            pic_seg(x, y, 0.42f, -0.38f, 0.42f, 0.02f, 0.08f, 0.02f));
        return fminf(fminf(head, stem), flag);
    }
    if (g == 'm') {
        float left = fminf(pic_head(x + 0.62f, y - 0.66f, 0.31f, 0.22f),
            pic_seg(x, y, -0.34f, 0.60f, -0.34f, -0.62f, 0.055f, 0.055f));
        float right = fminf(pic_head(x - 0.40f, y - 0.50f, 0.31f, 0.22f),
            pic_seg(x, y, 0.68f, 0.44f, 0.68f, -0.80f, 0.055f, 0.055f));
        return fminf(fminf(left, right), pic_seg(x, y, -0.32f, -0.60f, 0.66f, -0.78f, 0.11f, 0.11f));
    }
    if (g == 'c') return pic_len(fmaxf(fabsf(x) - 0.42f, 0), fmaxf(fabsf(y) - 0.16f, 0)) - 0.14f;
    if (g == 'o') return pic_len(x, y) - 0.5f;
    if (g == 'f') {
        float r = pic_len(x, y), a = fabsf(remainderf(atan2f(x, y), 1.0472f)), u = r * sinf(a), v = r * cosf(a);
        return fminf(pic_seg(u, v, 0, 0, 0, 0.90f, 0.085f, 0.07f), pic_seg(u, v, 0, 0.46f, 0.25f, 0.72f, 0.06f, 0.05f));
    }
    x = fabsf(x);
    if (g == 'k') {   // between four circles
        x *= 1.3f; y = fabsf(y);
        return x > 1 || y > 1 ? fminf(pic_len(x - 1, y), pic_len(x, y - 1)) : (1.02f - pic_len(x - 1, y - 1)) * 0.85f;
    }
    if (g == 'h') {
        float u = x * 0.60f, v = 0.52f - y * 0.60f, k = fmaxf(u + v, 0) / 2;
        if (u + v > 1) return (pic_len(u - 0.25f, v - 0.75f) - 0.35355f) / 0.60f;
        return sqrtf(fminf(u * u + (v - 1) * (v - 1), (u - k) * (u - k) + (v - k) * (v - k))) * (u > v ? 1 : -1) / 0.60f;
    }
    y = -y;   // five-pointed star, corners a little rounded
    float k = 2 * fmaxf(0.809017f * x - 0.587785f * y, 0);
    x -= k * 0.809017f; y += k * 0.587785f;
    k = 2 * fmaxf(-0.809017f * x - 0.587785f * y, 0);
    x += k * 0.809017f; y += k * 0.587785f;
    x = fabsf(x); y -= 0.86f;
    float bx = 0.5f * 0.587785f, by = 0.5f * 0.809017f - 1, t = fminf(0.86f, fmaxf(0, (x * bx + y * by) / (bx * bx + by * by)));
    return pic_len(x - bx * t, y - by * t) * (y * bx - x * by < 0 ? -1 : 1) - 0.09f;
}

static void pic_glyph(char g, float cx, float cy, float r, float deg, COLORREF col, int a)
{
    float R = r * U.s, co = cosf(deg * 0.017453f), si = sinf(deg * 0.017453f);
    cx *= U.s; cy *= U.s;
    int ix0 = clampi((int)floorf(cx - R * 1.2f), U.x0, U.x1), ix1 = clampi((int)ceilf(cx + R * 1.2f), U.x0, U.x1);
    int iy0 = clampi((int)floorf(cy - R * 1.2f), U.y0, U.y1), iy1 = clampi((int)ceilf(cy + R * 1.2f), U.y0, U.y1);
    for (int y = iy0; y < iy1; y++)
        for (int x = ix0; x < ix1; x++) {
            float u = (x + 0.5f - cx) / R, v = (y + 0.5f - cy) / R, c = 0.5f - pic_sdf(g, u * co + v * si, v * co - u * si) * R;
            if (c > 0) ui_px(y * U.w + x, GetBValue(col), GetGValue(col), GetRValue(col), (int)(a * fminf(c, 1) + 0.5f));
        }
}

static const COLORREF PIC_INK[4] = { PC_CREAM, PC_HONEY, PC_BLUE, PC_ROSE };

static void pic_none(float x0, float y0, float x1, float y1)   // "off": a thin dash
{
    float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, w = 0.28f * (y1 - y0);
    ui_rect(cx - w, cy - 0.9f, cx + w, cy + 0.9f, 0.9f, 0, PC_CREAM, 96);
}

static void pic_part(int kind, float x0, float y0, float x1, float y1)
{
    static const signed char AT[7][5] = {   // x, y, size (per cent of the box, of its height), turn, how faint
        { 13, 60, 19, -12, 60 }, { 33, 36, 26, 6, 0 }, { 50, 70, 15, 14, 90 }, { 65, 38, 21, -10, 25 },
        { 86, 58, 25, 10, 0 }, { 77, 20, 8, -18, 100 }, { 20, 16, 8, 20, 110 } };
    static const char *GLYPHS[PARTS_COUNT] = { "", "nmnmn", "sssssss", "nsmsnss", "hhhhhhh", "kkkkkkk",
        "ccccccc", "ffofffo", "nshkmfc" };
    static const char *INKS[PARTS_COUNT] = { "", "10101", "1100101", "0101011", "3303303", "1101010",
        "1201201", "0202022", "0130101" };
    float w = x1 - x0, h = y1 - y0;
    if (!kind) { pic_none(x0, y0, x1, y1); return; }
    for (int i = 0; GLYPHS[kind][i]; i++) {
        bool paper = GLYPHS[kind][i] == 'c';
        float x = AT[i][0] / 100.0f, turn = AT[i][3] * (paper ? 4 : 1), r = h * AT[i][2] / (paper ? 90 : 115);
        if (kind & 1) x = 1 - x;   // two arrangements, so that neighbours do not look stamped
        pic_glyph(GLYPHS[kind][i], x0 + w * x, y0 + h * AT[i][1] / 100, r, turn, PIC_INK[INKS[kind][i] - '0'], 255 - AT[i][4]);
    }
}

static void pic_firework(float cx, float cy, float r, COLORREF c, int a)
{
    pic_glow(cx, cy, r * 1.1f, r * 1.1f, c, a / 5);
    for (int i = 0; i < 12; i++) {
        float t = (i + 0.3f) * 0.5236f, k = i & 1 ? 0.72f : 1, u = sinf(t) * r * k, v = -cosf(t) * r * k;
        pic_stroke(cx + u * 0.30f, cy + v * 0.30f, cx + u * 0.84f, cy + v * 0.84f, r * 0.03f, r * 0.085f, c, 0, a * 3 / 4);
        pic_dot(cx + u * 0.96f, cy + v * 0.96f, r * 0.065f, i & 1 ? PC_CREAM : c, a);
    }
}

static void pic_comet(float x0, float y0, float x1, float y1, float th)   // flies from x0, y0 to x1, y1
{
    pic_stroke(x0, y0, x1, y1, th * 0.15f, th, PC_CREAM, 0, 235);
    pic_glow(x1, y1, th * 4, th * 4, PC_HONEY, 110);
    pic_glyph('k', x1, y1, th * 2.3f, 20, PC_CREAM, 255);
}

static void pic_moment(int kind, float x0, float y0, float x1, float y1)
{
    float w = x1 - x0, h = y1 - y0, cx = (x0 + x1) / 2, ty = y0 + 0.70f * h, th = 0.15f * h, half = 0.23f * w;
    if (!kind) { pic_none(x0, y0, x1, y1); return; }
    if (kind == 4) {
        pic_firework(x0 + 0.13f * w, y0 + 0.50f * h, 0.42f * h, PC_HONEY, 255);
        pic_firework(x0 + 0.87f * w, y0 + 0.42f * h, 0.34f * h, PC_BLUE, 230);
    }
    if (kind == 5) pic_firework(x0 + 0.89f * w, y0 + 0.46f * h, 0.38f * h, PC_HONEY, 235);
    pic_text(cx - half, ty, cx + half, ty, th, th, 255);
    if (kind == 1 || kind == 5) {   // off the word that is being sung
        static const float AT[6][3] = { { -0.62f, 0.42f, 0.10f }, { -0.18f, 0.20f, 0.17f }, { 0.34f, 0.36f, 0.11f },
            { 0.80f, 0.20f, 0.09f }, { 1.02f, 0.52f, 0.13f }, { -0.95f, 0.20f, 0.07f } };
        for (int i = 0; i < (kind == 5 ? 3 : 6); i++)
            pic_glyph('k', cx + 0.70f * half + AT[i][0] * h, y0 + AT[i][1] * h, AT[i][2] * h, 0, PIC_INK[i & 1], i > 2 ? 205 : 255);
    }
    if (kind == 2) {
        static const float AT[5][4] = { { 0.11f, 0.60f, 0.17f, -20 }, { 0.25f, 0.30f, 0.21f, -10 }, { 0.50f, 0.27f, 0.23f, 0 },
            { 0.73f, 0.31f, 0.20f, 10 }, { 0.90f, 0.58f, 0.18f, 20 } };
        for (int i = 0; i < 5; i++)
            pic_glyph(i & 1 ? 'm' : 'n', x0 + AT[i][0] * w, y0 + AT[i][1] * h, AT[i][2] * h, AT[i][3], PIC_INK[i & 1],
                i % 4 ? 255 : 170);
    }
    if (kind == 3) pic_comet(x0 + 0.86f * w, y0 + 0.08f * h, x0 + 0.33f * w, y0 + 0.36f * h, 0.07f * h);
    if (kind == 5) {
        pic_comet(x0 + 0.46f * w, y0 + 0.06f * h, x0 + 0.19f * w, y0 + 0.30f * h, 0.06f * h);
        pic_glyph('n', x0 + 0.09f * w, y0 + 0.66f * h, 0.20f * h, -10, PC_BLUE, 255);
    }
}

static void pic_cover(float x, float y, float d, int shape)
{
    static const Stop SUNSET[4] = { { 0, RGB(62, 82, 112), 255 }, { 0.34f, RGB(128, 122, 118), 255 },
        { 0.74f, RGB(218, 154, 96), 255 }, { 0.90f, RGB(48, 44, 46), 255 } };
    x = pic_snap(x); y = pic_snap(y); d = pic_snap(d);
    float r = shape == WSHAPE_SQUARE ? 0.17f * d : d / 2, cx = x + d / 2, cy = y + d / 2;
    ui_grad(x, y, x + d, y + d, r, SUNSET, 4);
    if (shape != WSHAPE_VINYL) pic_dot(cx + 0.12f * d, y + 0.50f * d, 0.14f * d, RGB(255, 236, 196), 255);
    pic_hill(x, y, x + d, y + d, r, 0.74f, 0.08f, 0.8f, 0.55f, RGB(58, 54, 58), RGB(34, 32, 36));
    if (shape != WSHAPE_VINYL) return;
    for (int i = 0; i < 3; i++) {
        float k = (0.05f + 0.085f * i) * d;
        ui_rect(x + k, y + k, x + d - k, y + d - k, d, 0.03f * d, RGB(0, 0, 0), 96);
    }
    pic_dot(cx, cy, 0.15f * d, RGB(22, 20, 21), 255);
    pic_dot(cx, cy, 0.045f * d, PC_CREAM, 255);
}

static void pic_rows(float x, float cy, float w, float h, int a)   // title above, artist below
{
    ui_rect(x, cy - 0.21f * h, x + w, cy - 0.05f * h, 0.08f * h, 0, PC_CREAM, a);
    ui_rect(x, cy + 0.09f * h, x + 0.64f * w, cy + 0.21f * h, 0.06f * h, 0, PC_CREAM, a * 5 / 9);
}

static void pic_layout(int v, float x0, float y0, float x1, float y1)
{
    float w = x1 - x0, h = y1 - y0, cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, d = v == WLAY_LINE ? 0.42f * h : 0.78f * h;
    if (v == WLAY_COVER) { pic_cover(cx - d / 2, cy - d / 2, d, WSHAPE_SQUARE); return; }
    pic_cover(x0 + 0.05f * w, cy - d / 2, d, WSHAPE_SQUARE);
    float tx = x0 + 0.05f * w + d + 0.07f * w, r = 0.075f * h;
    if (v == WLAY_TWO) { pic_rows(tx, cy, x1 - 0.05f * w - tx, h, 255); return; }
    float mid = tx + (x1 - 0.05f * w - tx) * 0.60f;
    ui_rect(tx, cy - r, mid, cy + r, r, 0, PC_CREAM, 255);
    ui_rect(mid + 0.06f * w, cy - r * 0.8f, x1 - 0.05f * w, cy + r * 0.8f, r, 0, PC_CREAM, 140);
}

static void pic_wbg(int v, float x0, float y0, float x1, float y1)
{
    float w = x1 - x0, h = y1 - y0, cy = (y0 + y1) / 2, d = 0.46f * h;
    pic_land(x0, y0, x1, y1, 7, 1, 0.15f, 1901);
    x0 += 0.09f * w; x1 -= 0.09f * w; y0 += 0.15f * h; y1 -= 0.15f * h;
    if (v) {
        ui_rect(x0, y0, x1, y1, 6, 0, v == WBG_GLASS ? RGB(8, 8, 12) : RGB(24, 20, 17), v == WBG_GLASS ? 120 : 250);
        ui_rect(x0, y0, x1, y1, 6, 1, v == WBG_GLASS ? RGB(255, 255, 255) : RGB(255, 214, 150), v == WBG_GLASS ? 36 : 90);
    }
    pic_cover(x0 + 0.12f * h, cy - d / 2, d, WSHAPE_SQUARE);
    pic_rows(x0 + 0.12f * h + d + 0.06f * w, cy, 0.40f * w, 0.85f * h, 255);
}

static void pic_shape(int v, float x0, float y0, float x1, float y1)
{
    float d = 0.88f * (y1 - y0);
    pic_cover((x0 + x1 - d) / 2, (y0 + y1 - d) / 2, d, v);
}

static void pic_eq(int v, float x0, float y0, float x1, float y1)
{
    static const float UP[4] = { 0.50f, 0.84f, 0.66f, 0.38f };
    static const float GREEN[3] = { 0.36f, 0.86f, 0.45f }, WHITE[3] = { 0.95f, 0.95f, 0.95f };   // as on the panel itself
    float h = y1 - y0, b = 0.15f * h, gap = 0.27f * h, cx = (x0 + x1) / 2, foot = y0 + 0.86f * h;
    COLORREF c = !v ? PC_CREAM : pic_rgb(v == 1 ? GREEN : v == 2 ? g_album + 3 : WHITE);
    for (int i = 0; i < 4; i++) {
        float x = cx + (i - 1.5f) * gap;
        if (v) ui_rect(x - b / 2, foot - UP[i] * h, x + b / 2, foot, b * 0.35f, 0, c, 255);
        else ui_rect(x - b / 2, foot - 0.08f * h, x + b / 2, foot, 1, 0, c, 90);
    }
}

static void pic_panel(float cx, float cy, float w, float h, int a)   // a small song panel
{
    float x = cx - w / 2, y = cy - h / 2, d = h * 0.60f;
    ui_rect(x, y, x + w, y + h, 0.24f * h, 0, RGB(74, 60, 48), a);
    ui_rect(x, y, x + w, y + h, 0.24f * h, 1, PC_CREAM, a / 3);
    ui_rect(x + 0.2f * h, cy - d / 2, x + 0.2f * h + d, cy + d / 2, 0.14f * h, 0, PC_HONEY, a);
    pic_rows(x + 0.36f * h + d, cy, w - 0.62f * h - d, h * 1.15f, a);
}

static void pic_anim(int v, float x0, float y0, float x1, float y1)
{
    float w = x1 - x0, h = y1 - y0, cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, pw = 0.60f * w, ph = 0.60f * h;
    if (v == 1) {   // from nothing on the left to all there on the right
        int cx0 = U.x0, cx1 = U.x1, a = (int)(floorf((cx - pw / 2) * U.s)), b = (int)ceilf((cx + pw / 2) * U.s);
        for (int x = a > cx0 ? a : cx0; x < b && x < cx1; x++) {
            U.x0 = x; U.x1 = x + 1;
            pic_panel(cx, cy, pw, ph, (int)(255 * clamp01((x - a) / (0.85f * (b - a)))));
        }
        U.x0 = cx0; U.x1 = cx1;
        return;
    }
    if (v == 2) {
        ui_rect(x0 + 1, y0 + 0.08f * h, x0 + 2.4f, y1 - 0.08f * h, 0.7f, 0, PC_CREAM, 120);   // the edge of the screen
        for (int i = -1; i < 2; i++) {
            float y = cy + i * 0.19f * h;
            pic_stroke(x0 + (i ? 0.16f : 0.10f) * w, y, x0 + 0.33f * w, y, 0.6f, 1.6f, PC_CREAM, 0, 150);
        }
        cx = x1 - pw / 2 - 1;
    }
    if (v == 3) for (int i = 1; i < 3; i++) {
        float g = i * 0.085f * h;
        ui_rect(cx - pw / 2 - g, cy - ph / 2 - g, cx + pw / 2 + g, cy + ph / 2 + g, 0.24f * ph + g, 1, PC_CREAM, 120 - i * 40);
    }
    pic_panel(cx, cy, pw, ph, 255);
}

// A rounded strip from c[0..2] on the left to c[3..5] on the right; c = NULL: the whole colour wheel.
static void pic_strip(const float *c, float x0, float y0, float x1, float y1, float rad)
{
    float s = U.s;
    x0 *= s; y0 *= s; x1 *= s; y1 *= s; rad = fminf(rad * s, (y1 - y0) / 2);
    int iy0 = clampi((int)floorf(y0), U.y0, U.y1), iy1 = clampi((int)ceilf(y1), U.y0, U.y1);
    for (int x = clampi((int)floorf(x0), U.x0, U.x1); x < clampi((int)ceilf(x1), U.x0, U.x1); x++) {
        float t = clamp01((x + 0.5f - x0) / (x1 - x0));
        int h = c ? 0 : hue_rgb((int)(t * 360));
        COLORREF k = c ? pic_mix(pic_rgb(c), pic_rgb(c + 3), t * t * (3 - 2 * t)) : RGB(h >> 16 & 255, h >> 8 & 255, h & 255);
        for (int y = iy0; y < iy1; y++) {
            float q = rr_cov(x + 0.5f, y + 0.5f, (x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2, (y1 - y0) / 2, rad, 0);
            if (q > 0) ui_px(y * U.w + x, GetBValue(k), GetGValue(k), GetRValue(k), (int)(255 * q + 0.5f));
        }
    }
}

static void pic_hue(float x0, float y0, float x1, float y1, float rad) { pic_strip(NULL, x0, y0, x1, y1, rad); }

static void pic_swatch(int palette, float x0, float y0, float x1, float y1, float rad)
{
    float own[6];
    const float *c = palette == PAL_ALBUM ? g_album : palette == PAL_RAINBOW ? NULL : PALETTES[palette];
    if (palette == PAL_OWN) {   // as pal_now()
        int v = S.ownRgb < 0 ? hue_rgb(S.hue) : S.ownRgb;
        for (int i = 0; i < 3; i++) {
            own[i] = ((v >> (16 - 8 * i)) & 255) / 255.0f;
            own[i + 3] = own[i] * 0.6f + 0.4f;
        }
        c = own;
    }
    pic_strip(c, x0, y0, x1, y1, rad);
}

static void pic_screen(float x0, float y0, float x1, float y1)
{
    x0 = pic_snap(x0); y0 = pic_snap(y0); x1 = pic_snap(x1); y1 = pic_snap(y1);
    pic_land(x0, y0, x1, y1, 10, 0.8f, 0.30f, 812);
    ui_rect(x0, y0, x1, y1, 10, 1.2f, PC_CREAM, 70);
}
