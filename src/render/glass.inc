// Frosted glass behind the menu window: what is on the screen there, halved three times by blits (exact 2 x 2
// averages on whole pixels, so a fine pattern gives no moire), blurred at 1/8 size and drawn back in the window's shape.
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_FRAMEBUFFER_SRGB 0x8DB9

// Optional: without one of them the menu has no glass.
#define GLASS_FUNCS(X) \
    X(void, glGenFramebuffers, (GLsizei, GLuint *)) \
    X(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) \
    X(GLenum, glCheckFramebufferStatus, (GLenum)) \
    X(void, glBlitFramebuffer, (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)) \
    X(GLenum, glGetError, (void))
GLASS_FUNCS(X_DECL)

static const char *GLASS_VS =
    "#version 330 core\n"
    "uniform vec4 uBox;\n"
    "void main() { gl_Position = vec4(mix(uBox.xy, uBox.zw, vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1))), 0.0, 1.0); }\n";

static const char *GLASS_FS =
    "#version 330 core\n"
    "uniform sampler2D uTex; uniform vec2 uUsed; uniform vec2 uDir; uniform vec2 uOrg; uniform vec4 uWin; uniform float uRad; uniform float uAlpha;\n"
    "layout(location = 0) out vec4 oColor;\n"
    "vec3 T(vec2 p) { return texture(uTex, clamp(p, vec2(0.5), uUsed - 0.5) / vec2(textureSize(uTex, 0))).rgb; }\n"   // p in texels
    "void main() {\n"
    "  vec2 p = gl_FragCoord.xy;\n"
    "  if (uDir != vec2(0.0)) {\n"   // blur along uDir: a Gauss of 6 texels = 48 pixels, each tap between two texels
    "    vec3 c = T(p); float s = 1.0;\n"
    "    for (float o = 1.5; o < 16.0; o += 2.0) {\n"
    "      float w = 2.0 * exp(-o * o / 72.0);\n"
    "      c += (T(p + uDir * o) + T(p - uDir * o)) * w; s += 2.0 * w;\n"
    "    }\n"
    "    oColor = vec4(c / s, 1.0); return;\n"
    "  }\n"
    "  vec2 q = abs(p - uWin.xy) - uWin.zw + uRad;\n"   // uWin: middle and half size
    "  float a = clamp(0.5 + uRad - length(max(q, 0.0)) - min(max(q.x, q.y), 0.0), 0.0, 1.0) * uAlpha;\n"
    "  vec3 c = T((p - uOrg) / 8.0);\n"
    "  c = mix(vec3(dot(c, vec3(0.299, 0.587, 0.114))), c, 0.6) * 0.7;\n"
    // Grain: about one step of 8 bit once the panel covers it, so the soft gradient shows no bands.
    "  c += (fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))) - 0.5) * 0.03;\n"
    "  oColor = vec4(c * a, a);\n"
    "}\n";

static GLuint g_glassProg, g_glassTex[4], g_glassFb[4];   // 1/2, 1/4, 1/8 and 1/8 again for the blur
static GLint g_glassU[7];
static int g_glassW, g_glassH;   // room in the textures, in screen pixels
static bool g_glassOff;          // cannot be done here, never tried again

static bool glass_program(void)
{
#define X_OPT(ret, name, args) if (!(name##_ = (PFN_##name)r_GetProcAddress(#name))) return false;
    GLASS_FUNCS(X_OPT)
    GLuint vs = compile(GL_VERTEX_SHADER, GLASS_VS), fs = compile(GL_FRAGMENT_SHADER, GLASS_FS);
    if (!vs || !fs) return false;
    g_glassProg = glCreateProgram_();
    glAttachShader_(g_glassProg, vs);
    glAttachShader_(g_glassProg, fs);
    glLinkProgram_(g_glassProg);
    GLint ok = 0;
    glGetProgramiv_(g_glassProg, GL_LINK_STATUS, &ok);
    static const char *const NAME[7] = { "uBox", "uUsed", "uDir", "uOrg", "uWin", "uRad", "uAlpha" };
    for (int i = 0; i < 7; i++) g_glassU[i] = glGetUniformLocation_(g_glassProg, NAME[i]);
    glUseProgram_(g_glassProg);
    glUniform1i_(glGetUniformLocation_(g_glassProg, "uTex"), 15);
    glGenTextures_(4, g_glassTex);
    glGenFramebuffers_(4, g_glassFb);
    return ok;
}

