#include "rom_view.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

const char *RomView_FilterName(RomFilter_t Filter)
{
    switch (Filter) {
        case kRomFilterFavorites: return "FAVOURITES";
        case kRomFilterSaves: return "HAS SAVES";
        case kRomFilterCheats: return "HAS CHEATS";
        default: return "ALL";
    }
}

uint32_t RomView_Hash(const char *Text, size_t Length)
{
    uint32_t Hash = 2166136261u;
    for (size_t I = 0; I < Length && Text[I]; ++I) {
        Hash ^= (uint8_t)tolower((unsigned char)Text[I]);
        Hash *= 16777619u;
    }
    return Hash;
}

static int CompareHash(const void *Left, const void *Right)
{
    const uint32_t A = *(const uint32_t *)Left, B = *(const uint32_t *)Right;
    return A < B ? -1 : A > B;
}

void RomView_SortHashes(uint32_t *Hashes, size_t Count)
{
    if (Hashes && Count > 1) qsort(Hashes, Count, sizeof(*Hashes), CompareHash);
}

bool RomView_HasHash(const uint32_t *Hashes, size_t Count, uint32_t Hash)
{
    return Hashes && Count && bsearch(&Hash, Hashes, Count, sizeof(*Hashes), CompareHash);
}

/* Case-insensitive search for Length bytes of Word inside Title. */
static bool Contains(const char *Title, const char *Word, size_t Length)
{
    for (; *Title; ++Title) {
        size_t I = 0;
        while (I < Length && Title[I] && tolower((unsigned char)Title[I]) == tolower((unsigned char)Word[I])) ++I;
        if (I == Length) return true;
    }
    return false;
}

bool RomView_Matches(const char *Title, const char *Query)
{
    if (!Query) return true;
    if (!Title) Title = "";
    while (*Query) {
        while (*Query == ' ') ++Query;
        const size_t Length = strcspn(Query, " ");
        if (Length && !Contains(Title, Query, Length)) return false;
        Query += Length;
    }
    return true;
}

/* Next line of Text from *Offset: start and length without the line break. */
static bool NextLine(const char *Text, size_t Length, size_t *Offset, size_t *Start, size_t *LineLength)
{
    if (*Offset >= Length) return false;
    *Start = *Offset;
    size_t End = *Offset;
    while (End < Length && Text[End] != '\n') ++End;
    *Offset = End < Length ? End + 1 : End;
    if (End > *Start && Text[End - 1] == '\r') --End;
    *LineLength = End - *Start;
    return true;
}

size_t RomView_FavoriteHashes(const char *Text, size_t Length, uint32_t *Hashes, size_t Max)
{
    size_t Count = 0, Offset = 0, Start, LineLength;
    while (Count < Max && NextLine(Text, Length, &Offset, &Start, &LineLength))
        if (LineLength) Hashes[Count++] = RomView_Hash(Text + Start, LineLength);
    return Count;
}

static bool SamePath(const char *Line, size_t LineLength, const char *Path)
{
    const size_t PathLength = strlen(Path);
    if (LineLength != PathLength) return false;
    for (size_t I = 0; I < PathLength; ++I)
        if (tolower((unsigned char)Line[I]) != tolower((unsigned char)Path[I])) return false;
    return true;
}

int RomView_ToggleFavorite(char *Text, size_t *Length, size_t Capacity, const char *Path)
{
    if (!Text || !Length || !Path || !*Path || strchr(Path, '\n')) return -1;
    /* Remove every copy in place. */
    size_t Read = 0, Write = 0, Start, LineLength;
    bool Removed = false;
    while (NextLine(Text, *Length, &Read, &Start, &LineLength)) {
        if (!LineLength) continue;
        if (SamePath(Text + Start, LineLength, Path)) { Removed = true; continue; }
        memmove(Text + Write, Text + Start, LineLength);
        Write += LineLength;
        Text[Write++] = '\n';
    }
    if (Removed) { *Length = Write; return 0; }
    const size_t PathLength = strlen(Path);
    if (Write + PathLength + 1 > Capacity) {
        /* Compaction above only dropped blank lines and CRs: still a valid file. */
        *Length = Write;
        return -1;
    }
    memcpy(Text + Write, Path, PathLength);
    Write += PathLength;
    Text[Write++] = '\n';
    *Length = Write;
    return 1;
}

size_t RomView_EachFavorite(const char *Text, size_t Length, const char *Prefix,
                            void (*Visit)(const char *Path, size_t PathLength, void *Arg), void *Arg)
{
    const size_t PrefixLength = Prefix ? strlen(Prefix) : 0;
    size_t Count = 0, Offset = 0, Start, LineLength;
    while (NextLine(Text, Length, &Offset, &Start, &LineLength)) {
        if (!LineLength || LineLength < PrefixLength) continue;
        bool Match = true;
        for (size_t I = 0; I < PrefixLength && Match; ++I)
            Match = tolower((unsigned char)Text[Start + I]) == tolower((unsigned char)Prefix[I]);
        if (!Match) continue;
        ++Count;
        if (Visit) Visit(Text + Start, LineLength, Arg);
    }
    return Count;
}

size_t RomView_StemLength(const char *Name)
{
    const char *Dot = strrchr(Name, '.');
    return Dot && Dot != Name ? (size_t)(Dot - Name) : strlen(Name);
}
