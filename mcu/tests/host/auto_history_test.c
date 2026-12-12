/* The auto saves before the latest: order, the oldest replaced, power cuts. */
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <sys/stat.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
/* FatFs refuses to rename over an existing file. */
static int FatRename(const char *From, const char *To) { struct stat S; if (!stat(To, &S)) { errno = EEXIST; return -1; } return rename(From, To); }
#define rename FatRename
#include "../../main/auto_history.c"
#undef rename

static const char Rom[] = "/sdcard/CHROMAGIC/BACKUPS/GB/Alpha.gb", Latest[] = "auto-history-latest.state3", Temp[] = "auto-history-latest.state3.tmp";
static const StateFileGame_t Game = {.Title = "ALPHA", .RomSize = 32768, .GlobalChecksum = 7};
static AutoHistory_t L;

static void Write(const char *Path, const StateFileGame_t *G, uint32_t Seconds, uint32_t Order, bool Stamped)
{
    uint8_t Header[kStateFileHeaderSize];
    StateFile_EncodeHeader(G, StateFile_GamePayloadLength(G), Seconds, Header);
    if (Stamped) StateFile_SetStamp(Header, &(StateFileStamp_t){true, Seconds, Order});
    FILE *F = fopen(Path, "wb"); assert(F && fwrite(Header, sizeof(Header), 1, F) == 1); fclose(F);
}
static void List(void) { memset(&L, 0xee, sizeof(L)); AutoHistory_List(Rom, Latest, &Game, &L); }
static void Save(uint32_t Seconds) { List(); const uint32_t Order = AutoHistory_NextOrder(&L); assert(AutoHistory_Keep(Rom, Latest, &L) == ESP_OK); Write(Latest, &Game, Seconds, Order, true); }
static void Is(unsigned N, const uint32_t *Seconds) { List(); assert(L.Count == N); for (unsigned I = 0; I < N; ++I) assert(L.Items[I].Stamp.Seconds == Seconds[I]); }
#define IS(...) Is(sizeof((uint32_t[]){__VA_ARGS__}) / 4, (uint32_t[]){__VA_ARGS__})
static void Clear(void)
{
    char Path[kAutoHistoryPathSize];
    (void)unlink(Latest); (void)unlink(Temp);
    for (unsigned I = 1; I <= kAutoHistoryFiles; ++I) { assert(AutoHistory_Path(Rom, I, Path)); (void)chmod(Path, 0644); (void)unlink(Path); }
    *strrchr(Path, '/') = '\0'; (void)rmdir(Path); (void)rmdir(AUTO_HISTORY_ROOT);
}
static bool There(const char *Path) { struct stat S; return !stat(Path, &S); }

