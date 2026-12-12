#include "play_counts.h"

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef PLAY_COUNTS_FILE
#define PLAY_COUNTS_FILE "/sdcard/CHROMAGIC/PLAYS.BIN"
#endif

enum { kChunk = 16 };   /* records per fread: 192 bytes of stack */

esp_err_t PlayCounts_Record(const char *Path)
{
    if (!Path || !*Path) return ESP_ERR_INVALID_ARG;
    const uint32_t Hash = RomView_Hash(Path, (size_t)-1);
    FILE *pFile = fopen(PLAY_COUNTS_FILE, "r+b");
    if (!pFile && errno == ENOENT) pFile = fopen(PLAY_COUNTS_FILE, "w+b");   /* any other error must not empty it */
    if (!pFile) return ESP_FAIL;
    uint8_t Chunk[kChunk * kRomPlayRecordSize];
    RomPlay_t Found = {0};
    long FoundAt = -1, OldestAt = 0;
    uint32_t Latest = 0, Oldest = UINT32_MAX;
    size_t Records = 0, Read;
    /* One pass: this game's record, the latest sequence number, the oldest record. */
    while (Records < kRomPlaysMax && (Read = fread(Chunk, kRomPlayRecordSize, kChunk, pFile)) > 0) {
        for (size_t I = 0; I < Read && Records < kRomPlaysMax; ++I, ++Records) {
            RomPlay_t Play;
            RomView_DecodePlay(Chunk + I * kRomPlayRecordSize, &Play);
            if (Play.Sequence > Latest) Latest = Play.Sequence;
            if (Play.Hash == Hash && FoundAt < 0) { Found = Play; FoundAt = (long)Records; }
            if (Play.Sequence < Oldest) { Oldest = Play.Sequence; OldestAt = (long)Records; }
        }
    }
    esp_err_t Result = ferror(pFile) ? ESP_FAIL : ESP_OK;
    RomPlay_t Play = {.Hash = Hash, .Count = 1, .Sequence = Latest < UINT32_MAX ? Latest + 1 : Latest};
    long At = (long)Records;   /* append; a torn last record is overwritten */
    if (FoundAt >= 0) { At = FoundAt; Play.Count = Found.Count < UINT32_MAX ? Found.Count + 1 : Found.Count; }
    else if (Records >= kRomPlaysMax) At = OldestAt;
    uint8_t Record[kRomPlayRecordSize];
    RomView_EncodePlay(&Play, Record);
    if (Result == ESP_OK && (fseek(pFile, At * kRomPlayRecordSize, SEEK_SET) ||
                             fwrite(Record, sizeof(Record), 1, pFile) != 1)) Result = ESP_FAIL;
    if (fclose(pFile) && Result == ESP_OK) Result = ESP_FAIL;
    return Result;
}

uint32_t PlayCounts_Of(const char *Path)
{
    FILE *pFile = Path ? fopen(PLAY_COUNTS_FILE, "rb") : NULL;
    if (!pFile) return 0;
    const uint32_t Hash = RomView_Hash(Path, (size_t)-1);
    uint8_t Chunk[kChunk * kRomPlayRecordSize];
    uint32_t Count = 0;
    bool Found = false;
    for (size_t Records = 0, Read; !Found && Records < kRomPlaysMax && (Read = fread(Chunk, kRomPlayRecordSize, kChunk, pFile)) > 0; Records += Read)
        for (size_t I = 0; I < Read && !Found; ++I) {
            RomPlay_t Play;
            RomView_DecodePlay(Chunk + I * kRomPlayRecordSize, &Play);
            if ((Found = Play.Hash == Hash)) Count = Play.Count;
        }
    fclose(pFile);
    return Count;
}

static int CompareKeys(const void *pLeft, const void *pRight)
{
    const uint32_t A = ((const PlayKey_t *)pLeft)->Hash, B = ((const PlayKey_t *)pRight)->Hash;
    return A < B ? -1 : A > B;
}

size_t PlayCounts_Load(RomSort_t Sort, PlayKey_t **ppKeys)
{
    *ppKeys = NULL;
    FILE *pFile = fopen(PLAY_COUNTS_FILE, "rb");
    if (!pFile) return 0;
    long Size = 0;
    if (!fseek(pFile, 0, SEEK_END)) Size = ftell(pFile);
    size_t Total = Size > 0 ? (size_t)Size / kRomPlayRecordSize : 0;
    if (Total > kRomPlaysMax) Total = kRomPlaysMax;
    PlayKey_t *pKeys = Total && !fseek(pFile, 0, SEEK_SET) ? malloc(Total * sizeof(*pKeys)) : NULL;
    size_t Count = 0, Read;
    uint8_t Chunk[kChunk * kRomPlayRecordSize];
    while (pKeys && Count < Total && (Read = fread(Chunk, kRomPlayRecordSize, kChunk, pFile)) > 0) {
        for (size_t I = 0; I < Read && Count < Total; ++I) {
            RomPlay_t Play;
            RomView_DecodePlay(Chunk + I * kRomPlayRecordSize, &Play);
            const uint32_t Key = RomView_PlayKey(&Play, Sort);
            if (Key) pKeys[Count++] = (PlayKey_t){.Hash = Play.Hash, .Key = Key};
        }
    }
    fclose(pFile);
    if (!Count) { free(pKeys); return 0; }
    qsort(pKeys, Count, sizeof(*pKeys), CompareKeys);
    *ppKeys = pKeys;
    return Count;
}

uint32_t PlayCounts_Find(const PlayKey_t *pKeys, size_t Count, uint32_t Hash)
{
    const PlayKey_t Wanted = {.Hash = Hash};
    const PlayKey_t *pFound = pKeys && Count ? bsearch(&Wanted, pKeys, Count, sizeof(*pKeys), CompareKeys) : NULL;
    return pFound ? pFound->Key : 0;
}
