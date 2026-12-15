/* The shared parts of the menu: fonts, painter (ui_paint.c) and navigator (ui_nav.c). */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ui_font.h"
#include "ui_host.h"
#include "battery.h"
#include "mutex.h"
#include "osd.h"
#include "ui_nav.h"
#include "ui_paint.h"

static void TestFonts(void)
{
    const lv_font_t *Fonts[] = {&halcyon_ui, &halcyon_ui_bold};
    for (unsigned F = 0; F < 2; ++F) {
        assert(lv_font_get_line_height(Fonts[F]) == 9);
        for (uint32_t C = 0x20; C <= 0x80; ++C) {
            const uint32_t Letter = C == 0x7F ? 0xD7 : C == 0x80 ? 0x2026 : C;
            lv_font_glyph_dsc_t G;
            assert(Fonts[F]->get_glyph_dsc(Fonts[F], &G, Letter, 0));
            assert(G.adv_w >= 1 && G.adv_w <= 9 && G.box_w <= G.adv_w);
            assert(G.ofs_y >= -2 && G.ofs_y + G.box_h <= 7);
            if (Letter == ' ') continue;
            assert(G.ofs_x + G.box_w < G.adv_w);   /* letters never touch */
            const uint8_t *Bits = Fonts[F]->get_glyph_bitmap(Fonts[F], Letter);
            unsigned Ink = 0;
            for (unsigned B = 0; B < (G.box_w * G.box_h + 7u) / 8; ++B) Ink |= Bits[B];
            assert(Ink);
        }
        /* A letter it lacks comes from the old font instead of a box. */
        assert(Fonts[F]->fallback != NULL);
    }
    assert(lv_txt_get_width("Game Boy Color", 14, &halcyon_ui, 0, LV_TEXT_FLAG_NONE) <= 80);
}

/* ---- Painter ---- */
static void (*PaintNow)(UiPaint_t *P);
static bool GlassNow;
static uint32_t ClockNow;
static uint32_t LastHash;
static void PaintEvent(lv_event_t *Event)
{
    UiPaint_t P;
    UiPaint_Begin(&P, lv_event_get_draw_ctx(Event), kMenuAccent_Games, GlassNow, ClockNow);
    PaintNow(&P);
}
static void Paint(void (*Fn)(UiPaint_t *P), bool Glass)
{
    PaintNow = Fn; GlassNow = Glass;
    UiPaint_t P;
    UiPaint_Begin(&P, NULL, kMenuAccent_Games, Glass, ClockNow);
    Fn(&P);
    LastHash = P.Hash;
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(NULL);
}
/* Pixels of Color in a box, and the first and last column holding one. */
static unsigned Ink(int X, int Y, int W, int H, lv_color_t Color, int *First, int *Last)
{
    unsigned Count = 0;
    for (int I = X; I < X + W; ++I)
        for (int J = Y; J < Y + H; ++J)
            if (HostPixel(I, J) == Color.full) {
                if (!Count++ && First) *First = I;
                if (Last) *Last = I;
            }
    return Count;
}

#define LONG_NAME "An Extra Long Game Name That Keeps Going Well Past The Screen"
static UiRow_t Rows[12];
static unsigned RowCount, RowSelected, RowsShown = kUiRows;
static void GetRow(unsigned I, UiRow_t *Out) { assert(I < RowCount); *Out = Rows[I]; }
static void PaintRows(UiPaint_t *P) { UiPaint_List(P, kUiListY, kUiRowH, RowsShown, RowCount, RowSelected, 0, GetRow); }
static void PaintAll(UiPaint_t *P)
{
    const UiHint_t Hints[] = {{"A", "Select"}, {"B", "Back to game"}};
    UiPaint_Title(P, "Castle Quest", true);
    PaintRows(P);
    UiPaint_Hints(P, Hints, 2);
}
static void PaintLongTitle(UiPaint_t *P) { UiPaint_Title(P, LONG_NAME, true); }
static void PaintOddBytes(UiPaint_t *P) { UiPaint_Text(P, 8, 40, 60, "Pok\xC3\xA9mon \xFF\xFE Red And Some More", false, P->Text); }

