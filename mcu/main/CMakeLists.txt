cmake_minimum_required(VERSION 3.22)

if(CONFIG_CHROMAGIC_WIFI_FILES)
    set(WIFI_SOURCES wifi_files.c wifi_file_store.c wifi_network.c wifi_credentials.c wifi_link.c link_espnow.c link_port.c trade_partner.c trade_files.c trade_files_core.c)
    set(WIFI_ASSETS wifi_files.html)
endif()

idf_component_register(
    SRCS ${WIFI_SOURCES}
        "main.c" "gfx.c" "fpga_tx.c" "fpga_rx.c" "fpga_common.c" "pwrmgr.c"
        "sd_card.c" "sd_list.c" "sd_publish.c" "cart_link.c" "cart_bulk.c" "cart_mapper.c" "cart_rtc.c"
        "native_state_control.c" "native_state_shortcuts.c" "auto_state.c" "color_temp_hotkey.c"
        "cart_backup.c" "cart_store.c" "virtual_cart.c" "lynx_hle.c" "diag_log.c" "battery_log.c" "state_save_branch.c" "state_file.c" "rom_browser.c" "pc_backup.c" "pc_sd.c" "pc_connect.c" "pc_connect_proto.c"
        "rom_browser_worker.c" "game_index.c" "box_art.c" "video_preview.c" "last_game.c" "recent_games.c" "play_counts.c" "play_time.c" "auto_history.c" "speed_memory.c" "boot_resume.c" "intro_video.c" "intro_video_data.c" "core_switch.c" "cheats.c" "gg_cheats.c" "cheat_patch.c" "task_delete_fix.c"
    EMBED_TXTFILES ${WIFI_ASSETS}
    INCLUDE_DIRS "."
    REQUIRES
        images esp_driver_uart esp_driver_spi esp_driver_gpio esp_driver_sdmmc
        nvs_flash fatfs sdmmc vfs wear_levelling esp_partition spi_flash
        common battery button osd settings mutex
        console crc mbedtls json cwl trade esp_wifi esp_netif esp_event esp_http_server esp_app_format
)

# See task_delete_fix.c: replaces ESP-IDF 5.3's self-deleting vTaskDeleteWithCaps (leaks).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=vTaskDeleteWithCaps" "-u __wrap_vTaskDeleteWithCaps")
