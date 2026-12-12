#pragma once

#include "esp_err.h"
#include "ui_nav.h"

#include <stdbool.h>
#include <stdint.h>

typedef esp_err_t (*CartBackupStartCallback_t)(void);
void CartBackupUI_RegisterStartCallback(CartBackupStartCallback_t Callback);

/* From the backup's task. */
void CartBackupUI_SetProgress(uint8_t Percent, const char *pStage);
void CartBackupUI_SetComplete(const char *pPath);
void CartBackupUI_SetError(const char *pError);
bool CartBackupUI_IsRunning(void);

/* Copies the cartridge to the SD card. Nothing leaves it while that runs. */
extern const UiScreen_t CartBackupUI;
