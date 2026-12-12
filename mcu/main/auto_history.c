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

static bool ReadStamp(const char *Path, const StateFileGame_t *Game, StateFileStamp_t *Stamp)
{
    uint8_t Header[kStateFileHeaderSize];
    uint32_t Length, Crc;
    FILE *pFile = fopen(Path, "rb");
    if (!pFile) return false;
    const bool Read = fread(Header, sizeof(Header), 1, pFile) == 1;
    (void)fclose(pFile);
    if (!Read || StateFile_DecodeHeader(Header, Game, &Length, &Crc) != kStateFile_Ok) return false;
    StateFile_GetStamp(Header, Stamp);
    return true;
}

unsigned AutoHistory_List(const char *Rom, const char *Latest, const StateFileGame_t *Game, AutoHistoryItem_t Items[kAutoHistoryMax])
{
    unsigned Count = 0;
    if (Latest && Latest[0] && ReadStamp(Latest, Game, &Items[0].Stamp)) Items[Count++].File = 0;
    const unsigned First = Count;
    for (unsigned File = 1; File <= kAutoHistoryFiles; ++File) {
        char Path[kAutoHistoryPathSize];
        AutoHistoryItem_t Item = {.File = (uint8_t)File};
        if (!AutoHistory_Path(Rom, File, Path) || !ReadStamp(Path, Game, &Item.Stamp)) continue;
        unsigned At = Count++;
        for (; At > First && Items[At - 1].Stamp.Order < Item.Stamp.Order; --At) Items[At] = Items[At - 1];
        Items[At] = Item;
    }
    return Count;
}

uint32_t AutoHistory_NextOrder(const AutoHistoryItem_t *Items, unsigned Count)
{
    uint32_t Highest = 0;
    for (unsigned I = 0; I < Count; ++I) if (Items[I].Stamp.Order > Highest) Highest = Items[I].Stamp.Order;
    return Highest + 1;
}

esp_err_t AutoHistory_Keep(const char *Rom, const char *Latest, const AutoHistoryItem_t *Items, unsigned Count)
{
    if (!Count || Items[0].File != 0) return ESP_OK;   /* nothing sound to keep */
    unsigned Used = 0, File = Items[Count - 1].File;   /* the oldest, unless a place is free */
    for (unsigned I = 1; I < Count; ++I) Used |= 1u << Items[I].File;
    for (unsigned N = kAutoHistoryFiles; N >= 1; --N) if (!(Used >> N & 1)) File = N;
    char Path[kAutoHistoryPathSize];
    if (mkdir(AUTO_HISTORY_ROOT, 0775) && errno != EEXIST) return ESP_FAIL;
    (void)Folder(Rom, Path);
    if (mkdir(Path, 0775) && errno != EEXIST) return ESP_FAIL;
    if (!AutoHistory_Path(Rom, File, Path)) return ESP_ERR_INVALID_ARG;
    if (unlink(Path) && errno != ENOENT) return ESP_FAIL;
    return rename(Latest, Path) ? ESP_FAIL : ESP_OK;
}

bool AutoHistory_Recover(const char *Rom, const char *Latest, const StateFileGame_t *Game)
{
    AutoHistoryItem_t Items[kAutoHistoryMax];
    char Path[kAutoHistoryPathSize];
    return AutoHistory_List(Rom, NULL, Game, Items) && AutoHistory_Path(Rom, Items[0].File, Path) && !rename(Path, Latest);
}
