// ---------------------------------------------------------------- live samples on the menu's tiles
// Style tiles and ready-made looks show a short line drawn by the lyric shader, moving. The lines are baked
// once, smaller than lyrics, into rows of an own texture: row 0 = the player's font, row n = PRESETS[n].
#define SMP_W 512
#define SMP_ROW 112
#define SMP_H (SMP_ROW * PRESET_COUNT)
#define SMP_PX 40          // letters while baking
#define SMP_WORDS 4
#define SMP_SUNG 3000.0f   // ms: the line is sung, stays to be read, starts again
#define SMP_LOOP 4200.0f
#define SMP_SERIAL 3074578u   // "Assemble" takes its random places from the line's serial: these fit a tile

typedef struct { int look, v; float x0, y0, x1, y1; } Sample;   // look 0: S.style = v; look 1: ready-made look PRESETS[v]; box in screen pixels, y from the TOP
typedef struct { int w, h, nw, baked; Word word[SMP_WORDS]; } SampleRow;   // baked: the sample_key it was made for, 0 = none
static SampleRow g_smp[PRESET_COUNT];
static GLuint g_smpTex;

// Everything of the player's line that the shared drawing code reads: lent to the samples, then put back.
#define SMP_KEEP(X) X(S) X(g_textW) X(g_textH) X(g_rowsK) X(g_rowFit) X(g_rowN) X(g_rowS) X(g_rowE) X(g_pixK) X(g_org) \
    X(g_w) X(g_nw) X(g_alpha) X(g_progress) X(g_since) X(g_lastMs) X(g_glowBase) X(g_shownIdx) X(g_shownSerial) \
    X(g_fKey) X(g_fx) X(g_fy) X(g_fa) X(g_kKey) X(g_kx) X(g_ky) X(g_ks)
#define X_KEEP(v) __typeof__(v) k_##v;
typedef struct { SMP_KEEP(X_KEEP) } SampleKeep;

static int sample_key(void)   // everything in S that changes the pixels of a row; never 0
{
    return 1 + g_pl + 2 * (S.caps + 2 * (S.italic + 2 * (S.fontWeight + WEIGHT_COUNT * (S.fontId + FONT_COUNT * (S.spacing + 10)))));
}

static void sample_look(const Sample *s)   // S as this tile wants it; S is the player's own before
{
    S.motion = 0;
    if (!s->look) { S.style = s->v; return; }
    const int *p = PRESETS[s->v];
    S.style = p[0]; S.palette = p[1]; S.skyBrightness = p[5]; S.fontId = p[6]; S.fontWeight = p[7]; S.caps = p[8];
    S.italic = S.spacing = S.glow = S.glowCol = S.outlineCol = S.fill = 0;
    S.outline = 2;
}

static void sample_bake(int row)
{
    SampleRow *r = &g_smp[row];
    wchar_t t[32];
    wcscpy(t, TR(L"sing along now", L"śpiewaj ze mną"));
    if (S.caps) CharUpperBuffW(t, (DWORD)wcslen(t));
    HFONT lyric = g_lyricFont;
    g_lyricFont = NULL;
    g_linePx = SMP_PX;
    g_lineW = SMP_W;
    r->w = 0;
    memset(g_nmask, 0, SMP_W * SMP_ROW * 2);   // nothing of an earlier, longer line stays around the new one
    upload_at(g_smpTex, row * SMP_ROW, SMP_W, SMP_ROW, GL_RG, g_nmask);
    if (text_mask(t, false, g_nmask)) {
        r->w = g_textW;
        r->h = g_textH < SMP_ROW ? g_textH : SMP_ROW;
        r->nw = g_nw < SMP_WORDS ? g_nw : SMP_WORDS;
        memcpy(r->word, g_w, sizeof r->word);
        upload_at(g_smpTex, row * SMP_ROW, r->w, r->h, GL_RG, g_nmask);
    }
    r->baked = sample_key();
    g_linePx = 78;
    g_lineW = TEX_W;
    HFONT mine = g_lyricFont;
    g_lyricFont = lyric;
    if (lyric) SelectObject(g_textCanvas.dc, lyric);
    if (mine) DeleteObject(mine);
}

