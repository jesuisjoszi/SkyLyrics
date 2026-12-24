// Runs whole frames with the real shader in a hidden OpenGL window: rows of a long line, Exit, the
// menu, the camera reader, the game's GL state. No game or player needed; says "skipped" when the
// PC gives no OpenGL 3.3. gl_test.exe <folder> also writes pictures there. SL_TEST_SIZE="1920x1080" and
// SL_TEST_BACK=<24-bit BMP drawn behind everything>: pictures of the menu only, without the checks.
#include <windows.h>
static double g_clock = 1000;   // ms, moved by hand
static BOOL fake_qpc(LARGE_INTEGER *t) { t->QuadPart = (LONGLONG)(g_clock * 1000); return TRUE; }
#define QueryPerformanceCounter fake_qpc
#include "../src/proxy.c"
#undef QueryPerformanceCounter
#undef NDEBUG   // built with -O2, asserts stay on
#include <assert.h>

// ---- the player and the lyrics (instead of nowplaying.c)
static const wchar_t *g_lines[3];
static double g_songAt;         // song position, ms; every line lasts 4 s
static int g_nWords;            // > 0: word times, spread evenly over 3 s
void np_start(int m, const char *v) { (void)m; (void)v; }
int np_update(wchar_t *v, int c) { (void)v; (void)c; return 0; }
int np_current(int off, int keep, unsigned *serial, float *progress, float *since, float *dur)
{
    (void)off; (void)keep;
    int i = (int)(g_songAt / 4000);
    if (i > 2 || !g_lines[i]) return -1;
    *serial = 1; *since = (float)(g_songAt - i * 4000); *dur = 4000; *progress = *since / 4000;
    return i;
}
float np_break(int o, int *i, float *s) { (void)o; (void)i; (void)s; return -1; }
int np_words(unsigned s, int i, int *out, int max)
{
    (void)s; (void)i;
    for (int k = 0; k < g_nWords && k < max; k++) out[k] = 3000 * k / g_nWords;
    return g_nWords;
}
void np_text(unsigned s, int i, wchar_t *b, int cap) { (void)s; b[0] = 0; if (i < 3 && g_lines[i]) wcsncpy(b, g_lines[i], cap - 1), b[cap - 1] = 0; }
void np_track(wchar_t *b, int cap) { (void)cap; b[0] = 0; }
void np_info(wchar_t *t, wchar_t *a, wchar_t *art, int cap, unsigned *s, int *p) { (void)cap; wcscpy(t, L"A song"); wcscpy(a, L"Someone"); art[0] = 0; *s = 1; *p = 1; }
unsigned np_info_serial(int *p) { *p = 1; return 1; }
float np_song_progress(int *at, int *len) { *at = 84000; *len = 210000; return 0.4f; }
int np_found(void) { return 3; }
void np_open_url(const wchar_t *u) { (void)u; }
void np_pulse(int on) { (void)on; }
static float g_testBeat;
float np_beat(void) { return g_testBeat; }

// ---- OpenGL: a hidden window, drawing goes to a texture ("framebuffer 0" is mapped to it)
static int W = 1280, H = 420;
static HMODULE g_gl;
static GLuint g_fbo, g_backFbo;
static unsigned char *g_px;
static PFN_glBindFramebuffer real_bind;
static void APIENTRY bind_fb(GLenum t, GLuint f) { real_bind(t, f ? f : g_fbo); }
static SDL_FunctionPointer get_proc(const char *name)
{
    void *p = (void *)wglGetProcAddress(name);
    return (SDL_FunctionPointer)(p ? p : (void *)GetProcAddress(g_gl, name));
}
static bool win_size(void *w, int *pw, int *ph) { (void)w; *pw = W; *ph = H; return true; }
static bool swap(SDL_Window *w) { (void)w; return true; }
#define FN(ret, name, args) ret (APIENTRY *name) args = (ret (APIENTRY *) args)get_proc(#name)

static bool context(void)
{
    HWND wnd = CreateWindowW(L"STATIC", L"", WS_POPUP, 0, 0, 64, 64, NULL, NULL, NULL, NULL);
    HDC dc = GetDC(wnd);
    PIXELFORMATDESCRIPTOR pf = { sizeof pf, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32 };
    if (!dc || !SetPixelFormat(dc, ChoosePixelFormat(dc, &pf), &pf)) return false;
    HGLRC old = wglCreateContext(dc);
    if (!old || !wglMakeCurrent(dc, old)) return false;
    typedef HGLRC (WINAPI *PFN_Create)(HDC, HGLRC, const int *);
    PFN_Create create = (PFN_Create)(void *)wglGetProcAddress("wglCreateContextAttribsARB");
    const int at[] = { 0x2091, 3, 0x2092, 3, 0x9126, 1, 0 };   // 3.3 core
    HGLRC rc = create ? create(dc, NULL, at) : NULL;
    return rc && wglMakeCurrent(dc, rc);
}

