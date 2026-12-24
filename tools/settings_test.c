// Run from a fresh temporary directory. Never use the player's settings.
#include "../src/proxy.c"
#undef NDEBUG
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

    S.mode = MODE_OFF;   // a code made with lyrics off puts the look on, not the lyrics off
    preset_code_make(code);
    S.mode = MODE_WORLD;
    S.style = 2;
    assert(preset_code_read(code) == CODE_OK && S.mode == MODE_WORLD && S.style == 7);
    S.style = STYLE_COUNT;   // a style this version does not have: says so, changes nothing
    preset_code_make(code);
    S.style = 2;
    assert(preset_code_read(code) == CODE_NEWER && S.style == 2);

    // A new player has no presets folder: the first pasted code must not put everything back to default.
    S.style = 9;
    S.skySize = 175;
    preset_code_make(code);
    assert(CreateDirectoryW(L"new-player", NULL));
    wcscpy(wcsrchr(g_dir, L'\\'), L"\\new-player");
    wcscpy(g_ini, g_dir);
    wcscat(g_ini, L"\\settings.ini");
    S.style = 1;
    S.skySize = 100;
    assert(preset_code_read(code) == CODE_OK && S.style == 9 && S.skySize == 175);

    // Keys: a word, 0 and the mouse buttons are never the menu key.
    ini_put(L"Version", SETTINGS_VERSION);
    static const wchar_t *const KEY[] = { L"0", L"1", L"2", L"F6", L"45", L"117" };
    for (int i = 0; i < 6; i++) {
        WritePrivateProfileStringW(L"SkyLyrics", L"MenuKey", KEY[i], g_ini);
        WritePrivateProfileStringW(L"SkyLyrics", L"ToggleKey", KEY[i], g_ini);
        settings_read();
        assert(S.menuKey == (i < 5 ? VK_INSERT : 117) && S.toggleKey == (i < 4 ? 0 : i == 4 ? 45 : 117));
    }

    // A new start of the game: the names of the presets letter by letter, the mark on the look that is on.
    wchar_t home[MAX_PATH];
    assert(GetCurrentDirectoryW(MAX_PATH, home) < MAX_PATH - 48 && SetEnvironmentVariableW(L"LOCALAPPDATA", home));
    settings_load();
    assert(wcsstr(g_ini, home) == g_ini);
    static const wchar_t *const NAMES[] = { L"日本 \xD83C\xDFB5", L"Żółć", L"", L"a \"b\" = c;" };
    for (int i = 0; i < 4; i++) { my_preset_save(i); my_preset_name(i, NAMES[i]); }
    memset(g_presetName, 0, sizeof g_presetName);
    S.preset = 0;
    g_pick = 3;
    settings_save();
    settings_load();
    for (int i = 0; i < 4; i++) assert(!wcscmp(g_presetName[i], NAMES[i]));
    assert(g_pick == 3 && !wcscmp(g_nameBuf, NAMES[3]));
    g_pick = 4;   // never saved
    settings_save();
    settings_load();
    assert(g_pick == -1);
    S.preset = 3;
    settings_save();
    settings_load();
    assert(g_pick == MYPRESET_COUNT + 2);
    puts("settings tests ok");
    return 0;
}
