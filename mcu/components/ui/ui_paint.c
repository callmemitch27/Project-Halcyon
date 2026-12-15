#include "ui_paint.h"

#include "menu_theme.h"
#include "ui_font.h"

#include <stdio.h>
#include <string.h>

LV_FONT_DECLARE(chromatic_banner);

enum {
    kPad = 4, kGap = 6,        /* inside a row; between a name and its value */
    kMinValueW = 60,
    kTitleRight = 126,         /* Wi-Fi and battery icons from here */
    kScrollWaitMs = 1000, kScrollMsPerPx = 42, kScrollGap = 24,
    kTextSize = 160,
};

/* ---- Hash (FNV-1a) ---- */
static void Mix(UiPaint_t *P, const void *Data, size_t Size)
{
    for (const uint8_t *B = Data; Size--; ++B) P->Hash = (P->Hash ^ *B) * 16777619u;
}
static void MixCall(UiPaint_t *P, int X, int Y, int W, int H, uint32_t What, lv_color_t Color)
{
    const int32_t All[] = {X, Y, W, H, (int32_t)What, Color.full};
    Mix(P, All, sizeof(All));
}

void UiPaint_Begin(UiPaint_t *P, lv_draw_ctx_t *Ctx, uint32_t StockAccent, bool Glass, uint32_t NowMs)
{
    const lv_color_t Accent = MenuTheme_AccentHex(StockAccent);
    *P = (UiPaint_t){
        .Ctx = Ctx, .Hash = 2166136261u, .NowMs = NowMs, .Glass = Glass, .Accent = Accent,
        .Selected = MenuTheme_Selected(Accent), .Panel = MenuTheme_Panel(), .Text = MenuTheme_Text(), .Muted = MenuTheme_Grey(0x80),
    };
    /* The FPGA shows the game where it finds this colour, at a quarter of its brightness. */
    const lv_color_t Back = Glass ? lv_color_hex(0xFF00FF) : P->Panel;
    UiPaint_Rect(P, 0, 0, kUiWidth, kUiHeight, Back);
}

void UiPaint_Rect(UiPaint_t *P, int X, int Y, int W, int H, lv_color_t Color)
{
    MixCall(P, X, Y, W, H, 1, Color);
    if (!P->Ctx || W <= 0 || H <= 0) return;
    lv_draw_rect_dsc_t Dsc;
    lv_draw_rect_dsc_init(&Dsc);
    Dsc.bg_color = Color;
    const lv_area_t Area = {X, Y, X + W - 1, Y + H - 1};
    lv_draw_rect(P->Ctx, &Dsc, &Area);
}

void UiPaint_Bar(UiPaint_t *P, int X, int Y, int W, int H, lv_color_t Color)
{
    UiPaint_Rect(P, X + 1, Y, W - 2, H, Color);
    UiPaint_Rect(P, X, Y + 1, 1, H - 2, Color);
    UiPaint_Rect(P, X + W - 1, Y + 1, 1, H - 2, Color);
}

/* ---- Text ---- */
static const lv_font_t *Font(bool Bold) { return Bold ? &halcyon_ui_bold : &halcyon_ui; }
static int WidthIn(const lv_font_t *F, int Space, const char *Text)
{
    const int W = lv_txt_get_width(Text, strlen(Text), F, Space, LV_TEXT_FLAG_NONE);
    return W > 0 && Space == 0 ? W - 1 : W;   /* without the gap after the last letter */
}
int UiPaint_Width(const char *Text, bool Bold) { return WidthIn(Font(Bold), 0, Text); }

const char *UiPaint_Break(const char *Text, int W, bool Bold, char *First, size_t Size)
{
    snprintf(First, Size, "%s", Text);
    while (UiPaint_Width(First, Bold) > W) {
        char *Space = strrchr(First, ' ');
        if (!Space) { snprintf(First, Size, "%s", Text); return NULL; }
        *Space = '\0';
    }
    const char *Rest = Text + strlen(First);
    return *Rest ? Rest + 1 : NULL;
}

