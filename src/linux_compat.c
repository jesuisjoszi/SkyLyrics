// Linux build only: see linux_compat.h. Text through Cairo's toy font API (fontconfig picks the
// font; Windows names such as "Segoe UI" fall back to the system sans), loaded with dlopen so the
// library needs no Cairo at link time. Everything here runs only when a line or the menu changes.
#include "skylyrics.h"
#include <errno.h>
#include <locale.h>
#include <sys/stat.h>

// ---------------------------------------------------------------- strings
// Until a program picks a locale, towupper knows only a-z, and the game may never pick one: this one is ours.
static locale_t letters(void)
{
    static locale_t l;
    if (!l) l = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!l) l = newlocale(LC_CTYPE_MASK, "", (locale_t)0);
    return l;
}
void CharUpperBuffW(wchar_t *s, DWORD n)
{
    const locale_t l = letters();
    for (DWORD i = 0; i < n; i++) s[i] = (wchar_t)(l ? towupper_l((wint_t)s[i], l) : towupper((wint_t)s[i]));
}
void CharLowerBuffW(wchar_t *s, DWORD n)
{
    const locale_t l = letters();
    for (DWORD i = 0; i < n; i++) s[i] = (wchar_t)(l ? towlower_l((wint_t)s[i], l) : towlower((wint_t)s[i]));
}

// UTF-8 -> UTF-32 with MultiByteToWideChar's contract: srcLen -1 = up to and with the NUL;
// dstLen 0 = return the size needed; too small = 0. Bad bytes become U+FFFD.
int MultiByteToWideChar(UINT cp, DWORD flags, const char *src, int srcLen, wchar_t *dst, int dstLen)
{
    (void)cp; (void)flags;
    const unsigned char *p = (const unsigned char *)src, *end = srcLen < 0 ? NULL : p + srcLen;
    int n = 0;
    for (;;) {
        if (end ? p >= end : false) break;
        unsigned c = *p++, need = 0;
        if (c >= 0xF0 && c < 0xF8) { c &= 7; need = 3; }
        else if (c >= 0xE0) { c &= 15; need = 2; }
        else if (c >= 0xC0) { c &= 31; need = 1; }
        else if (c >= 0x80) c = 0xFFFD;
        for (; need; need--) {
            if ((end && p >= end) || (*p & 0xC0) != 0x80) { c = 0xFFFD; break; }
            c = (c << 6) | (*p++ & 0x3F);
        }
        if (dstLen) { if (n >= dstLen) return 0; dst[n] = (wchar_t)c; }
        n++;
        if (!end && c == 0) break;
    }
    return n;
}

int sl_utf8(const wchar_t *src, int n, char *dst, int cap)
{
    int o = 0;
    for (int i = 0; n < 0 ? src[i] != 0 : i < n; i++) {
        unsigned c = (unsigned)src[i];
        int len = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (o + len >= cap) break;
        if (len == 1) dst[o++] = (char)c;
        else if (len == 2) { dst[o++] = (char)(0xC0 | c >> 6); dst[o++] = (char)(0x80 | (c & 63)); }
        else if (len == 3) { dst[o++] = (char)(0xE0 | c >> 12); dst[o++] = (char)(0x80 | (c >> 6 & 63)); dst[o++] = (char)(0x80 | (c & 63)); }
        else { dst[o++] = (char)(0xF0 | c >> 18); dst[o++] = (char)(0x80 | (c >> 12 & 63)); dst[o++] = (char)(0x80 | (c >> 6 & 63)); dst[o++] = (char)(0x80 | (c & 63)); }
    }
    dst[o] = 0;
    return o;
}

FILE *_wfopen(const wchar_t *path, const wchar_t *mode)
{
    char p[MAX_PATH * 4], m[8];
    sl_utf8(path, -1, p, sizeof p);
    sl_utf8(mode, -1, m, sizeof m);
    return fopen(p, m);
}