static void TestRows(void)
{
    const lv_color_t Accent = MenuTheme_AccentHex(kMenuAccent_Games);
    int First, Last, NameEnd;
    RowCount = 2; RowSelected = 1;
    Rows[0] = (UiRow_t){.Name = LONG_NAME, .Value = "Stretch"};
    Rows[1] = (UiRow_t){.Name = "Short", .Value = "Off"};
    Paint(PaintRows, false);
    assert(Ink(0, 16, 160, 14, Accent, &First, &Last) && Last <= 152);
    assert(Ink(0, 16, 160, 14, MenuTheme_Text(), NULL, &NameEnd));
    assert(First - NameEnd > 4);                        /* the name never reaches its value */
    assert(Ink(0, 16, 8, 14, MenuTheme_Text(), NULL, NULL) == 0);

    /* Selected: a filled bar with clipped corners, and bold text in the panel colour. */
    assert(HostPixel(4, 30) == MenuTheme_Panel().full && HostPixel(5, 30) == MenuTheme_Selected(Accent).full);
    assert(HostPixel(155, 43) == MenuTheme_Panel().full && HostPixel(155, 42) == MenuTheme_Selected(Accent).full);
    assert(Ink(8, 31, 60, 12, MenuTheme_Panel(), &First, &Last) && Last - First + 1 == UiPaint_Width("Short", true));

    /* Too wide for bold: normal weight, both ends still on screen. */
    Rows[1] = (UiRow_t){.Name = "Lynx/SMS screen setting", .Value = "Original"};
    assert(UiPaint_Width("Lynx/SMS screen setting", true) + UiPaint_Width("Original", true) + 6 > 144);
    Paint(PaintRows, false);
    assert(Ink(8, 31, 100, 12, MenuTheme_Panel(), &First, &Last) && Last < 8 + UiPaint_Width("Lynx/SMS screen setting", false) + 2);

    /* A long selected name scrolls, inside its own space. */
    Rows[1] = (UiRow_t){.Name = LONG_NAME, .Value = "Off"};
    ClockNow = 0; Paint(PaintRows, false);
    const uint32_t Start = LastHash;
    ClockNow = 500; Paint(PaintRows, false); assert(LastHash == Start);      /* waits first */
    ClockNow = 4000; Paint(PaintRows, false); assert(LastHash != Start);
    assert(Ink(0, 31, 8, 12, MenuTheme_Selected(Accent), NULL, NULL) == 4 * 12);   /* nothing left of the text */
    const int Value = 152 - UiPaint_Width("Off", false);
    assert(Ink(Value - 5, 31, 4, 12, MenuTheme_Selected(Accent), NULL, NULL) == 4 * 12);
    ClockNow = 0;

    Rows[0] = (UiRow_t){.Name = "Load state", .Value = "Empty", .Disabled = true};
    Paint(PaintRows, false);
    assert(Ink(0, 16, 160, 14, MenuTheme_Text(), NULL, NULL) == 0 && Ink(0, 16, 160, 14, Accent, NULL, NULL) == 0);
    assert(Ink(0, 16, 160, 14, MenuTheme_Grey(0x80), NULL, NULL) > 20);
}

