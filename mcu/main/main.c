#include "native_state_control.h"
#include "fast_forward_ui.h"
#include "wifi_files.h"
#include "trade_choice.h"
#include "trade_partner.h"
#include "wifi_link.h"
#include <stdio.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_console.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "gfx.h"
#include "board.h"
#include "brightness.h"
#include "color_correct_lcd.h"
#include "color_correct_usb.h"
#include "cart_bulk.h"
#include "cart_store.h"
#include "box_art.h"
#include "video_preview.h"
#include "core_switch.h"
#include "rom_title.h"
#include <string.h>
#include "last_game.h"
#include "cart_link.h"
#include "cart_backup.h"
#include "dpad_ctl.h"
#include "fpga_rx.h"
#include "fpga_tx.h"
#include "frameblend.h"
#include "gbc_color_temp.h"
#include "menu_warmth.h"
#include "fw.h"
#include "osd.h"
#include "osd_default.h"
#include "low_batt_icon_ctl.h"
#include "style.h"
#include "player_num.h"
#include "pc_backup.h"
#include "pc_connect.h"
#include "pc_backup_mode.h"
#include "screen_transit_ctl.h"
#include "lynx_stretch.h"
#include "aa_type.h"
#include "startup_mode.h"
#include "play_time.h"
#include "link_mode.h"
#include "game_list_mode.h"
#include "menu_theme_ctl.h"
#include "custom_palettes.h"
#include "mutex.h"
#include "sd_card.h"
#include "serial_num.h"
#include "settings.h"
#include "silent.h"
#include "pwrmgr.h"
#include "rom_browser.h"
#include "rom_browser_worker.h"
#include "speed_memory.h"
#include "virtual_cart.h"
#include "diag_log.h"
#include "battery_log.h"
#include "boot_resume.h"

enum {
    kLVGL_TickPeriod_us = 1000u, // 1 millisecond
};

enum {
    kFPGATxTask_StackDepth = 8*1024,   // [bytes]
    kFPGARxTask_StackDepth = 8*1024,   // [bytes]
    kSleepTask_StackDepth  = 4*1024,   // [bytes]
    kTimerTask_StackDepth  = 8*1024,   // [bytes]

    kFPGATxTask_Priority = configMAX_PRIORITIES - 10,
    kFPGARxTask_Priority = configMAX_PRIORITIES - 10,
    kSleepTask_Priority  = configMAX_PRIORITIES - 9,
};

static const char *TAG = "main";
static volatile uint8_t fpga_hsync = 0;

static void lvgl_tick(void *arg);

static void persist_storage_init(void);
static void example_lvgl_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_map);
static void lvglTimerTask(void* param);
static void send_lines(spi_device_handle_t spi, int ypos, uint16_t *linedata);

static spi_device_handle_t spi;
static lv_disp_draw_buf_t disp_buf; // contains internal graphic buffer(s) called draw buffer(s)
static lv_disp_drv_t disp_drv;      // contains callback functions
static lv_disp_t *disp;

// Having some issue with floating point here so scale 9.6 10x
#define ROWS_PER_XFER_X10 32
#define NUMTRANS 1440/ROWS_PER_XFER_X10
#define PIXELSPERXFER 16*ROWS_PER_XFER_X10
#define BYTESPERXFER PIXELSPERXFER*2

static void notify_lvgl_flush_ready(spi_transaction_t *pTransaction)
{
    static int rownum = 0;

    if ((pTransaction->cmd & 0x400) == 0 ||
        pTransaction->addr >= 0x00020000u)
    {
        return;
    }

    rownum = rownum + ROWS_PER_XFER_X10;
    if(rownum >= 1440)
    {
        rownum = 0;
        lv_disp_flush_ready(&disp_drv);
    }
}

static void example_lvgl_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_map)
{
    if (VirtualCart_IsActive() && !OSD_IsVisible())
    {
        lv_disp_flush_ready(drv);
        return;
    }
    /* Halcyon: the cores warm only the game picture, so warm the menu here to match the
     * Colour temperature setting. LVGL redraws the whole frame before every flush
     * (full_refresh), so warming the buffer in place never warms a pixel twice. The boot
     * intro is sent by intro_present without this and stays neutral. */
    static MenuWarmth_t Warmth;
    static bool Built;
    const GBCColorTempLevel_t Level = GBCColorTemp_GetLevel();
    if (!Built || Warmth.Level != Level) { MenuWarmth_Build(&Warmth, Level); Built = true; }
    MenuWarmth_Apply(&Warmth, (uint16_t *)drv->draw_buf->buf1, kOSD_NumPixels);
    // copy a buffer's content to a specific area of the display
    send_lines(spi, 0, drv->draw_buf->buf1);
}

