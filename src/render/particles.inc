#define PART_MAX 128
enum { PG_NOTE, PG_NOTE2, PG_STAR, PG_STAR2, PG_HEART, PG_SPARK, PG_CONFETTI, PG_SNOW };
static Part g_parts[PART_MAX];
static int g_nparts, g_partWord = -1;
static double g_partNext;

static float rnd01(void) { g_rng = g_rng * 1664525u + 1013904223u; return (float)(g_rng >> 8) / 16777216.0f; }

static int part_glyph(void)
{
    static const int mix[6] = { PG_NOTE, PG_NOTE2, PG_STAR, PG_HEART, PG_SPARK, PG_CONFETTI };
    int pick = rnd01() < 0.5f ? 0 : 1;
    switch (S.particles) {
    case 1: return PG_NOTE + pick;
    case 2: return PG_STAR + pick;
    case 3: return (int)(rnd01() * 3.999f);
    case 4: return PG_HEART;
    case 5: return PG_SPARK;
    case 6: return PG_CONFETTI;
    case 7: return PG_SNOW;
    default: return mix[(int)(rnd01() * 5.999f)];
    }
}

static Part *part_new(int glyph, float x, float y)
{
    static const int limits[] = { 24, 64, PART_MAX };
    if (g_nparts >= limits[g_quality]) return NULL;
    Part *q = &g_parts[g_nparts++];
    memset(q, 0, sizeof *q);
    q->glyph = glyph;
    q->x = x; q->y = y;
    q->hue = rnd01();
    return q;
}

static void part_spawn(float x, float y)
{
    if (!S.particles) return;
    Part *q = part_new(part_glyph(), x, y);
    if (!q) return;
    q->vx = (rnd01() * 2 - 1) * 0.35f;
    q->vy = 0.45f + rnd01() * 0.5f;
    q->g = 0;
    q->age = 0;
    q->life = 1.6f + rnd01() * 1.0f;
    q->rot = (rnd01() * 2 - 1) * 0.4f;
    q->vr = (rnd01() * 2 - 1) * 0.8f;
    q->size = 0.32f + rnd01() * 0.22f;
    q->hue = rnd01();
    switch (q->glyph) {
    case PG_SPARK:      // twinkles in place over the text
        q->vx *= 0.15f; q->vy = 0.05f; q->vr *= 0.3f;
        q->y -= rnd01() * 2.2f * g_rowsK;
        q->life = 0.9f + rnd01() * 0.7f;
        break;
    case PG_CONFETTI:   // shot up, spins, falls back
        q->vx *= 2.4f; q->vy = 1.4f + rnd01() * 0.8f; q->g = 2.8f;
        q->vr = (rnd01() * 2 - 1) * 7.0f;
        q->size = 0.15f + rnd01() * 0.1f;
        q->life = 1.4f + rnd01() * 0.7f;
        break;
    case PG_SNOW:       // drifts down from above
        q->y += 1.2f + rnd01() * 1.2f; q->vy = -(0.25f + rnd01() * 0.25f); q->vx *= 0.5f;
        q->size = 0.2f + rnd01() * 0.15f;
        q->life = 2.6f + rnd01() * 1.2f;
        break;
    }
}

// Moment effects. A ring of n particles flying out of (x, y); hue < 0: each its own.
static void moment_burst(float x, float y, int n, int glyph, float speed, int kind, float hue)
{
    for (int k = 0; k < n; k++) {
        Part *q = part_new(glyph, x, y);
        if (!q) return;
        float an = (k + rnd01() * 0.6f) / n * 6.2832f, v = speed * (0.6f + rnd01() * 0.6f);
        q->vx = cosf(an) * v;
        q->vy = sinf(an) * v + speed * 0.3f;
        q->g = speed * 1.2f;
        q->life = 0.7f + rnd01() * 0.5f;
        q->size = 0.2f + rnd01() * 0.12f;
        q->vr = (rnd01() * 2 - 1) * 3;
        q->kind = kind;
        if (hue >= 0) q->hue = hue;
    }
}

