#include "cover.h"

#include "menu_theme.h"

const char *Cover_SystemName(RomPlatform_t Platform)
{
    static const char *const kNames[] = {"", "Game Boy", "Game Boy Color", "Game Gear", "Master System", "NES", "Atari Lynx", "SG-1000", "Cartridge"};
    return (unsigned)Platform < sizeof(kNames) / sizeof(kNames[0]) ? kNames[Platform] : "";
}
void Cover_SetImage(lv_img_dsc_t *Image, const uint16_t *Pixels)
{
    *Image = (lv_img_dsc_t){.header = {.cf = LV_IMG_CF_TRUE_COLOR, .w = kCoverW, .h = kCoverH}, .data_size = kCoverBytes, .data = (const uint8_t *)Pixels};
    lv_img_cache_invalidate_src(Image);
}
void Cover_Paint(UiPaint_t *P, int X, int Y, const lv_img_dsc_t *Image, uint32_t Version, RomPlatform_t Platform)
{
    if (Image) { UiPaint_Image(P, X, Y, Image, Version); return; }
    char First[64];
    const char *Rest = UiPaint_Break(Cover_SystemName(Platform), kCoverW - 8, false, First, sizeof(First));
    UiPaint_Rect(P, X, Y, kCoverW, kCoverH, MenuTheme_Grey(0x20));
    const int W = UiPaint_Width(First, false), TextY = Y + (Rest ? 14 : 20);
    UiPaint_Text(P, X + (kCoverW - W) / 2, TextY, kCoverW, First, false, P->Muted);
    if (Rest) UiPaint_Text(P, X + (kCoverW - UiPaint_Width(Rest, false)) / 2, TextY + 11, kCoverW, Rest, false, P->Muted);
}