static void lvgl_tick(void *arg)
{
    /* Tell LVGL how many milliseconds has elapsed */
    lv_tick_inc(kLVGL_TickPeriod_us / 1000u);
}

static void lvglTimerTask(void* param)
{
    while(1)
    {
        // The task running lv_timer_handler should have lower priority than that running `lv_tick_inc`
        lv_timer_handler();
        PlayTime_Tick((uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS), VirtualCart_IsActive() && !OSD_IsVisible());
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

static DMA_ATTR lv_color_t buffy[160*144];

static void send_lines(spi_device_handle_t spi, int ypos, uint16_t *linedata)
{
    esp_err_t ret;

    if (!CartBulk_DisplayTransferBegin())
    {
        lv_disp_flush_ready(&disp_drv);
        return;
    }

    int x;
    //Transaction descriptors. Declared static so they're not allocated on the stack; we need this memory even when this
    //function is finished because the SPI driver needs access to it even while we're already calculating the next line.
    static spi_transaction_t trans[NUMTRANS];

    //In theory, it's better to initialize trans and data only once and hang on to the initialized
    //variables. We allocate them on the stack, so we need to re-init them each call.
    for (x=0; x<NUMTRANS; x++) {
        memset(&trans[x], 0, sizeof(spi_transaction_t));
        trans[x].tx_buffer = &buffy[x*PIXELSPERXFER];//finally send the line datai
        trans[x].length = BYTESPERXFER * 8;  //Data length, in bits
        trans[x].flags = SPI_TRANS_MODE_QIO; //undo SPI_TRANS_USE_TXDATA flag
        trans[x].cmd = 0x400 | 1023;//write
        trans[x].addr = x*BYTESPERXFER;
    }

    //Queue all transactions.
    for (x=0; x<NUMTRANS; x++) {
        ret=spi_device_queue_trans(spi, &trans[x], portMAX_DELAY);
        assert(ret==ESP_OK);
        CartBulk_DisplayTransactionQueued();
    }

    CartBulk_DisplayTransferEnd();

    return;
    //When we are here, the SPI driver is busy (in the background) getting the transactions sent. That happens
    //mostly using DMA, so the CPU doesn't have much to do here. We're not going to wait for the transaction to
    //finish because we may as well spend the time calculating the next line. When that is done, we can call
    //send_line_finish, which will wait for the transfers to be done and check their status.
}

/* Boot intro: send buffy (the OSD frame) and wait until the DMA finishes,
 * so the next decoded frame can safely overwrite it. */
static void intro_present(void)
{
    send_lines(spi, 0, NULL);
    if (CartBulk_DisplayTransferBegin()) CartBulk_DisplayTransferEnd();
}

static void register_update_callbacks(void)
{
    Brightness_RegisterOnUpdateCb(FPGA_Tx_WriteBrightness);
    PlayerNum_RegisterOnUpdateCb(FPGA_Tx_SendSysCtl);
    SilentMode_RegisterOnUpdateCb(FPGA_Tx_SendSysCtl);
    ColorCorrectLCD_RegisterOnUpdateCb(FPGA_Tx_SendSysCtl);
    ColorCorrectUSB_RegisterOnUpdateCb(FPGA_Tx_SendSysCtl);
    FrameBlend_RegisterOnUpdateCb(FPGA_Tx_SendSysCtl);
    GBCColorTemp_RegisterOnUpdateCb(FPGA_Tx_SendSysCtl);
    ScreenTransitCtl_RegisterOnUpdateCb(FPGA_Tx_SendSysCtl);
    LynxStretch_RegisterOnUpdateCb(FPGA_Tx_SendSysCtl);
    DPadCtl_RegisterOnUpdateCb(FPGA_Tx_SendSysCtl);
    LowBattIconCtl_RegisterOnUpdateCb(FPGA_Tx_SendSysCtl);
    Button_RegisterOnButtonPokeCb(FPGA_Tx_PokeButtons);
    Style_RegisterOnUpdateCb(FPGA_Tx_WritePaletteStyle);
}

static void persist_storage_init(void)
{
    Settings_Initialize();
    Firmware_Initialize();
    SerialNum_Initialize();
    Button_RegisterCommands();

    const fnSettingApply_t fnApplySetting[kNumSettingKeys] = {
        [kSettingKey_FrameBlend]       = FrameBlend_ApplySetting,
        [kSettingKey_GBCColorTemp]     = GBCColorTemp_ApplySetting,
        [kSettingKey_ColorCorrectLCD]  = ColorCorrectLCD_ApplySetting,
        [kSettingKey_ColorCorrectUSB]  = ColorCorrectUSB_ApplySetting,
        [kSettingKey_PlayerNum]        = PlayerNum_ApplySetting,
        [kSettingKey_SilentMode]       = SilentMode_ApplySetting,
        [kSettingKey_Brightness]       = Brightness_ApplySetting,
        [kSettingKey_ScreenTransitCtl] = ScreenTransitCtl_ApplySetting,
        [kSettingKey_LynxStretch]      = LynxStretch_ApplySetting,
        [kSettingKey_StartUp]          = StartUp_ApplySetting,
        [kSettingKey_GameList]         = GameList_ApplySetting,
        [kSettingKey_MenuTheme]        = MenuThemeCtl_ApplySetting,
        [kSettingKey_LinkMode]         = LinkMode_ApplySetting,
        [kSettingKey_TradeGet]         = TradeChoice_ApplySetting,
        [kSettingKey_AAType]           = AAType_ApplySetting,
        [kSettingKey_DPadCtl]          = DPadCtl_ApplySetting,
        [kSettingKey_LowBattIconCtl]   = LowBattIconCtl_ApplySetting,
        [kSettingKey_PaletteStyleID]   = Style_ApplySetting,
        [kSettingKey_PCBackupMode]     = PCBackupMode_ApplySetting,
    };

    OSD_Result_t eResult;
    for(SettingKey_t k = kSettingKey_FirstKey; k < kNumSettingKeys; k++)
    {
        SettingValue_t Value = {
            .eType = kSettingDataType_U32,
            .U32 = 0,
        };

        const char* pSettingName = Settings_KeyToName(k);

        // Set up the data type eType for each key
        if ((eResult = Settings_RetrieveDefault(k, &Value)) != kOSD_Result_Ok)
        {
            ESP_LOGE(TAG, "Failed to setup %s with its default, err = %d", pSettingName, eResult);
            continue;
        }

        if ((eResult = Settings_Retrieve(k, &Value.U32)) != kOSD_Result_Ok)
        {
            ESP_LOGE(TAG, "Failed to load setting %s, err = %d. Using default value.", pSettingName, eResult);

            // Create the entry if not existent, or store the default
            if ((eResult = Settings_Update(k, Value.U32)) != kOSD_Result_Ok)
            {
                ESP_LOGE(TAG, "Failed to update setting %s on init, err = %d.", pSettingName, eResult);
            }
        }
        else
        {
            ESP_LOGI(TAG, "Setting loaded, %s = %lu", pSettingName, Value.U32);
        }

        // Send over the setting to the module
        if (fnApplySetting[k] != NULL)
        {
            if ((eResult = fnApplySetting[k](&Value)) != kOSD_Result_Ok)
            {
                ESP_LOGE(TAG, "Failed to apply setting %s to %lu, err = %d.", pSettingName, Value.U32, eResult);
            }
        }
    }
}

static esp_console_repl_t *pRepl = NULL;
static esp_console_repl_config_t ReplConfig = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
static esp_console_dev_uart_config_t ReplHWConfig = ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();

/* The box art the menu shows for a game (cart games: copied off the
 * cartridge; SD games: CHROMAGIC/ART), for the start-up loading card; NULL
 * when there is none. */
static uint8_t *LoadCardArt(const char *pRom)
{
    static const char kBackups[] = "/sdcard/CHROMAGIC/BACKUPS/";
    char Path[LAST_GAME_PATH_SIZE + 64];
    int Length = -1;
    if (CartStore_IsOwnGamePath(pRom))
        Length = snprintf(Path, sizeof(Path), "%s/%s.cma", CART_STORE_ART_ROOT, pRom + sizeof(CART_STORE_OWN_ROOT));
    else if (CartStore_IsCartPath(pRom))
        Length = snprintf(Path, sizeof(Path), "%s/%s.cma", CART_STORE_ART_ROOT, pRom + sizeof(CART_STORE_ROOT));
    else if (!strncmp(pRom, kBackups, sizeof(kBackups) - 1))
        Length = snprintf(Path, sizeof(Path), "/sdcard/CHROMAGIC/ART/%s.cma", pRom + sizeof(kBackups) - 1);
    if (Length < 0 || (size_t)Length >= sizeof(Path)) return NULL;
    sdmmc_card_t *pCard = NULL;
    if (SDCard_MountArt(&pCard) != ESP_OK) return NULL;
    /* The menu's 128x92 cover (CMAR v2); older 72x80 covers come back centred in it. */
    uint8_t *pArt = malloc(PREVIEW_BYTES);
    FILE *pFile = pArt ? fopen(Path, "rb") : NULL;
    const bool Ok = pFile && PanelArt_Read(pFile, pArt);
    if (pFile) fclose(pFile);
    (void)SDCard_Unmount(pCard);
    if (!Ok) { free(pArt); return NULL; }
    /* Magenta (0xF81F) is the overlay's see-through colour: nudge it, as the menu does. */
    for (unsigned I = 0; I < PREVIEW_BYTES; I += 2)
        if (pArt[I] == 0x1f && pArt[I + 1] == 0xf8) pArt[I] = 0x1e;
    return pArt;
}

/* Halcyon fast forward: the GB/GBC core reads UART 0x14; other cores ignore it. */
static bool FastForwardOnGbCore(void) { return CoreSwitch_IsCore(kCoreSystem_GB); }
static void FastForwardToFpga(bool On)
{
    const esp_err_t Result = FPGA_Tx_Turbo(On);
    printf("FAST_FORWARD %s result=%s\n", On ? "on" : "off", esp_err_to_name(Result));
}
/* UI task: the quick menu's Always, for the running game. */
static bool KeepSpeed(bool Always)
{
    char Path[LAST_GAME_PATH_SIZE];
    const esp_err_t Result = VirtualCart_ActiveRomPath(Path, sizeof(Path)) ? SpeedMemory_Keep(Path, Always) : ESP_ERR_INVALID_STATE;
    if (Result != ESP_OK) printf("SPEED keep_error=%s\n", esp_err_to_name(Result));
    return Result == ESP_OK;
}

void app_main(void)
{
    persist_storage_init();
    Mutex_Init();
    ESP_ERROR_CHECK(CartLink_Init());
    ESP_ERROR_CHECK(CartBackup_Init());
    ESP_ERROR_CHECK(CartStore_Init());
    ESP_ERROR_CHECK(RomBrowser_Init());
    if (RomBrowserWorker_Init() != ESP_OK)
        printf("ROM_BROWSER: low memory; artwork disabled, basic browser available\n");
    ESP_ERROR_CHECK(PCBackup_Init());

    // Set up the system management UART to/from the FPGA
    ESP_LOGI(TAG, "Initialize FPGA UART");
    const uart_config_t uart_config = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    uart_driver_install(UART_NUM_1, kFPGA_TxConsts_BufferSize, kFPGA_RxConsts_BufferSize, 0, NULL, 0);
    uart_param_config(UART_NUM_1, &uart_config);
    uart_set_pin(UART_NUM_1, PIN_NUM_UART_TO_FPGA, PIN_NUM_UART_FROM_FPGA, -1, -1);

    gpio_sleep_set_direction(PIN_NUM_UART_FROM_FPGA, GPIO_MODE_INPUT);
    gpio_sleep_set_pull_mode(PIN_NUM_UART_FROM_FPGA, GPIO_PULLUP_ONLY);

    // Task is created earlier than the others to apply the settings ASAP
    xTaskCreate(FPGA_TxTask, "fpga_tx_task", kFPGATxTask_StackDepth, NULL, kFPGATxTask_Priority, FPGA_GetTxTaskHandle());

    // Task is created early in order to recieve fast messages (e.g hotkey palette data)
    // These tasks are started in the "paused" state
    xTaskCreate(FPGA_RxTask, "fpga_rx_task", kFPGARxTask_StackDepth, NULL, kFPGARxTask_Priority, FPGA_GetRxTaskHandle());

    // Let the tasks run for a bit to transmit config data to the FPGA core
    const size_t kTransmitCfgCounts = 6;
    for(size_t i = 0; i < kTransmitCfgCounts; i++)
    {
        FPGA_Tx_SendAll();
        vTaskDelay( pdMS_TO_TICKS(10) );
    }

    ESP_LOGI(TAG, "Initialize SPI Master");

    spi_bus_config_t buscfg={
        .miso_io_num=PIN_NUM_QSPI_MISO,
        .mosi_io_num=PIN_NUM_QSPI_MOSI,
        .sclk_io_num=PIN_NUM_QSPI_CLK,
        .quadwp_io_num=PIN_NUM_QSPI_WP,
        .quadhd_io_num=PIN_NUM_QSPI_HD,
        .max_transfer_sz=(BYTESPERXFER*8)+46,
        .flags=SPICOMMON_BUSFLAG_QUAD | SPICOMMON_BUSFLAG_MASTER
    };
    spi_device_interface_config_t devcfg={
        .clock_speed_hz=40*1000*1000,           //Clock out at 40 MHz
        .input_delay_ns=13,
        .mode=0,                                //SPI mode 0
        .spics_io_num=PIN_NUM_QSPI_CS,
        .queue_size=NUMTRANS,
        .pre_cb=NULL,
        .flags=SPI_DEVICE_HALFDUPLEX,
        .cs_ena_pretrans=3,
        .cs_ena_posttrans=3,
        .command_bits=11,
        .address_bits=32,
        .dummy_bits=3,
        .post_cb=notify_lvgl_flush_ready
    };

    //Initialize the SPI bus
    esp_err_t ret=spi_bus_initialize(VSPI_HOST, &buscfg, SPI_DMA_CH_AUTO);
    ESP_ERROR_CHECK(ret);
    ret=spi_bus_add_device(VSPI_HOST, &devcfg, &spi);
    ESP_ERROR_CHECK(ret);
    ESP_ERROR_CHECK(CartBulk_Init(spi));
    /* Cartridge maintenance resets the game core. Do it before menu setup and
     * the two-second startup delay, not after a physical game has started. */
    printf("BOOT_RESUME early_check_ms=%lld\n", esp_timer_get_time()/1000);
    const BootResumeCartridge_t BootCartridge = BootResume_CheckCartridge();
    PCBackup_TransportReady();

    ESP_LOGI(TAG, "Initialize LVGL library");
    lv_init();
    // alloc draw buffers used by LVGL
    // it's recommended to choose the size of the draw buffer(s) to be at least 1/10 screen sized
    lv_color_t *buf1 = (lv_color_t*)&buffy;
    assert(buf1);
    lv_disp_draw_buf_init(&disp_buf, buf1, NULL, kOSD_NumPixels);

    ESP_LOGI(TAG, "Register display driver to LVGL");
    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res = kOSD_Width_px;
    disp_drv.ver_res = kOSD_Height_px;
    disp_drv.direct_mode = 1;
    disp_drv.full_refresh = 1;
    disp_drv.flush_cb = example_lvgl_flush_cb;
    disp_drv.draw_buf = &disp_buf;
    disp = lv_disp_drv_register(&disp_drv);

    //Configuration is completed.

    ESP_LOGI(TAG, "Install LVGL tick timer");
    // ESP timer periods are microseconds; LVGL ticks are milliseconds.
    const esp_timer_create_args_t lvgl_tick_timer_args = {
        .callback = &lvgl_tick,
        .name = "lvgl_tick"
    };
    esp_timer_handle_t lvgl_tick_timer = NULL;
    ESP_ERROR_CHECK(esp_timer_create(&lvgl_tick_timer_args, &lvgl_tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(lvgl_tick_timer, kLVGL_TickPeriod_us));

    ESP_LOGI(TAG, "Display LVGL animation");
    lv_obj_t *scr = lv_disp_get_scr_act(disp);

    /* Custom Game Boy palettes (.pal files in CHROMAGIC/PALETTES) before the palette menu is built. */
    {
        sdmmc_card_t *pPalCard = NULL;
        if (SDCard_MountPhysical(&pPalCard) == ESP_OK)
        {
            const unsigned Palettes = CustomPal_LoadDir(CUSTOM_PALETTE_DIR);
            (void)SDCard_Unmount(pPalCard);
            if (Palettes) printf("CUSTOM_PALETTES count=%u\n", Palettes);
        }
    }
    OSD_Initialize();
    OSD_Default_Init(scr);
#ifdef CONFIG_CHROMAGIC_WIFI_FILES
    WifiFiles_Init();
    WifiLink_Init();
    TradePartner_Init();
#endif
    register_update_callbacks();
    Style_ReapplySaved();

    Gfx_Start(scr);

    /* Before the LVGL task starts drawing into buffy. */
    const bool IntroPlayed = BootResume_PlayIntro(&BootCartridge, (uint16_t *)buffy, intro_present);
    /* A core switch carrying a game keeps the hold until BootResume_Run
     * knows whether a cartridge game is staged next (no flash of its game). */
    /* While the cartridge is still held: a cart's own game switched off while
     * played from memory gets its save back on the chip, and box art missing
     * on this storage is copied off the cartridge. */
    CartStore_BootSync();
    if (!CoreSwitch_HasPending()) BootResume_ReleaseCartridge();
    /* A start-up that continues a core switch shows the game being loaded
     * instead of each core's blank screen (still before the LVGL task). */
    if (!IntroPlayed)
    {
        char SwitchPath[LAST_GAME_PATH_SIZE], SwitchTitle[48];
        if (CoreSwitch_PeekPending(SwitchPath, sizeof(SwitchPath)))
        {
            const char *pName = strrchr(SwitchPath, '/');
            RomTitle_Make(pName ? pName + 1 : SwitchPath, false, SwitchTitle, sizeof(SwitchTitle));
            Gfx_ShowCard(SwitchTitle, LoadCardArt(SwitchPath));
            if (!BootResume_ShowSwitchCard(Gfx_HideCard)) Gfx_HideCard();
        }
    }

    xTaskCreatePinnedToCore(lvglTimerTask, "lvgl Timer", kTimerTask_StackDepth, NULL, 4, NULL, 1);

    // Prompt to be printed before each line.
    ReplConfig.prompt = "mcu> ";
    ReplConfig.max_cmdline_length = 1024;

    ReplHWConfig.rx_gpio_num = GPIO_NUM_35;
    ReplHWConfig.tx_gpio_num = GPIO_NUM_36;
    ReplHWConfig.baud_rate = PCBackup_GetConsoleBaud();

    ESP_ERROR_CHECK(esp_console_new_repl_uart(&ReplHWConfig, &ReplConfig, &pRepl));
    ESP_ERROR_CHECK(PCBackup_ConfigureConsoleInput());
    esp_console_register_help_command();
    ESP_ERROR_CHECK(SDCard_RegisterConsoleCommand());
    ESP_ERROR_CHECK(FPGA_Rx_RegisterConsoleCommand());
    ESP_ERROR_CHECK(CartBulk_RegisterConsoleCommand());
    ESP_ERROR_CHECK(CartBackup_RegisterConsoleCommand());
    ESP_ERROR_CHECK(CartStore_RegisterConsoleCommands());
    ESP_ERROR_CHECK(VirtualCart_RegisterConsoleCommands());
    ESP_ERROR_CHECK(NativeStateControl_Init());
    FastForwardUI_Register(FastForwardOnGbCore, FastForwardToFpga, KeepSpeed);
    ESP_ERROR_CHECK(PCBackup_RegisterConsoleCommand());
    ESP_ERROR_CHECK(PCConnect_RegisterConsoleCommands());
    DiagLog_RegisterConsoleCommand();
    BattLog_RegisterConsoleCommand();
    BattLog_Init();
#ifdef CONFIG_CHROMAGIC_WIFI_FILES
    WifiFiles_RegisterConsoleCommands();
    WifiLink_RegisterConsoleCommands();
    TradePartner_RegisterConsoleCommands();
#endif
    // All commands must be registered prior to starting the REPL
    ESP_ERROR_CHECK(esp_console_start_repl(pRepl));
    PCBackup_ConsoleReady();

    if (!IntroPlayed) vTaskDelay( pdMS_TO_TICKS(2000) ); /* the intro already covered it */
    xTaskCreate(PwrMgr_Task, "pwr_mgr_task", kSleepTask_StackDepth, NULL, kSleepTask_Priority, NULL);
    BootResume_Run(&BootCartridge);
}
