#include "game_index.h"
#include "rom_title.h"
#include "rom_view.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { kStep = 32, kGrow = 256, kMaxLines = 60000, kStarts = 32, kLineSize = 704, kBufferSize = 2048 };

typedef struct { uint16_t Row[kStarts]; uint8_t Count; char Last; } Starts_t;

struct GameIndex {
    char *pFile;
    uint32_t Size;                 /* the file's size: a different one means it was replaced */
    uint32_t *pOffsets;            /* byte offset of line 0, 32, 64, ... */
    uint16_t Lines, Own, Shown;
    uint16_t *pOwn;                /* row -> line for the folder's own games; NULL when they are the whole file */
    uint16_t *pView;               /* the same for a search, filter or played sort */
    bool Viewing;
    Starts_t OwnStarts, ViewStarts;
};

typedef struct {
    int File;
    uint32_t Offset;               /* of the next line */
    size_t Used, Length;
    char Buffer[kBufferSize], Line[kLineSize];
} Reader_t;

typedef struct { uint32_t Key; uint16_t Line; } Played_t;

void GameSum_Add(GameSum_t *pSum, const char *pRelativePath)
{
    ++pSum->Count;
    pSum->Hashes += RomView_Hash(pRelativePath, (size_t)-1);
}

static Reader_t *OpenReader(const char *pFile, uint32_t Size)
{
    Reader_t *pReader = malloc(sizeof(*pReader));
    if (!pReader) return NULL;
    pReader->Offset = 0; pReader->Used = pReader->Length = 0;
    pReader->File = open(pFile, O_RDONLY);
    struct stat Stat;
    if (pReader->File >= 0 && Size && (fstat(pReader->File, &Stat) || (uint32_t)Stat.st_size != Size)) {
        close(pReader->File); pReader->File = -1;
    }
    return pReader;
}

static void CloseReader(Reader_t *pReader)
{
    if (pReader && pReader->File >= 0) close(pReader->File);
    free(pReader);
}

static bool Seek(Reader_t *pReader, uint32_t Offset)
{
    pReader->Used = pReader->Length = 0;
    pReader->Offset = Offset;
    return lseek(pReader->File, (off_t)Offset, SEEK_SET) == (off_t)Offset;
}

/* The next line, without its end, into Line. False at the end of the file, on
 * a read error, and for a line that is too long or has no line end. */
static bool NextLine(Reader_t *pReader)
{
    size_t Length = 0;
    for (;;) {
        if (pReader->Used == pReader->Length) {
            const ssize_t Read = read(pReader->File, pReader->Buffer, sizeof(pReader->Buffer));
            if (Read <= 0) return false;
            pReader->Used = 0; pReader->Length = (size_t)Read;
        }
        const char C = pReader->Buffer[pReader->Used++];
        ++pReader->Offset;
        if (C == '\n') break;
        if (Length + 1 >= sizeof(pReader->Line)) return false;
        pReader->Line[Length++] = C;
    }
    pReader->Line[Length] = '\0';
    return true;
}

/* Splits "flags<tab>title<tab>path" in place. NULL when it is not one. */
static char *ParseLine(char *pLine, unsigned *pFlags)
{
    char *pTitle = strchr(pLine, '\t');
    char *pPath = pTitle ? strchr(pTitle + 1, '\t') : NULL;
    if (!pPath || !pPath[1] || pPath[1] == '/') return NULL;
    *pTitle = '\0';
    *pFlags = (strchr(pLine, 'T') ? kRomFlagTranslation : 0) | (strchr(pLine, 'U') ? kRomFlagUnlicensed : 0);
    return pPath + 1;
}

static unsigned Depth(const char *pPath)
{
    unsigned Result = 0;
    for (; *pPath; ++pPath) Result += *pPath == '/';
    return Result;
}

static const char *FileName(const char *pPath)
{
    const char *pSlash = strrchr(pPath, '/');
    return pSlash ? pSlash + 1 : pPath;
}

static void AddStart(Starts_t *pStarts, size_t Row, const char *pPath)
{
    char Title[2], Letter[2];
    RomTitle_Make(FileName(pPath), false, Title, sizeof(Title));
    const char Group = *RomTitle_Group(Title, false, Letter);
    if ((pStarts->Count && Group == pStarts->Last) || pStarts->Count == kStarts) return;
    pStarts->Row[pStarts->Count++] = (uint16_t)Row;
    pStarts->Last = Group;
}

