// Run from a fresh temporary directory. Never use the player's settings.
#include "../src/proxy.c"
#include <assert.h>

int main(void)
{
    assert(GetCurrentDirectoryW(MAX_PATH, g_dir) < MAX_PATH - 48);
    assert(CreateDirectoryW(L"test-profile", NULL));
    wcscat(g_dir, L"\\test-profile");
    wcscpy(g_ini, g_dir);
    wcscat(g_ini, L"\\settings.ini");
    settings_read();
    S.mode = MODE_SCREEN;
    S.style = 7;
    S.offsetMs = -250;
    g_quality = 1;
    g_zoom = 115;
    settings_save();
    assert(!g_writeFailed);
    assert(ini_int(L"MenuZoom", 0, 0, 200) == 115);
    assert(ini_int(L"EffectQuality", 0, 0, 2) == 1);
    my_preset_save(0);
    S.style = 3;
    S.offsetMs = 450;
    settings_save();
    settings_read();
    assert(S.mode == MODE_SCREEN && S.style == 3 && S.offsetMs == 450);
    assert(my_preset_load(0));
    assert(S.style == 7 && S.offsetMs == 450);
    char code[CODE_TEXT];
    preset_code_make(code);
    assert(!strncmp(code, "SL1-", 4));
    S.mode = MODE_SKY;
    S.style = 1;
    g_zoom = 95;
    assert(preset_code_read("SL1-bad") == CODE_BAD);
    assert(S.style == 1 && S.mode == MODE_SKY);
    assert(preset_code_read(code) == CODE_OK);
    assert(S.mode == MODE_SCREEN && S.style == 7 && S.offsetMs == 450 && g_zoom == 95);
    settings_read();
    assert(S.mode == MODE_SCREEN && S.style == 7 && S.offsetMs == 450);
    puts("settings tests ok");
    return 0;
}
