/* The auto saves before the latest: order, the oldest replaced, power cuts. */
#undef NDEBUG
#include "auto_history.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char Rom[] = "/sdcard/CHROMAGIC/BACKUPS/GB/Alpha.gb", Latest[] = "auto-history-latest.state3";
static const StateFileGame_t Game = {.Title = "ALPHA", .RomSize = 32768, .GlobalChecksum = 7};
static AutoHistoryItem_t Items[kAutoHistoryMax];
static unsigned Count;

static void Write(const char *Path, const StateFileGame_t *G, uint32_t Seconds, uint32_t Order, bool Stamped)
{
    uint8_t Header[kStateFileHeaderSize];
    StateFile_EncodeHeader(G, StateFile_GamePayloadLength(G), 0, Header);
    if (Stamped) StateFile_SetStamp(Header, &(StateFileStamp_t){true, Seconds, Order});
    FILE *F = fopen(Path, "wb"); assert(F && fwrite(Header, sizeof(Header), 1, F) == 1); fclose(F);
}
static void List(void) { memset(Items, 0xee, sizeof(Items)); Count = AutoHistory_List(Rom, Latest, &Game, Items); }
static void Save(uint32_t Seconds) { List(); const uint32_t Order = AutoHistory_NextOrder(Items, Count); assert(AutoHistory_Keep(Rom, Latest, Items, Count) == ESP_OK); Write(Latest, &Game, Seconds, Order, true); }
static void Is(unsigned N, const uint32_t *Seconds) { List(); assert(Count == N); for (unsigned I = 0; I < N; ++I) assert(Items[I].Stamp.Seconds == Seconds[I]); }
#define IS(...) Is(sizeof((uint32_t[]){__VA_ARGS__}) / 4, (uint32_t[]){__VA_ARGS__})
static void Clear(void)
{
    char Path[kAutoHistoryPathSize];
    (void)unlink(Latest);
    for (unsigned I = 1; I <= kAutoHistoryFiles; ++I) { assert(AutoHistory_Path(Rom, I, Path)); (void)unlink(Path); }
    *strrchr(Path, '/') = '\0'; (void)rmdir(Path); (void)rmdir(AUTO_HISTORY_ROOT);
}

int main(void)
{
    char Path[kAutoHistoryPathSize];
    assert(!AutoHistory_Path(Rom, 0, Path) && !AutoHistory_Path(Rom, 5, Path) && !AutoHistory_Path("", 1, Path) && !Path[0]);
    Clear();
    List(); assert(Count == 0 && AutoHistory_NextOrder(Items, 0) == 1 && !AutoHistory_Recover(Rom, Latest, &Game));
    assert(AutoHistory_Keep(Rom, Latest, Items, 0) == ESP_OK);
    /* One from 1.0.0, without a time, is the oldest. */
    Write(Latest, &Game, 0, 0, false); List(); assert(Count == 1 && !Items[0].Stamp.Timed && Items[0].File == 0);
    Save(10); List(); assert(Count == 2 && Items[0].Stamp.Timed && !Items[1].Stamp.Timed);
    Save(20); Save(30); Save(40); List(); assert(Count == 5 && !Items[4].Stamp.Timed);
    /* The sixth replaces the oldest, and so on. */
    Save(50); IS(50, 40, 30, 20, 10); Save(60); IS(60, 50, 40, 30, 20); for (unsigned I = 7; I < 20; ++I) Save(I * 10); IS(190, 180, 170, 160, 150);
    /* Power cut after the move: the newest older one comes back, once. */
    List(); assert(AutoHistory_Keep(Rom, Latest, Items, Count) == ESP_OK); List(); assert(Count == 4 && Items[0].File != 0);
    assert(AutoHistory_Recover(Rom, Latest, &Game)); IS(190, 180, 170, 160);
    Save(200); IS(200, 190, 180, 170, 160);
    /* A damaged latest one is not kept, and costs none of the others. */
    FILE *F = fopen(Latest, "r+b"); fseek(F, 20, SEEK_SET); fputc(0x55, F); fclose(F);
    List(); assert(Count == 4); assert(AutoHistory_Keep(Rom, Latest, Items, Count) == ESP_OK); Write(Latest, &Game, 210, AutoHistory_NextOrder(Items, Count), true);
    IS(210, 190, 180, 170, 160);
    /* A damaged older one is the next place used. */
    assert(AutoHistory_Path(Rom, Items[2].File, Path) && !truncate(Path, 40)); List(); assert(Count == 4); Save(220); IS(220, 210, 190, 170, 160);
    /* Another game under the same name sees none of them. */
    StateFileGame_t Other = Game; Other.GlobalChecksum = 8; assert(AutoHistory_List(Rom, Latest, &Other, Items) == 0);
    Clear();
    puts("auto history: ok");
    return 0;
}
