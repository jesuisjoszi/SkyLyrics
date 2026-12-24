// Self-check of np_break (intro, blank-line break, short gap, sung line) and the paused line.
// Build: tools/zig/zig.exe cc -target x86_64-windows-gnu -I src tools/break_test.c -lole32 -luser32
#include "../src/nowplaying.c"
#include <assert.h>
#include <stdio.h>
void sl_log(const char *f, ...) { (void)f; }
void sl_path(wchar_t *o, const wchar_t *f) { (void)f; o[0] = 0; }
int main(void)
{
    static Line L[5] = { { 10000, 0 }, { 14000, 6 }, { 15000, 7 }, { 30000, 13 }, { 33000, 14 } };
    static wchar_t T[] = L"hello\0\0world\0\0end";   // 0 hello, 1 "", 2 world, 3 "", 4 end
    InitializeCriticalSection(&g_cs);
    g_started = 1; g_playing = 1; g_cur.l = L; g_cur.n = 5; g_cur.t = T;
    int intro; float since, r;
    g_posAt = now_ms(); g_pos = 2000 - 300;           // intro, 2 s in, first line at 10 s
    r = np_break(0, &intro, &since); assert(r > 0.19f && r < 0.21f && intro && since > 1999 && since < 2010);
    g_posAt = now_ms(); g_pos = 14500 - 300;          // blank line 14..15 s: only 1 s, no countdown
    r = np_break(0, &intro, &since); assert(r < 0);
    g_posAt = now_ms(); g_pos = 20000 - 300;          // "world" is sung: no countdown
    r = np_break(0, &intro, &since); assert(r < 0);
    g_posAt = now_ms(); g_pos = 31000 - 300;          // blank 30..33 s: 3 s, too short
    r = np_break(0, &intro, &since); assert(r < 0);
    L[4].ms = 40000;                                  // blank 30..40 s: 10 s break, 1 s in
    g_posAt = now_ms(); g_pos = 31000 - 300;
    r = np_break(0, &intro, &since); assert(r > 0.09f && r < 0.11f && !intro);
    g_playing = 0;
    r = np_break(0, &intro, &since); assert(r < 0);   // paused: nothing
    unsigned ser; float pr, dur;                      // paused at 31 s: blank line 3 kept only when asked
    assert(np_current(0, 0, &ser, &pr, &since, &dur) == -1);
    assert(np_current(0, 1, &ser, &pr, &since, &dur) == 3 && since > 999 && since < 1001);
    char rec[900] = "T\t";                            // a title longer than the buffer is cut, not lost
    memset(rec + 2, 'x', 600); strcpy(rec + 602, "\tArtist");
    g_cur.n = 0; handle_record(rec);
    assert(wcslen(g_title) == 255 && wcslen(g_track) == 255 && !wcscmp(g_artist, L"Artist"));
    strcpy(rec, "T\t"); memset(rec + 2, 'x', 254); strcpy(rec + 256, "\xF0\x9F\x98\x80\tA");
    handle_record(rec);
    assert(wcslen(g_title) == 254);                   // and never in the middle of an emoji
    char none[] = "T\t\t"; handle_record(none);
    assert(!g_title[0] && !g_track[0] && !g_artist[0]);
    puts("break tests ok");
    return 0;
}
