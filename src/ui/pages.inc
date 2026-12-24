// ---- What stands where. layout() makes one list of cells from the settings alone; drawing, the
// mouse, the keys and the test all go by it. Later cells lie on top of earlier ones.
enum { C_CARD, C_HEAD, C_LABEL, C_NOTE, C_VALUE, C_SONG, C_TIME, C_CHIP, C_SCREEN, C_BAR, C_HELP,   // only shown
    C_TAB, C_SUB, C_SEARCH, C_DISCORD, C_CLOSE, C_TILE, C_SEG, C_SLIDER, C_TOGGLE, C_BUTTON, C_FIELD, C_STEP, C_LINK, C_RESULT };   // clickable
typedef struct { int kind, opt; const Row *r; const wchar_t *text; float x0, y0, x1, y1; } Cell;   // opt: which choice / tab / step
#define CELL_MAX 96
static Cell g_cell[CELL_MAX];
static int g_cells;

#define PAGE_X0 36.0f
#define PAGE_X1 1144.0f
#define PAGE_Y 308.0f        // the content, 40 lower on Look (its own pages)
#define PAGE_END 716.0f
#define RESULT_H 44
#define RESULTS_SEEN 9
#define SUB_LINK(tab, sub) ((tab) * 16 + (sub))
static float g_tabW[TAB_COUNT] = { 92, 112, 124, 160, 134 }, g_subW[SUB_COUNT] = { 52, 27, 42, 34, 121, 63, 55 }, g_discordW = 176;   // measured by menu_render

static void add(int kind, const Row *r, int opt, const wchar_t *text, float x0, float y0, float x1, float y1)
{
    if (g_cells < CELL_MAX) g_cell[g_cells++] = (Cell){ kind, opt, r, text, x0, y0, x1, y1 };
}

// n choices of a setting (from the from-th on) as tiles, cols in a row; returns the y under them.
static float tiles(const int *field, int from, int n, int cols, float x0, float x1, float y, float h, float gap)
{
    const Row *r = row_for(field);
    float w = (x1 - x0 - gap * (cols - 1)) / cols;
    for (int i = 0; i < n; i++) {
        float x = x0 + (i % cols) * (w + gap), t = y + (i / cols) * (h + gap);
        add(C_TILE, r, r->lo + from + i, NULL, x, t, x + w, t + h);
    }
    return y + (n + cols - 1) / cols * (h + gap) - gap;
}

static void segments(const int *field, float x0, float x1, float y)   // 36 high
{
    const Row *r = row_for(field);
    int n = r->hi - r->lo + 1;
    for (int i = 0; i < n; i++) add(C_SEG, r, r->lo + i, NULL, x0 + (x1 - x0) * i / n, y, x0 + (x1 - x0) * (i + 1) / n, y + 36);
}

static void head(const wchar_t *text, float x, float y) { add(C_HEAD, NULL, 0, text, x, y, fminf(x + 520, PAGE_X1), y + 20); }
static void label(const int *field, float x0, float x1, float y) { add(C_LABEL, row_for(field), 0, NULL, x0, y, x1, y + 18); }
static void note(const wchar_t *text, float x0, float x1, float y, float h) { add(C_NOTE, NULL, 0, text, x0, y, x1, y + h); }
static void card(float x0, float y0, float x1, float y1) { add(C_CARD, NULL, 0, NULL, x0, y0, x1, y1); }
static void slider(const int *field, const wchar_t *text, float x0, float x1, float y) { add(C_SLIDER, row_for(field), 0, text, x0, y, x1, y + 44); }
static void toggle(const int *field, float x0, float x1, float y) { add(C_TOGGLE, row_for(field), 0, NULL, x0, y, x1, y + 36); }

static void timing(float x0, float x1, float y)   // of all songs, 64 high
{
    slider(&S.offsetMs, NULL, x0, x1, y);
    note(TR(L"later", L"później"), x0, x0 + 148, y + 46, 18);
    add(C_NOTE, NULL, 1, TR(L"earlier", L"wcześniej"), x1 - 148, y + 46, x1, y + 64);
}

static void places(float y)
{
    tiles(&S.mode, 0, MODE_COUNT, 4, PAGE_X0, PAGE_X1, y, 96, 12);
}

