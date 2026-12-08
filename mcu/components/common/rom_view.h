#pragma once
/* Halcyon: pure helpers for the game browser's search, filters and favourites.
 * No SD access here, so everything is host-tested. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    kRomFilterAll,
    kRomFilterFavorites,
    kRomFilterSaves,
    kRomFilterCheats,
    kRomFilterCount
} RomFilter_t;

enum { kRomQuerySize = 24, kRomFavoritesMax = 16 * 1024 };

/* Short label for the options panel: ALL, FAVOURITES, HAS SAVES, HAS CHEATS. */
const char *RomView_FilterName(RomFilter_t Filter);

/* FNV-1a over the lower-cased text, first Length bytes (or to the NUL). FAT is
 * case-insensitive, so "Game.SAV" and "game.sav" hash alike. */
uint32_t RomView_Hash(const char *Text, size_t Length);

/* Sorted hash sets for membership tests over a whole folder in one pass. */
void RomView_SortHashes(uint32_t *Hashes, size_t Count);
bool RomView_HasHash(const uint32_t *Hashes, size_t Count, uint32_t Hash);

/* Every space-separated word of Query appears in Title, ignoring case.
 * An empty query matches everything. */
bool RomView_Matches(const char *Title, const char *Query);

/* Favourites file: one absolute ROM path per line ("\n" or "\r\n").
 * Collects the hash of every path into Hashes (up to Max); returns the count. */
size_t RomView_FavoriteHashes(const char *Text, size_t Length, uint32_t *Hashes, size_t Max);
/* Adds Path when absent, removes every copy when present. Text holds Length
 * bytes in a buffer of Capacity. Returns 1 if added, 0 if removed, -1 if the
 * result would not fit (Text unchanged). */
int RomView_ToggleFavorite(char *Text, size_t *Length, size_t Capacity, const char *Path);
/* The paths in Text that start with Prefix, in file order: calls Visit for each
 * (not NUL-terminated: Path, PathLength). Returns how many matched. */
size_t RomView_EachFavorite(const char *Text, size_t Length, const char *Prefix,
                            void (*Visit)(const char *Path, size_t PathLength, void *Arg), void *Arg);

/* "name.gb" -> length of "name" (up to the last dot; whole length if none). */
size_t RomView_StemLength(const char *Name);