/* Appends Line to a list of Count lines that grows by kGrow. */
static bool AddLine(uint16_t **ppLines, size_t Count, size_t Line)
{
    if (Count % kGrow == 0) {
        uint16_t *pMore = realloc(*ppLines, (Count + kGrow) * sizeof(*pMore));
        if (!pMore) return false;
        *ppLines = pMore;
    }
    (*ppLines)[Count] = (uint16_t)Line;
    return true;
}

void GameIndex_Close(GameIndex_t *pIndex)
{
    if (!pIndex) return;
    free(pIndex->pFile); free(pIndex->pOffsets); free(pIndex->pOwn); free(pIndex->pView);
    free(pIndex);
}

static esp_err_t ReadHeader(Reader_t *pReader, const char *pSystem, GameIndex_t *pIndex)
{
    char Expected[32], *pEnd;
    const int Length = snprintf(Expected, sizeof(Expected), "HALCYON-INDEX\t1\t%s\t", pSystem);
    if (Length < 0 || (size_t)Length >= sizeof(Expected) || !NextLine(pReader) ||
        strncmp(pReader->Line, Expected, (size_t)Length)) return ESP_ERR_INVALID_VERSION;
    const unsigned long Lines = strtoul(pReader->Line + Length, &pEnd, 10);
    if (*pEnd || !Lines || Lines > kMaxLines) return ESP_ERR_INVALID_VERSION;
    pIndex->Lines = (uint16_t)Lines;
    pIndex->pOffsets = malloc((Lines + kStep - 1) / kStep * sizeof(*pIndex->pOffsets));
    return pIndex->pOffsets ? ESP_OK : ESP_ERR_NO_MEM;
}

static esp_err_t ReadLines(Reader_t *pReader, const GameSum_t *pCard, const char *pSelected,
                           GameIndex_t *pIndex, size_t *pRow)
{
    GameSum_t Sum = {0};
    for (size_t Line = 0; Line < pIndex->Lines; ++Line) {
        if (Line % kStep == 0) pIndex->pOffsets[Line / kStep] = pReader->Offset;
        unsigned Flags;
        char *pPath = NextLine(pReader) ? ParseLine(pReader->Line, &Flags) : NULL;
        if (!pPath) return ESP_ERR_INVALID_VERSION;
        const unsigned Levels = Depth(pPath);
        if (Levels <= kGameIndexDepth) GameSum_Add(&Sum, pPath);
        if (Levels) {
            /* The first subfolder game: from here rows and lines differ. */
            if (!pIndex->pOwn) {
                pIndex->pOwn = malloc(((size_t)pIndex->Own / kGrow + 1) * kGrow * sizeof(*pIndex->pOwn));
                if (!pIndex->pOwn) return ESP_ERR_NO_MEM;
                for (size_t Row = 0; Row < pIndex->Own; ++Row) pIndex->pOwn[Row] = (uint16_t)Row;
            }
            continue;
        }
        if (pIndex->pOwn && !AddLine(&pIndex->pOwn, pIndex->Own, Line)) return ESP_ERR_NO_MEM;
        AddStart(&pIndex->OwnStarts, pIndex->Own, pPath);
        if (pSelected && !strcmp(pPath, pSelected)) *pRow = pIndex->Own;
        ++pIndex->Own;
    }
    if (NextLine(pReader) || Sum.Count != pCard->Count || Sum.Hashes != pCard->Hashes) return ESP_ERR_INVALID_VERSION;
    return ESP_OK;
}