/* Draws one line from X, showing only what falls in Left to Left + W - 1. */
static void Draw(UiPaint_t *P, const lv_font_t *F, int Space, int X, int Y, int Left, int W, const char *Text, lv_color_t Color)
{
    MixCall(P, X, Y, Left, W, (uint32_t)(F == &halcyon_ui) + 2u * (F == &halcyon_ui_bold), Color);
    Mix(P, Text, strlen(Text) + 1);
    if (!P->Ctx || W <= 0 || !Text[0]) return;
    lv_draw_label_dsc_t Dsc;
    lv_draw_label_dsc_init(&Dsc);
    Dsc.font = F; Dsc.color = Color; Dsc.letter_space = Space; Dsc.flag = LV_TEXT_FLAG_EXPAND;
    const lv_area_t Area = {X, Y, X + 1023, Y + lv_font_get_line_height(F) - 1};
    const lv_area_t Box = {Left, Area.y1, Left + W - 1, Area.y2};
    const lv_area_t *Outer = P->Ctx->clip_area;
    lv_area_t Clip;
    if (!_lv_area_intersect(&Clip, &Box, Outer)) return;
    P->Ctx->clip_area = &Clip;
    lv_draw_label(P->Ctx, &Dsc, &Area, Text, NULL);
    P->Ctx->clip_area = Outer;
}

void UiPaint_Text(UiPaint_t *P, int X, int Y, int W, const char *Text, bool Bold, lv_color_t Color)
{
    if (!Text || W <= 0) return;
    char Cut[kTextSize];
    /* The hash needs only the text, not where it is cut. */
    if (P->Ctx && UiPaint_Width(Text, Bold) > W) {
        /* One pass over the letters, up to the last one that leaves room for the dots. */
        const int Room = W - UiPaint_Width(UI_ELLIPSIS, Bold);
        uint32_t At = 0;
        size_t Length = 0;
        for (int Used = 0; Text[At] && At <= sizeof(Cut) - sizeof(UI_ELLIPSIS);) {
            Length = At;
            Used += lv_font_get_glyph_width(Font(Bold), _lv_txt_encoded_next(Text, &At), 0);
            if (Used > Room) break;
        }
        while (Length && (Text[Length] & 0xC0) == 0x80) --Length;   /* never split a letter */
        while (Length && Text[Length - 1] == ' ') --Length;
        snprintf(Cut, sizeof(Cut), "%.*s" UI_ELLIPSIS, (int)Length, Text);
        Text = Cut;
    }
    Draw(P, Font(Bold), 0, X, Y, X, W, Text, Color);
}

static void Scroll(UiPaint_t *P, const lv_font_t *F, int Space, int X, int Y, int W, const char *Text, lv_color_t Color, uint32_t SinceMs)
{
    const int Full = WidthIn(F, Space, Text);
    int Shift = 0;
    const uint32_t Age = P->NowMs - SinceMs;
    if (Full > W && Age > kScrollWaitMs) Shift = (int)((Age - kScrollWaitMs) / kScrollMsPerPx % (uint32_t)(Full + kScrollGap));
    Draw(P, F, Space, X - Shift, Y, X, W, Text, Color);
    if (Shift) Draw(P, F, Space, X - Shift + Full + kScrollGap, Y, X, W, Text, Color);
}
void UiPaint_Scroll(UiPaint_t *P, int X, int Y, int W, const char *Text, bool Bold, lv_color_t Color, uint32_t SinceMs)
{
    if (Text && W > 0) Scroll(P, Font(Bold), 0, X, Y, W, Text, Color, SinceMs);
}

/* ---- Parts of a screen ---- */
static void Arrow(UiPaint_t *P, int X, int Y, int Direction, lv_color_t Color)
{
    for (int I = 0; I < 4; ++I) UiPaint_Rect(P, Direction < 0 ? X + I : X + 3 - I, Y + 3 - I, 1, 2 * I + 1, Color);
}

static int TitleRight = kTitleRight;
void UiPaint_SetTitleRight(int Right) { TitleRight = Right < kTitleRight ? Right : kTitleRight; }

void UiPaint_Title(UiPaint_t *P, const char *Text, bool MainMenu)
{
    char Upper[kTextSize];
    size_t I = 0;
    for (; Text[I] && I + 1 < sizeof(Upper); ++I) Upper[I] = Text[I] >= 'a' && Text[I] <= 'z' ? (char)(Text[I] - 32) : Text[I];
    Upper[I] = '\0';
    UiPaint_Rect(P, 0, 0, kUiWidth, kUiTitleH, P->Accent);
    const int X = MainMenu ? 12 : 6, Room = TitleRight - X - (MainMenu ? 7 : 0);
    const int Full = WidthIn(&chromatic_banner, -1, Upper), Shown = Full < Room ? Full : Room;
    Scroll(P, &chromatic_banner, -1, X, 3, Room, Upper, P->Panel, P->OpenedMs);
    if (MainMenu) {
        Arrow(P, 4, 3, -1, P->Panel);
        Arrow(P, X + Shown + 2, 3, 1, P->Panel);
    }
}

