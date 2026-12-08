#include "rom_view.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

const char *RomView_FilterName(RomFilter_t Filter)
{
    switch (Filter) {
        case kRomFilterFavorites: return "FAVOURITES";
        case kRomFilterSaves: return "HAS SAVES";
        case kRomFilterCheats: return "HAS CHEATS";
        case kRomFilterTranslations: return "TRANSLATED";
        case kRomFilterUnlicensed: return "UNLICENSED";
        default: return "ALL";
    }
}

const char *RomView_SortName(RomSort_t Sort)
{
    switch (Sort) {
        case kRomSortLast: return "LAST PLAYED";
        case kRomSortMost: return "MOST PLAYED";
        default: return "NAME";
    }
}

static bool SameWord(const char *Text, size_t Length, const char *Word)
{
    return strlen(Word) == Length && !strncasecmp(Text, Word, Length);
}

/* Case-insensitive: Text[0..Length) contains Word. */
static bool HasPart(const char *Text, size_t Length, const char *Word)
{
    const size_t WordLength = strlen(Word);
    for (size_t I = 0; I + WordLength <= Length; ++I)
        if (!strncasecmp(Text + I, Word, WordLength)) return true;
    return false;
}

/* Flags from one "(...)" or "[...]" tag of a file name. */
static unsigned TagFlags(const char *Tag, size_t Length)
{
    unsigned Flags = 0;
    /* GoodTools: [T+Eng] (complete) and [T-Eng] (partial) translations. */
    if (Length >= 2 && (Tag[0] == 'T' || Tag[0] == 't') && (Tag[1] == '+' || Tag[1] == '-')) Flags |= kRomFlagTranslation;
    if (HasPart(Tag, Length, "translat")) Flags |= kRomFlagTranslation;
    for (size_t I = 0; I < Length;) {
        if (!isalnum((unsigned char)Tag[I])) { ++I; continue; }
        size_t End = I;
        while (End < Length && isalnum((unsigned char)Tag[End])) ++End;
        if (SameWord(Tag + I, End - I, "unl") || SameWord(Tag + I, End - I, "unlicensed")) Flags |= kRomFlagUnlicensed;
        I = End;
    }
    return Flags;
}

unsigned RomView_PathFlags(const char *Path)
{
    if (!Path) return 0;
    unsigned Flags = 0;
    const char *Name = strrchr(Path, '/');
    Name = Name ? Name + 1 : Path;
    /* Folders: every component before the file name. */
    for (const char *Part = Path; Part < Name;) {
        const size_t Length = strcspn(Part, "/");
        if (HasPart(Part, Length, "translat")) Flags |= kRomFlagTranslation;
        if (HasPart(Part, Length, "unlicensed") || SameWord(Part, Length, "unl")) Flags |= kRomFlagUnlicensed;
        Part += Length + 1;
    }
    /* Tags in the file name. */
    for (const char *P = Name; *P; ++P) {
        if (*P != '(' && *P != '[') continue;
        const char *End = strchr(P + 1, *P == '(' ? ')' : ']');
        if (!End) break;
        Flags |= TagFlags(P + 1, (size_t)(End - P - 1));
        P = End;
    }
    return Flags;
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

static void Put32(uint8_t *Out, uint32_t Value)
{
    for (unsigned I = 0; I < 4; ++I) Out[I] = (uint8_t)(Value >> (8 * I));
}

static uint32_t Get32(const uint8_t *In)
{
    return (uint32_t)In[0] | (uint32_t)In[1] << 8 | (uint32_t)In[2] << 16 | (uint32_t)In[3] << 24;
}

void RomView_EncodePlay(const RomPlay_t *Play, uint8_t Out[kRomPlayRecordSize])
{
    Put32(Out, Play->Hash); Put32(Out + 4, Play->Count); Put32(Out + 8, Play->Sequence);
}

void RomView_DecodePlay(const uint8_t In[kRomPlayRecordSize], RomPlay_t *Play)
{
    Play->Hash = Get32(In); Play->Count = Get32(In + 4); Play->Sequence = Get32(In + 8);
}

uint32_t RomView_PlayKey(const RomPlay_t *Play, RomSort_t Sort)
{
    if (!Play || !Play->Count) return 0;
    return Sort == kRomSortLast ? Play->Sequence : Sort == kRomSortMost ? Play->Count : 0;
}
