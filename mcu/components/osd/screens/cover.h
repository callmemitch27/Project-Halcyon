#pragma once

#include "rom_browser_ui.h"
#include "ui_paint.h"

/* A game's cover at half size, or a plain tile with its system's name. */
enum { kCoverW = 64, kCoverH = 46, kCoverBytes = kCoverW * kCoverH * 2 };

const char *Cover_SystemName(RomPlatform_t Platform);
void Cover_SetImage(lv_img_dsc_t *Image, const uint16_t *Pixels);
/* Image NULL: the tile. Version: change it with the pixels. */
void Cover_Paint(UiPaint_t *P, int X, int Y, const lv_img_dsc_t *Image, uint32_t Version, RomPlatform_t Platform);
