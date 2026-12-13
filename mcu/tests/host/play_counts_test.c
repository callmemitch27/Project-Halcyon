#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "play_counts.h"

static long FileSize(void)
{
    FILE *pFile = fopen(PLAY_COUNTS_FILE, "rb");
    if (!pFile) return -1;
    fseek(pFile, 0, SEEK_END);
    const long Size = ftell(pFile);
    fclose(pFile);
    return Size;
}

static uint32_t Key(RomSort_t Sort, const char *Path)
{
    PlayKey_t *pKeys = NULL;
    const size_t Count = PlayCounts_Load(Sort, &pKeys);
    const uint32_t Found = PlayCounts_Find(pKeys, Count, RomView_Hash(Path, (size_t)-1));
    free(pKeys);
    return Found;
}

int main(void)
{
    static const char A[] = "/sdcard/CHROMAGIC/BACKUPS/GB/Alpha.gb", B[] = "/sdcard/CHROMAGIC/BACKUPS/GB/Beta.gb";
    (void)remove(PLAY_COUNTS_FILE);
    PlayKey_t *pKeys = (PlayKey_t *)1;
    assert(PlayCounts_Of(A) == 0);
    assert(PlayCounts_Load(kRomSortMost, &pKeys) == 0 && !pKeys);           /* no file: nothing played */
    assert(PlayCounts_Record(NULL) == ESP_ERR_INVALID_ARG && PlayCounts_Record("") == ESP_ERR_INVALID_ARG);
    assert(PlayCounts_Record(A) == ESP_OK && FileSize() == kRomPlayRecordSize);
    assert(PlayCounts_Record(B) == ESP_OK && PlayCounts_Record(A) == ESP_OK && FileSize() == 2 * kRomPlayRecordSize);
    /* A: twice, latest; B: once, earlier. Paths match whatever their case (FAT). */
    assert(Key(kRomSortMost, A) == 2 && Key(kRomSortMost, B) == 1);
    assert(Key(kRomSortLast, A) == 3 && Key(kRomSortLast, B) == 2);
    assert(Key(kRomSortLast, "/SDCARD/chromagic/backups/gb/ALPHA.GB") == 3);
    assert(PlayCounts_Of(A) == 2 && PlayCounts_Of(B) == 1 && PlayCounts_Of("/sdcard/never.gb") == 0 && PlayCounts_Of(NULL) == 0);
    assert(Key(kRomSortName, A) == 0 && Key(kRomSortMost, "/sdcard/never.gb") == 0);
    assert(PlayCounts_Find(NULL, 0, 1) == 0);
    /* A torn last record (power lost mid-write) is ignored, then overwritten. */
    FILE *pFile = fopen(PLAY_COUNTS_FILE, "ab"); assert(pFile); fputs("xyz", pFile); fclose(pFile);
    assert(Key(kRomSortMost, B) == 1);
    assert(PlayCounts_Record(B) == ESP_OK && FileSize() == 2 * kRomPlayRecordSize + 3);   /* updated in place */
    assert(Key(kRomSortMost, B) == 2 && Key(kRomSortLast, B) == 4);
    /* Full: the game started longest ago gives up its record; the file never grows past the limit. */
    char Path[64];
    for (unsigned I = 0; I < kRomPlaysMax - 2; ++I) {
        snprintf(Path, sizeof(Path), "/sdcard/CHROMAGIC/BACKUPS/NES/Game %u.nes", I);
        assert(PlayCounts_Record(Path) == ESP_OK);
    }
    assert(FileSize() == kRomPlaysMax * kRomPlayRecordSize);
    assert(PlayCounts_Record(A) == ESP_OK);                      /* A is now the latest, so B is the oldest */
    assert(PlayCounts_Record("/sdcard/CHROMAGIC/BACKUPS/GB/New.gb") == ESP_OK);
    assert(FileSize() == kRomPlaysMax * kRomPlayRecordSize);
    assert(Key(kRomSortMost, A) == 3 && Key(kRomSortMost, B) == 0 && Key(kRomSortMost, "/sdcard/CHROMAGIC/BACKUPS/GB/New.gb") == 1);
    PlayKey_t *pAll = NULL;
    assert(PlayCounts_Load(kRomSortLast, &pAll) == kRomPlaysMax && pAll);
    for (unsigned I = 1; I < kRomPlaysMax; ++I) assert(pAll[I - 1].Hash <= pAll[I].Hash);   /* sorted for lookups */
    free(pAll);
    assert(remove(PLAY_COUNTS_FILE) == 0);
    puts("PASS: play counts record, reload, torn record, full file");
    return 0;
}
