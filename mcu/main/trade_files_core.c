#include "trade_files_core.h"

#include <dirent.h>
#include <errno.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

enum { kPath = 320, kMaxCopies = 999 };

static uint32_t HashOf(const char *Name)
{
    uint32_t H = 2166136261u;
    while (*Name) H = (H ^ (uint8_t)*Name++) * 16777619u;
    return H & 0x7FFFFFFFu;
}
static void Folder(const char *Dir, bool Given, char *Out) { snprintf(Out, kPath, Given ? "%s/GIVEN" : "%s", Dir); }
static bool IsPk2(const char *Name)
{
    const size_t N = strlen(Name);
    return N > 4 && Name[0] != '.' && strcasecmp(Name + N - 4, ".pk2") == 0;
}
static bool ReadOne(const char *Path, TradeMon_t *Out)
{
    uint8_t Data[kTradePk2_Len + 1];            /* one more, to see that it ends */
    FILE *F = fopen(Path, "rb");
    if (!F) return false;
    const size_t N = fread(Data, 1, sizeof(Data), F);
    const bool Ok = !ferror(F);
    fclose(F);
    return Ok && TradePk2_Read(Data, (unsigned)N, Out) == kTradePk2_Ok;
}
static int Compare(const TradeFile_t *A, const TradeFile_t *B)
{
    return A->Species != B->Species ? A->Species - B->Species : A->Level - B->Level;
}

static bool ScanFolder(const char *Dir, bool Given, TradeFileList_t *L, bool (*Stop)(void *), void *Ctx)
{
    char Path[kPath];
    Folder(Dir, Given, Path);
    DIR *D = opendir(Path);
    if (!D) return errno == ENOENT;
    const size_t At = strlen(Path);
    const struct dirent *E;
    while ((E = readdir(D)) != NULL && !(Stop && Stop(Ctx)))
    {
        TradeMon_t Mon;
        if (!IsPk2(E->d_name)) continue;
        if (L->Count == L->Room) { L->More = true; break; }
        if ((size_t)snprintf(Path + At, kPath - At, "/%s", E->d_name) >= kPath - At || !ReadOne(Path, &Mon)) { L->Skipped++; continue; }
        TradeFile_t F = {.Hash = HashOf(E->d_name), .Egg = Mon.listed == kTrade_Egg, .Species = Mon.data[kTradeData_Species],
                         .Level = Mon.data[kTradeData_Level], .Given = Given};
        memcpy(F.Nick, Mon.nick, sizeof(F.Nick));
        unsigned I = L->Count++;
        for (; I > 0 && Compare(&L->Files[I - 1], &F) > 0; I--) L->Files[I] = L->Files[I - 1];
        L->Files[I] = F;
    }
    closedir(D);
    return true;
}
bool TradeFilesCore_Scan(const char *Dir, TradeFileList_t *L, bool (*Stop)(void *), void *Ctx)
{
    return ScanFolder(Dir, false, L, Stop, Ctx) && (L->More || ScanFolder(Dir, true, L, Stop, Ctx));
}

bool TradeFilesCore_Load(const char *Dir, const TradeFile_t *File, TradeMon_t *Out)
{
    char Path[kPath];
    Folder(Dir, File->Given, Path);
    DIR *D = opendir(Path);
    if (!D) return false;
    const size_t At = strlen(Path);
    const struct dirent *E;
    bool Ok = false;
    while (!Ok && (E = readdir(D)) != NULL)
    {
        if (!IsPk2(E->d_name) || HashOf(E->d_name) != File->Hash) continue;
        snprintf(Path + At, kPath - At, "/%s", E->d_name);
        Ok = ReadOne(Path, Out) && Out->data[kTradeData_Species] == File->Species && Out->data[kTradeData_Level] == File->Level;
    }
    closedir(D);
    return Ok;
}

static bool MakeFolder(const char *Path) { return mkdir(Path, 0775) == 0 || errno == EEXIST; }

bool TradeFilesCore_Save(const char *Dir, const TradeMon_t *Mon, void (*Tune)(FILE *))
{
    uint8_t Data[kTradePk2_Len], Back[kTradePk2_Len + 1];
    char Path[kPath], Name[kTradePk2_TextSize];
    struct stat St;
    TradePk2_Write(Mon, Data);
    TradePk2_Text(Mon->nick, Name);
    for (char *C = Name; *C; C++)           /* what a file name can't hold */
        if (strchr("\\/:*?\"<>|.", *C)) *C = '_';
    if (!MakeFolder(Dir)) return false;
    Folder(Dir, true, Path);
    if (!MakeFolder(Path)) return false;
    const size_t At = strlen(Path);
    const unsigned Species = Mon->data[kTradeData_Species], Level = Mon->data[kTradeData_Level];
    unsigned Nth = 1;
    for (; Nth <= kMaxCopies; Nth++)        /* never over another one */
    {
        if (Nth == 1) snprintf(Path + At, kPath - At, "/%03u %s Lv%u.pk2", Species, Name, Level);
        else snprintf(Path + At, kPath - At, "/%03u %s Lv%u (%u).pk2", Species, Name, Level, Nth);
        if (stat(Path, &St) != 0) break;
    }
    if (Nth > kMaxCopies || errno != ENOENT) return false;
    FILE *F = fopen(Path, "wb");
    if (!F) return false;
    if (Tune) Tune(F);
    bool Ok = fwrite(Data, 1, sizeof(Data), F) == sizeof(Data) && fflush(F) == 0 && fsync(fileno(F)) == 0;
    Ok = fclose(F) == 0 && Ok;
    if (Ok && (F = fopen(Path, "rb")) != NULL)
    {
        Ok = fread(Back, 1, sizeof(Back), F) == sizeof(Data) && memcmp(Back, Data, sizeof(Data)) == 0;
        fclose(F);
    }
    else Ok = false;
    if (!Ok) (void)unlink(Path);
    return Ok;
}
