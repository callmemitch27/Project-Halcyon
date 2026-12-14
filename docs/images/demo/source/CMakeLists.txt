cmake_minimum_required(VERSION 3.22)
project(halcyon_demo C)
set(CMAKE_C_STANDARD 11)
# The firmware to film: its mcu folder, with managed_components in it.
set(FW_ROOT "" CACHE PATH "mcu folder")
set(HOST "${FW_ROOT}/tests/host")
set(LV_ROOT "${FW_ROOT}/managed_components/lvgl__lvgl")
set(OSD "${FW_ROOT}/components/osd")
file(GLOB_RECURSE LV_SOURCES "${LV_ROOT}/src/*.c")
add_library(lvgl_host STATIC ${LV_SOURCES} "${FW_ROOT}/components/common/menu_theme.c")
target_compile_definitions(lvgl_host PUBLIC LV_CONF_SKIP LV_COLOR_DEPTH=16 LV_FONT_MONTSERRAT_28=1 LV_MEM_SIZE=49152 LV_LVGL_H_INCLUDE_SIMPLE "CONFIG_CHROMATIC_FW_VER_STR=\"1.0.0 (4.2)\"")
target_include_directories(lvgl_host PUBLIC "${LV_ROOT}" "${HOST}/stubs" "${HOST}")
foreach(DIR main components/common components/dlist components/button components/battery components/settings components/mutex components/osd components/osd/system components/osd/status components/osd/display components/osd/controls components/osd/palette components/ui components/osd/screens)
  target_include_directories(lvgl_host PUBLIC "${FW_ROOT}/${DIR}")
endforeach()
set(UI_PARTS "${FW_ROOT}/components/ui/ui_font.c" "${FW_ROOT}/components/ui/ui_font_bold.c" "${FW_ROOT}/components/ui/ui_paint.c" "${FW_ROOT}/components/ui/ui_nav.c"
  "${OSD}/system/banner_font.c" "${FW_ROOT}/components/fonts/fingfai.c" "${FW_ROOT}/components/battery/battery.c")
set(SETTINGS_PARTS
  "${OSD}/screens/settings_ui.c" "${OSD}/screens/settings_table.c" "${OSD}/screens/palette_ui.c"
  "${OSD}/controls/dpad_ctl.c" "${OSD}/palette/palette.c" "${OSD}/palette/style.c" "${OSD}/palette/custom_palettes.c" "${OSD}/palette/gbc_color_temp.c" "${OSD}/palette/menu_warmth.c"
  "${OSD}/display/frameblend.c" "${OSD}/display/color_correct_usb.c" "${OSD}/display/low_batt_icon_ctl.c" "${OSD}/display/screen_transit_ctl.c"
  "${OSD}/display/lynx_stretch.c" "${OSD}/display/menu_theme_ctl.c" "${OSD}/status/brightness.c" "${OSD}/status/fw.c" "${OSD}/system/silent.c"
  "${OSD}/system/serial_num.c" "${OSD}/system/player_num.c" "${OSD}/system/pc_backup_mode.c" "${OSD}/system/startup_mode.c" "${OSD}/system/link_mode.c" "${OSD}/system/game_list_mode.c"
  "${FW_ROOT}/components/images/img_halcyon_emblem.c")
add_executable(demo demo.c ${UI_PARTS} ${SETTINGS_PARTS} "${OSD}/screens/info_ui.c" "${OSD}/screens/wifi_files_ui.c" "${OSD}/screens/cart_backup_ui.c"
  "${OSD}/osd.c" "${OSD}/osd_default.c" "${FW_ROOT}/components/button/button.c"
  "${OSD}/screens/home_ui.c" "${OSD}/screens/games_ui.c" "${OSD}/screens/find_ui.c" "${OSD}/screens/cheats_ui.c" "${OSD}/screens/loading_ui.c" "${OSD}/screens/cover.c" "${OSD}/screens/library_counts.c"
  "${OSD}/system/rom_browser_link.c" "${OSD}/system/rom_browser_scroll.c" "${FW_ROOT}/components/common/rom_title.c" "${FW_ROOT}/components/common/rom_view.c" "${OSD}/screens/quick_menu_ui.c" "${OSD}/screens/states_ui.c" "${OSD}/system/native_state_ui.c" "${OSD}/system/fast_forward_ui.c")
target_compile_definitions(demo PRIVATE CONFIG_CHROMAGIC_WIFI_FILES=1)
target_compile_options(demo PRIVATE -ffunction-sections -fdata-sections)
target_link_options(demo PRIVATE -Wl,-dead_strip)
target_link_libraries(demo PRIVATE lvgl_host m)