static void sample_draw(const Sample *s, int row, int sw, int sh, double now)
{
    const SampleRow *r = &g_smp[row];
    float loop = S.style == 4 || S.style == 11 ? 2600 : SMP_LOOP;   // Typewriter and Rise are over in a second
    float since = (float)fmod(now + (s->look * STYLE_COUNT + s->v) * 1370.0, loop);   // every tile at its own moment
    bool sung = S.style == 2 || S.style == 4 || S.style == 11 || S.style >= WORD_FIRST;
    g_since = since;
    g_progress = clamp01(since / SMP_SUNG);
    g_alpha = sung ? clamp01((loop - since) / 250) : 1;
    g_textW = r->w; g_textH = r->h; g_nw = r->nw;
    g_rowsK = g_rowFit[0] = g_rowFit[1] = 1; g_rowFit[2] = 0;
    memcpy(g_w, r->word, sizeof r->word);
    float total = 0, acc = 0;
    for (int i = 0; i < g_nw; i++) total += g_w[i].len + 2;
    for (int i = 0; i < g_nw; i++) { g_w[i].at = 150 + (SMP_SUNG - 500) * acc / total; acc += g_w[i].len + 2; }

    // The styles need different room: size of the letters, how far words stray, lift (in H, half a line's height).
    float size = 1, lift = 0.14f;
    g_spiral = g_spreadY = 1;
    switch (S.style) {
    case 14: size = 0.9f; break;                                                          // floating
    case 17: g_spreadY = 0.25f; break;                                                    // assemble
    case 18: lift = 0; break;                                                             // bouncing
    case 19: size = 0.76f; g_spreadY = 0.42f;                                             // spiral, turning faster
             g_lastMs = g_startMs + (now - g_startMs) * 6; break;
    case 20: g_spreadY = 0.42f; break;                                                    // stairs
    case 21: size = 0.68f; lift = 0.26f; break;                                           // one word, twice as big
    case 23: size = 0.95f; break;                                                         // shaking
    }
    float bw = s->x1 - s->x0, bh = s->y1 - s->y0, ink = g_nw ? g_w[g_nw - 1].x1 - g_w[0].x0 : (float)g_textW;
    float k = size * fminf(bw * 0.93f / ink, bh / (g_textH - 2 * PAD)), H = g_textH * k / 2, u = 2.0f / g_textH;
    g_spreadY *= fminf(1, bh / 2 / H);   // fonts with a tall line (Gabriola)
    if (S.style == 19) g_spiral = bw * 0.055f / H;   // the outer word just inside the box
    // Floating words and Stack are laid out for a whole sky: own places here, under the key they look for.
    g_shownIdx = -3;
    g_shownSerial = SMP_SERIAL;
    g_fKey = g_kKey = SMP_SERIAL * 7919u ^ (unsigned)g_nw * 2654435761u ^ (unsigned)g_textW * 40503u;
    float under = 0, x = 0;   // Stack: the first word big, the others small under it
    for (int i = 1; i < g_nw; i++) under += (g_w[i].x1 - g_w[i].x0) * u * 0.62f + (i > 1 ? 0.3f : 0);
    for (int i = 0; i < g_nw; i++) {
        float w = (g_w[i].x1 - g_w[i].x0) * u * 0.62f;
        g_fx[i] = ((g_w[i].x0 + g_w[i].x1) / 2 - g_textW / 2.0f) * u;
        g_fy[i] = i & 1 ? -0.26f : 0.28f;
        g_fa[i] = i & 1 ? -0.11f : 0.13f;
        g_kx[i] = i ? x + w / 2 - under / 2 : 0;
        g_ky[i] = i ? -0.62f : 0.3f;
        g_ks[i] = i ? 0.62f : 1.15f;
        if (i) x += w + 0.3f;
    }
    Basis b = { { (s->x0 + s->x1) / sw - 1, 1 - (s->y0 + s->y1) / sh + lift * H * 2 / sh, 0 },
        { 2.0f / sw, 0, 0 }, { 0, 2.0f / sh, 0 }, g_textW * k / 2, H };

    // Ready-made looks: their brightness is meant for the sky; here only a hint of it, nothing burns out.
    draw_setup(2, g_smpTex, 0.85f, s->look ? 0.86f + 0.14f * clamp01((S.skyBrightness - 100) / 60.0f) : 1.0f);
    text_uniforms();
    glUniform2f_(u_uvoff, 0.0f, (float)row / PRESET_COUNT);
    glUniform2f_(u_uvmax, (float)g_textW / SMP_W, (float)g_textH / SMP_H);
    float texel = S.style == 12 ? 0.8f : SMP_PX / 78.0f;   // outline and shadow count in texels: as thick as on lyrics, a shadow more
    glUniform2f_(u_texel, texel / g_textW, texel / g_textH);
    if (S.style >= WORD_FIRST) draw_words(&b);
    else {
        put3(u_c, b.c, 1);
        put3(u_r, b.r, b.hw);
        put3(u_u, b.u, b.hh);
        quad();
    }
}

