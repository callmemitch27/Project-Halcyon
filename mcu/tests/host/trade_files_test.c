/* The trade partner's .pk2 files (main/trade_files_core.c), in a temporary folder. */
#undef NDEBUG
#include "trade_files_core.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char Dir[64];
static TradeFile_t Files[40];
static TradeFileList_t Scan(unsigned Room)
{
    TradeFileList_t L = {.Files = Files, .Room = Room};
    assert(TradeFilesCore_Scan(Dir, &L, NULL, NULL));
    return L;
}
static void Put(const char *Name, const void *Data, size_t N)
{
    char P[200]; snprintf(P, sizeof(P), "%s/%s", Dir, Name);
    FILE *F = fopen(P, "wb"); assert(F && fwrite(Data, 1, N, F) == N && !fclose(F));
}
static void Break(FILE *F) { assert(freopen("/dev/full", "wb", F)); }

int main(void)
{
    char Base[] = "/tmp/tradefilesXXXXXX";
    assert(mkdtemp(Base));
    snprintf(Dir, sizeof(Dir), "%s/TRADES", Base);
    TradeParty_t P; TradeParty_Placeholder(&P);
    TradeMon_t M = P.mon[0], Out;
    uint8_t Raw[kTradePk2_Len + 1] = {0};
    TradeFileList_t L = Scan(40);                       /* no folder yet: simply none */
    assert(!L.Count && !L.Skipped && !L.More);

    /* Saving makes the folders and never writes over another copy. */
    assert(TradeFilesCore_Save(Dir, &M, NULL) && TradeFilesCore_Save(Dir, &M, NULL));
    M.nick[0] = 0xF3; M.nick[1] = 0xE6;                 /* "/?" */
    assert(TradeFilesCore_Save(Dir, &M, NULL));
    char Path[200];
    static const char *const Names[] = {"132 DITTO Lv5.pk2", "132 DITTO Lv5 (2).pk2", "132 __TTO Lv5.pk2"};
    for (int I = 0; I < 3; I++) { snprintf(Path, sizeof(Path), "%s/GIVEN/%s", Dir, Names[I]); assert(!access(Path, R_OK)); }
    /* A write that fails is a no, and leaves nothing behind. */
    if (!access("/dev/full", W_OK)) { M.nick[0] = 0x80; assert(!TradeFilesCore_Save(Dir, &M, Break)); }
    L = Scan(40); assert(L.Count == 3 && !L.Skipped && Files[0].Given && Files[0].Species == 132 && Files[0].Level == 5);
    M = P.mon[0];

    TradePk2_Write(&M, Raw);
    Put("b.PK2", Raw, 73); Put("short.pk2", Raw, 72); Put("long.pk2", Raw, 74); Put("note.txt", Raw, 73); Put("._b.pk2", Raw, 73);
    M.listed = kTrade_Egg; M.data[kTradeData_Species] = 1; M.data[kTradeData_Exp + 2] = 135;
    TradePk2_Write(&M, Raw); Put("egg.pk2", Raw, 73);
    L = Scan(40); assert(L.Count == 5 && L.Skipped == 2 && !L.More);
    assert(Files[0].Species == 1 && Files[0].Egg && !Files[0].Given && Files[1].Species == 132);
    assert(TradeFilesCore_Load(Dir, &Files[0], &Out) && !memcmp(&Out, &M, sizeof(M)));
    for (unsigned I = 1; I < 5; I++) assert(TradeFilesCore_Load(Dir, &Files[I], &Out) && Out.listed == 132);
    /* Changed or gone since the list was read. */
    Raw[3 + kTradeData_Level] = 7; Put("egg.pk2", Raw, 73); assert(!TradeFilesCore_Load(Dir, &Files[0], &Out));
    snprintf(Path, sizeof(Path), "%s/egg.pk2", Dir); assert(!unlink(Path) && !TradeFilesCore_Load(Dir, &Files[0], &Out));
    L = Scan(2); assert(L.Count == 2 && L.More);
    /* A file where the folder should be. */
    snprintf(Dir, sizeof(Dir), "%s/FILE", Base);
    FILE *F = fopen(Dir, "wb"); assert(F && !fclose(F));
    assert(!TradeFilesCore_Save(Dir, &M, NULL));
    char Cmd[80]; snprintf(Cmd, sizeof(Cmd), "rm -r '%s'", Base); assert(!system(Cmd));
    puts("trade files: ok");
    return 0;
}
