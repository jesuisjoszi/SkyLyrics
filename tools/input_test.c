// Self-check of the menu's input: a key or button held when the menu opens gets exactly one release
// through to the game (else it would go on walking), everything else stays with the menu.
// Build: tools/zig/zig.exe cc -target x86_64-windows-gnu -I src tools/input_test.c
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include "../src/input.c"

HMODULE sl_real_module(void) { return NULL; }

static bool g_down[512];
static int g_resets;
static const bool *keyboard(int *n) { (void)n; return g_down; }
static unsigned buttons(float *x, float *y) { (void)x; (void)y; return 1; }   // left is held
static void *focus(void) { return g_down; }
static bool set(void *w, bool on) { (void)w; (void)on; return true; }
static bool get(void *w) { (void)w; return false; }
static bool cursor(void) { return false; }
static void reset(void) { g_resets++; }

static int event(unsigned type, unsigned code)   // 1 = the game gets it
{
    SdlEvent e = { type };
    memcpy(e.b + 24, &code, 4);
    return filter(&e);
}

static int held(unsigned code)   // a repeat of a key held down
{
    SdlEvent e = { 0x300 };
    memcpy(e.b + 24, &code, 4);
    e.b[37] = 1;
    return filter(&e);
}

int main(void)
{
    r_SDL_GetKeyboardFocus = focus; r_SDL_GetKeyboardState = keyboard; r_SDL_GetMouseState = buttons;
    r_SDL_SetWindowRelativeMouseMode = r_SDL_SetWindowMouseGrab = set;
    r_SDL_GetWindowRelativeMouseMode = r_SDL_GetWindowMouseGrab = get;
    r_SDL_ShowCursor = r_SDL_HideCursor = r_SDL_CursorVisible = cursor;
    r_SDL_ResetKeyboard = reset;
    enum { KEY_DOWN = 0x300, KEY_UP, BUTTON_DOWN = 0x401, BUTTON_UP, A = 4, W = 26, ENTER = 40, RIGHT = 79 };

    g_down[W] = true;
    assert(event(KEY_DOWN, W) && event(KEY_UP, W));                // menu closed: all goes to the game
    in_capture(true);
    sync_capture();
    assert(in_captured() && g_resets == 1);
    assert(event(KEY_UP, W) && !event(KEY_UP, W));                 // W was held: one release
    assert(!event(KEY_UP, A) && !event(KEY_DOWN, W));
    assert(event(BUTTON_UP, 1) && !event(BUTTON_UP, 1));           // so was the left button
    assert(!event(BUTTON_DOWN, 1) && !event(BUTTON_UP, 3));
    InEvent q[16];
    assert(in_drain(q, 16) == 5 && q[0].type == IN_KEY && q[1].type == IN_UP);   // the menu saw its own part
    assert(!event(KEY_DOWN, ENTER) && !held(ENTER) && !held(ENTER) && !event(KEY_DOWN, RIGHT) && !held(RIGHT));
    assert(in_drain(q, 16) == 3 && q[0].key == ENTER && q[1].key == RIGHT && q[2].key == RIGHT);   // Enter held down is one press, arrows go on
    in_capture(false);
    sync_capture();
    assert(!in_captured() && g_resets == 2 && event(KEY_UP, W) && event(BUTTON_DOWN, 1));
    puts("input ok");
}