static void (APIENTRY *blit)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
static void (APIENTRY *clear_color)(float, float, float, float), (APIENTRY *clear)(GLbitfield),
    (APIENTRY *read_px)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *);

// One frame of the game, in a world, the camera looking along +x; dt in ms.
static void step(double dt)
{
    g_clock += dt;
    g_songAt += dt;
    clear(0x4000);
    if (g_backFbo) {
        real_bind(GL_READ_FRAMEBUFFER, g_backFbo);
        blit(0, 0, W, H, 0, H, W, 0, GL_COLOR_BUFFER_BIT, 0x2600);
        real_bind(GL_READ_FRAMEBUFFER, g_fbo);
    }
    if (S.mode == MODE_SKY || S.mode == MODE_WORLD) sky_after_draw();
    g_skyFrame = g_frame;
    frame(NULL);
    g_skyPending = false;
    g_frame++;
}

static void look(void)   // settings as after a first start, on screen, plain
{
    settings_read();
    S.mode = MODE_SCREEN; S.screenY = 50; S.screenSize = 220; S.widget = 0; S.particles = 0; S.nextLine = 0;
    S.background = S.enterFx = S.exitFx = S.titleCard = S.breaks = 0;
    font_reset();
}

static void play(double from, double to)
{
    g_songAt = from;
    g_shownIdx = g_lineIdx = -9;
    while (g_songAt < to) step(20);
    read_px(0, 0, W, H, 0x80E1, GL_UNSIGNED_BYTE, g_px);   // BGRA, bottom row first
}

static const char *g_out;
static void picture(const char *name)
{
    if (!g_out) return;
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s/%s.bmp", g_out, name);
    FILE *f = fopen(path, "wb");
    assert(f);
    BITMAPINFOHEADER ih = { sizeof ih, W, H, 1, 32 };
    BITMAPFILEHEADER fh = { 0x4D42, sizeof fh + sizeof ih + W * H * 4, 0, 0, sizeof fh + sizeof ih };
    fwrite(&fh, 1, sizeof fh, f);
    fwrite(&ih, 1, sizeof ih, f);
    fwrite(g_px, 1, W * H * 4, f);
    fclose(f);
}

static void menu_picture(const char *name)
{
    look();
    g_menuOpen = g_menuDirty = true;
    play(0, 200);
    picture(name);
}

// Everything a draw at SwapWindow could leave changed.
#define STATE_N 200
static void gl_state(GLint *v)
{
    static const GLenum GET[] = { GL_CURRENT_PROGRAM, GL_VERTEX_ARRAY_BINDING, GL_ACTIVE_TEXTURE, GL_DRAW_FRAMEBUFFER_BINDING, GL_READ_FRAMEBUFFER_BINDING,
        GL_VIEWPORT, GL_SCISSOR_BOX, GL_COLOR_WRITEMASK, GL_DEPTH_WRITEMASK, GL_DEPTH_FUNC, GL_BLEND_SRC_RGB, GL_BLEND_DST_RGB, GL_BLEND_SRC_ALPHA,
        GL_BLEND_DST_ALPHA, GL_BLEND_EQUATION_RGB, GL_BLEND_EQUATION_ALPHA, GL_PIXEL_UNPACK_BUFFER_BINDING, 0x88ED, 0x8894, GL_UNPACK_ALIGNMENT,
        GL_UNPACK_ROW_LENGTH, 0x0D05, 0x0D02 },   // pack buffer, array buffer; pack alignment, pack row length
        ON[] = { GL_BLEND, GL_DEPTH_TEST, GL_STENCIL_TEST, GL_SCISSOR_TEST, GL_CULL_FACE, GL_FRAMEBUFFER_SRGB, 0x809D };
    GLint unit;
    memset(v, 0, STATE_N * sizeof *v);
    glGetIntegerv_(GL_ACTIVE_TEXTURE, &unit);
    for (int i = 0; i < (int)(sizeof GET / sizeof GET[0]); i++, v += 4) glGetIntegerv_(GET[i], v);
    for (int i = 0; i < (int)(sizeof ON / sizeof ON[0]); i++) *v++ = glIsEnabled_(ON[i]);
    for (int i = 0; i < 32; i++) {
        glActiveTexture_(GL_TEXTURE0 + i);
        glGetIntegerv_(GL_TEXTURE_BINDING_2D, v++);
        glGetIntegerv_(GL_SAMPLER_BINDING, v++);
    }
    glActiveTexture_((GLenum)unit);
}

