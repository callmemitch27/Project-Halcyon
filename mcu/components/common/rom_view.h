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
    kRomFilterTranslations,
    kRomFilterUnlicensed,
    kRomFilterCount
} RomFilter_t;

/* Order of a game list: by title (the default), most recently started first,
 * or most often started first. Games never started follow, by title. */
typedef enum {
    kRomSortName,
    kRomSortLast,
    kRomSortMost,
    kRomSortCount
} RomSort_t;

/* What a game's path says about it (RomView_PathFlags). */
enum { kRomFlagTranslation = 1, kRomFlagUnlicensed = 2 };

enum { kRomQuerySize = 24, kRomFavoritesMax = 16 * 1024 };

/* Short label for the options panel: ALL, FAVOURITES, HAS SAVES, HAS CHEATS,
 * TRANSLATED, UNLICENSED. */
const char *RomView_FilterName(RomFilter_t Filter);
/* NAME, LAST PLAYED, MOST PLAYED. */
const char *RomView_SortName(RomSort_t Sort);

/* kRomFlagTranslation when a folder on the path names translations ("Fan
 * Translations", "Translated") or the file name carries a translation tag
 * ("[T+Eng]", "[T-Fre]", "(Translated)", "(Fan Translation)");
 * kRomFlagUnlicensed when a folder is "Unlicensed" (or "Unl") or the file name
 * carries "(Unl)" / "(Unlicensed)". Only tags in () or [] count, so a title
 * such as "Lost in Translation" is not flagged. */
unsigned RomView_PathFlags(const char *Path);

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

/* Play counts (CHROMAGIC/PLAYS.BIN): fixed 12-byte records, little endian:
 * path hash (RomView_Hash of the full path), times started, and a sequence
 * number that grows with every start (the latest start has the largest). */
enum { kRomPlayRecordSize = 12, kRomPlaysMax = 256 };
typedef struct { uint32_t Hash, Count, Sequence; } RomPlay_t;
void RomView_EncodePlay(const RomPlay_t *Play, uint8_t Out[kRomPlayRecordSize]);
void RomView_DecodePlay(const uint8_t In[kRomPlayRecordSize], RomPlay_t *Play);
/* The sort key of a play record: the sequence for kRomSortLast, the count for
 * kRomSortMost; 0 (never played) otherwise. Larger sorts first. */
uint32_t RomView_PlayKey(const RomPlay_t *Play, RomSort_t Sort);