static const int *size_field(void) { return S.mode == MODE_SKY ? &S.skySize : S.mode == MODE_WORLD ? &S.worldSize : &S.screenSize; }

static void page_home(void)
{
    head(TR(L"Where the lyrics show", L"Gdzie pokazać tekst"), PAGE_X0, 308);
    places(334);
    head(TR(L"Pick a look", L"Wybierz wygląd"), PAGE_X0, 444);
    add(C_LINK, NULL, SUB_LINK(LOOK, STYLE_PAGE), TR(L"Make your own in Look", L"Ułóż własny w Wyglądzie"), PAGE_X1 - 220, 438, PAGE_X1, 466);
    tiles(&g_pick, 1 + MYPRESET_COUNT, PRESET_COUNT - 1, 7, PAGE_X0, PAGE_X1, 470, 60, 12);
    const Row *r = row_for(&g_pick);
    const float w = (PAGE_X1 - PAGE_X0 - 72) / 7;
    add(C_TILE, r, -1, NULL, PAGE_X1 - 2 * w - 12, 542, PAGE_X1 - w - 12, 602);
    add(C_LINK, r, SUB_LINK(LOOK, PRESETS_PAGE), TR(L"My presets", L"Moje presety"), PAGE_X1 - w, 542, PAGE_X1, 602);
    card(36, 618, 304, 716);
    slider(size_field(), TR(L"Text size", L"Wielkość tekstu"), 52, 288, 640);
    card(316, 618, 864, 716);
    timing(332, 848, 632);
    card(876, 618, 1144, 716);
    toggle(&S.nextLine, 892, 1128, 628);
    toggle(&S.widget, 892, 1128, 670);
}

static void page_presets(void)
{
    head(TR(L"Ready-made looks", L"Gotowe wyglądy"), PAGE_X0, 348);
    tiles(&g_pick, 1 + MYPRESET_COUNT, PRESET_COUNT - 1, 7, PAGE_X0, PAGE_X1, 374, 60, 12);
    const float w = (PAGE_X1 - PAGE_X0 - 72) / 7;
    add(C_TILE, row_for(&g_pick), -1, NULL, PAGE_X1 - 2 * w - 12, 446, PAGE_X1 - w - 12, 506);
    head(TR(L"My presets: the look, the place and the song panel", L"Moje presety: wygląd, położenie i panel piosenki"), PAGE_X0, 522);
    const Row *save = row_for(&g_saveTo);
    for (int i = 0; i < MYPRESET_COUNT; i++) {
        float x = PAGE_X0 + i * 224;
        if (!g_slotUsed[i]) { add(C_BUTTON, save, i, TR(L"Save here", L"Zapisz tutaj"), x, 548, x + 212, 620); continue; }
        add(C_TILE, row_for(&g_pick), i, NULL, x, 548, x + 212, 620);
        add(C_BUTTON, save, i, TR(L"Replace", L"Zastąp"), x + 120, 582, x + 206, 614);
    }
    label(&g_nameRow, 36, 372, 636);
    add(C_FIELD, row_for(&g_nameRow), 0, TR(L"Name for the preset you save", L"Nazwa dla zapisywanego presetu"), 36, 658, 372, 696);
    label(&g_actCopy, 396, 580, 636);
    add(C_BUTTON, row_for(&g_actCopy), 0, NULL, 396, 658, 580, 696);
    label(&g_codeRow, 604, 1144, 636);
    add(C_FIELD, row_for(&g_codeRow), 0, L"SL1-...", 604, 658, 1012, 696);
    add(C_BUTTON, row_for(&g_codeRow), 1, TR(L"Use code", L"Użyj kodu"), 1024, 658, 1144, 696);
}

static void page_style(void)
{
    head(TR(L"The whole line", L"Cała linijka"), PAGE_X0, 348);
    tiles(&S.style, 0, WORD_FIRST, 7, PAGE_X0, PAGE_X1, 372, 60, 8);
    head(TR(L"Every word on its own", L"Każde słowo osobno"), PAGE_X0, 512);
    tiles(&S.style, WORD_FIRST, STYLE_COUNT - WORD_FIRST, 7, PAGE_X0, PAGE_X1, 536, 60, 8);
    label(&S.wrap, 36, 146, 689);
    segments(&S.wrap, 150, 620, 680);
    toggle(&S.nextLine, 876, 1144, 680);
}