// Pixels near a colour between y0 and y1 (0 = top of the picture).
static int count(float y0, float y1, int r, int g, int b)
{
    int n = 0;
    for (int y = H - (int)y1; y < H - (int)y0; y++)
        for (int x = 0; x < W; x++) {
            const unsigned char *p = g_px + (y * W + x) * 4;
            n += abs(p[2] - r) < 40 && abs(p[1] - g) < 40 && abs(p[0] - b) < 40;
        }
    return n;
}

// Pixels of the next line in the picture just taken; on = how many of them lie on something else.
static int next_line(int *on)
{
    unsigned char *with = malloc(W * H * 4);
    int n = 0;
    assert(with);
    memcpy(with, g_px, W * H * 4);
    S.nextLine = 0;
    step(0);   // the same moment without it
    S.nextLine = 1;
    read_px(0, 0, W, H, 0x80E1, GL_UNSIGNED_BYTE, g_px);
    *on = 0;
    for (int i = 0; i < W * H; i++) {
        const unsigned char *p = with + i * 4, *q = g_px + i * 4, *sky = g_px;   // the first pixel is empty
        if (abs(p[1] - q[1]) < 24) continue;
        n++;
        *on += abs(q[1] - sky[1]) > 24;
    }
    free(with);
    return n;
}