int main(void)
{
    char Path[kAutoHistoryPathSize];
    assert(!AutoHistory_Path(Rom, 0, Path) && !AutoHistory_Path(Rom, 5, Path) && !AutoHistory_Path("", 1, Path) && !Path[0]);
    Clear();
    List(); assert(L.Count == 0 && AutoHistory_NextOrder(&L) == 1 && !AutoHistory_Recover(Rom, Latest, Temp, &Game) && !AutoHistory_DropOldest(Rom, &L));
    assert(AutoHistory_Keep(Rom, Latest, &L) == ESP_OK);
    /* One from 1.0.0, without a time, is the oldest. */
    Write(Latest, &Game, 5, 0, false); List(); assert(L.Count == 1 && !L.Items[0].Stamp.Timed && L.Items[0].File == 0 && !AutoHistory_DropOldest(Rom, &L));
    Save(10); List(); assert(L.Count == 2 && L.Items[0].Stamp.Timed && !L.Items[1].Stamp.Timed);
    Save(20); Save(30); Save(40); List(); assert(L.Count == 5 && !L.Items[4].Stamp.Timed);
    /* The sixth replaces the oldest, and so on. */
    Save(50); IS(50, 40, 30, 20, 10); Save(60); IS(60, 50, 40, 30, 20); for (unsigned I = 7; I < 20; ++I) Save(I * 10); IS(190, 180, 170, 160, 150);
    /* Back on 1.0.0 for one: it is newer than those before it, not the oldest. */
    Write(Latest, &Game, 7, 0, false); Save(200); List(); assert(L.Count == 5 && L.Items[0].Stamp.Seconds == 200 && !L.Items[1].Stamp.Timed && L.Items[2].Stamp.Seconds == 180);
    Save(201); Save(202); List(); assert(L.Items[0].Stamp.Seconds == 202 && L.Items[1].Stamp.Seconds == 201 && !L.Items[3].Stamp.Timed);
    /* A lower number, from a copy on a computer: the same. */
    Write(Latest, &Game, 33, 2, true); Save(203); IS(203, 33, 201, 200, 0);
    for (unsigned I = 15; I < 20; ++I) Save(I * 10);
    IS(190, 180, 170, 160, 150);
    /* Power cut after the move: the newest older one comes back, once. */
    List(); assert(AutoHistory_Keep(Rom, Latest, &L) == ESP_OK); List(); assert(L.Count == 4 && L.Items[0].File != 0);
    assert(AutoHistory_Recover(Rom, Latest, Temp, &Game)); IS(190, 180, 170, 160);
    /* The same, with the new one complete: that one is used. Cut short, it is not. */
    Save(200); List(); const uint32_t Next = AutoHistory_NextOrder(&L); assert(AutoHistory_Keep(Rom, Latest, &L) == ESP_OK);
    Write(Temp, &Game, 205, Next, true); assert(AutoHistory_Recover(Rom, Latest, Temp, &Game)); IS(200, 190, 180, 170); assert(There(Temp) && !unlink(Latest));
    List(); Write(Latest, &Game, 200, Next - 1, true);
    List(); assert(AutoHistory_Keep(Rom, Latest, &L) == ESP_OK); assert(!truncate(Temp, kStateFileHeaderSize + StateFile_GamePayloadLength(&Game)));
    assert(AutoHistory_Recover(Rom, Latest, Temp, &Game) && !There(Temp)); IS(205, 200, 190, 180, 170);
    /* Power cut during the move: two names for one file. Listed once, and both go together. */
    List(); assert(AutoHistory_Path(Rom, L.Items[4].File, Path) && !unlink(Path) && !link(Latest, Path)); const unsigned Twin = L.Items[4].File;
    IS(205, 200, 190, 180); assert(L.Twin == Twin);
    Save(210); assert(!There(Path)); IS(210, 200, 190, 180); assert(!L.Twin); Save(220); IS(220, 210, 200, 190, 180);
    /* The same twins when the cut was during Recover. */
    List(); assert(AutoHistory_Keep(Rom, Latest, &L) == ESP_OK); List(); assert(AutoHistory_Path(Rom, L.Items[0].File, Path) && !link(Path, Latest));
    Save(230); assert(!There(Path)); IS(230, 210, 200, 190); Save(240);
    /* A damaged latest one is not kept, and costs none of the others. */
    FILE *F = fopen(Latest, "r+b"); fseek(F, 20, SEEK_SET); fputc(0x55, F); fclose(F);
    List(); assert(L.Count == 4); assert(AutoHistory_Keep(Rom, Latest, &L) == ESP_OK); Write(Latest, &Game, 250, AutoHistory_NextOrder(&L), true);
    IS(250, 230, 210, 200, 190);
    /* A damaged older one is the next place used. */
    assert(AutoHistory_Path(Rom, L.Items[2].File, Path) && !truncate(Path, 40)); List(); assert(L.Count == 4); Save(260); IS(260, 250, 230, 200, 190);
    /* One that can't be read for now is not. */
    assert(AutoHistory_Path(Rom, L.Items[2].File, Path) && !chmod(Path, 0)); Save(270); IS(270, 260, 250, 200); assert(L.InUse); assert(!chmod(Path, 0644)); IS(270, 260, 250, 230, 200);
    /* Card full: the oldest goes, never the latest. */
    for (unsigned I = 4; I > 0; --I) { assert(AutoHistory_DropOldest(Rom, &L) && L.Count == I); }
    assert(!AutoHistory_DropOldest(Rom, &L)); IS(270);
    /* Another game under the same name sees none of them. */
    StateFileGame_t Other = Game; Other.GlobalChecksum = 8; AutoHistory_List(Rom, Latest, &Other, &L); assert(L.Count == 0);
    Clear();
    puts("auto history: ok");
    return 0;
}
