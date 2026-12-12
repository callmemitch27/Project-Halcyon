cmake_minimum_required(VERSION 3.22)

idf_component_register(
    SRCS "menu_theme.c" "rom_title.c" "rom_view.c"
    INCLUDE_DIRS "."
    REQUIRES button dlist lvgl
)
