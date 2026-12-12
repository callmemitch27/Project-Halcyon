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

/* Where older file 1 to 4 of the game at Rom is; false when File is out of range. */
bool AutoHistory_Path(const char *Rom, unsigned File, char Path[kAutoHistoryPathSize]);
/* The auto saves of this game with a sound header, newest first. */
unsigned AutoHistory_List(const char *Rom, const char *Latest, const StateFileGame_t *Game, AutoHistoryItem_t Items[kAutoHistoryMax]);
/* The number for the next auto save. */
uint32_t AutoHistory_NextOrder(const AutoHistoryItem_t *Items, unsigned Count);
/* A new auto save is ready to take Latest's place: move Latest to the older ones,
 * over the oldest when there are four. A damaged one is left to be replaced. */
esp_err_t AutoHistory_Keep(const char *Rom, const char *Latest, const AutoHistoryItem_t *Items, unsigned Count);
/* Latest is missing (a power cut during Keep): puts the newest older one in its place. */
bool AutoHistory_Recover(const char *Rom, const char *Latest, const StateFileGame_t *Game);
