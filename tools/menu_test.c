// Standalone input and GDI regression tests. No game, GL or player required.
#include "../src/proxy.c"
#include <assert.h>

static void render(float scale, const char *path)
{
    menu_render(scale);
    assert(U.h == (int)(MENU_H * scale + 0.5f));
    assert(U.w == (int)(MENU_W * scale + 0.5f));
    if (path) {
        FILE *f = fopen(path, "wb");
        assert(f);
        assert(fwrite(g_uiPix, 4, U.w * U.h, f) == (size_t)U.w * U.h);
        fclose(f);
    }
}

int main(int argc, char **argv)
{
    const Row *items[ROW_COUNT];
    g_ready = g_pl = true;
    S.menuKey = VK_INSERT;
    S.mode = MODE_SKY;
    S.skySize = S.screenSize = S.worldSize = S.widgetSize = 100;
    S.nextLine = S.widget = 1;
    g_menuTab = HOME;
    assert(menu_items(items) == 6 && items[2]->v == &S.skySize);
    InEvent e = {IN_DOWN, 190, 490, 1};
    menu_mouse(&e, 1);
    assert(S.preset == 2 && S.style == 7);
    render(0.9f, NULL);
    render(2, NULL);
    render(1, argc > 1 ? argv[1] : NULL);
    g_menuTab = POSITION;
    for (int i = 0; i < MODE_COUNT; ++i) {
        S.mode = i;
        int n = menu_items(items);
        assert(items[0]->v == &S.mode);
        for (int j = 1; j < n; ++j) assert(items[j]->tab == 2 + i);
        if (i == MODE_OFF) assert(n == 1);
    }
    S.mode = MODE_WORLD;
    g_menuTab = LOOK;
    g_menuSel = -1;
    assert(menu_items(items) == 7);
    S.style = 0;
    g_pick = -1;
    assert(menu_items(items) == 8);
    menu_key(81, 1, 0);
    menu_key(40, 1, 0);
    assert(g_section && menu_items(items) == 13);
    e = (InEvent){IN_MOVE, 100, LIST_Y + ROW_H + 12, 0};
    menu_mouse(&e, 0);
    assert(g_hover == 1);
    e.type = IN_WHEEL; e.key = -1;
    menu_mouse(&e, 0);
    assert(g_hover == 2);
    menu_key(81, 1, 0);
    assert(g_hover == -1);
    wcscpy(g_search, L"Rozmiar");
    assert(menu_items(items) == 4);
    g_search[0] = 0;
    S.style = 0;
    S.background = 0;
    g_section = row_for(&S.background) - 1;
    int count = menu_items(items);
    S.background = 1;
    assert(menu_items(items) == count + 1);
    g_section = row_for(&S.style) - 1;
    g_scroll = 0;
    g_menuSel = -1;
    render(1, argc > 2 ? argv[2] : NULL);
    for (int lang = 0; lang < 2; ++lang) {
        g_pl = lang;
        for (g_menuTab = 0; g_menuTab < TAB_COUNT; ++g_menuTab) {
            g_scroll = 0;
            render(1, NULL);
        }
    }
    puts("menu tests ok");
    return 0;
}
