#include "fw.h"

#include "osd_shared.h"
#include "lvgl.h"
#include "esp_log.h"

#if defined(ESP_PLATFORM)
#include "esp_console.h"
#include "esp_app_desc.h"
#endif

#ifndef CONFIG_CHROMATIC_FW_VER_STR
#error "The top-level Chromatic firmware version string must be defined."
#endif

enum { kMaxVerLen = 32 };

typedef struct Firmware {
    char ChromaticFWVerStr[kMaxVerLen];
    char AppFWVerStr[kMaxVerLen];
    char FPGAVerStr[kMaxVerLen];
    uint8_t FPGAVersionMajor;       // 0 means unknown or not supported by the connected FPGA
    uint8_t FPGAVersionMinor;       // 0 means unknown or not supported by the connected FPGA
    uint8_t FPGA_IsDebugBuild;      // 0 means unknown or not supported by the connected FPGA
} Firmware_t;

static Firmware_t _Ctx;
static const char* TAG = "fw";

#if defined(ESP_PLATFORM)
/* The fwversion "chromatic" value, when it differs from the name on Status.
 * PC apps such as ChroMagician recognise ChroMagic firmware by it. */
#ifdef CONFIG_CHROMATIC_FW_ID_STR
static const char kFirmwareIdStr[] = CONFIG_CHROMATIC_FW_ID_STR;
#else
static const char kFirmwareIdStr[] = "";
#endif

static int version_command(int argc, char **argv);
static OSD_Result_t register_version_dump(void);
#endif

const char *Firmware_MCUVersion(void) { return _Ctx.AppFWVerStr; }
const char *Firmware_ChromaticVersion(void) { return _Ctx.ChromaticFWVerStr; }
const char *Firmware_FPGAVersion(void)
{
    if (!Firmware_HasFPGAVersion()) return "Not known yet";
    lv_snprintf(_Ctx.FPGAVerStr, sizeof(_Ctx.FPGAVerStr), "v%u.%u%s", _Ctx.FPGAVersionMajor,
                _Ctx.FPGAVersionMinor, _Ctx.FPGA_IsDebugBuild ? " (dbg)" : "");
    return _Ctx.FPGAVerStr;
}

bool Firmware_HasFPGAVersion(void)
{
    return _Ctx.FPGAVersionMajor != 0;
}

void Firmware_SetFPGAVersion(uint8_t VersionMajor, uint8_t VersionMinor, uint8_t IsDebug)
{
    _Ctx.FPGAVersionMajor = VersionMajor;
    _Ctx.FPGAVersionMinor = VersionMinor;
    _Ctx.FPGA_IsDebugBuild = IsDebug;
}

OSD_Result_t Firmware_Initialize(void)
{
    OSD_Result_t eResult = kOSD_Result_Ok;

#if defined(ESP_PLATFORM)
    const esp_app_desc_t* pDesc = esp_app_get_description();
    lv_snprintf(_Ctx.AppFWVerStr, sizeof(_Ctx.AppFWVerStr), "v%s", pDesc->version);
    lv_snprintf(_Ctx.ChromaticFWVerStr, sizeof(_Ctx.ChromaticFWVerStr), "%s", CONFIG_CHROMATIC_FW_VER_STR);
    eResult = register_version_dump();
#else
    lv_snprintf(_Ctx.AppFWVerStr, sizeof(_Ctx.AppFWVerStr), "v%s", "1.00-SIM");
    lv_snprintf(_Ctx.ChromaticFWVerStr, sizeof(_Ctx.ChromaticFWVerStr), "%s", CONFIG_CHROMATIC_FW_VER_STR);
#endif

    return eResult;
}

#if defined(ESP_PLATFORM)
/* The web ChroMagician asks "connect status" and "fwversion" in turn and
 * takes any JSON with "mcu" for stock firmware, so the connect module
 * prints its STATUS record first (main/pc_connect.c). */
__attribute__((weak)) void Firmware_ReportConnectStatus(void) {}

static int version_command(int argc, char **argv)
{
    Firmware_ReportConnectStatus();
    const esp_app_desc_t* pDesc = esp_app_get_description();
    lv_snprintf(_Ctx.AppFWVerStr, sizeof(_Ctx.AppFWVerStr), "v%s", pDesc->version);

    printf(
        "{ \"mcu\": \"%s\", \"fpga\": \"%d.%d\", \"chromatic\": \"%s\" }\r\n",
        _Ctx.AppFWVerStr,
        _Ctx.FPGAVersionMajor,
        _Ctx.FPGAVersionMinor,
        kFirmwareIdStr[0] ? kFirmwareIdStr : _Ctx.ChromaticFWVerStr
    );

    return 0;
}

static OSD_Result_t register_version_dump(void)
{
    esp_console_cmd_t command = {
        .command = "fwversion",
        .help = "Print the device version information",
        .func = &version_command,
        .argtable = NULL,
    };

    esp_err_t err;
    if ((err = esp_console_cmd_register(&command)) != ESP_OK)
    {
        ESP_LOGE(TAG, "Registering 'version' command failed: %s", esp_err_to_name(err));
        return kOSD_Result_Err_CmdRegFailed;
    }

    return kOSD_Result_Ok;
}
#endif