esp_err_t GameIndex_Open(const char *pFile, const char *pSystem, const GameSum_t *pCard,
                         const char *pSelected, GameIndex_t **ppIndex, size_t *pRow)
{
    *ppIndex = NULL; *pRow = kNoGame;
    struct stat Stat;
    if (stat(pFile, &Stat) || !S_ISREG(Stat.st_mode)) return ESP_ERR_NOT_FOUND;
    GameIndex_t *pIndex = calloc(1, sizeof(*pIndex));
    Reader_t *pReader = OpenReader(pFile, 0);
    esp_err_t Result = pIndex && pReader && (pIndex->pFile = strdup(pFile)) ? ESP_OK : ESP_ERR_NO_MEM;
    if (Result == ESP_OK && pReader->File < 0) Result = ESP_FAIL;
    if (Result == ESP_OK) Result = ReadHeader(pReader, pSystem, pIndex);
    if (Result == ESP_OK) Result = ReadLines(pReader, pCard, pSelected, pIndex, pRow);
    CloseReader(pReader);
    if (Result != ESP_OK) { GameIndex_Close(pIndex); *pRow = kNoGame; return Result; }
    pIndex->Size = (uint32_t)Stat.st_size;
    *ppIndex = pIndex;
    return ESP_OK;
}

size_t GameIndex_Rows(const GameIndex_t *pIndex) { return pIndex->Viewing ? pIndex->Shown : pIndex->Own; }

static size_t LineOf(const GameIndex_t *pIndex, size_t Row)
{
    if (Row >= GameIndex_Rows(pIndex)) return kNoGame;
    const uint16_t *pLines = pIndex->Viewing ? pIndex->pView : pIndex->pOwn;
    return pLines ? pLines[Row] : Row;
}

static size_t RowOf(const GameIndex_t *pIndex, size_t Line)
{
    const size_t Rows = GameIndex_Rows(pIndex);
    for (size_t Row = 0; Line != kNoGame && Row < Rows; ++Row) if (LineOf(pIndex, Row) == Line) return Row;
    return kNoGame;
}

static void DropView(GameIndex_t *pIndex)
{
    free(pIndex->pView);
    pIndex->pView = NULL; pIndex->Shown = 0; pIndex->Viewing = false;
    memset(&pIndex->ViewStarts, 0, sizeof(pIndex->ViewStarts));
}

/* Larger key first; equal keys stay in title order. */
static int ComparePlayed(const void *pLeft, const void *pRight)
{
    const Played_t *Left = pLeft, *Right = pRight;
    if (Left->Key != Right->Key) return Left->Key > Right->Key ? -1 : 1;
    return (int)Left->Line - (int)Right->Line;
}

esp_err_t GameIndex_SetView(GameIndex_t *pIndex, GameIndex_Keep Keep, void *pArg, size_t *pRow)
{
    const size_t Selected = LineOf(pIndex, *pRow);
    DropView(pIndex);
    if (!Keep) { *pRow = RowOf(pIndex, Selected); return ESP_OK; }
    Reader_t *pReader = OpenReader(pIndex->pFile, pIndex->Size);
    Played_t *pPlayed = NULL;
    size_t Played = 0, Rest = 0;
    esp_err_t Result = !pReader ? ESP_ERR_NO_MEM :
        pReader->File >= 0 && Seek(pReader, pIndex->pOffsets[0]) ? ESP_OK : ESP_FAIL;
    for (size_t Line = 0; Result == ESP_OK && Line < pIndex->Lines; ++Line) {
        unsigned Flags;
        char *pPath = NextLine(pReader) ? ParseLine(pReader->Line, &Flags) : NULL;
        if (!pPath) { Result = ESP_FAIL; break; }
        uint32_t Key = 0;
        if (Depth(pPath) > kGameIndexDepth || !Keep(pPath, Flags, &Key, pArg)) continue;
        if (Key) {
            if (Played % 32 == 0) {
                Played_t *pMore = realloc(pPlayed, (Played + 32) * sizeof(*pMore));
                if (!pMore) { Result = ESP_ERR_NO_MEM; break; }
                pPlayed = pMore;
            }
            pPlayed[Played++] = (Played_t){.Key = Key, .Line = (uint16_t)Line};
            continue;
        }
        if (!AddLine(&pIndex->pView, Rest, Line)) { Result = ESP_ERR_NO_MEM; break; }
        AddStart(&pIndex->ViewStarts, Rest, pPath);
        ++Rest;
    }
    CloseReader(pReader);
    if (Result == ESP_OK && Played) {
        /* The played games go in front, as a group of their own for letter jumps. */
        uint16_t *pMore = realloc(pIndex->pView, (Played + Rest) * sizeof(*pMore));
        if (!pMore) Result = ESP_ERR_NO_MEM;
        else {
            pIndex->pView = pMore;
            memmove(pMore + Played, pMore, Rest * sizeof(*pMore));
            qsort(pPlayed, Played, sizeof(*pPlayed), ComparePlayed);
            for (size_t I = 0; I < Played; ++I) pMore[I] = pPlayed[I].Line;
            Starts_t *pStarts = &pIndex->ViewStarts;
            if (pStarts->Count == kStarts) --pStarts->Count;
            for (size_t I = pStarts->Count; I; --I) pStarts->Row[I] = (uint16_t)(pStarts->Row[I - 1] + Played);
            pStarts->Row[0] = 0; ++pStarts->Count;
        }
    }
    free(pPlayed);
    if (Result != ESP_OK) { DropView(pIndex); *pRow = RowOf(pIndex, Selected); return Result; }
    pIndex->Shown = (uint16_t)(Played + Rest);
    pIndex->Viewing = true;
    *pRow = RowOf(pIndex, Selected);
    return ESP_OK;
}

