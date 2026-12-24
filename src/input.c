// Menu input: while the SkyLyrics menu is open, mouse / keyboard / text go to the menu and
// not to the game (relative mouse off, cursor shown, game's key state zeroed).
//
// The SDL functions below are exported as "jmp [slot]" stubs whose slot lives inside this DLL.
// Aurora Shaders patches exactly these slots of the module named SDL3.dll (its own menu input
// and render scale); with plain PE forwarders it would find the slot outside our image and
// give up. With stubs it chains: game -> stub -> [Aurora hook ->] our hk_* -> SDL3_real.
#include "skylyrics.h"
#include <stdbool.h>
#include <string.h>

typedef union { unsigned type; unsigned long long align; unsigned char b[128]; } SdlEvent;

#ifdef _WIN32
#define SL_STUB(name) \
    __attribute__((used)) void *slot_##name = (void *)hk_##name; \
    __asm__(".text\n.globl " #name "\n.def " #name "; .scl 2; .type 32; .endef\n.p2align 4\n" \
            #name ":\n\tjmp *slot_" #name "(%rip)\n");
#else
// Linux: the exported name is our hook itself (linux/exports.map lists it).
#define SL_STUB(name) extern __typeof__(hk_##name) name __attribute__((alias("hk_" #name), visibility("default")));
#endif

#define REAL(ret, name, args) \
    typedef ret (*PFN_##name) args; static PFN_##name r_##name; \
    static PFN_##name real_##name(void) { \
        if (!r_##name) { HMODULE m = sl_real_module(); if (m) r_##name = (PFN_##name)GetProcAddress(m, #name); } \
        return r_##name; }

REAL(bool, SDL_PollEvent, (SdlEvent *))
REAL(int, SDL_PeepEvents, (SdlEvent *, int, int, unsigned, unsigned))
REAL(const bool *, SDL_GetKeyboardState, (int *))
REAL(unsigned, SDL_GetMouseState, (float *, float *))
REAL(unsigned, SDL_GetGlobalMouseState, (float *, float *))
REAL(unsigned, SDL_GetRelativeMouseState, (float *, float *))
REAL(bool, SDL_SetWindowRelativeMouseMode, (void *, bool))
REAL(bool, SDL_SetWindowMouseGrab, (void *, bool))
REAL(bool, SDL_GetWindowSizeInPixels, (void *, int *, int *))
REAL(void *, SDL_GetKeyboardFocus, (void))
REAL(bool, SDL_GetWindowRelativeMouseMode, (void *))
REAL(bool, SDL_GetWindowMouseGrab, (void *))
REAL(bool, SDL_CursorVisible, (void))
REAL(bool, SDL_ShowCursor, (void))
REAL(bool, SDL_HideCursor, (void))
REAL(void, SDL_ResetKeyboard, (void))
REAL(bool, SDL_StartTextInput, (void *))
REAL(bool, SDL_StopTextInput, (void *))
REAL(bool, SDL_TextInputActive, (void *))
REAL(bool, SDL_GetWindowSize, (void *, int *, int *))

// ---- state shared with the render thread
static volatile LONG g_want;          // render thread: 1 = menu open
static int g_captured;                // event thread only
static void *g_win;
static bool g_wasRelative, g_wasGrab, g_wasCursor, g_wasText;
static float g_scaleX = 1, g_scaleY = 1;   // window points -> pixels
static SRWLOCK g_lock = SRWLOCK_INIT;
#define QCAP 256
static InEvent g_q[QCAP];
static int g_qHead, g_qLen;
static bool g_zeroKeys[512];
static bool g_owedKeys[512];     // held when the menu opened: the game still gets these releases,
static unsigned g_owedButtons;   // or it would go on walking / mining (one release each)

void in_capture(bool on) { InterlockedExchange(&g_want, on ? 1 : 0); }
bool in_captured(void) { return g_captured != 0; }

static void push(int type, float x, float y, int key, wchar_t ch)
{
    AcquireSRWLockExclusive(&g_lock);
    if (g_qLen < QCAP) {
        InEvent *e = &g_q[(g_qHead + g_qLen++) % QCAP];
        e->type = type; e->x = x * g_scaleX; e->y = y * g_scaleY; e->key = key; e->ch = ch;
    }
    ReleaseSRWLockExclusive(&g_lock);
}

int in_drain(InEvent *out, int max)
{
    AcquireSRWLockExclusive(&g_lock);
    int n = g_qLen < max ? g_qLen : max;
    for (int i = 0; i < n; i++) out[i] = g_q[(g_qHead + i) % QCAP];
    g_qHead = (g_qHead + n) % QCAP;
    g_qLen -= n;
    ReleaseSRWLockExclusive(&g_lock);
    return n;
}

// Applies the render thread's wish on the event thread (SDL window calls belong there).
static void sync_capture(void)
{
    int want = g_want;
    if (want == g_captured) return;
    if (!real_SDL_GetKeyboardFocus() || !real_SDL_SetWindowRelativeMouseMode() || !real_SDL_SetWindowMouseGrab() ||
        !real_SDL_ShowCursor() || !real_SDL_HideCursor() || !real_SDL_CursorVisible() || !real_SDL_ResetKeyboard() ||
        !real_SDL_GetWindowRelativeMouseMode() || !real_SDL_GetWindowMouseGrab()) return;
    if (want) {
        void *w = r_SDL_GetKeyboardFocus();
        if (!w) return;   // game not focused: try again on the next poll
        g_win = w;
        g_wasRelative = r_SDL_GetWindowRelativeMouseMode(w);
        g_wasGrab = r_SDL_GetWindowMouseGrab(w);
        g_wasCursor = r_SDL_CursorVisible();
        g_wasText = real_SDL_TextInputActive() ? r_SDL_TextInputActive(w) : false;
        int lw = 0, lh = 0, pw = 0, ph = 0;
        if (real_SDL_GetWindowSize() && real_SDL_GetWindowSizeInPixels() && r_SDL_GetWindowSize(w, &lw, &lh) &&
            r_SDL_GetWindowSizeInPixels(w, &pw, &ph) && lw > 0 && lh > 0) {
            g_scaleX = (float)pw / lw;
            g_scaleY = (float)ph / lh;
        }
        if (real_SDL_GetKeyboardState()) memcpy(g_owedKeys, r_SDL_GetKeyboardState(NULL), sizeof g_owedKeys);
        g_owedButtons = real_SDL_GetMouseState() ? r_SDL_GetMouseState(NULL, NULL) : 0;
        g_captured = 1;
        r_SDL_ResetKeyboard();   // queues a release for every held key
        r_SDL_SetWindowRelativeMouseMode(w, false);
        r_SDL_SetWindowMouseGrab(w, false);
        r_SDL_ShowCursor();
        if (real_SDL_StartTextInput()) r_SDL_StartTextInput(w);
    } else {
        g_captured = 0;
        r_SDL_ResetKeyboard();
        if (!g_wasText && real_SDL_StopTextInput()) r_SDL_StopTextInput(g_win);
        r_SDL_SetWindowRelativeMouseMode(g_win, g_wasRelative);
        r_SDL_SetWindowMouseGrab(g_win, g_wasGrab);
        if (!g_wasCursor) r_SDL_HideCursor();
        g_win = NULL;
    }
}

static unsigned u32(const SdlEvent *e, int o) { unsigned v; memcpy(&v, e->b + o, 4); return v; }
static float f32(const SdlEvent *e, int o) { float v; memcpy(&v, e->b + o, 4); return v; }

// SDL3 event layouts: key: scancode @24, mod @32, repeat @37; text: char * @24; motion: x @28 y @32;
// button: button @24, x @28 y @32; wheel: y @28, direction @32, mouse x @36 y @40. Returns 1 = pass to the game.
static int filter(SdlEvent *e)
{
    if (!g_captured) return 1;
    switch (e->type) {
    case 0x300: {                                                     // key down (repeats too), ch = SDL_Keymod
        unsigned k = u32(e, 24);
        if (!e->b[37] || (k != 40 && k != 88)) push(IN_KEY, 0, 0, (int)k, (wchar_t)(u32(e, 32) & 0xFFFF));   // Enter held down is one press
        return 0;
    }
    case 0x301: {                                                     // key up
        unsigned k = u32(e, 24);
        if (k >= 512 || !g_owedKeys[k]) return 0;
        g_owedKeys[k] = false;
        return 1;
    }
    case 0x302: return 0;                                             // text editing
    case 0x303: {                                                     // text input (UTF-8)
        const char *s;
        memcpy(&s, e->b + 24, sizeof s);
        wchar_t w[32];
        int n = s ? MultiByteToWideChar(CP_UTF8, 0, s, -1, w, 32) : 0;
        for (int i = 0; i + 1 < n; i++) if (w[i] >= 32) push(IN_CHAR, 0, 0, 0, w[i]);
        return 0;
    }
    case 0x400: push(IN_MOVE, f32(e, 28), f32(e, 32), 0, 0); return 0;
    case 0x401: case 0x402: {
        unsigned bit = 1u << ((e->b[24] - 1) & 31);
        push(e->type == 0x401 ? IN_DOWN : IN_UP, f32(e, 28), f32(e, 32), e->b[24], 0);
        if (e->type == 0x401 || !(g_owedButtons & bit)) return 0;
        g_owedButtons &= ~bit;
        return 1;
    }
    case 0x403: {
        float y = f32(e, 28);
        if (u32(e, 32) == 1) y = -y;   // flipped wheel
        push(IN_WHEEL, f32(e, 36), f32(e, 40), y > 0 ? 1 : y < 0 ? -1 : 0, 0);
        return 0;
    }
    }
    return 1;
}

static bool hk_SDL_PollEvent(SdlEvent *e)
{
    if (!real_SDL_PollEvent()) return false;
    sync_capture();
    if (!e) return r_SDL_PollEvent(e);
    for (;;) {
        if (!r_SDL_PollEvent(e)) return false;
        if (filter(e)) return true;
    }
}

static int hk_SDL_PeepEvents(SdlEvent *ev, int n, int action, unsigned lo, unsigned hi)
{
    if (!real_SDL_PeepEvents()) return -1;
    sync_capture();
    int got = r_SDL_PeepEvents(ev, n, action, lo, hi);
    if (got <= 0 || action != 2 || !ev || !g_captured) return got;   // 2 = SDL_GETEVENT
    int kept = 0;
    for (int i = 0; i < got; i++) if (filter(&ev[i])) ev[kept++] = ev[i];
    return kept;
}

static const bool *hk_SDL_GetKeyboardState(int *count)
{
    if (!real_SDL_GetKeyboardState()) return NULL;
    const bool *s = r_SDL_GetKeyboardState(count);
    return g_captured ? g_zeroKeys : s;   // SDL has 512 scancodes
}

static unsigned hk_SDL_GetMouseState(float *x, float *y)
{
    if (!real_SDL_GetMouseState()) return 0;
    unsigned b = r_SDL_GetMouseState(x, y);
    return g_captured ? 0 : b;
}

static unsigned hk_SDL_GetGlobalMouseState(float *x, float *y)
{
    if (!real_SDL_GetGlobalMouseState()) return 0;
    unsigned b = r_SDL_GetGlobalMouseState(x, y);
    return g_captured ? 0 : b;
}

static unsigned hk_SDL_GetRelativeMouseState(float *x, float *y)
{
    if (!real_SDL_GetRelativeMouseState()) return 0;
    unsigned b = r_SDL_GetRelativeMouseState(x, y);
    if (!g_captured) return b;
    if (x) *x = 0;
    if (y) *y = 0;
    return 0;
}

static bool hk_SDL_SetWindowRelativeMouseMode(void *w, bool on)
{
    if (!real_SDL_SetWindowRelativeMouseMode()) return false;
    if (g_captured && w == g_win) { g_wasRelative = on; return true; }   // applied when the menu closes
    return r_SDL_SetWindowRelativeMouseMode(w, on);
}

static bool hk_SDL_SetWindowMouseGrab(void *w, bool on)
{
    if (!real_SDL_SetWindowMouseGrab()) return false;
    if (g_captured && w == g_win) { g_wasGrab = on; return true; }
    return r_SDL_SetWindowMouseGrab(w, on);
}

static bool hk_SDL_GetWindowSizeInPixels(void *w, int *pw, int *ph)
{
    return real_SDL_GetWindowSizeInPixels() ? r_SDL_GetWindowSizeInPixels(w, pw, ph) : false;
}

#ifndef _WIN32
// Linux stand-ins for GetAsyncKeyState / the foreground window: SDL's own keyboard state
// (keys stay Windows virtual-key codes in settings.ini, mapped to SDL scancodes here).
static int vk_scancode(int vk)
{
    if (vk >= 'A' && vk <= 'Z') return 4 + vk - 'A';
    if (vk >= '1' && vk <= '9') return 30 + vk - '1';
    if (vk >= 0x70 && vk <= 0x7B) return 58 + vk - 0x70;   // F1..F12
    if (vk >= 0x61 && vk <= 0x69) return 89 + vk - 0x61;   // numpad 1..9
    switch (vk) {
    case '0': return 39;
    case 0x08: return 42; case 0x09: return 43; case 0x0D: return 40; case 0x13: return 72;
    case 0x1B: return 41; case 0x20: return 44; case 0x21: return 75; case 0x22: return 78;
    case 0x23: return 77; case 0x24: return 74; case 0x25: return 80; case 0x26: return 82;
    case 0x27: return 79; case 0x28: return 81; case 0x2D: return 73; case 0x2E: return 76;
    case 0x60: return 98;
    }
    return 0;
}

bool in_vk_down(int vk)
{
    int sc = vk_scancode(vk);
    const bool *s = sc && real_SDL_GetKeyboardState() ? r_SDL_GetKeyboardState(NULL) : NULL;
    return s && s[sc];
}

bool in_focused(void) { return real_SDL_GetKeyboardFocus() && r_SDL_GetKeyboardFocus() != NULL; }
#endif

SL_STUB(SDL_PollEvent)
SL_STUB(SDL_PeepEvents)
SL_STUB(SDL_GetKeyboardState)
SL_STUB(SDL_GetMouseState)
SL_STUB(SDL_GetGlobalMouseState)
SL_STUB(SDL_GetRelativeMouseState)
SL_STUB(SDL_SetWindowRelativeMouseMode)
SL_STUB(SDL_SetWindowMouseGrab)
SL_STUB(SDL_GetWindowSizeInPixels)
