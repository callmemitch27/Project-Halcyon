#pragma once
/* A 160x144 screen for tests of the painted menu screens. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "menu_theme.h"

enum { kHostW = 160, kHostH = 144, kSeeThrough = 0xF81F };
static unsigned HostFlushed;   /* pixels sent to the screen since a test set it to 0 */
static lv_color_t HostFrame[kHostW * kHostH], HostBuffer[kHostW * kHostH];

static void HostFlush(lv_disp_drv_t *Driver, const lv_area_t *Area, lv_color_t *Pixels)
{
    HostFlushed += lv_area_get_size(Area);
    for (int Y = Area->y1; Y <= Area->y2; ++Y)
        for (int X = Area->x1; X <= Area->x2; ++X) HostFrame[Y * kHostW + X] = *Pixels++;
    lv_disp_flush_ready(Driver);
}
static lv_obj_t *HostScreen(void)
{
    static lv_disp_draw_buf_t Draw;
    static lv_disp_drv_t Driver;
    lv_init();
    lv_disp_draw_buf_init(&Draw, HostBuffer, NULL, kHostW * kHostH);
    lv_disp_drv_init(&Driver);
    Driver.hor_res = kHostW; Driver.ver_res = kHostH; Driver.draw_buf = &Draw; Driver.flush_cb = HostFlush;
    lv_disp_drv_register(&Driver);
    return lv_scr_act();
}
static inline uint16_t HostPixel(int X, int Y) { return HostFrame[Y * kHostW + X].full; }
/* With CHROMATIC_TEST_RENDER_DIR set, saves the screen as <dir>/<name>.ppm. See-through
 * pixels show a made-up game at the quarter brightness the FPGA gives them. */
static inline void HostPicture(const char *Name)
{
    const char *Folder = getenv("CHROMATIC_TEST_RENDER_DIR");
    if (!Folder) return;
    char Path[512];
    snprintf(Path, sizeof(Path), "%s/%s.ppm", Folder, Name);
    FILE *File = fopen(Path, "wb");
    assert(File);
    fprintf(File, "P6\n%d %d\n255\n", kHostW, kHostH);
    for (int Y = 0; Y < kHostH; ++Y)
        for (int X = 0; X < kHostW; ++X) {
            const lv_color32_t C = {.full = lv_color_to32(HostFrame[Y * kHostW + X])};
            unsigned char Rgb[3] = {C.ch.red, C.ch.green, C.ch.blue};
            if (HostPixel(X, Y) == kSeeThrough) {
                const bool Brick = Y > 112 || ((X / 8) % 5 == 2 && Y > 64 && Y < 80);
                const bool Line = Brick && (Y % 8 == 0 || (X + (Y / 8 % 2) * 4) % 8 == 0);
                Rgb[0] = (Brick ? Line ? 120 : 248 : 155) / 4;
                Rgb[1] = (Brick ? Line ? 60 : 176 : 220) / 4;
                Rgb[2] = (Brick ? Line ? 40 : 120 : 255) / 4;
            }
            fwrite(Rgb, 1, 3, File);
        }
    fclose(File);
}