int main(int argc, char **argv)
{
    g_out = argc > 1 ? argv[1] : NULL;
    g_gl = LoadLibraryW(L"opengl32.dll");
    if (!context()) { puts("gl: skipped, no OpenGL 3.3 here"); return 0; }
    g_real = (HMODULE)1;   // "SDL is loaded"
    r_GetProcAddress = get_proc;
    r_SwapWindow = swap;
    r_GetWindowSizeInPixels = (PFN_GetWindowSizeInPixels)win_size;
    g_qpcToMs = 1 / 1000.0;
    wcscpy(g_ini, L".\\no-such-settings.ini");
    const char *size = getenv("SL_TEST_SIZE"), *back = getenv("SL_TEST_BACK");
    if (size) assert(sscanf(size, "%dx%d", &W, &H) == 2 && W > 0 && H > 0);
    g_px = malloc(W * H * 4);
    assert(g_px);
    const wchar_t *fonts = _wgetenv(L"SL_TEST_FONTS");   // the game's Data\Shared\UI\Fonts, for pictures with its fonts
    static const wchar_t *const FILES[] = { L"Lexend-Bold.ttf", L"NotoSans-Bold.ttf", L"NunitoSans-VariableFont_YTLC,opsz,wdth,wght.ttf" };
    for (int i = 0; fonts && i < 3; i++) {
        wchar_t p[MAX_PATH];
        _snwprintf(p, MAX_PATH, L"%ls\\%ls", fonts, FILES[i]);
        AddFontResourceExW(p, FR_PRIVATE, 0);
    }
    gl_init();
    assert(g_ready);   // the shader compiles
    FN(void, glGenFramebuffers, (GLsizei, GLuint *));
    FN(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint));
    FN(void, glGenTextures, (GLsizei, GLuint *));
    FN(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *));
    FN(void, glViewport, (GLint, GLint, GLsizei, GLsizei));
    FN(GLenum, glGetError, (void));
    FN(void, glGenBuffers, (GLsizei, GLuint *));
    FN(void, glBindBuffer, (GLenum, GLuint));
    clear_color = (void (APIENTRY *)(float, float, float, float))get_proc("glClearColor");
    clear = (void (APIENTRY *)(GLbitfield))get_proc("glClear");
    read_px = (void (APIENTRY *)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *))get_proc("glReadPixels");
    blit = (void (APIENTRY *)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum))get_proc("glBlitFramebuffer");
    if (back) {
        HBITMAP pic = (HBITMAP)LoadImageA(NULL, back, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION);
        BITMAP bm;
        Canvas c = { 0 };
        assert(pic && GetObject(pic, sizeof bm, &bm) && canvas_init(&c, W, H));
        HDC from = CreateCompatibleDC(NULL);
        SelectObject(from, pic);
        SetStretchBltMode(c.dc, HALFTONE);
        StretchBlt(c.dc, 0, 0, W, H, from, 0, 0, bm.bmWidth, bm.bmHeight, SRCCOPY);
        GLuint t = make_texture(GL_RGBA8, W, H, GL_BGRA);
        glTexSubImage2D_(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_BGRA, GL_UNSIGNED_BYTE, c.bits);
        glGenFramebuffers(1, &g_backFbo);
        glBindFramebuffer_(0x8D40, g_backFbo);
        glFramebufferTexture2D(0x8D40, 0x8CE0, GL_TEXTURE_2D, t, 0);
    }
    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture_(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, 0x8058, W, H, 0, 0x80E1, GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffers(1, &g_fbo);
    real_bind = glBindFramebuffer_;
    glBindFramebuffer_ = bind_fb;
    real_bind(0x8D40, g_fbo);
    glFramebufferTexture2D(0x8D40, 0x8CE0, GL_TEXTURE_2D, tex, 0);
    glViewport(0, 0, W, H);
    clear_color(0.16f, 0.24f, 0.42f, 1);

    // Camera at 0, looking along +x: w = x, screen right = +z, up = y.
    static const float mvp[16] = { 0, 0, 0, 1,   0, 1.8f, 0, 0,   1, 0, 0, 0,   0, 0, 0.1f, 0 };
    memcpy(g_mvp, mvp, sizeof mvp);
    g_haveMvp = true;
    g_ancX = g_fwdX = 1; g_ancZ = g_fwdZ = 0;

    static const wchar_t *LONG = L"This is a rather long line of a song that has to be broken into some rows";
    static wchar_t huge[330];
    for (int i = 0; i < 30; i++) wcscat(huge, i % 3 ? L"wonderful " : L"day and ");
    wcscpy(huge + wcslen(huge) - 1, L" END");
    if (size || back) {   // pictures of the menu only: the checks below count pixels of the plain default picture
        g_lines[0] = L"This is a line of a song";
        menu_picture("menu");
        puts("gl: menu pictures only");
        return 0;
    }
    static const struct { const char *name; int style, pal, font, wrap, next, bg, italic, exit, fill, long_; double from, to; } SHOT[] = {
        { "karaoke_rows", 2, 1, 0, 1, 0, 0, 0, 0, 0, 1, 0, 2000 },
        { "typewriter_rows", 4, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 460 },
        { "next_line_background", 0, 0, 0, 1, 1, 1, 0, 0, 0, 1, 0, 2000 },
        { "one_row_next_background", 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 2000 },
        { "rows_lexend", 0, 0, 11, 1, 0, 0, 0, 0, 0, 2, 0, 2000 },
        { "rows_pixel", 0, 0, 13, 1, 0, 0, 0, 0, 0, 2, 0, 2000 },
        { "words_pixel", 18, 0, 13, 0, 0, 0, 0, 0, 0, 2, 0, 3900 },
        { "rows_huge", 0, 0, 0, 1, 0, 0, 0, 0, 0, 2, 0, 2000 },
        { "words_huge", 18, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 3900 },
        { "italic", 0, 0, 6, 1, 0, 0, 1, 0, 0, 0, 0, 2000 },
        { "neon_rainbow", 7, 13, 0, 1, 0, 0, 0, 0, 0, 0, 0, 2000 },
        { "neon_rainbow_rows", 7, 13, 0, 1, 0, 0, 0, 0, 0, 1, 0, 2000 },
        { "gradient_neon", 7, 14, 0, 1, 0, 0, 0, 0, 1, 0, 0, 2000 },
        { "exit_one_word", 21, 1, 0, 1, 0, 0, 0, 1, 0, 0, 0, 4100 },
        { "exit_gradient", 0, 14, 0, 1, 0, 0, 0, 1, 1, 0, 0, 4100 },
        { "shadow", 12, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 2000 },
        { "glow", 1, 2, 0, 1, 0, 0, 0, 0, 0, 0, 0, 2000 },
    };
    for (int i = 0; i < (int)(sizeof SHOT / sizeof SHOT[0]); i++) {
        look();
        S.style = SHOT[i].style; S.palette = SHOT[i].pal; S.fontId = SHOT[i].font; S.wrap = SHOT[i].wrap;
        S.nextLine = SHOT[i].next; S.background = SHOT[i].bg; S.italic = SHOT[i].italic; S.exitFx = SHOT[i].exit; S.fill = SHOT[i].fill;
        g_lines[0] = SHOT[i].long_ == 2 ? huge : SHOT[i].long_ ? LONG : L"A line of half an hour";
        g_lines[1] = L"and then the next one";
        g_lines[2] = NULL;
        play(SHOT[i].from, SHOT[i].to);
        picture(SHOT[i].name);
        assert(glGetError() == 0);
    }

    // Around you, 10 blocks ahead, to the side.
    look();
    S.mode = MODE_WORLD; S.worldFollow = 1; S.worldPlace = 3; S.worldFloat = 0; S.worldSize = 200; S.worldDistance = 5;
    g_lines[0] = L"Around you";
    play(0, 1000);
    picture("around_you");

#ifndef PICTURES
    assert(count(0, H, 255, 255, 255) > 100);
    // Karaoke on three rows: at one third the first row is sung and the last one is not.
    look();
    S.style = 2; S.palette = 1; S.screenSize = 300; S.outline = 0;
    g_lines[0] = L"This is a line of a song that is broken into rows";
    play(0, 1600);
    assert(g_rowN == 3);
    float high = 0.05f * H * 3 * g_rowsK, row = high / g_rowFit[1], y0 = (H - high) / 2 + row * g_rowFit[2];
    int sung[3];
    for (int k = 0; k < 3; k++) sung[k] = count(y0 + k * row, y0 + (k + 1) * row, 255, 89, 140);   // the accent colour of Sunset
    assert(sung[0] > 500 && sung[1] > 20 && sung[1] < sung[0] / 2 && sung[2] == 0);

    // Word places on rows: each inside its row, and the last word is known.
    look();
    g_lines[0] = LONG;
    play(0, 100);
    int spaces = 0;
    for (const wchar_t *c = LONG; *c; c++) spaces += *c == L' ';
    assert(g_nw == spaces + 1 && g_w[0].row == 0 && g_w[g_nw - 1].row == g_rowN - 1);
    for (int i = 0; i < g_nw; i++) assert(g_w[i].x0 >= g_org && g_w[i].x1 <= g_textW - g_org + 1);
    // No line ever loses words or leaves the texture, whatever its length and font.
    static const int FONT[] = { 0, 5, 6, 8, 9, 10, 13 };
    int bad = 0;
    for (int f = 0; f < 7; f++)
        for (int len = 90; len <= 270; len += 60) {
            wchar_t t[340];
            wcscpy(t, huge); wcscat(t, L" and more of it, on and on");
            t[len] = 0;
            for (int w = 0; w < 2; w++) {
                look();
                S.fontId = FONT[f]; S.style = w ? WORD_FIRST : 0;
                upload_text(t);
                int words = 1;
                for (int i = 0; t[i]; i++) words += t[i] == L' ' && t[i + 1] && t[i + 1] != L' ';
                if (words > MAX_WORDS) words = MAX_WORDS;
                if (g_nw != words || g_textH > TEX_H || g_textW > TEX_W)
                    fprintf(stderr, "font %d, %d letters, %s: %d of %d words, %d x %d\n", FONT[f], len, w ? "words" : "rows", g_nw, words, g_textW, g_textH);
                bad += g_nw != words || g_textH > TEX_H || g_textW > TEX_W;
            }
        }
    assert(!bad);

    // The next line is clear of the words of every word style. The background box holds every word and is all on the
    // screen, also low on it, with long words, and with a long line and the biggest letters.
    static const struct { int words, size, y; const wchar_t *line; } CASE[] = {
        { 6, 150, 42, L"when the night comes down again" },
        { 6, 150, 95, L"when the night comes down again" },
        { 4, 150, 50, L"unforgettable neighbourhoods everywhere straightforwardly" },
        { 20, 300, 95, L"when the night comes down again and all the little lamps go out we walk along the river home once more" },
    };
    g_lines[1] = L"and then the next one";
    for (int st = WORD_FIRST; st < STYLE_COUNT; st++) {
        for (int c = 0; c < 4; c++) {
            int box[4] = { W, H, 0, 0 }, words[4] = { W, H, 0, 0 };   // left, bottom, right, top
            char name[32];
            g_nWords = CASE[c].words;
            g_lines[0] = CASE[c].line;
            if (c % 2 == 0) {
                look();
                S.style = st; S.nextLine = 1; S.outline = 0; S.screenSize = CASE[c].size; S.screenY = CASE[c].y;
                play(3300, 3900);
                snprintf(name, sizeof name, "next_line_%d_%d", st, c);
                picture(name);
                int on, seen = next_line(&on);
                if (seen < 200 || on * 50 > seen) bad++, printf("style %d, case %d: next line %d pixels, %d on words\n", st, c, seen, on);
            }
            look();
            S.style = st; S.nextLine = 1; S.background = 1; S.bgOpacity = 100; S.outline = S.glow = 0;
            S.screenSize = CASE[c].size; S.screenY = CASE[c].y;
            play(2800, 3400);                 // every word has landed
            for (int f = 0; f < 5; f++) {   // they move
                for (int i = 0; i < 5; i++) step(20);
                read_px(0, 0, W, H, 0x80E1, GL_UNSIGNED_BYTE, g_px);
                for (int i = 0; i < W * H; i++) {
                    const unsigned char *p = g_px + i * 4;
                    int *r = p[1] > 170 ? words : p[1] < 24 ? box : NULL, x = i % W, y = i / W;
                    if (!r) continue;
                    r[0] = min(r[0], x); r[1] = min(r[1], y); r[2] = max(r[2], x); r[3] = max(r[3], y);
                }
            }
            snprintf(name, sizeof name, "box_%d_%d", st, c);
            picture(name);
            if (words[2] <= words[0] || words[0] < box[0] || words[1] < box[1] || words[2] > box[2] || words[3] > box[3] || box[0] < 2 || box[1] < 2 || box[2] > W - 3 || box[3] > H - 3)
                bad++, printf("style %d, case %d: words %d %d %d %d, box %d %d %d %d\n", st, c, words[0], words[1], words[2], words[3], box[0], box[1], box[2], box[3]);
        }
    }
    g_nWords = 0;
    fflush(stdout);
    assert(!bad);

    // A strong beat counts, however weak the pulse is set.
    look();
    S.pulse = 20;
    play(0, 100);
    const float hue = g_hueBeat;
    g_testBeat = 1;
    step(16);
    assert(g_hueBeat != hue && fabsf(g_pulse - 0.2f) < 0.001f);
    g_testBeat = 0;

    // The camera from the game's scene block: through the hook the game gets, only while it is needed.
    typedef void (APIENTRY *PFN_Sub)(GLenum, GLintptr, GLsizeiptr, const void *);
    PFN_Sub sub = (PFN_Sub)SDL_GL_GetProcAddress("glBufferSubData");
    typedef void (APIENTRY *PFN_Data)(GLenum, GLsizeiptr, const void *, GLenum);
    PFN_Data data = (PFN_Data)SDL_GL_GetProcAddress("glBufferData");
    typedef void *(APIENTRY *PFN_Map)(GLenum, GLintptr, GLsizeiptr, GLbitfield);
    PFN_Map map = (PFN_Map)SDL_GL_GetProcAddress("glMapBufferRange");
    typedef GLboolean (APIENTRY *PFN_Unmap)(GLenum);
    PFN_Unmap unmap = (PFN_Unmap)SDL_GL_GetProcAddress("glUnmapBuffer");
    assert((void *)sub == (void *)hk_glBufferSubData && (void *)map == (void *)hk_glMapBufferRange);
    GLuint ubo;
    glGenBuffers(1, &ubo);
    glBindBuffer(GL_UNIFORM_BUFFER, ubo);
    float scene[SCENE_BYTES / 4] = { 0 };
    data(GL_UNIFORM_BUFFER, SCENE_BYTES, NULL, 0x88E8);
    scene[132] = 1234.5f; scene[133] = 80.25f; scene[134] = -77.0f;   // CameraPosition
    scene[67] = 1;                                                     // ViewProjection's w row: looking along +x
    scene[140] = W; scene[141] = H; scene[144] = 0.1f;                 // screen size, near plane
    look();
    S.mode = MODE_WORLD; S.worldFollow = 1; S.worldFloat = 0; S.worldDistance = 5;
    sub(GL_UNIFORM_BUFFER, 0, SCENE_BYTES, scene);
    step(16);
    assert(!anchor_on());          // another follow mode: not even looked at
    S.worldFollow = FOLLOW_WORLD;
    scene[67] = -1;                // the camera of some other picture, looking the other way
    sub(GL_UNIFORM_BUFFER, 0, SCENE_BYTES, scene);
    step(16);
    assert(!anchor_on());
    scene[67] = 1;
    float *p = map(GL_UNIFORM_BUFFER, 0, SCENE_BYTES, 2);
    assert(p);
    memcpy(p, scene, sizeof scene);
    unmap(GL_UNIFORM_BUFFER);
    step(16);
    assert(anchor_on() && fabsf(g_camW[0] - 1234.5f) < 0.01f && fabsf(g_camW[1] - 80.25f) < 0.01f && fabsf(g_camW[2] + 77) < 0.01f);
    // The line stays where it appeared: walk 2 blocks past it to the left, it moves to the right.
    S.worldPlace = 0; S.worldSize = 100; S.worldDistance = 10;
    g_lines[0] = L"Here";
    g_songAt = 0; g_shownIdx = g_lineIdx = -9;
    for (int i = 0; i < 60; i++) { sub(GL_UNIFORM_BUFFER, 0, SCENE_BYTES, scene); step(16); }
    read_px(0, 0, W, H, 0x80E1, GL_UNSIGNED_BYTE, g_px);
    picture("world_before");
    int left = 0, right = 0;
    for (int i = 0; i < W * H; i++) if (g_px[i * 4] > 200 && g_px[i * 4 + 1] > 200 && g_px[i * 4 + 2] > 200) { if (i % W < W / 2) left++; else right++; }
    assert(left > 20 && right > 20 && abs(left - right) < (left + right) / 3);   // straight ahead
    scene[134] -= 2;
    for (int i = 0; i < 60; i++) { sub(GL_UNIFORM_BUFFER, 0, SCENE_BYTES, scene); step(16); }
    read_px(0, 0, W, H, 0x80E1, GL_UNSIGNED_BYTE, g_px);
    picture("world_after");
    int left2 = 0, right2 = 0;
    for (int i = 0; i < W * H; i++) if (g_px[i * 4] > 200 && g_px[i * 4 + 1] > 200 && g_px[i * 4 + 2] > 200) { if (i % W < W / 2) left2++; else right2++; }
    assert(left2 == 0 && right2 > 20);

    // The game's GL state is the same after a frame with everything on screen.
    look();
    S.widget = 1; S.particles = 8; g_menuOpen = true; g_menuDirty = true;
    g_lines[0] = LONG;
    glUseProgram_(0); glActiveTexture_(GL_TEXTURE0 + 3); glBindTexture_(GL_TEXTURE_2D, tex); glViewport(7, 8, 90, 100);
    glDisable_(GL_BLEND); glEnable_(GL_DEPTH_TEST);
    play(0, 200);
    GLint v[4], prog, unit, bound, fb;
    glGetIntegerv_(GL_VIEWPORT, v);
    glGetIntegerv_(GL_CURRENT_PROGRAM, &prog);
    glGetIntegerv_(GL_ACTIVE_TEXTURE, &unit);
    glGetIntegerv_(GL_TEXTURE_BINDING_2D, &bound);
    glGetIntegerv_(GL_DRAW_FRAMEBUFFER_BINDING, &fb);
    assert(v[0] == 7 && v[1] == 8 && v[2] == 90 && v[3] == 100 && prog == 0 && unit == GL_TEXTURE0 + 3 && bound == (GLint)tex && fb == (GLint)g_fbo);
    assert(!glIsEnabled_(GL_BLEND) && glIsEnabled_(GL_DEPTH_TEST));
    picture("menu");
    assert(glGetError() == 0);

    // The menu's stage: nine words of any word style stay between the header and the song strip, none is cut.
    look();
    g_menuOpen = g_menuDirty = true;
    S.screenY = 95; S.screenSize = 25;   // the line on the screen is behind the window
    for (int i = 0; i < 60; i++) step(100);   // no particles of the pictures before
    g_nWords = 9;
    unsigned char *empty = malloc(W * H * 4);
    int off = 0;
    assert(empty);
    for (int next = 0; next < 2; next++)
        for (S.style = WORD_FIRST; S.style < STYLE_COUNT; S.style++) {
            S.nextLine = next;
            g_lines[1] = L"and then the next one";
            g_lines[0] = L" ";
            play(3000, 3040);
            memcpy(empty, g_px, W * H * 4);
            g_lines[0] = L"when the night comes down we sing until dawn";
            float top = 1e9f, end = 0, left = 1e9f, right = 0;
            play(3000, 3040);
            for (int f = 0; f < 4; f++) {   // they move
                for (int i = 0; i < 5; i++) step(40);
                read_px(0, 0, W, H, 0x80E1, GL_UNSIGNED_BYTE, g_px);
                for (int y = 0; y < H; y++)
                    for (int x = 0; x < W; x++) {
                        const int i = ((H - 1 - y) * W + x) * 4;
                        const float my = (y - g_mY0) / g_mScale, mx = (x - g_mX0) / g_mScale;
                        if (my < 0 || my > STAGE_H - 4 || mx < 0 || mx >= MENU_W || abs(g_px[i + 1] - empty[i + 1]) < 60) continue;
                        top = fminf(top, my); end = fmaxf(end, my); left = fminf(left, mx); right = fmaxf(right, mx);
                    }
            }
            if (top < LINE_Y0 - 16 || end > LINE_Y1 + 2 || left < 28 || right > MENU_W - 28 || end - top < 20)
                printf("style %d, next line %d: %.0f to %.0f, across %.0f to %.0f\n", S.style, next, top, end, left, right), off++;
        }
    fflush(stdout);
    assert(!off);
    free(empty);
    g_nWords = 0;

    // The glass: over a pattern of single pixels it is one plain grey, nothing outside the window changes, and all
    // GL state is back, however odd. On a multisampled screen it gives up once, without a trace.
    FN(void, glGenSamplers, (GLsizei, GLuint *));
    FN(void, glGenRenderbuffers, (GLsizei, GLuint *));
    FN(void, glBindRenderbuffer, (GLenum, GLuint));
    FN(void, glRenderbufferStorageMultisample, (GLenum, GLsizei, GLenum, GLsizei, GLsizei));
    FN(void, glFramebufferRenderbuffer, (GLenum, GLenum, GLenum, GLuint));
    const float glassAt[4] = { 101, 50, 903, 300 };
    GLint before[STATE_N], after[STATE_N];
    GLuint buf, samp, rb, ms, screen = g_fbo;
    for (int i = 0; i < W * H; i++) ((unsigned *)g_px)[i] = (i % W + i / W) & 1 ? 0xFFFFFFFF : 0xFF000000;
    glBindTexture_(GL_TEXTURE_2D, tex);
    glTexSubImage2D_(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_BGRA, GL_UNSIGNED_BYTE, g_px);
    glGenBuffers(1, &buf); glGenSamplers(1, &samp); glGenRenderbuffers(1, &rb); glGenFramebuffers(1, &ms);
    glBindRenderbuffer(0x8D41, rb);
    glRenderbufferStorageMultisample(0x8D41, 4, GL_RGBA8, W, H);
    real_bind(0x8D40, ms);
    glFramebufferRenderbuffer(0x8D40, 0x8CE0, 0x8D41, rb);
    glUseProgram_(g_prog); glBindBuffer(GL_PIXEL_UNPACK_BUFFER, buf); glBindBuffer(0x88EB, buf);
    glActiveTexture_(GL_TEXTURE0 + 15); glBindTexture_(GL_TEXTURE_2D, tex); glBindSampler_(15, samp); glActiveTexture_(GL_TEXTURE0 + 5);
    glEnable_(GL_BLEND); glBlendFuncSeparatei_(0, 0x0302, 0x0305, GL_ZERO, GL_ONE); glBlendEquationSeparatei_(0, 0x800A, 0x8007);
    glEnable_(GL_SCISSOR_TEST); glScissor_(3, 4, 50, 60); glEnable_(GL_STENCIL_TEST); glEnable_(GL_CULL_FACE); glEnable_(GL_FRAMEBUFFER_SRGB);
    glColorMaski_(0, 0, 1, 0, 1); glDepthMask_(1);
    for (int i = 0; i < 2; i++) {
        g_fbo = i ? ms : screen;
        g_glassW = g_glassH = 0;
        gl_state(before);
        glass_draw(W, H, glassAt, 20, 1);
        gl_state(after);
        assert(g_glassOff == i && !memcmp(before, after, sizeof before) && glGetError() == 0);
    }
    g_fbo = screen;
    glBindBuffer(0x88EB, 0);
    real_bind(0x8D40, g_fbo);
    read_px(0, 0, W, H, GL_BGRA, GL_UNSIGNED_BYTE, g_px);
    int lo = 255, hi = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int v1 = g_px[(y * W + x) * 4 + 1], top = H - 1 - y;
            if (x < 101 || x >= 1004 || top < 50 || top >= 350) assert(v1 == ((x + y) & 1 ? 255 : 0));
            else if (x >= 121 && x < 984) { if (v1 < lo) lo = v1; if (v1 > hi) hi = v1; }
        }
    printf("glass over a checkerboard: %d to %d\n", lo, hi);
    assert(lo > 70 && hi < 110 && hi - lo <= 10);
#endif
    puts("gl: ok");
    return 0;
}
