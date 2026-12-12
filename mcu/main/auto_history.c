#include "auto_history.h"

#include "rom_view.h"
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef AUTO_HISTORY_ROOT
#define AUTO_HISTORY_ROOT "/sdcard/CHROMAGIC/AUTOSAVE"
#endif

static int Folder(const char *Rom, char Path[kAutoHistoryPathSize])
{
    return snprintf(Path, kAutoHistoryPathSize, AUTO_HISTORY_ROOT "/%08lx", (unsigned long)RomView_Hash(Rom, (size_t)-1));
}

bool AutoHistory_Path(const char *Rom, unsigned File, char Path[kAutoHistoryPathSize])
{
    Path[0] = '\0';
    if (!Rom || !Rom[0] || File < 1 || File > kAutoHistoryFiles) return false;
    const int Length = Folder(Rom, Path);
    return snprintf(Path + Length, kAutoHistoryPathSize - Length, "/%u.state", File) < kAutoHistoryPathSize - Length;
}

typedef enum { kNoFile, kDamaged, kUnreadable, kSound } FileState_t;

/* Check tells one save from another: it covers the checksum of the data and the stamp. */
static FileState_t ReadStamp(const char *Path, const StateFileGame_t *Game, StateFileStamp_t *Stamp, uint32_t *Check, uint32_t *Length)
{
    uint8_t Header[kStateFileHeaderSize];
    uint32_t Crc;
    errno = 0;
    FILE *pFile = fopen(Path, "rb");
    if (!pFile) return errno == ENOENT ? kNoFile : kUnreadable;
    const bool Read = fread(Header, sizeof(Header), 1, pFile) == 1, Failed = ferror(pFile) != 0;
    (void)fclose(pFile);
    if (Failed) return kUnreadable;
    if (!Read || StateFile_DecodeHeader(Header, Game, Length, &Crc) != kStateFile_Ok) return kDamaged;
    StateFile_GetStamp(Header, Stamp);
    *Check = StateFile_Crc32(0, Header, sizeof(Header) - 4);
    return kSound;
}

void AutoHistory_List(const char *Rom, const char *Latest, const StateFileGame_t *Game, AutoHistory_t *pList)
{
    uint32_t LatestCheck = 0, Check, Length;
    *pList = (AutoHistory_t){0};
    AutoHistoryItem_t *const Items = pList->Items;
    if (Latest && Latest[0] && ReadStamp(Latest, Game, &Items[0].Stamp, &LatestCheck, &Length) == kSound) pList->Count = 1;
    const unsigned First = pList->Count;
    for (unsigned File = 1; File <= kAutoHistoryFiles; ++File) {
        char Path[kAutoHistoryPathSize];
        AutoHistoryItem_t Item = {.File = (uint8_t)File};
        if (!AutoHistory_Path(Rom, File, Path)) continue;
        const FileState_t State = ReadStamp(Path, Game, &Item.Stamp, &Check, &Length);
        if (State == kUnreadable) pList->InUse |= 1u << File;
        if (State != kSound) continue;
        if (First && Check == LatestCheck) { pList->Twin = (uint8_t)File; continue; }
        unsigned At = pList->Count++;
        for (; At > First && Items[At - 1].Stamp.Order < Item.Stamp.Order; --At) Items[At] = Items[At - 1];
        Items[At] = Item;
    }
}

/* The latest one is newer than the others even if its number says otherwise: 1.0.0
 * writes none, and the file may have been copied back from a computer. */
static uint32_t LatestOrder(const AutoHistory_t *pList)
{
    const uint32_t Own = pList->Items[0].Stamp.Order;
    return pList->Count > 1 && Own <= pList->Items[1].Stamp.Order ? pList->Items[1].Stamp.Order + 1 : Own;
}

uint32_t AutoHistory_NextOrder(const AutoHistory_t *pList)
{
    if (!pList->Count) return 1;
    return (pList->Items[0].File ? pList->Items[0].Stamp.Order : LatestOrder(pList)) + 1;
}

static void Renumber(const char *Path, uint32_t Order)
{
    uint8_t Header[kStateFileHeaderSize];
    StateFileStamp_t Stamp;
    FILE *pFile = fopen(Path, "r+b");
    if (!pFile) return;
    if (fread(Header, sizeof(Header), 1, pFile) == 1) {
        StateFile_GetStamp(Header, &Stamp);
        Stamp.Order = Order;
        StateFile_SetStamp(Header, &Stamp);
        if (!fseek(pFile, 0, SEEK_SET)) (void)fwrite(Header, sizeof(Header), 1, pFile);
    }
    (void)fclose(pFile);
}

esp_err_t AutoHistory_Keep(const char *Rom, const char *Latest, const AutoHistory_t *pList)
{
    char Path[kAutoHistoryPathSize];
    if (!pList->Count || pList->Items[0].File) return ESP_OK;   /* nothing sound to keep */
    if (pList->Twin) {
        /* Two names for one file: removing either frees its space, so both go, with
         * nothing written in between. The new auto save is complete already. */
        if (!AutoHistory_Path(Rom, pList->Twin, Path)) return ESP_ERR_INVALID_ARG;
        const bool Removed = !unlink(Path);
        return !unlink(Latest) && Removed ? ESP_OK : ESP_FAIL;
    }
    unsigned Used = pList->InUse, File = pList->Items[pList->Count - 1].File;   /* the oldest, unless a place is free */
    for (unsigned I = 1; I < pList->Count; ++I) Used |= 1u << pList->Items[I].File;
    for (unsigned N = kAutoHistoryFiles; N >= 1; --N) if (!(Used >> N & 1)) File = N;
    if (!File) return ESP_FAIL;
    if (mkdir(AUTO_HISTORY_ROOT, 0775) && errno != EEXIST) return ESP_FAIL;
    (void)Folder(Rom, Path);
    if (mkdir(Path, 0775) && errno != EEXIST) return ESP_FAIL;
    if (!AutoHistory_Path(Rom, File, Path)) return ESP_ERR_INVALID_ARG;
    if (LatestOrder(pList) != pList->Items[0].Stamp.Order) Renumber(Latest, LatestOrder(pList));
    if (unlink(Path) && errno != ENOENT) return ESP_FAIL;
    return rename(Latest, Path) ? ESP_FAIL : ESP_OK;
}

bool AutoHistory_DropOldest(const char *Rom, AutoHistory_t *pList)
{
    char Path[kAutoHistoryPathSize];
    if (!pList->Count || !AutoHistory_Path(Rom, pList->Items[pList->Count - 1].File, Path) || unlink(Path)) return false;
    --pList->Count;
    return true;
}

bool AutoHistory_Recover(const char *Rom, const char *Latest, const char *Temp, const StateFileGame_t *Game)
{
    AutoHistory_t List;
    char Path[kAutoHistoryPathSize];
    struct stat Stat;
    uint32_t Check, Length;
    if (Temp && ReadStamp(Temp, Game, &List.Items[0].Stamp, &Check, &Length) == kSound && !stat(Temp, &Stat)
        && Stat.st_size == (off_t)(kStateFileHeaderSize + Length) && !rename(Temp, Latest)) return true;
    AutoHistory_List(Rom, NULL, Game, &List);
    return List.Count && AutoHistory_Path(Rom, List.Items[0].File, Path) && !rename(Path, Latest);
}