static void page_colour(void)
{
    head(TR(L"Colours of the text", L"Kolory tekstu"), PAGE_X0, 348);
    tiles(&S.palette, 0, PAL_TOTAL, 9, PAGE_X0, PAGE_X1, 372, 62, 8);
    card(36, 520, 584, 716);
    slider(&S.hue, NULL, 52, 568, 532);
    label(&g_hexRow, 52, 220, 603);
    add(C_FIELD, row_for(&g_hexRow), 0, L"#RRGGBB", 230, 592, 400, 630);
    slider(&S.skyBrightness, NULL, 52, 568, 654);
    card(596, 520, 1144, 716);
    label(&S.fill, 612, 1128, 534);
    tiles(&S.fill, 0, FILL_COUNT, 2, 612, 1128, 560, 66, 8);
}

static void page_letters(void)
{
    tiles(&S.fontId, 0, FONT_COUNT, 5, PAGE_X0, PAGE_X1, 348, 50, 8);
    card(36, 590, 584, 716);
    label(&S.fontWeight, 52, 200, 609);
    segments(&S.fontWeight, 212, 568, 600);
    slider(&S.spacing, NULL, 52, 568, 654);
    card(596, 590, 1144, 716);
    toggle(&S.italic, 612, 1128, 608);
    toggle(&S.caps, 612, 1128, 660);
}

static void page_glow(void)
{
    card(36, 348, 584, 564);
    slider(&S.glow, NULL, 52, 568, 362);
    label(&S.glowCol, 52, 568, 424);
    tiles(&S.glowCol, 0, GLOWC_COUNT, 2, 52, 568, 448, 46, 8);
    card(596, 348, 1144, 564);
    label(&S.outline, 612, 720, 371);
    segments(&S.outline, 728, 1128, 362);
    label(&S.outlineCol, 612, 1128, 424);
    tiles(&S.outlineCol, 0, OUTC_COUNT, 2, 612, 1128, 448, 46, 8);
    card(36, 576, 1144, 660);
    toggle(&S.background, 52, 568, 600);
    slider(&S.bgOpacity, NULL, 612, 1128, 594);
}

static void page_move(void)
{
    head(TR(L"How a line comes in", L"Jak linijka wchodzi"), PAGE_X0, 348);
    tiles(&S.enterFx, 0, ENTER_COUNT, 9, PAGE_X0, PAGE_X1, 372, 52, 8);
    head(TR(L"How it leaves", L"Jak znika"), PAGE_X0, 442);
    tiles(&S.exitFx, 0, EXIT_COUNT, 9, PAGE_X0, PAGE_X1, 466, 52, 8);
    head(TR(L"How it moves while it shows", L"Jak się rusza, gdy ją widać"), PAGE_X0, 536);
    tiles(&S.motion, 0, MOTION_COUNT, 7, PAGE_X0, 896, 560, 52, 8);
    slider(&S.motionAmt, NULL, 924, 1144, 562);
    note(TR(L"Point at a tile: the line at the top of this window plays it at once. A pulse in time with the music is in Extras.",
            L"Wskaż kafelek, a linijka u góry okna od razu to pokaże. Puls w rytm muzyki jest w Dodatkach."), PAGE_X0, PAGE_X1, 636, 20);
}

static void page_extras(void)
{
    head(TR(L"Particles around the text", L"Cząsteczki wokół tekstu"), PAGE_X0, 348);
    tiles(&S.particles, 0, PARTS_COUNT, 9, PAGE_X0, PAGE_X1, 372, 78, 8);
    head(TR(L"A burst at special moments", L"Wybuch w ważnych chwilach"), PAGE_X0, 468);
    tiles(&S.moment, 0, MOMENT_COUNT, 6, PAGE_X0, PAGE_X1, 492, 72, 8);
    card(36, 584, 584, 716);
    slider(&S.pulse, NULL, 52, 568, 612);
    card(596, 584, 1144, 716);
    toggle(&S.breaks, 612, 1128, 606);
    toggle(&S.titleCard, 612, 1128, 658);
}