void UiPaint_Hints(UiPaint_t *P, const UiHint_t *Hints, unsigned Count)
{
    UiPaint_Rect(P, 0, kUiHintY, kUiWidth, kUiHeight - kUiHintY, P->Panel);
    UiPaint_Rect(P, 0, kUiHintY, kUiWidth, 1, MenuTheme_Grey(0x40));
    int X = 6;
    for (unsigned I = 0; I < Count; ++I) {
        if (Hints[I].Button) {
            const int Inner = UiPaint_Width(Hints[I].Button, false), W = Inner + 5;
            UiPaint_Bar(P, X, kUiHintY + 2, W, 9, P->Accent);
            UiPaint_Text(P, X + (W - Inner + 1) / 2, kUiHintY + 3, Inner + 1, Hints[I].Button, false, P->Panel);
            X += W + 3;
        }
        UiPaint_Text(P, X, kUiHintY + 3, kUiWidth - X - 2, Hints[I].Text, false, P->Muted);
        X += UiPaint_Width(Hints[I].Text, false) + 7;
    }
}

static void Row(UiPaint_t *P, int Y, int H, const UiRow_t *R, bool Selected, uint32_t SinceMs)
{
    const char *Value = R->Value && R->Value[0] ? R->Value : NULL;
    int X = kUiListX + kPad, Room = kUiListW - 2 * kPad;
    const int TextY = Y + (H - 7) / 2;
    if (!P->Ctx && !Selected) {
        /* Without measuring: a list of long names is hashed on every tick. */
        MixCall(P, Y, H, R->Bar, R->BarMax, R->Disabled | R->Arrow << 1 | R->Star << 2, P->Accent);
        Mix(P, R->Name, strlen(R->Name) + 1);
        if (Value) Mix(P, Value, strlen(Value) + 1);
        if (R->Swatch) Mix(P, R->Swatch, 4 * sizeof(*R->Swatch));
        return;
    }
    bool Bold = Selected;
    if (Selected) {
        UiPaint_Bar(P, kUiListX, Y, kUiListW, H, P->Selected);
        const int Need = UiPaint_Width(R->Name, true) + (Value ? UiPaint_Width(Value, true) + kGap : 0) + (R->Arrow ? 8 : 0) + (R->Star ? 10 : 0);
        Bold = Need <= Room;
    }
    const lv_color_t Ink = Selected ? P->Panel : R->Disabled ? P->Muted : P->Text;
    if (R->Star) {
        static const uint8_t Rows[7] = {0x08, 0x08, 0x7F, 0x3E, 0x1C, 0x36, 0x22};
        for (int J = 0; J < 7; ++J)
            for (int I = 0, End; I < 7; I = End + 1) {
                for (End = I; End < 7 && Rows[J] >> (6 - End) & 1;) ++End;
                if (End > I) UiPaint_Rect(P, X + I, TextY + J, End - I, 1, Selected ? P->Panel : P->Accent);
            }
        X += 10; Room -= 10;
    }
    if (R->Arrow) {
        Arrow(P, X + Room - 4, TextY, 1, Selected ? P->Panel : P->Accent);
        Room -= 8;
    }
    if (R->BarMax) {
        /* One 3 px step per level, with a 1 px gap. */
        const int W = R->BarMax * 4 - 1;
        const lv_color_t On = Selected ? P->Panel : R->Disabled ? P->Muted : P->Accent;
        for (int I = 0; I < R->BarMax; ++I) {
            const bool Lit = I < R->Bar;
            UiPaint_Rect(P, X + Room - W + I * 4, TextY + (Lit ? 0 : 5), 3, Lit ? 7 : 2, On);
        }
        Room -= W + kGap;
    } else if (R->Swatch) {
        UiPaint_Rect(P, X + Room - 34, TextY - 1, 34, 9, P->Panel);
        for (int I = 0; I < 4; ++I) UiPaint_Rect(P, X + Room - 33 + I * 8, TextY, 8, 7, R->Swatch[I]);
        Room -= 34 + kGap;
    } else if (Value) {
        const int Full = UiPaint_Width(Value, Bold);
        int Most = Room - kGap - UiPaint_Width(R->Name, Bold);
        if (Most < kMinValueW) Most = kMinValueW;
        const int W = Full < Most ? Full : Most;
        /* A cut value still ends at the right edge. */
        UiPaint_Text(P, X + Room - W, TextY, W + 1, Value, Bold, Selected ? P->Panel : R->Disabled ? P->Muted : P->Accent);
        Room -= W + kGap;
    }
    if (Selected) UiPaint_Scroll(P, X, TextY, Room, R->Name, Bold, Ink, SinceMs);
    else UiPaint_Text(P, X, TextY, Room, R->Name, false, Ink);
}

