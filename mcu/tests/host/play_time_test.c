/* Play time per game: what counts, and what is kept on the card. */
#undef NDEBUG
#include "play_time.h"
#include <assert.h>
#include <stdio.h>

static const char A[] = "/sdcard/CHROMAGIC/BACKUPS/GB/Alpha.gb", B[] = "/sdcard/CHROMAGIC/BACKUPS/GB/Beta.gb";
static uint32_t Now;
static void Run(uint32_t Seconds, bool Playing) { for (uint32_t I = 0; I < Seconds * 10; ++I) PlayTime_Tick(Now += 100, Playing); }
static uint32_t Total(const char *Path) { uint32_t T = 99; assert(PlayTime_Flush(Path, &T) == ESP_OK); return T; }
static long Size(void) { FILE *F = fopen(PLAY_TIME_FILE, "rb"); if (!F) return -1; fseek(F, 0, SEEK_END); const long S = ftell(F); fclose(F); return S; }

int main(void)
{
    (void)remove(PLAY_TIME_FILE);
    Now = UINT32_MAX - 5000;                          /* the clock goes round during play */
    PlayTime_Tick(Now, true); PlayTime_Reset();
    Run(20, true); assert(Total(A) == 20 && Size() == 8);
    /* The menu stops it, and play goes on after it. */
    PlayTime_Tick(Now, false); Run(50, false); PlayTime_Tick(Now, true); Run(7, true); assert(Total(A) == 27);
    /* Parts of a second are kept for the next time. */
    for (int I = 0; I < 5; ++I) PlayTime_Tick(Now += 300, true);
    assert(Total(A) == 28); PlayTime_Tick(Now += 500, true); assert(Total(A) == 29);
    /* A long gap is not play. */
    PlayTime_Tick(Now += 600000, true); assert(Total(A) == 30);
    /* Another game; the first keeps its own. FAT paths match whatever their case. */
    Run(1, true); PlayTime_Reset(); Run(3, true); assert(Total(B) == 3 && Total(A) == 30 && Size() == 16);
    assert(Total("/SDCARD/chromagic/backups/gb/ALPHA.GB") == 30);
    /* No path: nothing is lost. */
    uint32_t T; Run(4, true); assert(PlayTime_Flush("", &T) != ESP_OK && T == 0 && PlayTime_Flush(NULL, &T) != ESP_OK); assert(Total(B) == 7);
    /* A torn last record is written over. */
    FILE *F = fopen(PLAY_TIME_FILE, "ab"); fwrite("xyz", 3, 1, F); fclose(F);
    assert(Total("/c.gb") == 0 && Size() == 24 && Total(A) == 30 && Total(B) == 7);
    /* Full (4 in this test): the least played goes. */
    Run(9, true); assert(Total("/d.gb") == 9 && Size() == 32); Run(2, true); assert(Total("/e.gb") == 2 && Size() == 32);
    assert(Total(A) == 30 && Total(B) == 7 && Total("/d.gb") == 9);
    (void)remove(PLAY_TIME_FILE);
    puts("play time: ok");
    return 0;
}
