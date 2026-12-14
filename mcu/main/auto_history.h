#pragma once
/* Halcyon: the auto saves before the latest. The latest stays beside its game
 * ("<rom>.state3"); up to four older ones are in a small folder per game,
 * CHROMAGIC/AUTOSAVE/<path hash>/1.state to 4.state, in no order: the number in
 * each file's stamp tells which is newer. The SD card must be mounted. */
#include "esp_err.h"
#include "state_file.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { kAutoHistoryFiles = 4, kAutoHistoryMax = kAutoHistoryFiles + 1, kAutoHistoryPathSize = 64 };
/* File: 0 is the latest, 1 to 4 the older ones. */
typedef struct { uint8_t File; StateFileStamp_t Stamp; } AutoHistoryItem_t;
/* Those with a sound header, the latest first, then the newest. Twin: an older file
 * (0: none) that is the very same save as the latest. FatFs writes the new name
 * before it removes the old one, so a power cut during a move leaves two names for
 * one file. InUse: a bit per older file that is there but could not be read. */
typedef struct { uint8_t Count, Twin, InUse; AutoHistoryItem_t Items[kAutoHistoryMax]; } AutoHistory_t;

/* Where older file 1 to 4 of the game at Rom is; false when File is out of range. */
bool AutoHistory_Path(const char *Rom, unsigned File, char Path[kAutoHistoryPathSize]);
void AutoHistory_List(const char *Rom, const char *Latest, const StateFileGame_t *Game, AutoHistory_t *pList);
/* The number for the next auto save. */
uint32_t AutoHistory_NextOrder(const AutoHistory_t *pList);
/* A new auto save is complete and ready to take Latest's place: move Latest to the
 * older ones, over the oldest when there are four. A damaged one is left to be replaced. */
esp_err_t AutoHistory_Keep(const char *Rom, const char *Latest, const AutoHistory_t *pList);
/* Card full: deletes the oldest of the older ones. False when there is none. */
bool AutoHistory_DropOldest(const char *Rom, AutoHistory_t *pList);
/* Latest is missing (a power cut or an error while it was replaced): the new one in
 * Temp takes its place if it is complete, else the newest older one. Temp may be NULL. */
bool AutoHistory_Recover(const char *Rom, const char *Latest, const char *Temp, const StateFileGame_t *Game);