BOOL QueryPerformanceCounter(LARGE_INTEGER *t)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    t->QuadPart = (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
    return TRUE;
}

BOOL QueryPerformanceFrequency(LARGE_INTEGER *f) { f->QuadPart = 1000000000LL; return TRUE; }

void GetLocalTime(SYSTEMTIME *t)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    memset(t, 0, sizeof *t);
    t->wHour = (uint16_t)tm.tm_hour; t->wMinute = (uint16_t)tm.tm_min; t->wSecond = (uint16_t)tm.tm_sec;
}

// ---------------------------------------------------------------- settings.ini
// One file, read once into memory; every write rewrites it (only when a setting changes).
#define INI_MAX 128
static struct { wchar_t key[48], val[128]; } g_kv[INI_MAX];
static int g_kvN = -1;
static wchar_t g_kvFile[MAX_PATH];   // which file g_kv holds (settings.ini, a preset, song-timing.ini)

// shortcut: sections are ignored and INI_MAX keys per file, so song-timing.ini keeps ~128 songs on Linux.
static void ini_load(const wchar_t *file)
{
    if (g_kvN >= 0 && !wcscmp(file, g_kvFile)) return;
    wcsncpy(g_kvFile, file, MAX_PATH - 1);
    g_kvFile[MAX_PATH - 1] = 0;
    g_kvN = 0;
    FILE *f = _wfopen(file, L"r");
    if (!f) return;
    char line[512];
    while (g_kvN < INI_MAX && fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (line[0] == '[' || line[0] == ';' || !eq) continue;
        *eq = 0;
        char *v = eq + 1;
        v[strcspn(v, "\r\n")] = 0;
        if (!MultiByteToWideChar(CP_UTF8, 0, line, -1, g_kv[g_kvN].key, 48)) continue;
        if (!MultiByteToWideChar(CP_UTF8, 0, v, -1, g_kv[g_kvN].val, 128)) g_kv[g_kvN].val[0] = 0;
        g_kvN++;
    }
    fclose(f);
}

static const wchar_t *ini_get(const wchar_t *key, const wchar_t *file)
{
    ini_load(file);
    for (int i = 0; i < g_kvN; i++) if (!wcscasecmp(g_kv[i].key, key)) return g_kv[i].val;
    return NULL;
}

DWORD GetPrivateProfileStringW(const wchar_t *sec, const wchar_t *key, const wchar_t *def, wchar_t *out, DWORD cap, const wchar_t *file)
{
    (void)sec;
    const wchar_t *v = ini_get(key, file);
    wcsncpy(out, v ? v : def, cap - 1);
    out[cap - 1] = 0;
    return (DWORD)wcslen(out);
}

BOOL WritePrivateProfileStringW(const wchar_t *sec, const wchar_t *key, const wchar_t *val, const wchar_t *file)
{
    (void)sec;
    ini_load(file);
    int i = 0;
    while (i < g_kvN && wcscasecmp(g_kv[i].key, key)) i++;
    if (i == g_kvN) {
        if (g_kvN == INI_MAX) return FALSE;
        wcsncpy(g_kv[i].key, key, 47);
        g_kv[i].key[47] = 0;
        g_kvN++;
    }
    wcsncpy(g_kv[i].val, val, 127);
    g_kv[i].val[127] = 0;
    FILE *f = _wfopen(file, L"w");
    if (!f) return FALSE;
    fputs("[SkyLyrics]\n", f);
    char k[200], v[520];
    for (int j = 0; j < g_kvN; j++) {
        sl_utf8(g_kv[j].key, -1, k, sizeof k);
        sl_utf8(g_kv[j].val, -1, v, sizeof v);
        fprintf(f, "%s=%s\n", k, v);
    }
    fclose(f);
    return TRUE;
}

