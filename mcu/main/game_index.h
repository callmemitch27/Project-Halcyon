#pragma once
/* Halcyon: reads the installer's game index (CHROMAGIC/INDEX/<SYSTEM>.TXT,
 * format in docs/game-browser.md), so a folder of thousands of games opens as
 * one list without holding their names in memory. What stays in memory is one
 * file offset per 32 lines, the start of each letter, 2 bytes per listed game
 * when the list is not simply every line of the file, and a window of names
 * around the selection. Every call that reads the file needs the SD card
 * mounted. No locking: the browser worker is the only caller that changes it. */
#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct GameIndex GameIndex_t;

/* Fingerprint of the games on the card: how many, and the sum of their path
 * hashes. Equal sums mean the index lists exactly these games. */
typedef struct { uint32_t Count, Hashes; } GameSum_t;
void GameSum_Add(GameSum_t *pSum, const char *pRelativePath);

/* Subfolder levels below the system folder that are listed and searched. */
enum { kGameIndexDepth = 2 };
enum { kGameWindow = 48 };
static const size_t kNoGame = (size_t)-1;

/* Names for kGameWindow rows: paths below the system folder. */
typedef struct {
    size_t First, Count;
    unsigned View;                 /* rom_browser.c: the list these rows belong to */
    char *pPaths[kGameWindow];
    bool Favorite[kGameWindow];
} GameWindow_t;

/* Opens pFile when it is a complete version 1 index for pSystem that lists
 * exactly the games in *pCard; ESP_ERR_NOT_FOUND without one,
 * ESP_ERR_INVALID_VERSION when it does not fit, ESP_ERR_NO_MEM when memory is
 * short. The list is the games directly in the folder. *pRow is the row of
 * pSelected (a path below the system folder, may be NULL), or kNoGame. */
esp_err_t GameIndex_Open(const char *pFile, const char *pSystem, const GameSum_t *pCard,
                         const char *pSelected, GameIndex_t **ppIndex, size_t *pRow);
void GameIndex_Close(GameIndex_t *pIndex);
/* Rows in the list now shown. */
size_t GameIndex_Rows(const GameIndex_t *pIndex);

/* Keep says whether a game (path below the system folder, kRomFlag... flags) is
 * shown, from subfolders too; a non-zero *pKey puts it first, larger keys
 * before smaller. Keep NULL is the folder's own list again (no SD access).
 * *pRow follows the selected game, kNoGame when it is not shown. On failure
 * the folder's own list is back. */
typedef bool (*GameIndex_Keep)(const char *pPath, unsigned Flags, uint32_t *pKey, void *pArg);
esp_err_t GameIndex_SetView(GameIndex_t *pIndex, GameIndex_Keep Keep, void *pArg, size_t *pRow);

/* The names around Row in a new window; free with GameWindow_Free. */
esp_err_t GameIndex_Names(const GameIndex_t *pIndex, size_t Row, GameWindow_t **ppWindow);
void GameWindow_Free(GameWindow_t *pWindow);

/* First row of the next (Direction > 0) or previous letter, wrapping; from a
 * folder (Row kNoGame) the first or last letter. No SD access. */
size_t GameIndex_Jump(const GameIndex_t *pIndex, size_t Row, int Direction);
