#include "menu_theme_images.h"

#include "menu_theme.h"
#include "osd_shared.h"

/* The tab frames and the green buttons have their colours baked in. Instead of
 * a copy for each theme, this LVGL decoder changes the pixels as each line is
 * read from flash. Classic doesn't use it: LVGL draws the images as they are. */

LV_IMG_DECLARE(menu_status);
LV_IMG_DECLARE(menu_display);
LV_IMG_DECLARE(menu_controls);
LV_IMG_DECLARE(menu_palette);
LV_IMG_DECLARE(menu_palette_gbc);
LV_IMG_DECLARE(menu_system);
LV_IMG_DECLARE(img_option_en);
LV_IMG_DECLARE(img_option_dis);
LV_IMG_DECLARE(img_toggle_on);
LV_IMG_DECLARE(img_toggle_off);

enum {
    kButton = 0,            /* Accent: a button, with the greens below */
    kTabRows_px = 17,       /* frames: the rows behind the tabs keep their black */
};

/* img_option_en and img_toggle_on: face, lower edge, shine. */
static const uint32_t Greens[] = {0x84FF00, 0x6BCE00, 0xCEFF00};

static const struct {
    const lv_img_dsc_t *pImage;
    uint32_t Accent;        /* as drawn in the image: RGB565, not quite the tab's colour */
    bool OwnGreys;          /* has artwork that keeps its colours */
} Images[] = {
    {&menu_status,      0xFF0000, false},
    {&menu_display,     0xFFE400, false},
    {&menu_controls,    0x00CCFF, true},
    {&menu_palette,     0x9250D8, false},
    {&menu_palette_gbc, 0x9250D8, false},
    {&menu_system,      0xFF3498, false},
    {&img_option_en,    kButton,  false},
    {&img_option_dis,   kButton,  false},
    {&img_toggle_on,    kButton,  false},
    {&img_toggle_off,   kButton,  false},
};

/* By data address, not descriptor: the tall frame is drawn from slices of these images. */
static int Find(const void *pSrc)
{
    if (MenuTheme_Get() == kMenuTheme_Classic || lv_img_src_get_type(pSrc) != LV_IMG_SRC_VARIABLE) return -1;
    const uint8_t *const pData = ((const lv_img_dsc_t *)pSrc)->data;
    for (int i = 0; i < (int)ARRAY_SIZE(Images); i++)
    {
        if (pData >= Images[i].pImage->data && pData < Images[i].pImage->data + Images[i].pImage->data_size) return i;
    }
    return -1;
}

static lv_res_t Info(lv_img_decoder_t *pDecoder, const void *pSrc, lv_img_header_t *pHeader)
{
    (void)pDecoder;
    if (Find(pSrc) < 0) return LV_RES_INV;
    *pHeader = ((const lv_img_dsc_t *)pSrc)->header;
    return LV_RES_OK;
}

static lv_res_t Open(lv_img_decoder_t *pDecoder, lv_img_decoder_dsc_t *pDsc)
{
    (void)pDecoder;
    pDsc->img_data = NULL;  /* read a line at a time */
    return LV_RES_OK;
}

static lv_color_t Recolour(lv_color_t Pixel, int Index, bool Panel)
{
    if (Pixel.full == lv_color_black().full) return Panel ? MenuTheme_Panel() : Pixel;
    const uint32_t Accent = Images[Index].Accent;
    if (Accent == kButton)
    {
        const lv_color_t On = MenuTheme_Selected(MenuTheme_TabAccent());
        if (Pixel.full == lv_color_hex(Greens[0]).full) return On;
        if (Pixel.full == lv_color_hex(Greens[1]).full) return lv_color_mix(On, lv_color_black(), 205);
        if (Pixel.full == lv_color_hex(Greens[2]).full) return lv_color_mix(On, lv_color_white(), 150);
    }
    else if (Pixel.full == lv_color_hex(Accent).full) return MenuTheme_TabAccent();
    if (Images[Index].OwnGreys) return Pixel;
    const uint32_t Colour = lv_color_to32(Pixel);
    const int R = Colour >> 16 & 0xFF, G = Colour >> 8 & 0xFF, B = Colour & 0xFF;
    if (LV_ABS(R - G) < 10 && LV_ABS(G - B) < 10) return MenuTheme_Grey(G);
    return Pixel;           /* chroma key, the red OFF switch */
}

static lv_res_t ReadLine(lv_img_decoder_t *pDecoder, lv_img_decoder_dsc_t *pDsc, lv_coord_t X, lv_coord_t Y,
                         lv_coord_t Length, uint8_t *pOut)
{
    (void)pDecoder;
    const lv_img_dsc_t *const pSlice = pDsc->src;
    const int Index = Find(pSlice);
    if (Index < 0) return LV_RES_INV;
    const bool Alpha = pSlice->header.cf == LV_IMG_CF_TRUE_COLOR_ALPHA;
    const size_t Size = Alpha ? LV_IMG_PX_SIZE_ALPHA_BYTE : sizeof(lv_color_t);
    const size_t Stride = pSlice->header.w * Size;
    const uint8_t *pIn = pSlice->data + Y * Stride + X * Size;
    const size_t Row = (pIn - Images[Index].pImage->data) / Stride;
    const bool Panel = Images[Index].Accent == kButton || Row >= kTabRows_px;
    /* Long runs of one colour: only work out a pixel when it changes. */
    lv_color_t Last = lv_color_black(), New = Recolour(Last, Index, Panel);
    for (lv_coord_t i = 0; i < Length; i++, pIn += Size, pOut += Size)
    {
        lv_color_t Pixel;
        lv_memcpy_small(&Pixel, pIn, sizeof(Pixel));
        if (Pixel.full != Last.full)
        {
            Last = Pixel;
            New = Recolour(Pixel, Index, Panel);
        }
        lv_memcpy_small(pOut, &New, sizeof(New));
        if (Alpha) pOut[Size - 1] = pIn[Size - 1];
    }
    return LV_RES_OK;
}

void MenuThemeImages_Register(void)
{
    lv_img_decoder_t *const pDecoder = lv_img_decoder_create();
    if (pDecoder == NULL) return;
    lv_img_decoder_set_info_cb(pDecoder, Info);
    lv_img_decoder_set_open_cb(pDecoder, Open);
    lv_img_decoder_set_read_line_cb(pDecoder, ReadLine);
}