// A new line starts: notes burst out of it, a shooting star crosses above it, a rocket goes up.
static void moment_line(float A)
{
    int m = S.moment;
    if (m == 2 || m == 5)
        for (int k = 0; k < 12; k++) {
            Part *q = part_new(rnd01() < 0.5f ? PG_NOTE : PG_NOTE2, (rnd01() * 2 - 1) * A * 0.8f, -rnd01() * 1.6f * g_rowsK);
            if (!q) break;
            q->vx = q->x / fmaxf(A, 0.5f) * 1.8f + (rnd01() * 2 - 1) * 0.5f;
            q->vy = 1.2f + rnd01() * 1.4f;
            q->g = 2.2f;
            q->life = 1.1f + rnd01() * 0.5f;
            q->size = 0.3f + rnd01() * 0.2f;
            q->vr = (rnd01() * 2 - 1) * 2.5f;
        }
    if (m == 3 || m == 5) {
        float dir = rnd01() < 0.5f ? 1.0f : -1.0f;
        Part *q = part_new(PG_STAR, -dir * (A + 1.5f), 2.2f + rnd01() * 1.2f);
        if (q) { q->kind = 2; q->vx = dir * (2 * A + 3) / 1.1f; q->vy = -0.9f; q->life = 1.1f; q->size = 0.4f; }
    }
    if (m == 4 || m == 5) {
        Part *q = part_new(PG_SPARK, (rnd01() * 2 - 1) * A * 0.6f, -0.5f);
        if (q) { q->kind = 1; q->vy = 4.5f; q->g = 3.0f; q->life = 0.75f; q->size = 0.25f; }
    }
}

// Per frame, at most PART_MAX small structs: ages and moves them, spawns a few while a line shows.
static void particles_update(float dt, double now, bool lineShown, bool newLine)
{
    for (int i = 0; i < g_nparts;) {
        Part *q = &g_parts[i];
        q->age += dt;
        q->vy -= q->g * dt;
        if (q->glyph == PG_SNOW) q->x += sinf(q->age * 2.0f + q->hue * 6.28f) * 0.15f * dt;
        q->x += q->vx * dt; q->y += q->vy * dt; q->rot += q->vr * dt;
        if (q->age < q->life) { i++; continue; }
        Part dead = *q;
        g_parts[i] = g_parts[--g_nparts];
        if (dead.kind == 1) moment_burst(dead.x, dead.y, 18, PG_SPARK, 2.4f, 3, dead.hue);   // the rocket bursts
    }
    if (!lineShown || !g_textH) return;
    float A = (float)g_textW / g_textH * g_rowsK;   // half width in row half heights
    static float lastSince;   // the menu preview loops its sample line: a new line every round
    bool loop = g_shownIdx == -3 && g_since < lastSince;
    lastSince = g_since;
    if (S.moment && (newLine || loop)) moment_line(A);
    if (newLine) g_partWord = -1;
    int cur = -1;   // a word starting to be sung sends one up from its place (one row only)
    for (int i = 0; i < g_nw; i++) if (g_since >= g_w[i].at) cur = i;
    if (cur != g_partWord && cur >= 0 && g_rowsK <= 1.01f) {
        float wx = ((g_w[cur].x0 + g_w[cur].x1) / 2 - g_textW / 2.0f) / (g_textH / 2.0f);
        part_spawn(wx, 0.0f);
        if (S.moment == 1 || S.moment == 5) moment_burst(wx, -0.4f, 7, PG_SPARK, 1.8f, 0, -1);
    }
    g_partWord = cur;
    if (!S.particles) return;
    int burst = S.particles == 6 ? 14 : S.particles == 8 ? 8 : 5;
    if (newLine) for (int k = 0; k < burst; k++) part_spawn((rnd01() * 2 - 1) * A * 0.9f, rnd01() * 0.3f);
    if (now >= g_partNext) {
        part_spawn((rnd01() * 2 - 1) * A * 0.95f, rnd01() * 0.2f);
        g_partNext = now + (S.particles == 5 ? 120 + rnd01() * 140 : S.particles == 7 ? 180 + rnd01() * 200 :
                            300 + rnd01() * 350);
    }
    static bool beatHeld;   // a strong beat sends a few up
    if (g_pulse > 0.5f && !beatHeld) {
        beatHeld = true;
        for (int k = 0; k < 3; k++) part_spawn((rnd01() * 2 - 1) * A * 0.9f, rnd01() * 0.2f);
    } else if (g_pulse < 0.25f) beatHeld = false;
}