static void TestLongList(void)
{
    static const char *const Names[] = {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l"};
    RowCount = 12;
    for (unsigned I = 0; I < 12; ++I) Rows[I] = (UiRow_t){.Name = Names[I]};
    for (RowSelected = 0; RowSelected < 12; ++RowSelected) {
        Paint(PaintRows, false);
        unsigned Bars = 0;
        for (unsigned I = 0; I < kUiRows; ++I) Bars += HostPixel(80, 16 + I * 14 + 6) != MenuTheme_Panel().full;
        assert(Bars == 1);
        assert(Ink(0, 128, 160, 16, MenuTheme_Text(), NULL, NULL) == 0);
    }
    RowSelected = 0;
}

static void TestBarsAndGlass(void)
{
    const lv_color_t Accent = MenuTheme_AccentHex(kMenuAccent_Games);
    RowCount = 2; RowSelected = 0;
    Rows[0] = (UiRow_t){.Name = "Resume"}; Rows[1] = (UiRow_t){.Name = "Cheats", .Value = "2 on"};
    Paint(PaintAll, true);
    assert(HostPixel(159, 0) == Accent.full && HostPixel(0, 12) == Accent.full);
    assert(HostPixel(80, 14) == kSeeThrough && HostPixel(80, 100) == kSeeThrough && HostPixel(80, 131) == kSeeThrough);
    for (int X = 0; X < 160; ++X) for (int Y = 0; Y < 144; ++Y)
        if (Y < 13 || Y >= 132) assert(HostPixel(X, Y) != kSeeThrough);
    Paint(PaintAll, false);
    for (int I = 0; I < 160 * 144; ++I) assert(HostFrame[I].full != kSeeThrough);

    /* A long title stays left of the battery and Wi-Fi icons. */
    for (ClockNow = 0; ClockNow < 20000; ClockNow += 700) {
        Paint(PaintLongTitle, false);
        assert(Ink(127, 0, 33, 13, Accent, NULL, NULL) == 33 * 13);
    }
    ClockNow = 0;
    Paint(PaintOddBytes, false);
    assert(Ink(0, 30, 8, 30, MenuTheme_Text(), NULL, NULL) == 0 && Ink(68, 30, 92, 30, MenuTheme_Text(), NULL, NULL) == 0);
}

/* Text is cut at the last letter that fits; checked against trying every length. */
static const char *CutText; static int CutW; static bool CutBold;
static void PaintCut(UiPaint_t *P) { UiPaint_Text(P, 8, 40, CutW, CutText, CutBold, P->Text); }
static void PaintWhole(UiPaint_t *P) { UiPaint_Text(P, 8, 40, 150, CutText, CutBold, P->Text); }
static void TestCut(void)
{
    static const char *const Texts[] = {LONG_NAME, "Pok\xC3\xA9mon Red And Some More Letters", "Two  spaces   here   and   there"};
    static lv_color_t Want[kHostW * kHostH];
    for (unsigned T = 0; T < 3; ++T) for (unsigned B = 0; B < 2; ++B) for (CutW = 12; CutW < 120; CutW += 5) {
        char Best[96] = UI_ELLIPSIS;
        for (size_t N = 1; N <= strlen(Texts[T]); ++N) {
            char Try[96];
            if ((Texts[T][N] & 0xC0) == 0x80 || Texts[T][N - 1] == ' ') continue;
            snprintf(Try, sizeof(Try), "%.*s" UI_ELLIPSIS, (int)N, Texts[T]);
            if (UiPaint_Width(Try, B) <= CutW) strcpy(Best, Try);
        }
        CutBold = B;
        CutText = Best; Paint(PaintWhole, false); memcpy(Want, HostFrame, sizeof(Want));
        CutText = Texts[T]; Paint(PaintCut, false);
        assert(!memcmp(Want, HostFrame, sizeof(Want)));
    }
}

static void PaintProgress0(UiPaint_t *P) { UiPaint_Progress(P, 60, 0); }
static void PaintProgress50(UiPaint_t *P) { UiPaint_Progress(P, 60, 50); }
static void PaintProgress100(UiPaint_t *P) { UiPaint_Progress(P, 60, 250); }
static void TestProgress(void)
{
    const lv_color_t Accent = MenuTheme_AccentHex(kMenuAccent_Games);
    int First, Last;
    Paint(PaintProgress0, false); const unsigned None = Ink(14, 63, 132, 1, Accent, NULL, NULL);
    const uint32_t Was = LastHash;
    assert(Ink(0, 60, 160, 1, Accent, &First, &Last) >= 130 && First + Last == 159);   /* centred outline */
    Paint(PaintProgress50, false); const unsigned Half = Ink(14, 63, 132, 1, Accent, NULL, NULL); assert(LastHash != Was);
    Paint(PaintProgress100, false); assert(Ink(14, 63, 132, 1, Accent, NULL, NULL) == 132);
    assert(None == 0 && Half >= 65 && Half <= 67);
    assert(Ink(60, 72, 40, 9, MenuTheme_Text(), NULL, NULL) > 10);                        /* the percentage */
}

static void TestHash(void)
{
    Paint(PaintAll, false);
    const uint32_t Same = LastHash;
    Paint(PaintAll, false); assert(LastHash == Same);
    Rows[1].Value = "3 on"; Paint(PaintAll, false); assert(LastHash != Same); Rows[1].Value = "2 on";
    RowSelected = 1; Paint(PaintAll, false); assert(LastHash != Same); RowSelected = 0;
    Paint(PaintAll, true); assert(LastHash != Same);
    for (MenuTheme_t T = 1; T < kNumMenuThemes; ++T) { MenuTheme_Set(T); Paint(PaintAll, false); assert(LastHash != Same); }
    MenuTheme_Set(kMenuTheme_Classic);
    Paint(PaintAll, false); assert(LastHash == Same);
}

/* ---- Navigator ---- */
static bool Visible, Playing;
static unsigned Openings;
static uint16_t Held;
static unsigned MenuClosed;
bool OSD_IsVisible(void) { return Visible; }
unsigned OSD_Openings(void) { return Openings; }
uint16_t Button_GetHeldBits(void) { return Held; }
MutexResult_t Mutex_Take(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
MutexResult_t Mutex_Give(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
static bool GameRunning(void) { return Playing; }
static void CloseMenu(void) { ++MenuClosed; Visible = false; }

static OSD_Widget_t Nav;
static lv_obj_t *NavScreen;
static unsigned Opened[6], Closed[6], Painted[6];
static bool UseSides;
static UiList_t Picked;
static void *Own;
#define STUB(I) \
    static void Open##I(void) { ++Opened[I]; } \
    static void Close##I(void) { ++Closed[I]; } \
    static void Paint##I(UiPaint_t *P) { ++Painted[I]; UiPaint_Title(P, "Screen " #I, true); } \
    static const UiScreen_t Stub##I = {.StockAccent = kMenuAccent_Games, .Open = Open##I, .Paint = Paint##I, .Close = Close##I}; \
    static const UiScreen_t *Pick##I(void) { return &Stub##I; }
STUB(0) STUB(1) STUB(2) STUB(3)
static bool ListButton(Button_t B)
{
    if (UseSides && (B == kButton_Left || B == kButton_Right)) return true;
    return UiList_Move(&Picked, B, 5);
}
static void Open4(void) { ++Opened[4]; Picked = (UiList_t){0}; }
static void Close4(void) { ++Closed[4]; }
static void Paint4(UiPaint_t *P) { UiRow_t R; (void)R; RowCount = 5; UiPaint_List(P, 16, 14, 8, 5, Picked.Selected, Picked.SinceMs, GetRow); }
static const UiScreen_t ListStub = {.StockAccent = kMenuAccent_System, .Open = Open4, .Paint = Paint4, .Button = ListButton, .Close = Close4};
static void Open5(void) { Own = lv_mem_alloc(64); }
static void Close5(void) { ++Closed[5]; lv_mem_free(Own); Own = NULL; }
static const UiScreen_t OwnStub = {.StockAccent = kMenuAccent_System, .Open = Open5, .Paint = Paint0, .Close = Close5};
static const UiScreen_t *PickFirst(void) { return Playing ? &ListStub : &Stub0; }
static const UiScreen_t *Wanted;
static const UiScreen_t *TakeWanted(void) { const UiScreen_t *W = Wanted; Wanted = NULL; return W; }

static void Tick(unsigned Ms) { lv_tick_inc(Ms); assert(Nav.fnDraw(NavScreen) == kOSD_Result_Ok); }
static void Press(Button_t B) { assert(Nav.fnOnButton(B, kButtonState_Pressed, NULL) == kOSD_Result_Ok); Tick(20); }
static void Reopen(void) { Visible = false; Tick(20); Visible = true; Tick(20); }

static void TestMainMenus(void)
{
    assert(UiNav_Initialize(&Nav) == kOSD_Result_Ok);
    UiNav_SetMain(kUiMain_First, Pick0); UiNav_SetMain(kUiMain_Games, Pick1);
    UiNav_SetMain(kUiMain_Favourites, Pick2); UiNav_SetMain(kUiMain_Settings, Pick3);
    UiNav_RegisterResume(GameRunning, CloseMenu);
    Tick(20);
    assert(UiNav_Current() == NULL && Painted[0] == 0);          /* nothing while hidden */
    Press(kButton_Right); assert(UiNav_Current() == NULL);
    Visible = true; Tick(20);
    assert(UiNav_Current() == &Stub0 && UiNav_AtMain() && Painted[0]);
    Press(kButton_Right); assert(UiNav_Current() == &Stub1 && Closed[0] == 1 && Opened[1] == 1);
    Press(kButton_Right); assert(UiNav_Current() == &Stub2);
    Press(kButton_Right); assert(UiNav_Current() == &Stub3);
    Press(kButton_Right); assert(UiNav_Current() == &Stub0);
    Press(kButton_Left);  assert(UiNav_Current() == &Stub3);
    UiNav_SetMain(kUiMain_Favourites, NULL);
    Press(kButton_Left);  assert(UiNav_Current() == &Stub1);
    UiNav_GoMain(kUiMain_Settings); assert(UiNav_Current() == &Stub3);
    /* Reopened: back at the first menu, the old one closed once. */
    const unsigned Was = Closed[3], Seen = Painted[3];
    Visible = false; Tick(20); Tick(20);
    assert(Closed[3] == Was + 1 && UiNav_Current() == NULL && Painted[3] == Seen);
    Visible = true; Tick(20); assert(UiNav_Current() == &Stub0);
}

static void TestLevels(void)
{
    Reopen();
    Press(kButton_Right);
    UiNav_Push(&ListStub); Tick(20);
    assert(UiNav_Current() == &ListStub && !UiNav_AtMain());
    const unsigned Was = Closed[1], Again = Opened[1];
    Press(kButton_Right); assert(UiNav_Current() == &ListStub);   /* only main menus are side by side */
    Press(kButton_Down); assert(Picked.Selected == 1);
    Press(kButton_B); assert(UiNav_Current() == &Stub1 && Closed[1] == Was && Opened[1] == Again && Closed[4] == 1);
    Press(kButton_B); assert(UiNav_Current() == &Stub0 && MenuClosed == 0);
    Press(kButton_B); assert(UiNav_Current() == &Stub0);
    Playing = true; Reopen();
    Press(kButton_B); assert(MenuClosed == 1); Playing = false;

    /* Hidden, then shown, two levels down. */
    Visible = true; Tick(20); Press(kButton_Right);
    UiNav_Push(&ListStub); UiNav_Push(&OwnStub); Tick(20);
    assert(Own);
    const unsigned Last = Closed[5], List = Closed[4], Games = Closed[1];
    Reopen();
    assert(!Own && Closed[5] == Last + 1 && Closed[4] == List + 1 && Closed[1] == Games + 1);
    assert(UiNav_Current() == &Stub0);
    for (unsigned I = 0; I < 9; ++I) UiNav_Push(&ListStub);        /* never past its depth */
    Tick(20); Reopen();

    /* A main menu may use Left and Right itself. */
    UiNav_SetMain(kUiMain_First, PickFirst); Playing = true; Reopen();
    assert(UiNav_Current() == &ListStub && UiNav_AtMain());
    UseSides = true; Press(kButton_Right); assert(UiNav_Current() == &ListStub);
    UseSides = false; Press(kButton_Right); assert(UiNav_Current() == &Stub1);
    /* The game ends while its menu is open, also one level down. */
    Press(kButton_Left); UiNav_Push(&Stub2); Tick(20);
    Playing = false; Tick(20); assert(UiNav_Current() == &Stub0);
    /* The save state buttons open their screen over the first menu, as soon as the menu shows. */
    Visible = false; Tick(20); Wanted = &ListStub; Tick(20); Tick(20); assert(UiNav_Current() == NULL);
    Visible = true; Tick(20); assert(UiNav_Current() == &ListStub && !UiNav_AtMain());
    Press(kButton_B); assert(UiNav_Current() == &Stub0);
}

static void TestHeldButton(void)
{
    Reopen(); UiNav_Push(&ListStub); Tick(20);
    Held = kButtonBits_Down; Press(kButton_Down); assert(Picked.Selected == 1);
    Tick(300); assert(Picked.Selected == 1);
    Tick(60); assert(Picked.Selected == 2);
    Tick(80); assert(Picked.Selected == 2);
    Tick(20); assert(Picked.Selected == 3);
    for (unsigned I = 0; I < 20; ++I) Tick(100);
    assert(Picked.Selected == 4);                                  /* holding stops at the end */
    Held = 0; Tick(20); Press(kButton_Down); assert(Picked.Selected == 0);   /* a press wraps */
    Press(kButton_Up); assert(Picked.Selected == 4);
    /* Held from before the menu opened: not a repeat. */
    Held = kButtonBits_Up; Reopen(); UiNav_Push(&ListStub);
    for (unsigned I = 0; I < 20; ++I) Tick(100);
    assert(Picked.Selected == 0);
    Held = 0; Tick(20);
}

static unsigned Moves;
static bool OwnButton(Button_t B) { if (B == kButton_Down) ++Moves; return true; }
static void TestOwnRepeat(void)
{
    static const UiScreen_t Own = {.Paint = Paint1, .Button = OwnButton, .OwnRepeat = true};
    Reopen(); UiNav_Push(&Own); Tick(20);
    Held = kButtonBits_Down; Press(kButton_Down);
    for (unsigned I = 0; I < 20; ++I) Tick(100);
    assert(Moves == 1); Held = 0;
}

/* Closed and opened again before the menu was drawn hidden: still starts at the first menu. */
static void TestQuickReopen(void)
{
    Reopen(); Press(kButton_Right); assert(UiNav_Current() == &Stub1);
    const unsigned Was = Closed[1];
    ++Openings; Tick(20);
    assert(UiNav_Current() == &Stub0 && Closed[1] == Was + 1);
}

/* A title starts at its beginning whenever its screen opens. */
static void PaintLong(UiPaint_t *P) { UiPaint_Title(P, LONG_NAME, false); }
static void TestTitleStart(void)
{
    static const UiScreen_t Long = {.StockAccent = kMenuAccent_Games, .Paint = PaintLong};
    static lv_color_t Start[kHostW * kHostH];
    Reopen(); UiNav_Push(&Long); Tick(0); lv_refr_now(NULL); memcpy(Start, HostFrame, sizeof(Start));
    Tick(3333); lv_refr_now(NULL); assert(memcmp(Start, HostFrame, sizeof(Start)));
    UiNav_Back(); Tick(1234); UiNav_Push(&Long); Tick(500); lv_refr_now(NULL);
    assert(!memcmp(Start, HostFrame, sizeof(Start)));
}

/* A new frame of a picture sends only the picture. */
static lv_color_t Pixels[64 * 46];
static uint32_t Version;
static void PaintPicture(UiPaint_t *P)
{
    static const lv_img_dsc_t Image = {.header = {.cf = LV_IMG_CF_TRUE_COLOR, .w = 64, .h = 46}, .data_size = sizeof(Pixels), .data = (const uint8_t *)Pixels};
    UiPaint_Title(P, "Games", false);
    UiPaint_Image(P, 6, 17, &Image, Version);
}
static void TestPicture(void)
{
    static const UiScreen_t Picture = {.StockAccent = kMenuAccent_Games, .Paint = PaintPicture};
    Reopen(); UiNav_Push(&Picture); Tick(20); lv_refr_now(NULL);
    HostFlushed = 0; Tick(20); lv_refr_now(NULL); assert(HostFlushed == 0);
    for (unsigned I = 0; I < 64 * 46; ++I) Pixels[I] = lv_color_hex(0x00FF00);
    ++Version; Tick(20); lv_refr_now(NULL);
    assert(HostFlushed >= 64 * 46 && HostFlushed <= 74 * 56 && HostPixel(6, 17) == Pixels[0].full && HostPixel(69, 62) == Pixels[0].full);
}

static void TestRedraw(void)
{
    Reopen(); lv_refr_now(NULL);
    assert(HostPixel(0, 0) == MenuTheme_AccentHex(kMenuAccent_Games).full);
    Painted[0] = 0; Tick(20); lv_refr_now(NULL); assert(Painted[0] == 1);   /* hash only */
    MenuTheme_Set(kMenuTheme_Grape); Tick(20); lv_refr_now(NULL);
    assert(HostPixel(0, 0) == MenuTheme_AccentHex(kMenuAccent_Games).full);
    MenuTheme_Set(kMenuTheme_Classic); Tick(20);
    lv_mem_monitor_t Before, After;
    const uint32_t Children = lv_obj_get_child_cnt(NavScreen);
    lv_mem_monitor(&Before);
    for (unsigned I = 0; I < 100; ++I) { Press(kButton_Right); UiNav_Push(&OwnStub); Tick(20); Press(kButton_B); lv_refr_now(NULL); }
    Reopen(); lv_refr_now(NULL);
    lv_mem_monitor(&After);
    assert(lv_obj_get_child_cnt(NavScreen) == Children && After.free_size + 64 >= Before.free_size);
}

static void TestTitleIcons(void)
{
    static OSD_Widget_t Battery;
    assert(Battery_Init(&Battery) == kOSD_Result_Ok);
    const lv_color_t Panel = MenuTheme_Panel();
    Battery_UpdateVoltage(3.8f, kBatteryKind_AA);
    Reopen(); assert(Battery.fnDraw(NavScreen) == kOSD_Result_Ok); lv_refr_now(NULL);
    assert(HostPixel(141, 3) == Panel.full && HostPixel(149, 6) == Panel.full && HostPixel(154, 6) == Panel.full);
    assert(HostPixel(142, 4) == MenuTheme_AccentHex(kMenuAccent_Games).full);
    for (int I = 0; I < 60; ++I) Battery_UpdateVoltage(2.7f, kBatteryKind_AA);   /* settles over ~10 s of readings */
    assert(Battery.fnDraw(NavScreen) == kOSD_Result_Ok); lv_refr_now(NULL);
    assert(HostPixel(143, 6) == lv_color_hex(0xFF0000).full && HostPixel(149, 6) == Panel.full);   /* red on the dark body */
    for (int I = 0; I < 60; ++I) Battery_UpdateVoltage(3.8f, kBatteryKind_AA);
    assert(Battery.fnDraw(NavScreen) == kOSD_Result_Ok);
    assert(Ink(128, 2, 11, 9, Panel, NULL, NULL) == 0);
    UiNav_RegisterWifi(GameRunning); Playing = true; UiNav_SetMain(kUiMain_First, Pick0); Tick(20); lv_refr_now(NULL);
    assert(Ink(128, 2, 11, 9, Panel, NULL, NULL) > 10); HostPicture("nav-icons");
    Playing = false; Tick(20); lv_refr_now(NULL); assert(Ink(128, 2, 11, 9, Panel, NULL, NULL) == 0);
    /* Halcyon battery level: the pack's percentage left of the icon, none with AA cells. */
    assert(Ink(112, 2, 28, 9, Panel, NULL, NULL) == 0 && Battery_ShownPercent() == -1);
    Battery_UpdateVoltage(3.58f, kBatteryKind_LiPo);
    assert(Battery_ShownPercent() == 78);
    Tick(20); lv_refr_now(NULL);
    assert(Ink(112, 2, 28, 9, Panel, NULL, NULL) > 10); HostPicture("nav-battery-percent");
    Playing = true; Tick(20); lv_refr_now(NULL);
    assert(Ink(128, 2, 11, 9, Panel, NULL, NULL) > 10 && Ink(100, 2, 27, 9, Panel, NULL, NULL) > 10);   /* Wi-Fi, then the percentage */
    Playing = false;
    /* One reading far off only nudges the average: no restart from it. */
    BatteryReading_t R;
    Battery_UpdateVoltage(3.20f, kBatteryKind_LiPo);
    assert(Battery_GetReading(&R) && R.Smoothed_V > 3.53f && R.Smoothed_V < 3.54f && Battery_ShownPercent() < 78);
    Battery_UpdateVoltage(3.58f, kBatteryKind_LiPo);
    assert(Battery_ShownPercent() < 78);                            /* on battery it does not go back up */
    Battery_SetChargeState(kBatteryCharge_Done);
    Battery_UpdateVoltage(3.58f, kBatteryKind_LiPo);
    assert(Battery_ShownPercent() == 100);                          /* the charger says full */
    Battery_SetChargeState(kBatteryCharge_Off);
    Battery_UpdateVoltage(3.8f, kBatteryKind_AA);
    assert(Battery_ShownPercent() == -1);
    Tick(20); lv_refr_now(NULL); assert(Ink(112, 2, 28, 9, Panel, NULL, NULL) == 0);
}

int main(void)
{
    NavScreen = HostScreen();
    lv_obj_add_event_cb(NavScreen, PaintEvent, LV_EVENT_DRAW_MAIN_END, NULL);
    TestFonts();
    for (MenuTheme_t T = 0; T < kNumMenuThemes; ++T) {
        MenuTheme_Set(T);
        TestRows(); TestLongList(); TestBarsAndGlass();
        char Name[32]; snprintf(Name, sizeof(Name), "paint-%u", T);
        Paint(PaintAll, true); HostPicture(Name);
    }
    MenuTheme_Set(kMenuTheme_Classic);
    TestHash(); TestCut(); TestProgress();
    lv_obj_remove_event_cb(NavScreen, PaintEvent);
    lv_obj_set_style_bg_color(NavScreen, lv_color_hex(0xFF00FF), 0);
    UiNav_RegisterShortcut(TakeWanted);
    for (unsigned I = 0; I < 5; ++I) Rows[I] = (UiRow_t){.Name = "Row"};
    TestMainMenus(); TestLevels(); TestHeldButton(); TestOwnRepeat(); TestQuickReopen(); TestTitleStart(); TestPicture(); TestRedraw(); TestTitleIcons();
    puts("ui: ok");
    return 0;
}