static void screen_controls(float x0, float x1, float y)   // size and height of the text on the screen
{
    slider(&S.screenSize, NULL, x0, x1, y);
    slider(&S.screenY, NULL, x0, x1, y + 56);
}

static void page_position(void)
{
    places(308);
    switch (S.mode) {
    case MODE_SKY:
        card(36, 420, 584, 604);
        slider(&S.skySize, NULL, 52, 568, 434);
        slider(&S.skyElevation, NULL, 52, 568, 490);
        slider(&S.skyBrightness, NULL, 52, 568, 546);
        card(596, 420, 1144, 604);
        label(&S.clouds, 612, 1128, 436);
        tiles(&S.clouds, 0, CLOUDS_COUNT, 3, 612, 1128, 464, 124, 8);
        break;
    case MODE_WORLD:
        card(36, 420, 397, 716);
        head(TR(L"Where a line appears", L"Gdzie pojawia się linijka"), 52, 430);
        tiles(&S.worldPlace, 0, PLACE_COUNT, 3, 52, 381, 454, 74, 8);
        slider(&S.worldSpread, NULL, 52, 381, 618);
        slider(&S.worldRun, NULL, 52, 381, 666);
        card(409, 420, 771, 716);
        head(TR(L"How far and how big", L"Jak daleko i jak duży"), 425, 430);
        slider(&S.worldDistance, NULL, 425, 755, 458);
        slider(&S.worldHeight, NULL, 425, 755, 512);
        slider(&S.worldSize, NULL, 425, 755, 566);
        slider(&S.skyBrightness, NULL, 425, 755, 620);
        toggle(&S.worldWalls, 425, 755, 672);
        card(783, 420, 1144, 716);
        head(TR(L"When you move", L"Gdy się ruszasz"), 799, 430);
        tiles(&S.worldFollow, 0, FOLLOW_COUNT, 2, 799, 1128, 454, 60, 8);
        slider(S.worldFollow == FOLLOW_WORLD ? &S.worldOld : &S.worldFollowSpeed, NULL, 799, 1128, 588);
        toggle(&S.worldKeep, 799, 1128, 636);
        toggle(&S.worldFloat, 799, 1128, 672);
        break;
    case MODE_SCREEN:
        card(36, 420, 584, 604);
        screen_controls(52, 568, 452);
        card(596, 420, 1144, 604);
        label(&S.screenSide, 612, 1128, 436);
        tiles(&S.screenSide, 0, SIDE_COUNT, 4, 612, 1128, 464, 124, 8);
        break;
    default:
        card(36, 420, 1144, 520);
        add(C_NOTE, NULL, 2, TR(L"The lyrics are off. Pick a place above to bring them back. The song panel has a switch of its own.",
            L"Tekst jest wyłączony. Wybierz miejsce powyżej, aby wrócił. Panel piosenki ma swój własny przełącznik."), 52, 460, 1128, 480);
    }
}

static void page_player(void)
{
    card(36, 308, 397, 716);
    toggle(&S.widget, 52, 381, 318);
    add(C_SCREEN, row_for(&S.widgetCorner), 0, NULL, 52, 364, 381, 549);
    const Row *r = row_for(&S.widgetCorner);
    for (int i = 0; i < 4; i++) {
        float x = i & 1 ? 269 : 62, y = i & 2 ? 493 : 374;
        add(C_TILE, r, i, NULL, x, y, x + 102, y + 46);
    }
    if (S.widgetCorner == 4) add(C_SCREEN, r, 1, NULL, 52, 364, 381, 549);
    else if (S.widgetX || S.widgetY) add(C_TILE, r, 4, NULL, 170, 434, 263, 478);   // back to where it was dragged
    note(TR(L"Or drag the panel on the screen with the mouse.", L"Albo przeciągnij panel na ekranie myszką."), 52, 381, 560, 36);
    slider(&S.widgetSize, NULL, 52, 381, 612);
    card(409, 308, 771, 716);
    label(&S.widgetLayout, 425, 755, 320);
    tiles(&S.widgetLayout, 0, WLAY_COUNT, 3, 425, 755, 344, 74, 8);
    label(&S.widgetBg, 425, 755, 430);
    tiles(&S.widgetBg, 0, WBG_COUNT, 3, 425, 755, 454, 74, 8);
    label(&S.widgetEq, 425, 755, 540);
    tiles(&S.widgetEq, 0, WEQ_COUNT, 4, 425, 755, 564, 74, 8);
    toggle(&S.widgetProgress, 425, 755, 660);
    card(783, 308, 1144, 716);
    toggle(&S.widgetCover, 799, 1128, 318);
    label(&S.widgetShape, 799, 1128, 366);
    tiles(&S.widgetShape, 0, WSHAPE_COUNT, 3, 799, 1128, 390, 74, 8);
    label(&S.widgetAnim, 799, 1128, 476);
    tiles(&S.widgetAnim, 0, WANIM_COUNT, 2, 799, 1128, 500, 44, 8);
    label(&S.widgetShow, 799, 1128, 612);
    segments(&S.widgetShow, 799, 1128, 636);
}

