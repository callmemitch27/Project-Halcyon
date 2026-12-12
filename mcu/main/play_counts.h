#pragma once
/* Halcyon: how often and how recently each game was started, for the game
 * browser's "last played" and "most played" sorts. One small file on the SD
 * card (format in rom_view.h); the SD card must already be mounted. */
#include "esp_err.h"
#include "rom_view.h"
#include <stddef.h>
#include <stdint.h>

typedef struct { uint32_t Hash, Key; } PlayKey_t;

/* Counts one start of the game at Path (full path). Updates its record in
 * place, appends a new one, or, with the file full, reuses the record of the
 * game started longest ago. Writes 12 bytes; no heap use. */
esp_err_t PlayCounts_Record(const char *Path);
/* How often the game at Path was started; 0 without a record. No heap use. */
uint32_t PlayCounts_Of(const char *Path);
/* The sort key of every played game, sorted by hash, in a new array sized to
 * the file (at most kRomPlaysMax entries, 8 bytes each). *ppKeys is NULL and
 * the count 0 when nothing was played or memory is short. Caller frees. */
size_t PlayCounts_Load(RomSort_t Sort, PlayKey_t **ppKeys);
/* The key for Hash in a sorted array from PlayCounts_Load; 0 if absent. */
uint32_t PlayCounts_Find(const PlayKey_t *pKeys, size_t Count, uint32_t Hash);
