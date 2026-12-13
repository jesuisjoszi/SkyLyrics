// Self-check of the colour code field: parse_hex / rgb_hue / hue_rgb.
// Build: tools/zig/zig.exe cc -target x86_64-windows-gnu -I src tools/hex_test.c src/nowplaying.c src/input.c src/vershim.c -lgdi32 -luser32 -lole32
#include "../src/proxy.c"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    assert(parse_hex(L"#FF8800") == 0xFF8800);
    assert(parse_hex(L"ff8800") == 0xFF8800);
    assert(parse_hex(L"#f80") == 0xFF8800);
    assert(parse_hex(L"#FF880") == -1 && parse_hex(L"#GG0000") == -1 && parse_hex(L"") == -1 && parse_hex(L"#") == -1);
    assert(rgb_hue(0xFF0000) == 0 && rgb_hue(0x00FF00) == 120 && rgb_hue(0x0000FF) == 240 && rgb_hue(0x808080) == 0);
    assert(abs(rgb_hue(hue_rgb(200)) - 200) <= 2);
    puts("hex tests ok");
    return 0;
}