// ---------------------------------------------------------------- Cairo (dlopen)
typedef struct _cairo cairo_t;
typedef struct _cairo_surface cairo_surface_t;
typedef struct _cairo_font_options cairo_font_options_t;
typedef struct { double x_bearing, y_bearing, width, height, x_advance, y_advance; } cairo_text_extents_t;
typedef struct { double ascent, descent, height, max_x_advance, max_y_advance; } cairo_font_extents_t;
enum { CAIRO_FORMAT_ARGB32 = 0, CAIRO_OPERATOR_SOURCE = 1, CAIRO_OPERATOR_OVER = 2, CAIRO_ANTIALIAS_NONE = 1, CAIRO_ANTIALIAS_GRAY = 2,
       CAIRO_FONT_SLANT_NORMAL = 0, CAIRO_FONT_SLANT_ITALIC = 1, CAIRO_FONT_WEIGHT_NORMAL = 0, CAIRO_FONT_WEIGHT_BOLD = 1 };

#define CAIRO_FUNCS(X) \
    X(cairo_surface_t *, cairo_image_surface_create_for_data, (unsigned char *, int, int, int, int)) \
    X(cairo_t *, cairo_create, (cairo_surface_t *)) \
    X(void, cairo_destroy, (cairo_t *)) \
    X(void, cairo_surface_destroy, (cairo_surface_t *)) \
    X(void, cairo_surface_flush, (cairo_surface_t *)) \
    X(void, cairo_surface_mark_dirty, (cairo_surface_t *)) \
    X(void, cairo_select_font_face, (cairo_t *, const char *, int, int)) \
    X(void, cairo_set_font_size, (cairo_t *, double)) \
    X(cairo_font_options_t *, cairo_font_options_create, (void)) \
    X(void, cairo_font_options_set_antialias, (cairo_font_options_t *, int)) \
    X(void, cairo_font_options_destroy, (cairo_font_options_t *)) \
    X(void, cairo_set_font_options, (cairo_t *, const cairo_font_options_t *)) \
    X(void, cairo_set_source_rgba, (cairo_t *, double, double, double, double)) \
    X(void, cairo_set_operator, (cairo_t *, int)) \
    X(void, cairo_rectangle, (cairo_t *, double, double, double, double)) \
    X(void, cairo_fill, (cairo_t *)) \
    X(void, cairo_clip, (cairo_t *)) \
    X(void, cairo_save, (cairo_t *)) \
    X(void, cairo_restore, (cairo_t *)) \
    X(void, cairo_move_to, (cairo_t *, double, double)) \
    X(void, cairo_show_text, (cairo_t *, const char *)) \
    X(void, cairo_text_extents, (cairo_t *, const char *, cairo_text_extents_t *)) \
    X(void, cairo_font_extents, (cairo_t *, cairo_font_extents_t *))

#define C_DECL(ret, name, args) static ret (*p_##name) args;
CAIRO_FUNCS(C_DECL)
static int g_cairo;   // 0 = not tried, 1 = ready, -1 = missing

