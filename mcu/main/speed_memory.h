#pragma once
/* Halcyon: the games whose 2x speed is set to Always. One list of path hashes in the
 * settings memory (NVS namespace "speed"), so it needs no SD card while a game runs.
 * A game that is renamed or moved starts at normal speed again. */
#include "esp_err.h"
#include <stdbool.h>

enum { SPEED_MEMORY_MAX = 256 };   /* 1 KB */
bool SpeedMemory_Always(const char *Path);
/* Writes only when it changes. ESP_ERR_NO_MEM: the list is full. */
esp_err_t SpeedMemory_Keep(const char *Path, bool Always);