void GameWindow_Free(GameWindow_t *pWindow)
{
    if (!pWindow) return;
    for (size_t I = 0; I < pWindow->Count; ++I) free(pWindow->pPaths[I]);
    free(pWindow);
}

esp_err_t GameIndex_Names(const GameIndex_t *pIndex, size_t Row, GameWindow_t **ppWindow)
{
    *ppWindow = NULL;
    const size_t Rows = GameIndex_Rows(pIndex);
    GameWindow_t *pWindow = calloc(1, sizeof(*pWindow));
    if (!pWindow) return ESP_ERR_NO_MEM;
    if (!Rows) { *ppWindow = pWindow; return ESP_OK; }
    if (Row >= Rows) Row = Rows - 1;
    pWindow->First = Row > kGameWindow / 2 ? Row - kGameWindow / 2 : 0;
    if (Rows > kGameWindow && pWindow->First > Rows - kGameWindow) pWindow->First = Rows - kGameWindow;
    if (Rows <= kGameWindow) pWindow->First = 0;
    Reader_t *pReader = OpenReader(pIndex->pFile, pIndex->Size);
    esp_err_t Result = !pReader ? ESP_ERR_NO_MEM : pReader->File >= 0 ? ESP_OK : ESP_FAIL;
    size_t Next = kNoGame;   /* the line the reader is at */
    while (Result == ESP_OK && pWindow->Count < kGameWindow && pWindow->First + pWindow->Count < Rows) {
        const size_t Line = LineOf(pIndex, pWindow->First + pWindow->Count);
        if (Next == kNoGame || Line < Next || Line - Next >= kStep) {
            if (!Seek(pReader, pIndex->pOffsets[Line / kStep])) { Result = ESP_FAIL; break; }
            Next = Line / kStep * kStep;
        }
        bool Read = true;
        for (; Read && Next <= Line; ++Next) Read = NextLine(pReader);
        unsigned Flags;
        const char *pPath = Read ? ParseLine(pReader->Line, &Flags) : NULL;
        if (!pPath) { Result = ESP_FAIL; break; }
        if (!(pWindow->pPaths[pWindow->Count] = strdup(pPath))) { Result = ESP_ERR_NO_MEM; break; }
        ++pWindow->Count;
    }
    CloseReader(pReader);
    if (Result != ESP_OK) { GameWindow_Free(pWindow); return Result; }
    *ppWindow = pWindow;
    return ESP_OK;
}

size_t GameIndex_Jump(const GameIndex_t *pIndex, size_t Row, int Direction)
{
    const Starts_t *pStarts = pIndex->Viewing ? &pIndex->ViewStarts : &pIndex->OwnStarts;
    if (!pStarts->Count || !Direction) return Row;
    if (Row == kNoGame) return pStarts->Row[Direction > 0 ? 0 : pStarts->Count - 1];
    size_t Group = 0;
    while (Group + 1 < pStarts->Count && pStarts->Row[Group + 1] <= Row) ++Group;
    Group = Direction > 0 ? (Group + 1) % pStarts->Count : (Group + pStarts->Count - 1) % pStarts->Count;
    return pStarts->Row[Group];
}