static bool cairo_ok(void)
{
    if (g_cairo) return g_cairo > 0;
    g_cairo = -1;
    void *lib = dlopen("libcairo.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!lib) { sl_log("libcairo.so.2 not found: no text (install cairo)"); return false; }
#define C_LOAD(ret, name, args) if (!(p_##name = (ret (*) args)dlsym(lib, #name))) { sl_log("cairo lacks %s", #name); return false; }
    CAIRO_FUNCS(C_LOAD)
    g_cairo = 1;
    return true;
}

// ---------------------------------------------------------------- mini GDI
enum { G_DC = 1, G_BITMAP, G_FONT, G_BRUSH };
struct sl_gdi {
    int kind;
    // bitmap
    int w, h;
    unsigned char *bits;
    // font
    int px, bold, icons, sharp, italic;   // sharp: no smoothing (NONANTIALIASED_QUALITY)
    unsigned serial;   // a new font may reuse a deleted one's address
    char family[64];
    // brush
    COLORREF color;
    // dc
    struct sl_gdi *bmp, *font;
    unsigned applied;   // serial of the font set on cr, 0 = none
    cairo_surface_t *surf;
    cairo_t *cr;
    COLORREF text;
};

static struct sl_gdi g_black = { .kind = G_BRUSH, .color = 0 };

static struct sl_gdi *gdi_new(int kind)
{
    struct sl_gdi *o = calloc(1, sizeof *o);
    if (o) o->kind = kind;
    return o;
}

HDC CreateCompatibleDC(HDC dc) { (void)dc; return gdi_new(G_DC); }

HBITMAP CreateDIBSection(HDC dc, const BITMAPINFO *bi, UINT usage, void **bits, void *section, DWORD offset)
{
    (void)dc; (void)usage; (void)section; (void)offset;
    int w = bi->bmiHeader.biWidth, h = bi->bmiHeader.biHeight < 0 ? -bi->bmiHeader.biHeight : bi->bmiHeader.biHeight;
    struct sl_gdi *b = gdi_new(G_BITMAP);
    if (!b) return NULL;
    b->w = w; b->h = h;
    b->bits = calloc((size_t)w * h, 4);   // Cairo ARGB32 = the same B, G, R, A bytes as a GDI DIB
    if (!b->bits) { free(b); return NULL; }
    *bits = b->bits;
    return b;
}

// fontconfig app font: Cairo's toy API asks the same fontconfig, so the family is found by name.
int sl_add_font(const wchar_t *path)
{
    static int (*add)(void *, const unsigned char *);
    static int tried;
    if (!tried) {
        tried = 1;
        void *lib = dlopen("libfontconfig.so.1", RTLD_NOW | RTLD_LOCAL);
        if (lib) add = (int (*)(void *, const unsigned char *))dlsym(lib, "FcConfigAppFontAddFile");
        if (!add) sl_log("fontconfig not found: game fonts unavailable");
    }
    char p[MAX_PATH * 2];
    if (!add || sl_utf8(path, -1, p, sizeof p) <= 0) return 0;
    return add(NULL, (const unsigned char *)p) ? 1 : 0;
}

HFONT sl_font(int px, int weight, const wchar_t *face, int quality, int italic)
{
    struct sl_gdi *f = gdi_new(G_FONT);
    if (!f) return NULL;
    static unsigned serials;
    f->serial = ++serials;
    f->px = px;
    f->sharp = quality == NONANTIALIASED_QUALITY;
    f->bold = weight >= FW_SEMIBOLD;
    f->italic = italic != 0;
    char name[64];
    sl_utf8(face, -1, name, sizeof name);
    f->icons = !strncmp(name, "Segoe MDL2", 10);
    const char *fam = name;
    if (f->icons) fam = "DejaVu Sans";   // it has the symbols of icon_char; cairo stays with one font
    else if (!strcmp(name, "Segoe UI")) fam = "sans-serif";
    else if (!strcmp(name, "Consolas")) fam = "monospace";
    else if (!strncmp(name, "Nunito Sans", 11)) fam = "Nunito Sans";   // its weights are families of their own only on Windows
    snprintf(f->family, sizeof f->family, "%s", fam);
    return f;
}

HGDIOBJ SelectObject(HDC dc, HGDIOBJ obj)
{
    if (!dc || !obj) return NULL;
    HGDIOBJ old = NULL;
    if (obj->kind == G_FONT) { old = dc->font; dc->font = obj; }
    else if (obj->kind == G_BITMAP && dc->bmp != obj) {
        old = dc->bmp;
        if (dc->cr) { p_cairo_destroy(dc->cr); p_cairo_surface_destroy(dc->surf); dc->cr = NULL; dc->surf = NULL; }
        dc->bmp = obj;
        dc->applied = 0;
        if (cairo_ok()) {
            dc->surf = p_cairo_image_surface_create_for_data(obj->bits, CAIRO_FORMAT_ARGB32, obj->w, obj->h, obj->w * 4);
            dc->cr = p_cairo_create(dc->surf);
            cairo_font_options_t *o = p_cairo_font_options_create();
            p_cairo_font_options_set_antialias(o, CAIRO_ANTIALIAS_GRAY);   // one coverage value, no colour fringes
            p_cairo_set_font_options(dc->cr, o);
            p_cairo_font_options_destroy(o);
        }
    }
    return old;
}

HGDIOBJ GetStockObject(int id) { (void)id; return &g_black; }

HBRUSH CreateSolidBrush(COLORREF c)
{
    struct sl_gdi *b = gdi_new(G_BRUSH);
    if (b) b->color = c;
    return b;
}

BOOL DeleteObject(HGDIOBJ obj)
{
    if (!obj || obj == &g_black) return TRUE;
    if (obj->kind == G_BITMAP) free(obj->bits);
    free(obj);
    return TRUE;
}

BOOL DeleteDC(HDC dc)
{
    if (!dc) return TRUE;
    if (dc->cr) { p_cairo_destroy(dc->cr); p_cairo_surface_destroy(dc->surf); }
    free(dc);
    return TRUE;
}

COLORREF SetTextColor(HDC dc, COLORREF c)
{
    COLORREF old = dc->text;
    dc->text = c;
    return old;
}

int FillRect(HDC dc, const RECT *r, HBRUSH b)
{
    if (!dc->cr || !b) return 0;
    p_cairo_surface_mark_dirty(dc->surf);   // the shared code also writes the pixels directly
    p_cairo_save(dc->cr);
    p_cairo_set_operator(dc->cr, CAIRO_OPERATOR_SOURCE);
    p_cairo_set_source_rgba(dc->cr, GetRValue(b->color) / 255.0, GetGValue(b->color) / 255.0, GetBValue(b->color) / 255.0, 1);
    p_cairo_rectangle(dc->cr, r->left, r->top, r->right - r->left, r->bottom - r->top);
    p_cairo_fill(dc->cr);
    p_cairo_restore(dc->cr);
    p_cairo_surface_flush(dc->surf);
    return 1;
}

// Segoe MDL2 icons used by the menu, as common Unicode symbols.
static wchar_t icon_char(wchar_t c)
{
    switch (c) {
    case 0xE721: return 0x26B2;   // search
    case 0xE8BB: return 0x2715;   // close
    case 0xE707: return 0x25CE;   // map pin
    case 0xE710: return 0x002B;   // plus
    case 0xE713: return 0x2699;   // settings
    case 0xE728: return 0x2605;   // my presets
    case 0xE76C: return 0x203A;   // go there
    case 0xE790: return 0x25D0;   // look
    case 0xE80F: return 0x2302;   // start
    case 0xE8BD: return 0x2709;   // Discord
    case 0xE8D6: case 0xEC4F: return 0x266B;   // music
    }
    return c;
}

static int text_utf8(HDC dc, const wchar_t *t, int n, char *out, int cap)
{
    if (!dc->font || !dc->font->icons) return sl_utf8(t, n, out, cap);
    wchar_t tmp[64];
    int k = 0;
    for (int i = 0; (n < 0 ? t[i] != 0 : i < n) && k < 63; i++) tmp[k++] = icon_char(t[i]);
    tmp[k] = 0;
    return sl_utf8(tmp, -1, out, cap);
}

static bool apply_font(HDC dc)
{
    if (!dc->cr || !dc->font) return false;
    if (dc->applied != dc->font->serial) {
        p_cairo_select_font_face(dc->cr, dc->font->family, dc->font->italic ? CAIRO_FONT_SLANT_ITALIC : CAIRO_FONT_SLANT_NORMAL,
                                 dc->font->bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
        p_cairo_set_font_size(dc->cr, dc->font->px);
        cairo_font_options_t *o = p_cairo_font_options_create();
        p_cairo_font_options_set_antialias(o, dc->font->sharp ? CAIRO_ANTIALIAS_NONE : CAIRO_ANTIALIAS_GRAY);
        p_cairo_set_font_options(dc->cr, o);
        p_cairo_font_options_destroy(o);
        dc->applied = dc->font->serial;
    }
    return true;
}

static double width_of(HDC dc, const char *s)
{
    cairo_text_extents_t e;
    p_cairo_text_extents(dc->cr, s, &e);
    return e.x_advance;
}

BOOL GetTextExtentPoint32W(HDC dc, const wchar_t *text, int n, SIZE *out)
{
    out->cx = out->cy = 0;
    if (!apply_font(dc)) return FALSE;
    char s[4096];
    text_utf8(dc, text, n, s, sizeof s);
    cairo_font_extents_t fe;
    p_cairo_font_extents(dc->cr, &fe);
    out->cx = (LONG)(width_of(dc, s) + 0.5);
    out->cy = (LONG)(fe.ascent + fe.descent + 0.5);
    return TRUE;
}

// One line in the rectangle: DT_CALCRECT, DT_CENTER / DT_RIGHT, DT_VCENTER, DT_END_ELLIPSIS; clipped without DT_NOCLIP.
int DrawTextW(HDC dc, const wchar_t *text, int n, RECT *r, UINT fmt)
{
    if (!apply_font(dc)) return 0;
    char s[4096];
    int len = text_utf8(dc, text, n, s, sizeof s - 4);
    cairo_font_extents_t fe;
    p_cairo_font_extents(dc->cr, &fe);
    double fh = fe.ascent + fe.descent, w = width_of(dc, s), rw = r->right - r->left, rh = r->bottom - r->top;
    if (fmt & DT_CALCRECT) {
        r->right = r->left + (LONG)(w + 0.999);
        r->bottom = r->top + (LONG)(fh + 0.999);
        return (int)(fh + 0.999);
    }
    if ((fmt & DT_END_ELLIPSIS) && w > rw) {
        // Longest prefix (whole UTF-8 characters) that fits with "…" after it.
        int lo = 0, hi = len;
        char save[4];
        while (lo < hi) {
            int mid = (lo + hi + 1) / 2;
            while (mid > lo && (s[mid] & 0xC0) == 0x80) mid--;
            if (mid == lo) break;
            memcpy(save, s + mid, 4);
            memcpy(s + mid, "\xE2\x80\xA6", 4);
            bool fits = width_of(dc, s) <= rw;
            memcpy(s + mid, save, 4);
            if (fits) lo = mid; else hi = mid - 1;
        }
        memcpy(s + lo, "\xE2\x80\xA6", 4);
        w = width_of(dc, s);
    }
    double x = r->left, y = r->top + fe.ascent;
    if (fmt & DT_CENTER) x = r->left + (rw - w) / 2;
    else if (fmt & DT_RIGHT) x = r->right - w;
    if (fmt & DT_VCENTER) y = r->top + (rh - fh) / 2 + fe.ascent;
    p_cairo_surface_mark_dirty(dc->surf);
    p_cairo_save(dc->cr);
    if (!(fmt & DT_NOCLIP)) {
        p_cairo_rectangle(dc->cr, r->left, r->top, rw, rh);
        p_cairo_clip(dc->cr);
    }
    p_cairo_set_operator(dc->cr, CAIRO_OPERATOR_OVER);
    p_cairo_set_source_rgba(dc->cr, GetRValue(dc->text) / 255.0, GetGValue(dc->text) / 255.0, GetBValue(dc->text) / 255.0, 1);
    p_cairo_move_to(dc->cr, x, y);
    p_cairo_show_text(dc->cr, s);
    p_cairo_restore(dc->cr);
    p_cairo_surface_flush(dc->surf);
    return (int)fh;
}
