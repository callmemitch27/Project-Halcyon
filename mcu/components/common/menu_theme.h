#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

/* Menu colour themes. The saved number is the position here: add new ones at the end. */
typedef enum MenuTheme {
    kMenuTheme_Classic,     /* the stock colour for each tab */
    kMenuTheme_SoftTabs,
    kMenuTheme_Kingfisher,
    kMenuTheme_Mono,
    kMenuTheme_Amber,
    kMenuTheme_PocketLCD,
    kMenuTheme_Grape,
    kNumMenuThemes,
} MenuTheme_t;

/* Stock colour of each tab; pass these to MenuTheme_Accent. */
enum {
    kMenuAccent_Status   = 0xFF0000,
    kMenuAccent_Display  = 0xFFFF00,
    kMenuAccent_Controls = 0x00CCFF,
    kMenuAccent_Palette  = 0x924ED7,
    kMenuAccent_System   = 0xFF3399,
    kMenuAccent_Games    = 0x66FF66,
};

void MenuTheme_Set(MenuTheme_t eTheme);     /* out of range = Classic */
MenuTheme_t MenuTheme_Get(void);
const char *MenuTheme_Name(MenuTheme_t eTheme);

/* The theme's colour for a tab, from that tab's stock colour. */
lv_color_t MenuTheme_Accent(lv_color_t Stock);
lv_color_t MenuTheme_AccentHex(uint32_t Stock);
/* The selected item's colour, from the tab's theme colour. */
lv_color_t MenuTheme_Selected(lv_color_t Accent);
lv_color_t MenuTheme_Panel(void);           /* black in Classic */
lv_color_t MenuTheme_Text(void);            /* white in Classic */
/* A grey (or white) of the stock menu, in the theme's text tint. */
lv_color_t MenuTheme_Grey(uint8_t Level);

/* The open tab's colour, for the frame and button images (menu_theme_images.c). */
void MenuTheme_SetTabAccent(lv_color_t Accent);
lv_color_t MenuTheme_TabAccent(void);