// Unit 15 is active. Textures for w x h screen pixels, both multiples of 8.
static bool glass_room(int w, int h)
{
    GLint unpack = 0;
    bool ok = true;
    glGetIntegerv_(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack);
    glBindBuffer_(GL_PIXEL_UNPACK_BUFFER, 0);
    for (int i = 0; i < 4; i++) {
        int k = i < 3 ? 2 << i : 8;
        glBindTexture_(GL_TEXTURE_2D, g_glassTex[i]);
        glTexImage2D_(GL_TEXTURE_2D, 0, GL_RGBA8, w / k, h / k, 0, GL_BGRA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);   // clamped in the shader
        glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, g_glassFb[i]);
        glFramebufferTexture2D_(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_glassTex[i], 0);
        ok = ok && glCheckFramebufferStatus_(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    glBindBuffer_(GL_PIXEL_UNPACK_BUFFER, (GLuint)unpack);
    g_glassW = w; g_glassH = h;
    return ok;
}

// rect = x, y (from the top), w, h in screen pixels; right before the menu panel is drawn.
static void glass_draw(int sw, int sh, const float *rect, float radPx, float alpha)
{
    if (g_glassOff || alpha <= 0) return;
    // The window and some of its surroundings, on the screen's grid of 8 (the picture stays calm while the window is dragged).
    float bottom = sh - rect[1] - rect[3];
    int x0 = clampi((int)rect[0] - 64, 0, sw) & ~7, x1 = clampi((int)(rect[0] + rect[2]) + 71, 0, sw) & ~7,
        y0 = clampi((int)bottom - 64, 0, sh) & ~7, y1 = clampi((int)(bottom + rect[3]) + 71, 0, sh) & ~7, w = x1 - x0, h = y1 - y0,
        roomW = ((int)rect[2] + 151) & ~7, roomH = ((int)rect[3] + 151) & ~7;   // the most this window needs anywhere on the screen
    if (w <= 0 || h <= 0) return;

    static const GLenum OFF[5] = { GL_DEPTH_TEST, GL_STENCIL_TEST, GL_SCISSOR_TEST, GL_CULL_FACE, GL_FRAMEBUFFER_SRGB };
    GLboolean on[5];
    GLint draw = 0, read = 0, vp[4];
    GlState st;
    state_save(&st);
    glGetIntegerv_(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
    glGetIntegerv_(GL_READ_FRAMEBUFFER_BINDING, &read);
    glGetIntegerv_(GL_VIEWPORT, vp);
    for (int i = 0; i < 5; i++) if ((on[i] = glIsEnabled_(OFF[i]))) glDisable_(OFF[i]);   // sRGB too: the pixels go through as they are

    bool ok = g_glassProg || glass_program(), fresh = ok && (roomW > g_glassW || roomH > g_glassH);
    if (fresh) {
        for (int i = 0; i < 8 && glGetError_(); i++) {}   // not ours
        ok = glass_room(roomW > g_glassW ? roomW : g_glassW, roomH > g_glassH ? roomH : g_glassH);
    }
    if (ok) {
        for (int i = 0; i < 3; i++) {
            glBindFramebuffer_(GL_READ_FRAMEBUFFER, i ? g_glassFb[i - 1] : 0);
            glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, g_glassFb[i]);
            int k = 1 << i, ax = i ? 0 : x0, ay = i ? 0 : y0;
            glBlitFramebuffer_(ax, ay, ax + w / k, ay + h / k, 0, 0, w / k / 2, h / k / 2, GL_COLOR_BUFFER_BIT, GL_LINEAR);
        }
        if (fresh) ok = glGetError_() == 0;   // a multisampled screen cannot be copied this way; asked once, it stalls the driver
    }
    if (ok) {
        glUseProgram_(g_glassProg);
        glBindVertexArray_(g_vao);
        glBindSampler_(15, 0);
        glDisablei_(GL_BLEND, 0);
        glColorMaski_(0, 1, 1, 1, 1);
        glViewport_(0, 0, w / 8, h / 8);
        glUniform4f_(g_glassU[0], -1, -1, 1, 1);
        glUniform2f_(g_glassU[1], w / 8.0f, h / 8.0f);
        for (int i = 0; i < 2; i++) {
            glBindTexture_(GL_TEXTURE_2D, g_glassTex[2 + i]);
            glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, g_glassFb[3 - i]);
            glUniform2f_(g_glassU[2], i ? 0.0f : 1.0f, i ? 1.0f : 0.0f);
            quad();
        }
        glBindTexture_(GL_TEXTURE_2D, g_glassTex[2]);
        glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, 0);
        glViewport_(0, 0, sw, sh);
        glEnablei_(GL_BLEND, 0);
        glBlendFuncSeparatei_(0, GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
        glBlendEquationSeparatei_(0, GL_FUNC_ADD, GL_FUNC_ADD);
        glUniform4f_(g_glassU[0], rect[0] / sw * 2 - 1, bottom / sh * 2 - 1, (rect[0] + rect[2]) / sw * 2 - 1, (bottom + rect[3]) / sh * 2 - 1);
        glUniform2f_(g_glassU[2], 0, 0);
        glUniform2f_(g_glassU[3], (float)x0, (float)y0);
        glUniform4f_(g_glassU[4], rect[0] + rect[2] / 2, bottom + rect[3] / 2, rect[2] / 2, rect[3] / 2);
        glUniform1f_(g_glassU[5], radPx);
        glUniform1f_(g_glassU[6], alpha);
        quad();
    } else {
        g_glassOff = true;
        sl_log("menu glass: not possible here");
    }

    for (int i = 0; i < 5; i++) if (on[i]) glEnable_(OFF[i]);
    glViewport_(vp[0], vp[1], vp[2], vp[3]);
    glBindFramebuffer_(GL_READ_FRAMEBUFFER, (GLuint)read);
    glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, (GLuint)draw);
    state_restore(&st);
}
