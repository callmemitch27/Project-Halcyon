cmake_minimum_required(VERSION 3.22)

idf_component_register(SRCS "ui_font.c" "ui_font_bold.c" "ui_paint.c" "ui_nav.c"
                    INCLUDE_DIRS "."
                    REQUIRES common battery button dlist fonts lvgl osd)
