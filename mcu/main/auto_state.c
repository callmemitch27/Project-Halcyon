#include "auto_state.h"
#include "last_game.h"
#include "virtual_cart.h"
#include "native_state_control.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

static const char Namespace[] = "auto_state";

static esp_err_t Put(const char *Key, const char *Value)
{
    nvs_handle_t H;
    esp_err_t R = nvs_open(Namespace, NVS_READWRITE, &H);
    if (R != ESP_OK) return R;
    if (Value) {
        char Old[LAST_GAME_PATH_SIZE]; size_t Size = sizeof(Old);
        /* The same value again does not wear flash with a write. */
        if (nvs_get_str(H, Key, Old, &Size) == ESP_OK && !strcmp(Old, Value)) { nvs_close(H); return ESP_OK; }
        R = nvs_set_str(H, Key, Value);
    } else {
        R = nvs_erase_key(H, Key);
        if (R == ESP_ERR_NVS_NOT_FOUND) R = ESP_OK;
    }
    if (R == ESP_OK) R = nvs_commit(H);
    nvs_close(H);
    return R;
}

static bool Get(const char *Key, char *Value, size_t Size)
{
    nvs_handle_t H;
    if (!Value || !Size || nvs_open(Namespace, NVS_READONLY, &H) != ESP_OK) return false;
    const bool Found = nvs_get_str(H, Key, Value, &Size) == ESP_OK;
    nvs_close(H);
    if (!Found) Value[0] = '\0';
    return Found && Value[0];
}

esp_err_t AutoState_Save(void)
{
    char Path[LAST_GAME_PATH_SIZE];
    if (!VirtualCart_ActiveRomPath(Path, sizeof(Path))) return ESP_ERR_INVALID_STATE;
    bool Supported = false, Uncertain = false; uint8_t Mask = 0; uint32_t Session = 0;
    esp_err_t R = ESP_ERR_NOT_FINISHED;
    /* Busy while the game's own save is being written: wait for it (up to 3 s). */
    for (unsigned Try = 0; Try < 60 && (R = VirtualCart_NativeSlotInfo(&Supported, &Mask, &Uncertain, &Session)) == ESP_ERR_NOT_FINISHED; ++Try)
        vTaskDelay(pdMS_TO_TICKS(50));
    if (R != ESP_OK || !Supported || Uncertain || !Session) {
        printf("AUTO_STATE skip info=%s supported=%u uncertain=%u session=%lu\n", esp_err_to_name(R),
               Supported ? 1u : 0u, Uncertain ? 1u : 0u, (unsigned long)Session);
        return R != ESP_OK ? R : ESP_ERR_NOT_SUPPORTED;
    }
    /* The core may be mid-frame or another state action may be finishing: retry briefly. */
    for (unsigned Try = 0; Try < 15; ++Try) {
        R = VirtualCart_StateCaptureSlot(false, kAutoStateSlot, Session);
        if (R != ESP_ERR_INVALID_STATE && R != ESP_ERR_TIMEOUT) break;
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    /* Kept only in the FPGA (SD write failed) does not survive leaving the game. */
    if (R == ESP_OK && VirtualCart_LastStateSdFailed()) R = ESP_FAIL;
    printf("AUTO_STATE save=%s path=\"%s\"\n", esp_err_to_name(R), Path);
    if (R == ESP_OK) (void)Put("saved", Path);
    return R;
}

bool AutoState_Has(const char *Path)
{
    char Saved[LAST_GAME_PATH_SIZE];
    return Path && Get("saved", Saved, sizeof(Saved)) && !strcmp(Saved, Path);
}

esp_err_t AutoState_SetPendingLoad(const char *Path)
{
    esp_err_t R = Put("load", Path);
    if (R == ESP_OK) NativeStateControl_ArmAutoLoad(Path);
    return R;
}
bool AutoState_GetPendingLoad(char *Path, size_t Size) { return Get("load", Path, Size); }
void AutoState_ClearPendingLoad(void)
{
    char Path[LAST_GAME_PATH_SIZE];
    NativeStateControl_ArmAutoLoad(NULL);
    if (Get("load", Path, sizeof(Path))) (void)Put("load", NULL);
}
