#pragma once

#include "lvgl.h"

/* Project Halcyon's menu font, 5x7, made by tools/generate_ui_font.py:
 * printable ASCII, the multiplication sign and the ellipsis. */
LV_FONT_DECLARE(halcyon_ui);
LV_FONT_DECLARE(halcyon_ui_bold);

#define UI_TIMES    "\xC3\x97"
#define UI_ELLIPSIS "\xE2\x80\xA6"
