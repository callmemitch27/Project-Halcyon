#pragma once

#include "lvgl.h"

#include <stdbool.h>
#include <stdint.h>

/* Draws the menu's screens straight to the display: no LVGL object per label, because
 * LVGL has only 32 KB. A screen's Paint function runs twice: without Ctx it only adds up
 * a hash of what it would draw, and the navigator redraws when that changes. */
typedef struct UiPaint {
    lv_draw_ctx_t *Ctx;   /* NULL: hash only */
    uint32_t Hash, NowMs;
    uint32_t OpenedMs;    /* when the screen was opened: its title scrolls from then */
    lv_area_t Picture;    /* the last UiPaint_Image: a new version redraws only this */
    uint32_t PictureVersion;
    lv_color_t Accent, Selected, Panel, Text, Muted;
    bool Glass;           /* the running game shows through the background */
} UiPaint_t;

typedef struct UiRow {
    const char *Name, *Value;   /* Value may be NULL */
    bool Disabled, Arrow, Star;
    uint8_t Bar, BarMax;        /* a level instead of Value, with BarMax */
    const lv_color_t *Swatch;   /* four colours instead of Value */
} UiRow_t;

typedef struct UiHint { const char *Button, *Text; } UiHint_t;   /* Button NULL: only text */
typedef void (*UiRowFn_t)(unsigned Index, UiRow_t *Out);

enum {
    kUiWidth = 160, kUiHeight = 144, kUiTitleH = 13, kUiHintY = 132,
    kUiListX = 4, kUiListW = 152, kUiListY = 16, kUiRowH = 14, kUiRows = 8, kUiKeyW = 15, kUiKeyH = 16, kUiKeysX = 5, kUiKeysY = 42,
};

/* Also fills the background. StockAccent: kMenuAccent_... of the screen. */
void UiPaint_Begin(UiPaint_t *P, lv_draw_ctx_t *Ctx, uint32_t StockAccent, bool Glass, uint32_t NowMs);
void UiPaint_Rect(UiPaint_t *P, int X, int Y, int W, int H, lv_color_t Color);
/* Filled, with the four corner pixels left out. */
void UiPaint_Bar(UiPaint_t *P, int X, int Y, int W, int H, lv_color_t Color);
/* One line; what does not fit in W is cut with an ellipsis. */
void UiPaint_Text(UiPaint_t *P, int X, int Y, int W, const char *Text, bool Bold, lv_color_t Color);
/* One line that scrolls when it does not fit; SinceMs is when it was selected. */
void UiPaint_Scroll(UiPaint_t *P, int X, int Y, int W, const char *Text, bool Bold, lv_color_t Color, uint32_t SinceMs);
/* MainMenu: arrows show that Left and Right change menu. */
void UiPaint_Title(UiPaint_t *P, const char *Text, bool MainMenu);
/* The title stops before this x (the navigator leaves room for the battery percentage). */
void UiPaint_SetTitleRight(int Right);
void UiPaint_Hints(UiPaint_t *P, const UiHint_t *Hints, unsigned Count);
void UiPaint_List(UiPaint_t *P, int Y, int RowH, unsigned Shown, unsigned Count, unsigned Selected,
                  uint32_t SinceMs, UiRowFn_t Row);
/* Small explanation; a line break starts the next of its lines, 11 px apart. */
void UiPaint_Note(UiPaint_t *P, int Y, const char *Text);
/* A 136 px bar in the middle of the line, with the percentage under it. */
void UiPaint_Progress(UiPaint_t *P, int Y, unsigned Percent);
/* A key of an on-screen keyboard. */
void UiPaint_Key(UiPaint_t *P, int X, int Y, int W, const char *Key, bool On, lv_color_t Color);
/* The box over it, with the text typed so far; a long one shows its end. */
void UiPaint_Typed(UiPaint_t *P, const char *Text);
/* At most one per screen. Version: change it when the pixels behind Image change. */
void UiPaint_Image(UiPaint_t *P, int X, int Y, const lv_img_dsc_t *Image, uint32_t Version);
/* A picture from the old menu, whose empty parts are the see-through colour: they are
 * left out. */
void UiPaint_Sprite(UiPaint_t *P, int X, int Y, const lv_img_dsc_t *Image);
int UiPaint_Width(const char *Text, bool Bold);
/* Breaks Text at a space so that the first line fits in W. Returns the rest, or NULL. */
const char *UiPaint_Break(const char *Text, int W, bool Bold, char *First, size_t Size);