static void page_options(void)
{
    card(36, 308, 584, 716);
    timing(52, 568, 317);
    label(&S.pauseShow, 52, 568, 398);
    segments(&S.pauseShow, 52, 568, 420);
    toggle(&S.lobby, 52, 568, 472);
    label(&S.lobbyLook, 52, 568, 516);
    tiles(&S.lobbyLook, 0, LOBBY_COUNT, 5, 52, 568, 540, 52, 8);
    if (menu_uses_screen() && S.mode != MODE_SCREEN) {   // else these stand in Position
        slider(&S.screenSize, NULL, 52, 302, 608);
        slider(&S.screenY, NULL, 318, 568, 608);
        label(&S.screenSide, 52, 116, 673);
        segments(&S.screenSide, 124, 568, 664);
    }
    card(596, 308, 1144, 716);
    label(&S.lang, 612, 760, 329);
    segments(&S.lang, 772, 1128, 320);
    label(&S.updates, 612, 760, 379);
    segments(&S.updates, 772, 1128, 370);
    label(&g_quality, 612, 760, 429);
    segments(&g_quality, 772, 1128, 420);
    slider(&g_zoom, NULL, 612, 1128, 476);
    label(&g_actLyrics, 612, 900, 557);
    add(C_BUTTON, row_for(&g_actLyrics), 0, NULL, 940, 548, 1128, 586);
    label(&g_actSite, 612, 900, 609);
    add(C_BUTTON, row_for(&g_actSite), 0, NULL, 940, 600, 1128, 638);
}

// ---- search
static const wchar_t *const PLACE_NAME_EN[] = { L"Sky", L"Around you", L"Screen" }, *const PLACE_NAME_PL[] = { L"Niebo", L"Przy graczu", L"Ekran" };

static const Row *row_head(const Row *r) { while (r > ROWS && r->kind != K_HEADER) r--; return r; }

static int row_sub(const Row *r)   // which page of Look
{
    int sub = -1;
    for (const Row *q = ROWS; q <= r; q++) sub += q->tab == 1 && q->kind == K_HEADER;
    return sub;
}

static int row_tab(const Row *r)
{
    if (r->tab == 1) return LOOK;
    if (r->tab == 5) return PLAYER;
    if (r->tab == 4 && menu_uses_screen() && S.mode != MODE_SCREEN) return OPTIONS;
    return r->tab ? POSITION : r->v == &S.mode ? HOME : OPTIONS;
}

static void row_path(const Row *r, wchar_t *out, int cap)   // "Look › Letters"
{
    int tab = row_tab(r);
    if (r->v == &g_songOff) { wcsncpy(out, TR(L"At the top of this window", L"U góry tego okna"), cap); return; }
    const wchar_t *sub = r->tab == 1 ? TR(row_head(r)->en, row_head(r)->pl) : r->tab >= 2 && r->tab <= 4 ? TR(PLACE_NAME_EN, PLACE_NAME_PL)[r->tab - 2] : NULL;
    _snwprintf(out, cap, sub ? L"%ls  ›  %ls" : L"%ls", TR(TAB_EN, TAB_PL)[tab], sub);
    out[cap - 1] = 0;
}