void UiPaint_List(UiPaint_t *P, int Y, int RowH, unsigned Shown, unsigned Count, unsigned Selected, uint32_t SinceMs, UiRowFn_t Get)
{
    /* The selection stays in the middle, except near either end. */
    unsigned First = Count <= Shown || Selected < Shown / 2 ? 0 : Selected - Shown / 2;
    if (Count > Shown && First > Count - Shown) First = Count - Shown;
    for (unsigned I = 0; I < Shown && First + I < Count; ++I) {
        UiRow_t R = {.Name = ""};
        Get(First + I, &R);
        if (!R.Name) R.Name = "";
        Row(P, Y + (int)I * RowH, RowH, &R, First + I == Selected, SinceMs);
    }
}

void UiPaint_Note(UiPaint_t *P, int Y, const char *Text)
{
    const lv_color_t Ink = P->Glass ? P->Text : P->Muted;
    for (const char *Break; Text; Text = Break ? Break + 1 : NULL, Y += 11) {
        char Line[64];
        Break = strchr(Text, '\n');
        snprintf(Line, sizeof(Line), "%.*s", Break ? (int)(Break - Text) : (int)strlen(Text), Text);
        UiPaint_Text(P, kUiListX + kPad, Y, kUiListW - 2 * kPad, Line, false, Ink);
    }
}

void UiPaint_Progress(UiPaint_t *P, int Y, unsigned Percent)
{
    if (Percent > 100) Percent = 100;
    UiPaint_Bar(P, 12, Y, 136, 8, P->Accent);
    UiPaint_Rect(P, 13, Y + 1, 134, 6, P->Panel);
    UiPaint_Rect(P, 14, Y + 2, (int)(132 * Percent / 100), 4, P->Accent);
    char Text[8];
    snprintf(Text, sizeof(Text), "%u%%", Percent);
    UiPaint_Text(P, (kUiWidth - UiPaint_Width(Text, false)) / 2, Y + 12, 40, Text, false, P->Text);
}

void UiPaint_Image(UiPaint_t *P, int X, int Y, const lv_img_dsc_t *Image, uint32_t Version)
{
    const lv_area_t Area = {X, Y, X + Image->header.w - 1, Y + Image->header.h - 1};
    MixCall(P, X, Y, Image->header.w, Image->header.h, 5, P->Panel);
    P->Picture = Area;
    P->PictureVersion = Version;
    if (!P->Ctx) return;
    lv_draw_img_dsc_t Dsc;
    lv_draw_img_dsc_init(&Dsc);
    lv_draw_img(P->Ctx, &Dsc, &Area, Image);
}

void UiPaint_Sprite(UiPaint_t *P, int X, int Y, const lv_img_dsc_t *Image)
{
    const int W = Image->header.w, H = Image->header.h;
    MixCall(P, X, Y, W, H, 4, P->Panel);
    if (!P->Ctx) return;
    const lv_color_t *Pixels = (const lv_color_t *)Image->data;
    for (int J = 0; J < H; ++J)
        for (int I = 0, End; I < W; I = End) {
            const lv_color_t Color = Pixels[J * W + I];
            for (End = I + 1; End < W && Pixels[J * W + End].full == Color.full;) ++End;
            if (Color.full != lv_color_hex(0xFF00FF).full) UiPaint_Rect(P, X + I, Y + J, End - I, 1, Color);
        }
}

void UiPaint_Key(UiPaint_t *P, int X, int Y, int W, const char *Key, bool On, lv_color_t Color)
{
    if (On) UiPaint_Bar(P, X, Y, W, kUiKeyH - 1, P->Selected);
    const int TextW = UiPaint_Width(Key, On);
    UiPaint_Text(P, X + (W - TextW + 1) / 2, Y + 4, TextW + 1, Key, On, On ? P->Panel : Color);
}
void UiPaint_Typed(UiPaint_t *P, const char *Text)
{
    enum { kCursorW = 6 };
    while (*Text && UiPaint_Width(Text, true) > kUiListW - 9 - kCursorW) ++Text;
    UiPaint_Rect(P, kUiListX, 18, kUiListW, 17, MenuTheme_Grey(0x20));
    UiPaint_Text(P, kUiListX + 4, 23, kUiListW - 8, Text, true, P->Text);
    UiPaint_Rect(P, kUiListX + 5 + UiPaint_Width(Text, true), 31, kCursorW - 1, 1, P->Accent);
}