static void particles_draw(const Basis *b)
{
    if (!g_nparts) return;
    const float *pal = pal_now();
    float H = b->hh / g_rowsK;   // particles keep the size of one row
    glUniform2f_(u_uvoff, 0.0f, (float)PART_ROW / TEX_ROWS);
    glUniform2f_(u_uvmax, (float)PART_CELLS * PART_CELL / TEX_W, (float)PART_CELL / TEX_ROWS);
    glUniform2f_(u_texel, 1.0f / (PART_CELLS * PART_CELL), 1.0f / PART_CELL);
    glUniform2f_(u_expand, 1.0f, 1.0f);
    glUniform1i_(u_style, 0);
    glUniform1i_(u_fx, 0);
    glUniform1f_(u_wave, 0.0f);
    for (int i = 0; i < g_nparts; i++) {
        const Part *q = &g_parts[i];
        float k = q->age / q->life, a = clamp01(q->age / 0.15f) * clamp01((1 - k) / 0.4f);
        float ca = cosf(q->rot), sa = sinf(q->rot), c[3], r[3], u[3];
        for (int j = 0; j < 3; j++) {
            r[j] = b->r[j] * ca + b->u[j] * sa;
            u[j] = b->u[j] * ca - b->r[j] * sa;
        }
        float sz = q->size * H;
        if (q->glyph == PG_SPARK && q->kind != 1) sz *= 0.35f + 0.65f * fabsf(sinf(q->age * 7.0f + q->hue * 6.28f));
        glUniform2f_(u_sub, q->glyph / (float)PART_CELLS, (q->glyph + 1) / (float)PART_CELLS);
        if (q->kind == 3) {   // firework spark: its rocket's colour
            float rgb[3];
            hue3(q->hue, rgb);
            glUniform3f_(u_colA, rgb[0], rgb[1], rgb[2]);
        } else switch (q->glyph) {
        case PG_NOTE: case PG_NOTE2: case PG_HEART: glUniform3f_(u_colA, pal[3], pal[4], pal[5]); break;
        case PG_CONFETTI: {   // its own rainbow colour
            float h6 = q->hue * 6, f = h6 - floorf(h6), rgb[3];
            int k = (int)h6 % 6;
            float v1 = 1, v2 = 1 - f, v3 = f;
            rgb[0] = k == 0 || k == 5 ? v1 : k == 1 ? v2 : k == 4 ? v3 : 0.15f;
            rgb[1] = k == 1 || k == 2 ? v1 : k == 0 ? v3 : k == 3 ? v2 : 0.15f;
            rgb[2] = k == 3 || k == 4 ? v1 : k == 2 ? v3 : k == 5 ? v2 : 0.15f;
            glUniform3f_(u_colA, rgb[0], rgb[1], rgb[2]);
            break; }
        case PG_SNOW: glUniform3f_(u_colA, 0.9f, 0.95f, 1.0f); break;
        default: glUniform3f_(u_colA, 0.6f + pal[0] * 0.4f, 0.6f + pal[1] * 0.4f, 0.6f + pal[2] * 0.4f);
        }
        glUniform1f_(u_glow, q->glyph == PG_STAR || q->glyph == PG_STAR2 || q->glyph == PG_SPARK ? 0.5f : 0.0f);
        int trail = q->kind == 2 ? 7 : 0;   // shooting star: fading copies behind it
        for (int t = 0; t <= trail; t++) {
            float back = t * 0.04f, f = 1 - t / (trail + 1.0f);
            for (int j = 0; j < 3; j++)
                c[j] = b->c[j] + b->r[j] * (q->x - q->vx * back) * H + b->u[j] * (b->hh + (q->y - q->vy * back) * H);
            put3(u_c, c, 1);
            put3(u_r, r, sz * f);
            put3(u_u, u, sz * f);
            glUniform1f_(u_alpha, g_alpha * a * 0.9f * f);
            quad();
        }
    }
    text_uniforms();
}

// "Stays in the world": the line before keeps its spot and fades out there.
static int g_prevW, g_prevH;
static float g_curHH, g_prevHH, g_prevAnc[3], g_anc[3];
static double g_prevStart;
#define PREV_FADE_MS 600.0   // after Old line stays (S.worldOld ms) it fades out over this

static bool prev_visible(void)
{
    return S.mode == MODE_WORLD && S.worldFollow == FOLLOW_WORLD && g_prevOk && g_prevW &&
        g_lastMs - g_prevStart < S.worldOld + PREV_FADE_MS;
}

// Exit: the old line still leaving (not in "Stays in the world", which keeps it at its spot).
static bool exit_visible(void)
{
    return g_exitKind && g_exW && g_exH && g_lastMs - g_exStart < EXIT_MS &&
        !(S.mode == MODE_WORLD && S.worldFollow == FOLLOW_WORLD);
}

// Size of what is drawn: the line, or the old line while only that one is still leaving.