static int search_rows(const Row **out)
{
    int n = 0;
    for (int help = 0; help < 2 && !n; help++)   // no name has the word: look in the descriptions ("sound" finds Pulse with the music)
        for (const Row *r = ROWS; r < ROWS + ROW_COUNT; r++) {
            if (r->kind == K_HEADER) continue;
            const Row *h = row_head(r);
            const wchar_t *in[] = { r->pl, r->en, h->pl, h->en, TAB_PL[row_tab(r)], TAB_EN[row_tab(r)] };
            bool hit = help && (contains_ci(r->hintPl, g_search) || contains_ci(r->hintEn, g_search));
            for (int i = 0; i < 6 && !help; i++) hit |= contains_ci(in[i], g_search);
            if (hit) out[n++] = r;
        }
    return n;
}

static void page_results(void)
{
    const Row *rows[ROW_COUNT];
    int n = search_rows(rows);
    g_scroll = clampi(g_scroll, 0, n > RESULTS_SEEN ? n - RESULTS_SEEN : 0);
    for (int i = 0; i < RESULTS_SEEN && g_scroll + i < n; i++)
        add(C_RESULT, rows[g_scroll + i], g_scroll + i, NULL, PAGE_X0, PAGE_Y + i * RESULT_H, n > RESULTS_SEEN ? PAGE_X1 - 16 : PAGE_X1, PAGE_Y + i * RESULT_H + 40);
    if (n > RESULTS_SEEN) add(C_BAR, NULL, n, NULL, PAGE_X1 - 6, PAGE_Y, PAGE_X1, PAGE_Y + RESULTS_SEEN * RESULT_H - 4);   // how far it is scrolled
    if (!n) note(TR(L"Nothing found. Try another word, or fewer letters.", L"Nic nie znaleziono. Spróbuj innego słowa albo mniej liter."), PAGE_X0, PAGE_X1, PAGE_Y + 8, 20);
}

static void layout(void)
{
    static void (*const PAGES[])(void) = { page_home, NULL, page_position, page_player, page_options };
    static void (*const SUBS[])(void) = { page_presets, page_style, page_colour, page_letters, page_glow, page_move, page_extras };
    g_cells = 0;
    const Row *song = row_for(&g_songOff);
    add(C_CHIP, NULL, 0, NULL, 330, 18, 850, 50);
    add(C_DISCORD, NULL, 0, TR(L"Help on Discord", L"Pomoc na Discordzie"), 1096 - g_discordW, 16, 1096, 52);
    add(C_CLOSE, NULL, 0, NULL, 1108, 16, 1144, 52);
    add(C_SONG, NULL, 0, NULL, 36, 186, 500, 230);
    add(C_TIME, NULL, 0, NULL, 510, 198, 630, 218);
    add(C_LABEL, song, 1, NULL, 650, 199, 872, 217);
    add(C_STEP, song, -1, TR(L"Later", L"Później"), 884, 192, 964, 224);
    add(C_VALUE, song, 0, NULL, 966, 192, 1046, 224);
    add(C_STEP, song, 1, TR(L"Earlier", L"Wcześniej"), 1048, 192, 1144, 224);
    float x = PAGE_X0;
    for (int i = 0; i < TAB_COUNT; i++) { add(C_TAB, NULL, i, TR(TAB_EN, TAB_PL)[i], x, 252, x + g_tabW[i], 292); x += g_tabW[i] + 4; }
    add(C_SEARCH, NULL, 0, NULL, 872, 254, PAGE_X1, 290);
    if (g_search[0]) page_results();
    else if (g_menuTab == LOOK) {
        x = PAGE_X0 - 10;
        int sub = 0;
        for (const Row *r = ROWS; r < ROWS + ROW_COUNT; r++) if (r->tab == 1 && r->kind == K_HEADER) {
            add(C_SUB, NULL, sub, TR(r->en, r->pl), x, 302, x + g_subW[sub] + 20, 336);
            x += g_subW[sub++] + 24;
        }
        SUBS[g_lookTab]();
    } else PAGES[g_menuTab]();
    add(C_HELP, NULL, 0, NULL, PAGE_X0, 728, PAGE_X1, 772);
}
