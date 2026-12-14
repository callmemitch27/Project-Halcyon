#include "play_time.h"

#include "rom_view.h"
#include <errno.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>

#ifndef PLAY_TIME_FILE
#define PLAY_TIME_FILE "/sdcard/CHROMAGIC/PLAYTIME.BIN"
#endif
#ifndef PLAY_TIME_GAMES
#define PLAY_TIME_GAMES 4096
#endif

/* Longest step counted: a longer gap means the caller was held up, not played. */
enum { kMaxStepMs = 1000, kRecord = 8, kChunk = 16 };

static atomic_uint Counted;   /* ms */
static uint32_t LastMs;
static bool WasPlaying;

void PlayTime_Reset(void) { atomic_store(&Counted, 0); }

void PlayTime_Tick(uint32_t NowMs, bool Playing)
{
    const uint32_t Step = NowMs - LastMs;
    if (Playing && WasPlaying) atomic_fetch_add(&Counted, Step < kMaxStepMs ? Step : kMaxStepMs);
    LastMs = NowMs;
    WasPlaying = Playing;
}

static uint32_t Get32(const uint8_t *P) { return P[0] | (uint32_t)P[1] << 8 | (uint32_t)P[2] << 16 | (uint32_t)P[3] << 24; }
static void Put32(uint8_t *P, uint32_t V) { for (unsigned I = 0; I < 4; ++I) P[I] = (uint8_t)(V >> (8 * I)); }

/* Records of a path hash and seconds, in no order. */
esp_err_t PlayTime_Flush(const char *Path, uint32_t *Total)
{
    *Total = 0;
    if (!Path || !*Path) return ESP_ERR_INVALID_ARG;
    const uint32_t Hash = RomView_Hash(Path, (size_t)-1), Add = atomic_load(&Counted) / 1000;
    FILE *pFile = fopen(PLAY_TIME_FILE, "r+b");
    if (!pFile && errno == ENOENT) pFile = fopen(PLAY_TIME_FILE, "w+b");   /* any other error must not empty it */
    if (!pFile) return ESP_FAIL;
    uint8_t Chunk[kChunk * kRecord];
    uint32_t Seconds = 0, Least = UINT32_MAX;
    long Records = 0, At = -1, LeastAt = 0;
    size_t Read;
    while (At < 0 && Records < PLAY_TIME_GAMES && (Read = fread(Chunk, kRecord, kChunk, pFile)) > 0)
        for (size_t I = 0; I < Read && At < 0; ++I, ++Records) {
            const uint32_t Value = Get32(Chunk + I * kRecord + 4);
            if (Get32(Chunk + I * kRecord) == Hash) { At = Records; Seconds = Value; }
            else if (Value < Least) { Least = Value; LeastAt = Records; }
        }
    esp_err_t Result = ferror(pFile) ? ESP_FAIL : ESP_OK;
    const bool New = At < 0;
    if (New) At = Records < PLAY_TIME_GAMES ? Records : LeastAt;   /* full: the least played one goes */
    Seconds = Seconds > UINT32_MAX - Add ? UINT32_MAX : Seconds + Add;
    if (Result == ESP_OK && (New || Add)) {
        Put32(Chunk, Hash);
        Put32(Chunk + 4, Seconds);
        if (fseek(pFile, At * kRecord, SEEK_SET) || fwrite(Chunk, kRecord, 1, pFile) != 1) Result = ESP_FAIL;
    }
    if (fclose(pFile) && Result == ESP_OK) Result = ESP_FAIL;
    if (Result != ESP_OK) return Result;
    atomic_fetch_sub(&Counted, Add * 1000);
    *Total = Seconds;
    return ESP_OK;
}