// Once per frame while a page with samples is open, after the menu panel. clip: the menu's list box in
// pixels (x, y from the bottom, w, h) or NULL.
static void samples_draw(int sw, int sh, const Sample *list, int n, const int *clip, double now)
{
    if (!g_ready || n <= 0) return;
    static SampleKeep keep;
#define X_SAVE(v) memcpy(&keep.k_##v, &v, sizeof v);
#define X_BACK(v) memcpy(&v, &keep.k_##v, sizeof v);
    SMP_KEEP(X_SAVE)
    GlState st;
    state_save(&st);
    GLint fb = 0, vp[4], box[4];
    glGetIntegerv_(GL_DRAW_FRAMEBUFFER_BINDING, &fb);
    glGetIntegerv_(GL_SCISSOR_BOX, box);
    glGetIntegerv_(GL_VIEWPORT, vp);
    GLboolean depth = glIsEnabled_(GL_DEPTH_TEST), stencil = glIsEnabled_(GL_STENCIL_TEST),
        scissor = glIsEnabled_(GL_SCISSOR_TEST);
    glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, 0);
    glViewport_(0, 0, sw, sh);
    glDisable_(GL_DEPTH_TEST);
    glDisable_(GL_STENCIL_TEST);
    glEnable_(GL_SCISSOR_TEST);
    glUseProgram_(g_prog);
    if (!g_smpTex) {
        GLint unpack = 0;
        glGetIntegerv_(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack);
        glBindBuffer_(GL_PIXEL_UNPACK_BUFFER, 0);
        g_smpTex = make_texture(GL_RG8, SMP_W, SMP_H, GL_RG);   // unit 15: state_restore puts its texture back
        glBindBuffer_(GL_PIXEL_UNPACK_BUFFER, (GLuint)unpack);
    }
    bool baked = false;   // one row a frame at most: a few ms each
    for (int i = 0; i < n; i++) {
        const Sample *s = &list[i];
        int row = s->look ? s->v : 0, x0 = (int)s->x0, y0 = sh - (int)s->y1, x1 = (int)s->x1, y1 = sh - (int)s->y0;
        if (clip) {
            if (x0 < clip[0]) x0 = clip[0];
            if (y0 < clip[1]) y0 = clip[1];
            if (x1 > clip[0] + clip[2]) x1 = clip[0] + clip[2];
            if (y1 > clip[1] + clip[3]) y1 = clip[1] + clip[3];
        }
        if (x0 >= x1 || y0 >= y1) continue;
        S = keep.k_S;
        g_lastMs = keep.k_g_lastMs;
        sample_look(s);
        if (!baked && g_smp[row].baked != sample_key()) { sample_bake(row); baked = true; }
        if (!g_smp[row].w) continue;
        glScissor_(x0, y0, x1 - x0, y1 - y0);
        sample_draw(s, row, sw, sh, now);
    }
    glScissor_(box[0], box[1], box[2], box[3]);
    if (!scissor) glDisable_(GL_SCISSOR_TEST);
    if (stencil) glEnable_(GL_STENCIL_TEST);
    if (depth) glEnable_(GL_DEPTH_TEST);
    glViewport_(vp[0], vp[1], vp[2], vp[3]);
    glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, (GLuint)fb);
    state_restore(&st);
    SMP_KEEP(X_BACK)
    g_spiral = g_spreadY = 1;
}
