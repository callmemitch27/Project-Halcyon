#include "rom_browser.h"

#include "rom_browser_ui.h"
#include "button.h"
#include "fpga_tx.h"
#include "osd.h"
#include "sd_card.h"
#include "virtual_cart.h"
#include "rom_title.h"
#include "cheats.h"
#include "recent_games.h"
#include "cart_store.h"
#include "rom_view.h"
#include "game_index.h"
#include "play_counts.h"
#include "last_game.h"
#include "core_switch.h"
#include "auto_state.h"
#include "state_file.h"
#include "boot_resume.h"
#include "native_state_control.h"

#include <dirent.h>
#include <errno.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#ifdef ESP_PLATFORM
#include "esp_timer.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
static void TraceCatalog(const char *Phase, esp_err_t Error)
{
    printf("ROM_BROWSER_SCAN phase=%s error=%s time_ms=%lld heap=%lu stack=%u\n",
           Phase, esp_err_to_name(Error), (long long)(esp_timer_get_time() / 1000),
           (unsigned long)esp_get_free_heap_size(),
           (unsigned)uxTaskGetStackHighWaterMark(NULL));
}
#else
#define TraceCatalog(Phase, Error) ((void)0)
#endif

#ifndef ROM_BROWSER_ROOT
#define ROM_BROWSER_ROOT "/sdcard/CHROMAGIC/BACKUPS"
#endif
static const char *const RomDirectory = ROM_BROWSER_ROOT;
enum { kPathSize = 320, kSavePathReserve = 5 };
static char CurrentDirectory[kPathSize] = ROM_BROWSER_ROOT;
static bool RecentView;
/* Halcyon: favourites live in one text file of absolute ROM paths; each system
 * folder gets a virtual "Favourites" folder listing that system's favourites. */
#ifndef ROM_BROWSER_FAVORITES
#define ROM_BROWSER_FAVORITES "/sdcard/CHROMAGIC/FAVORITES.TXT"
#endif
#ifndef ROM_BROWSER_CHEATS
#define ROM_BROWSER_CHEATS "/sdcard/CHROMAGIC/CHEATS"
#endif
#ifndef ROM_BROWSER_INDEX
#define ROM_BROWSER_INDEX "/sdcard/CHROMAGIC/INDEX"
#endif
static bool FavoritesView;
static const char kFavoritesFolder[] = "Favourites";
/* The inserted cartridge's Halcyon games (cart_store.c), shown as a
 * "Cartridge" folder at the library root. */
static bool CartView;
static const char kCartFolder[] = "Cartridge";
static bool CartLibrary;   /* no microSD card: the cartridge's games are the top folder */
/* The Favourites menu: every system's favourites in one list, in place of a folder.
 * CurrentDirectory stays where Games is. */
static bool AllFavorites;
/* A folder with more games than fit in memory (~95 KB free while browsing, about
 * 50 bytes a game) lists letter ranges instead ("A-F", "G-L", ...), each holding at
 * most kRangeTarget games where the letters allow; opening one reads only its games.
 * With the installer's index for the folder it is one list instead (see Big).
 * Buckets: 0 = titles starting below 'A' (digits, symbols), 1-26 = A-Z, 27 = later. */
enum { kListLimit = 600, kRangeTarget = 400, kBuckets = 28 };
static struct { bool Active; unsigned char Lo, Hi; } Range;

/* Flags as bits: 16 bytes a game on the ESP32, sort key included (20 before). */
typedef struct {
    char *pName;
    char *pPath;
    uint32_t Played; /* Halcyon: play-count sort key while a sorted view is shown */
    bool Directory : 1;
    bool Recent : 1;
    bool Cart : 1;
    bool Pinned : 1; /* the cartridge's own game: first in the Cartridge list */
    bool Range : 1;  /* a letter range of a big folder; Lo/Hi are buckets */
    bool Favorites : 1; /* the virtual Favourites folder */
    bool Favorite : 1;  /* this game is a favourite */
    unsigned char Lo, Hi;
} RomEntry_t;

typedef struct RomCatalog {
    RomEntry_t *pEntries;
    size_t Count;
    size_t Capacity;
} RomCatalog_t;

static RomCatalog_t Catalog;
/* Halcyon: search and filters show a subset of the catalog. Indices given to
 * the UI are positions in this view; the catalog itself is unchanged. */
static struct { size_t *pMap; size_t Count, Capacity, Base; bool Active; } View;
static size_t Raw(size_t Index)
{
    if (!View.Active) return Index;
    return Index < View.Count ? View.pMap[Index] : (size_t)-1;
}
static size_t Visible(size_t RawIndex)
{
    if (!View.Active) return RawIndex;
    for (size_t I = 0; I < View.Count; ++I) if (View.pMap[I] == RawIndex) return I;
    return 0;
}
static void ResetView(void)
{
    /* Games found in subfolders for a search were appended after the folder's own entries. */
    if (View.Active)
        while (Catalog.Count > View.Base) {
            --Catalog.Count;
            free(Catalog.pEntries[Catalog.Count].pName);
            free(Catalog.pEntries[Catalog.Count].pPath);
        }
    free(View.pMap);
    View.pMap = NULL; View.Count = View.Capacity = View.Base = 0; View.Active = false;
}
/* Halcyon: a big system folder listed from the installer's index (game_index.h).
 * The catalog then holds only the folders, which come first; the games follow.
 * pNames is read and replaced on the UI task while a list is on screen; the
 * worker leaves new names in NextNames and frees pNames only while opening or
 * closing a folder. List tells names of the current list from older ones. */
static struct {
    GameIndex_t *pIndex;
    GameWindow_t *pNames;
    uint32_t *pFavorites; size_t Favorites;   /* sorted path hashes */
    size_t Restore;                            /* row remembered for this folder, or kNoGame */
    unsigned List;
    bool Viewing;                              /* a search, filter or sort: no folders */
} Big = {.Restore = (size_t)-1};
static _Atomic(GameWindow_t *) NextNames;
static atomic_bool NamesFailed;

static void CloseBig(void)
{
    GameIndex_Close(Big.pIndex);
    GameWindow_Free(Big.pNames);
    GameWindow_Free(atomic_exchange(&NextNames, NULL));
    free(Big.pFavorites);
    Big.pIndex = NULL; Big.pNames = NULL; Big.pFavorites = NULL; Big.Favorites = 0;
    Big.Restore = kNoGame; Big.Viewing = false; ++Big.List;
    atomic_store(&NamesFailed, false);
}

/* The game row at a list position; kNoGame for a folder or without an index. */
static size_t BigRow(size_t Index)
{
    if (!Big.pIndex) return kNoGame;
    if (Big.Viewing) return Index;
    return Index >= Catalog.Count ? Index - Catalog.Count : kNoGame;
}
static size_t BigPosition(size_t Row) { return Big.Viewing ? Row : Catalog.Count + Row; }

/* Where a game's name is in the window; kGameWindow while it is not read yet. */
static size_t BigSlot(size_t Index)
{
    const size_t Row = BigRow(Index);
    const GameWindow_t *pNames = Big.pNames;
    if (Row == kNoGame || !pNames || pNames->View != Big.List || Row < pNames->First ||
        Row - pNames->First >= pNames->Count) return kGameWindow;
    return Row - pNames->First;
}
static const char *BigPath(size_t Index)
{
    const size_t Slot = BigSlot(Index);
    return Slot < kGameWindow ? Big.pNames->pPaths[Slot] : NULL;
}

/* Bounded session-only location cache: no flash writes while browsing.
 * Mode: 0 folder, 1 Recent, 2 a system's favourites, 3 all favourites. */
static struct { char Directory[kPathSize], Name[kPathSize]; unsigned char Mode; int Range; } Locations[8];
static unsigned NextLocation;

static bool IsRomName(const char *pName)
{
    if (pName == NULL || RomTitle_IsDemo(pName))
    {
        return false;
    }
    /* No-Intro BIOS dumps share cartridge extensions but are system firmware,
     * not launchable games. Keep them on disk while excluding them from play. */
    if (strncasecmp(pName, "[BIOS]", 6) == 0)
    {
        return false;
    }
    const char *pDot = strrchr(pName, '.');
    return pDot != NULL &&
           (strcasecmp(pDot, ".gb") == 0 || strcasecmp(pDot, ".gbc") == 0 || strcasecmp(pDot, ".gg") == 0 ||
            strcasecmp(pDot, ".sms") == 0 || strcasecmp(pDot, ".sg") == 0 || strcasecmp(pDot, ".nes") == 0 ||
            strcasecmp(pDot, ".lnx") == 0 || strcasecmp(pDot, ".lyx") == 0 || strcasecmp(pDot, ".o") == 0);
}

static int CompareNames(const void *pLeft, const void *pRight)
{
    const RomEntry_t *Left = pLeft, *Right = pRight;
    if (Left->Pinned != Right->Pinned) return Left->Pinned ? -1 : 1;
    if (Left->Recent != Right->Recent) return Left->Recent ? -1 : 1;
    if (Left->Favorites != Right->Favorites) return Left->Favorites ? -1 : 1;
    if (Left->Range != Right->Range) return Left->Range ? -1 : 1;   /* ranges keep letter order, then folders */
    if (Left->Directory != Right->Directory) return Left->Directory ? -1 : 1;
    return RomTitle_Compare(Left->pName, Right->pName, Left->Directory);
}

static void CloseCatalog(void)
{
    ResetView();
    CloseBig();
    for (size_t i = 0; i < Catalog.Count; ++i)
    {
        free(Catalog.pEntries[i].pName);
        free(Catalog.pEntries[i].pPath);
    }
    free(Catalog.pEntries);
    Catalog.pEntries = NULL;
    Catalog.Count = 0;
    Catalog.Capacity = 0;
}

static esp_err_t AppendName(const char *pName, bool Directory)
{
    if (Catalog.Count == Catalog.Capacity)
    {
        /* Doubling a big catalog needs one free block twice its size while
         * memory is tight (about 25 KB free in a 500-game folder after Wi-Fi
         * has run), so past 256 entries it grows 64 at a time. */
        const size_t Capacity = !Catalog.Capacity ? 32 :
            Catalog.Capacity < 256 ? Catalog.Capacity * 2 : Catalog.Capacity + 64;
        RomEntry_t *Expanded = realloc(Catalog.pEntries, Capacity * sizeof(*Expanded));
        if (!Expanded) return ESP_ERR_NO_MEM;
        Catalog.pEntries = Expanded;
        Catalog.Capacity = Capacity;
    }
    Catalog.pEntries[Catalog.Count] = (RomEntry_t){.pName = strdup(pName)};
    if (Catalog.pEntries[Catalog.Count].pName == NULL)
    {
        return ESP_ERR_NO_MEM;
    }
    Catalog.pEntries[Catalog.Count++].Directory = Directory;
    return ESP_OK;
}

static bool AtRoot(void)
{
    return !AllFavorites && !CartView && !Range.Active && strcmp(CurrentDirectory, RomDirectory) == 0;
}

static unsigned Bucket(const char *pName)
{
    char First[2];
    RomTitle_Make(pName, false, First, sizeof(First));   /* sort order is by this title */
    const unsigned char C = (unsigned char)First[0];
    return C < 'A' ? 0 : C <= 'Z' ? C - 'A' + 1 : kBuckets - 1;
}

static char BucketLetter(unsigned B)
{
    return B == 0 ? '0' : B < kBuckets - 1 ? (char)('A' + B - 1) : '#';
}

/* Over the limit: free the games read so far, keep the folders. */
static void DropGames(void)
{
    size_t Kept = 0;
    for (size_t I = 0; I < Catalog.Count; ++I) {
        if (Catalog.pEntries[I].Directory) { Catalog.pEntries[Kept++] = Catalog.pEntries[I]; continue; }
        free(Catalog.pEntries[I].pName);
        free(Catalog.pEntries[I].pPath);
    }
    Catalog.Count = Kept;
}

/* "0-9", "A" or "A-F". */
static void RangeName(unsigned Lo, unsigned Hi, char *Name, size_t Size)
{
    if (Lo == 0 && Hi == 0) snprintf(Name, Size, "0-9");
    else if (Lo == Hi) snprintf(Name, Size, "%c", BucketLetter(Lo));
    else snprintf(Name, Size, "%c-%c", BucketLetter(Lo), BucketLetter(Hi));
}

/* Consecutive letters merged up to kRangeTarget games; a single letter may hold more. */
static esp_err_t AppendRanges(const size_t Counts[kBuckets])
{
    esp_err_t Result = ESP_OK;
    for (unsigned B = 0; B < kBuckets && Result == ESP_OK;) {
        if (!Counts[B]) { ++B; continue; }
        const unsigned Lo = B;
        size_t Games = Counts[B++];
        while (B < kBuckets && (!Counts[B] || Games + Counts[B] <= kRangeTarget)) Games += Counts[B++];
        unsigned Hi = B - 1;
        while (Hi > Lo && !Counts[Hi]) --Hi;
        char Label[8];
        RangeName(Lo, Hi, Label, sizeof(Label));
        Result = AppendName(Label, true);
        if (Result == ESP_OK) {
            RomEntry_t *pEntry = &Catalog.pEntries[Catalog.Count - 1];
            pEntry->Range = true; pEntry->Lo = (unsigned char)Lo; pEntry->Hi = (unsigned char)Hi;
        }
    }
    return Result;
}

static RecentSystem_t CurrentSystem(void)
{
    if (AtRoot() || CartView || AllFavorites) return kRecentNone;
    const char *Name=CurrentDirectory+strlen(RomDirectory)+1;
    return !strcasecmp(Name,"GB") ? kRecentGB : !strcasecmp(Name,"GBC") ? kRecentGBC :
        !strcasecmp(Name,"GG") ? kRecentGG : !strcasecmp(Name,"SMS") ? kRecentSMS : !strcasecmp(Name,"NES") ? kRecentNES :
        !strcasecmp(Name,"LYNX") ? kRecentLynx : !strcasecmp(Name,"SG") ? kRecentSG : kRecentNone;
}

/* At most 20 stat calls, on the existing worker-owned SD mount. */
static esp_err_t AppendRecent(void)
{
    RecentSystem_t System=CurrentSystem();
    if (!System) return ESP_OK;
    RecentGames_t *Games=malloc(sizeof(*Games));
    if (!Games) { printf("RECENT_GAMES no_memory\n"); return ESP_OK; } /* History never prevents ordinary browsing. */
    esp_err_t Result=RecentGames_Read(System,Games);
    if (Result!=ESP_OK) {
        printf("RECENT_GAMES read_error=%s\n",esp_err_to_name(Result));
        free(Games); return ESP_OK; /* History never prevents ordinary browsing. */
    }
    for (size_t I=0;I<Games->Count;++I) {
        struct stat Stat;
        const char *Path=Games->Paths[I];
        if (!IsRomName(strrchr(Path,'/')+1)) continue;
        if (strlen(Path)+kSavePathReserve>=kPathSize || stat(Path,&Stat) || !S_ISREG(Stat.st_mode)) continue;
        if (!RecentView) {
            Result=AppendName("Recent",true);
            if (Result==ESP_OK) Catalog.pEntries[Catalog.Count-1].Recent=true;
            break;
        }
        Result=AppendName(strrchr(Path,'/')+1,false);
        if (Result!=ESP_OK) break;
        Catalog.pEntries[Catalog.Count-1].pPath=strdup(Path);
        if (!Catalog.pEntries[Catalog.Count-1].pPath) { Result=ESP_ERR_NO_MEM; break; }
    }
    free(Games);
    return Result;
}

/* Reads the favourites file into a new buffer sized to the file plus Spare
 * bytes, at most kRomFavoritesMax (*pCapacity). An absent file with no Spare
 * allocates nothing (*ppText NULL, length 0): opening a folder right after a
 * big one has fragmented the heap must not need a large block. The SD card
 * must be mounted. */
static esp_err_t ReadFavorites(char **ppText, size_t *pLength, size_t Spare, size_t *pCapacity)
{
    *ppText = NULL;
    *pLength = 0;
    struct stat Stat;
    const size_t Size = stat(ROM_BROWSER_FAVORITES, &Stat) == 0 && S_ISREG(Stat.st_mode) ? (size_t)Stat.st_size : 0;
    size_t Capacity = Size + Spare;
    if (Capacity > kRomFavoritesMax) Capacity = kRomFavoritesMax;
    if (pCapacity) *pCapacity = Capacity;
    if (!Capacity) return ESP_OK;
    *ppText = malloc(Capacity);
    if (!*ppText) return ESP_ERR_NO_MEM;
    if (!Size) return ESP_OK;
    FILE *pFile = fopen(ROM_BROWSER_FAVORITES, "rb");
    if (!pFile) return ESP_OK;
    *pLength = fread(*ppText, 1, Capacity, pFile);
    const bool Failed = ferror(pFile);
    fclose(pFile);
    return Failed ? ESP_FAIL : ESP_OK;
}

static bool EntryPath(size_t RawIndex, char *Path, size_t Size)
{
    if (RawIndex >= Catalog.Count || Catalog.pEntries[RawIndex].Directory) return false;
    const int Length = Catalog.pEntries[RawIndex].pPath ? snprintf(Path, Size, "%s", Catalog.pEntries[RawIndex].pPath) :
        snprintf(Path, Size, "%s/%s", CartView ? CART_STORE_ROOT : CurrentDirectory, Catalog.pEntries[RawIndex].pName);
    return Length >= 0 && (size_t)Length < Size;
}

/* Sets each game's Favorite bit from the file: one hash per path, one lookup per game. */
static void MarkFavorites(void)
{
    char *pText; size_t Length;
    if (ReadFavorites(&pText, &Length, 0, NULL) != ESP_OK || !Length) { free(pText); return; }
    enum { kMaxFavorites = 512 };
    uint32_t *pHashes = malloc(kMaxFavorites * sizeof(*pHashes));
    if (pHashes) {
        const size_t Count = RomView_FavoriteHashes(pText, Length, pHashes, kMaxFavorites);
        RomView_SortHashes(pHashes, Count);
        char Path[kPathSize];
        for (size_t I = 0; I < Catalog.Count; ++I)
            if (EntryPath(I, Path, sizeof(Path)))
                Catalog.pEntries[I].Favorite = RomView_HasHash(pHashes, Count, RomView_Hash(Path, sizeof(Path)));
    }
    free(pHashes); free(pText);
}

/* The system folder a favourite must sit in to be listed here: "<root>/GB/". */
static bool SystemPrefix(char *Prefix, size_t Size)
{
    if (CurrentSystem() == kRecentNone) return false;
    const int Length = snprintf(Prefix, Size, "%s/", CurrentDirectory);
    return Length >= 0 && (size_t)Length < Size;
}

static bool FileExists(const char *pPath)
{
    struct stat Stat;
    return !stat(pPath, &Stat) && S_ISREG(Stat.st_mode);
}

/* Whether the inserted cartridge holds this game. */
static bool CartGameExists(const char *pPath)
{
    char Own[kPathSize];
    if (CartStore_IsOwnGamePath(pPath)) return CartStore_OwnGame(Own, sizeof(Own)) && !strcmp(Own, pPath);
    CartStoreEntry_t Entry;
    for (size_t I = 0; CartStore_Entry(I, &Entry); ++I)
        if (!strcasecmp(Entry.Name, pPath + sizeof(CART_STORE_ROOT))) return true;
    return false;
}

typedef struct { esp_err_t Result; bool Found; bool List; } FavoriteVisit_t;
static void VisitFavorite(const char *pPath, size_t Length, void *pArg)
{
    FavoriteVisit_t *Visit = pArg;
    if (Visit->Result != ESP_OK || (Visit->Found && !Visit->List)) return;
    char Path[kPathSize];
    if (Length + kSavePathReserve >= sizeof(Path)) return;
    memcpy(Path, pPath, Length); Path[Length] = '\0';
    const char *pName = strrchr(Path, '/');
    if (!pName || !IsRomName(pName + 1)) return;
    if (CartStore_IsCartPath(Path) ? !CartGameExists(Path) : strncmp(Path, RomDirectory, strlen(RomDirectory)) || !FileExists(Path)) return;
    Visit->Found = true;
    if (!Visit->List) return;
    Visit->Result = AppendName(pName + 1, false);
    if (Visit->Result != ESP_OK) return;
    RomEntry_t *pEntry = &Catalog.pEntries[Catalog.Count - 1];
    pEntry->Favorite = true;
    if (!(pEntry->pPath = strdup(Path))) Visit->Result = ESP_ERR_NO_MEM;
}

/* All of them, whatever their system. */
static esp_err_t AppendAllFavorites(void)
{
    char *pText; size_t Length;
    FavoriteVisit_t Visit = {.Result = ReadFavorites(&pText, &Length, 0, NULL), .List = true};
    if (Visit.Result == ESP_OK && Length) RomView_EachFavorite(pText, Length, "", VisitFavorite, &Visit);
    free(pText);
    return Visit.Result;
}

/* In a system folder: the virtual "Favourites" folder when any of this
 * system's favourites exist; inside it, those games. */
static esp_err_t AppendFavorites(void)
{
    char Prefix[kPathSize];
    if (!SystemPrefix(Prefix, sizeof(Prefix))) return ESP_OK;
    char *pText; size_t Length;
    esp_err_t Result = ReadFavorites(&pText, &Length, 0, NULL);
    if (Result != ESP_OK || !Length) {
        /* Favourites never prevent ordinary browsing. */
        if (Result != ESP_OK) printf("FAVORITES read_error=%s\n", esp_err_to_name(Result));
        free(pText); return ESP_OK;
    }
    FavoriteVisit_t Visit = {.Result = ESP_OK, .List = FavoritesView};
    RomView_EachFavorite(pText, Length, Prefix, VisitFavorite, &Visit);
    free(pText);
    if (Visit.Result != ESP_OK) {
        if (FavoritesView) return Visit.Result;   /* inside the folder the list is the point */
        printf("FAVORITES list_error=%s\n", esp_err_to_name(Visit.Result));
        return ESP_OK;
    }
    if (!FavoritesView && Visit.Found) {
        Result = AppendName(kFavoritesFolder, true);
        if (Result == ESP_OK) Catalog.pEntries[Catalog.Count - 1].Favorites = true;
        return Result;
    }
    return ESP_OK;
}

/* Remembered locations tell a range view apart from its folder's top level. */
static int RangeKey(void) { return Range.Active && !AllFavorites ? Range.Lo : -1; }

static unsigned char ViewMode(void) { return AllFavorites ? 3 : RecentView ? 1 : FavoritesView ? 2 : 0; }
static const char *LocationKey(void) { return AllFavorites ? "" : CurrentDirectory; }

/* The entry last selected in the open folder; NULL when there is none. */
static const char *Remembered(void)
{
    for (unsigned Slot = 0; Slot < 8; ++Slot)
        if (Locations[Slot].Mode==ViewMode() && Locations[Slot].Range==RangeKey() && !strcmp(Locations[Slot].Directory, LocationKey()))
            return Locations[Slot].Name;
    return NULL;
}

/* Visits every file in the folder Path (Length bytes, a buffer of kPathSize)
 * and up to Levels of subfolders with its path below byte Root of Path. */
typedef void (*WalkVisit_t)(const char *pRelative, void *pArg);
static void Walk(char *Path, size_t Length, size_t Root, unsigned Levels, WalkVisit_t Visit, void *pArg)
{
    DIR *pDirectory = opendir(Path);
    if (!pDirectory) return;   /* a folder we cannot read adds nothing */
    for (struct dirent *pEntry; (pEntry = readdir(pDirectory)) != NULL;) {
        if (pEntry->d_name[0] == '.') continue;
        const size_t Name = strlen(pEntry->d_name);
        if (Length + 1 + Name + kSavePathReserve >= kPathSize) continue;
        Path[Length] = '/';
        memcpy(Path + Length + 1, pEntry->d_name, Name + 1);
        if (pEntry->d_type != DT_DIR) Visit(Path + Root, pArg);
        else if (Levels) Walk(Path, Length + 1 + Name, Root, Levels - 1, Visit, pArg);
        Path[Length] = '\0';
    }
    closedir(pDirectory);
}

static void SumGame(const char *pRelative, void *pArg)
{
    if (IsRomName(strrchr(pRelative, '/') + 1)) GameSum_Add(pArg, pRelative);
}

/* (Re)reads the favourites as sorted path hashes, for the index's games. */
static void ReadBigFavorites(void)
{
    char *pText; size_t Length;
    free(Big.pFavorites);
    Big.pFavorites = NULL; Big.Favorites = 0;
    if (ReadFavorites(&pText, &Length, 0, NULL) == ESP_OK && Length) {
        size_t Lines = 1;
        for (size_t I = 0; I < Length; ++I) Lines += pText[I] == '\n';
        if ((Big.pFavorites = malloc(Lines * sizeof(*Big.pFavorites)))) {
            Big.Favorites = RomView_FavoriteHashes(pText, Length, Big.pFavorites, Lines);
            RomView_SortHashes(Big.pFavorites, Big.Favorites);
        }
    }
    free(pText);
}

static bool BigFullPath(const char *pRelative, char *Path, size_t Size)
{
    const int Length = snprintf(Path, Size, "%s/%s", CurrentDirectory, pRelative);
    return Length >= 0 && (size_t)Length < Size;
}

/* The names around a game row, favourites marked. SD card mounted. */
static esp_err_t ReadNames(size_t Row, GameWindow_t **ppNames)
{
    const esp_err_t Result = GameIndex_Names(Big.pIndex, Row == kNoGame ? 0 : Row, ppNames);
    if (Result != ESP_OK) return Result;
    char Path[kPathSize];
    (*ppNames)->View = Big.List;
    for (size_t I = 0; I < (*ppNames)->Count; ++I)
        (*ppNames)->Favorite[I] = BigFullPath((*ppNames)->pPaths[I], Path, sizeof(Path)) &&
            RomView_HasHash(Big.pFavorites, Big.Favorites, RomView_Hash(Path, sizeof(Path)));
    return ESP_OK;
}

/* Opens the installer's index for a system folder too big for the catalog,
 * which holds just its folders now. Card is the folder's own games; those in
 * subfolders are added here. False (the letter ranges, as without an index)
 * unless the index lists exactly the games on the card. */
static bool OpenBig(GameSum_t Card)
{
    if (CurrentSystem() == kRecentNone) return false;
    char Path[kPathSize], File[kPathSize], System[8];
    const size_t Root = strlen(CurrentDirectory) + 1;
    for (size_t I = 0; I < Catalog.Count; ++I) {
        if (!BigFullPath(Catalog.pEntries[I].pName, Path, sizeof(Path))) continue;
        Walk(Path, strlen(Path), Root, kGameIndexDepth - 1, SumGame, &Card);
    }
    const char *pName = CurrentDirectory + strlen(RomDirectory) + 1;
    size_t Length = 0;
    for (; pName[Length] && Length + 1 < sizeof(System); ++Length)
        System[Length] = pName[Length] >= 'a' && pName[Length] <= 'z' ? pName[Length] - 32 : pName[Length];
    System[Length] = '\0';
    if (snprintf(File, sizeof(File), "%s/%s.TXT", ROM_BROWSER_INDEX, System) >= (int)sizeof(File)) return false;
    esp_err_t Result = GameIndex_Open(File, System, &Card, Remembered(), &Big.pIndex, &Big.Restore);
    if (Result == ESP_OK) {
        ReadBigFavorites();
        Result = ReadNames(Big.Restore, &Big.pNames);
    }
    printf("GAME_INDEX system=%s games=%u result=%s\n", System, (unsigned)Card.Count, esp_err_to_name(Result));
    if (Result != ESP_OK) CloseBig();
    return Result == ESP_OK;
}

static esp_err_t ReadCatalog(size_t *pCount, bool ResumeLocation)
{
    if (pCount == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    CloseCatalog();
    TraceCatalog("mount", ESP_OK);

    /* Read the cartridge's directory first: with no microSD card, a cartridge
     * carrying Halcyon games gets the internal store (sd_card.h). */
    (void)CartStore_Refresh(false);
    sdmmc_card_t *pCard = NULL;
    esp_err_t Result = SDCard_Mount(&pCard);
    if (Result != ESP_OK)
    {
        TraceCatalog("mount_failed", Result);
        return Result;
    }

    TraceCatalog("directory", ESP_OK);

    if (AllFavorites) {
        Result = AppendAllFavorites();
        goto Cleanup;
    }

    /* No microSD card: the cartridge's games are the whole library. */
    CartLibrary = SDCard_IsVirtual();
    if (CartView || CartLibrary) {
        const size_t Count = CartStore_Refresh(false);
        char Own[kPathSize];
        if (CartStore_OwnGame(Own, sizeof(Own))) {
            Result = AppendName(strrchr(Own, '/') + 1, false);
            if (Result == ESP_OK && !(Catalog.pEntries[Catalog.Count-1].pPath = strdup(Own))) Result = ESP_ERR_NO_MEM;
            if (Result == ESP_OK) Catalog.pEntries[Catalog.Count-1].Pinned = true;
        }
        for (size_t I = 0; Result == ESP_OK && I < Count; ++I) {
            CartStoreEntry_t Entry;
            char Path[kPathSize];
            if (!CartStore_Entry(I, &Entry) || !IsRomName(Entry.Name)) continue;
            snprintf(Path, sizeof(Path), "%s/%s", CART_STORE_ROOT, Entry.Name);
            Result = AppendName(Entry.Name, false);
            if (Result == ESP_OK && !(Catalog.pEntries[Catalog.Count-1].pPath = strdup(Path))) Result = ESP_ERR_NO_MEM;
        }
        goto Cleanup;
    }

    if (FavoritesView) {
        struct stat Stat;
        if (ResumeLocation && (stat(CurrentDirectory,&Stat) || !S_ISDIR(Stat.st_mode))) {
            FavoritesView=false; strcpy(CurrentDirectory,RomDirectory);
        } else {
            Result=AppendFavorites();
            goto Cleanup;
        }
    }

    if (RecentView) {
        struct stat Stat;
        if (ResumeLocation && (stat(CurrentDirectory,&Stat) || !S_ISDIR(Stat.st_mode))) {
            RecentView=false; strcpy(CurrentDirectory,RomDirectory);
        } else {
            Result=AppendRecent();
            goto Cleanup;
        }
    }

    DIR *pDirectory = opendir(CurrentDirectory);
    if (pDirectory == NULL && ResumeLocation && !AtRoot() &&
        (errno == ENOENT || errno == ENOTDIR))
    {
        strcpy(CurrentDirectory, RomDirectory);
        Range.Active = false;
        pDirectory = opendir(CurrentDirectory);
    }
    if (pDirectory == NULL)
    {
        Result = errno == ENOENT && AtRoot() ? ESP_OK : ESP_FAIL;
        goto Cleanup;
    }

    size_t Counts[kBuckets] = {0};
    size_t Games = 0;
    GameSum_t Sum = {0};
    bool Over = false;
    for (;;)
    {
        errno = 0;
        struct dirent *pEntry = readdir(pDirectory);
        if (pEntry == NULL)
        {
            if (errno != 0) Result = ESP_FAIL;
            break;
        }
        /* Finder's AppleDouble files retain .gb/.gbc extensions but contain
         * metadata, not ROMs. Hidden folders are not library entries either. */
        if (pEntry->d_name[0] == '.')
        {
            continue;
        }

        char Path[kPathSize];
        const int Length = snprintf(Path, sizeof(Path), "%s/%s", CurrentDirectory,
                                    pEntry->d_name);
        if (Length < 0 || Length >= (int)sizeof(Path))
        {
            continue;
        }
        /* ESP-IDF FATFS supplies d_type from the directory entry. Calling
         * stat for every name rescans the directory and makes this quadratic. */
        bool Directory = pEntry->d_type == DT_DIR;
        bool Regular = pEntry->d_type == DT_REG;
        if (pEntry->d_type == DT_UNKNOWN)
        {
            struct stat Stat;
            if (stat(Path, &Stat) != 0) continue;
            Directory = S_ISDIR(Stat.st_mode);
            Regular = S_ISREG(Stat.st_mode);
        }
        if (!Directory && (!Regular || !IsRomName(pEntry->d_name) ||
                           Length + kSavePathReserve >= kPathSize)) continue;
        if (Directory) {
            if (Range.Active) continue;   /* folders are listed beside the ranges */
            Result = AppendName(pEntry->d_name, true);
            if (Result != ESP_OK) break;
            continue;
        }
        const unsigned B = Bucket(pEntry->d_name);
        if (Range.Active && (B < Range.Lo || B > Range.Hi)) continue;
        ++Counts[B];
        GameSum_Add(&Sum, pEntry->d_name);
        if (Over) continue;
        if (!Range.Active && ++Games > kListLimit) { Over = true; DropGames(); continue; }
        Result = AppendName(pEntry->d_name, false);
        if (Result == ESP_ERR_NO_MEM && !Range.Active) {
            /* Out of memory below the limit (little free heap): fall back to ranges. */
            Over = true; DropGames(); Result = ESP_OK; continue;
        }
        if (Result != ESP_OK) break;
    }
    if (closedir(pDirectory) != 0 && Result == ESP_OK)
    {
        Result = ESP_FAIL;
    }
    if (Result == ESP_OK && Over && !OpenBig(Sum)) Result = AppendRanges(Counts);
    if (Result==ESP_OK && !Range.Active) Result=AppendRecent();
    if (Result==ESP_OK && !Range.Active) Result=AppendFavorites();
    /* The cartridge folder, when the inserted cart carries Halcyon games
     * or a game of its own. */
    char OwnPath[kPathSize];
    if (Result == ESP_OK && AtRoot() && (CartStore_Refresh(false) > 0 || CartStore_OwnGame(OwnPath, sizeof(OwnPath)))) {
        Result = AppendName(kCartFolder, true);
        if (Result == ESP_OK) Catalog.pEntries[Catalog.Count-1].Cart = true;
    }

Cleanup:
    if (Result == ESP_OK && !AllFavorites) MarkFavorites();
    TraceCatalog("unmount", Result);
    {
        const esp_err_t UnmountResult = SDCard_Unmount(pCard);
        if (Result == ESP_OK && UnmountResult != ESP_OK)
        {
            Result = UnmountResult;
        }
    }
    if (Result != ESP_OK)
    {
        CloseCatalog();
        return Result;
    }

    if (Catalog.Count > 1 && !RecentView)
    {
        TraceCatalog("sort", ESP_OK);
        qsort(Catalog.pEntries, Catalog.Count, sizeof(*Catalog.pEntries),
              CompareNames);
    }
    *pCount = Catalog.Count + (Big.pIndex ? GameIndex_Rows(Big.pIndex) : 0);
    TraceCatalog("complete", ESP_OK);
    return ESP_OK;
}

static esp_err_t OpenCatalog(size_t *pCount)
{
    AllFavorites = false;
    return ReadCatalog(pCount, true);
}

static void Remember(size_t Index);
/* The top folder, with the entry selected that Games was last in. */
static esp_err_t OpenTop(size_t *pCount)
{
    char Name[64] = "";
    const bool WasCart = CartView;
    const char *pBelow = CurrentDirectory + strlen(RomDirectory);
    if (*pBelow) snprintf(Name, sizeof(Name), "%.*s", (int)strcspn(pBelow + 1, "/"), pBelow + 1);
    AllFavorites = CartView = RecentView = FavoritesView = Range.Active = false;
    snprintf(CurrentDirectory, sizeof(CurrentDirectory), "%s", RomDirectory);
    const esp_err_t Result = ReadCatalog(pCount, true);
    for (size_t I = 0; Result == ESP_OK && (WasCart || Name[0]) && I < Catalog.Count; ++I)
        if (Catalog.pEntries[I].Directory && (WasCart ? Catalog.pEntries[I].Cart : !strcmp(Catalog.pEntries[I].pName, Name))) { Remember(I); break; }
    return Result;
}

static esp_err_t OpenFavorites(size_t *pCount)
{
    AllFavorites = true;
    CartView = RecentView = FavoritesView = Range.Active = false;   /* left by Games; Recent is not sorted */
    return ReadCatalog(pCount, false);
}

static const char *NameAt(size_t Index)
{
    if (BigRow(Index) != kNoGame) {
        const char *pPath = BigPath(Index), *pSlash = pPath ? strrchr(pPath, '/') : NULL;
        return pSlash ? pSlash + 1 : pPath;
    }
    Index = Raw(Index);
    return Index < Catalog.Count ? Catalog.pEntries[Index].pName : NULL;
}

static bool IsDirectory(size_t Index)
{
    if (BigRow(Index) != kNoGame) return false;
    Index = Raw(Index);
    return Index < Catalog.Count && Catalog.pEntries[Index].Directory;
}

static esp_err_t EnterDirectory(size_t Index, size_t *pCount)
{
    if (!IsDirectory(Index) || pCount == NULL) return ESP_ERR_INVALID_ARG;
    Index = Raw(Index);
    if (Catalog.pEntries[Index].Favorites) {
        FavoritesView=true;
        return ReadCatalog(pCount,false);
    }
    if (Catalog.pEntries[Index].Recent) {
        RecentView=true;
        return ReadCatalog(pCount,false);
    }
    if (Catalog.pEntries[Index].Cart) {
        CartView=true;
        (void)CartStore_Refresh(true);
        return ReadCatalog(pCount,false);
    }
    if (Catalog.pEntries[Index].Range) {
        Range.Active=true; Range.Lo=Catalog.pEntries[Index].Lo; Range.Hi=Catalog.pEntries[Index].Hi;
        return ReadCatalog(pCount,false);
    }
    char Path[kPathSize];
    const int Length = snprintf(Path, sizeof(Path), "%s/%s", CurrentDirectory,
                                Catalog.pEntries[Index].pName);
    if (Length < 0 || Length >= (int)sizeof(Path)) return ESP_ERR_INVALID_SIZE;
    memcpy(CurrentDirectory, Path, Length + 1);
    return ReadCatalog(pCount, false);
}

static esp_err_t ParentDirectory(size_t *pCount, size_t *pSelected)
{
    if (AtRoot() || AllFavorites || pCount == NULL || pSelected == NULL) return ESP_ERR_INVALID_ARG;
    if (CartView) {
        CartView=false;
        const esp_err_t Result=ReadCatalog(pCount,false);
        *pSelected=0;
        for (size_t I=0; Result==ESP_OK && I<Catalog.Count; ++I) if (Catalog.pEntries[I].Cart) *pSelected=I;
        return Result;
    }
    if (RecentView) {
        RecentView=false;
        *pSelected=0;
        return ReadCatalog(pCount,false);
    }
    if (FavoritesView) {
        FavoritesView=false;
        const esp_err_t Result=ReadCatalog(pCount,false);
        *pSelected=0;
        for (size_t I=0; Result==ESP_OK && I<Catalog.Count; ++I) if (Catalog.pEntries[I].Favorites) *pSelected=I;
        return Result;
    }
    if (Range.Active) {
        const unsigned char Lo=Range.Lo;
        Range.Active=false;
        const esp_err_t Result=ReadCatalog(pCount,false);
        *pSelected=0;
        for (size_t I=0; Result==ESP_OK && I<Catalog.Count; ++I) if (Catalog.pEntries[I].Range && Catalog.pEntries[I].Lo<=Lo && Lo<=Catalog.pEntries[I].Hi) *pSelected=I;
        return Result;
    }
    char *pSlash = strrchr(CurrentDirectory, '/');
    char Previous[kPathSize];
    strcpy(Previous, pSlash + 1);
    *pSlash = '\0';
    const esp_err_t Result = ReadCatalog(pCount, false);
    *pSelected = 0;
    for (size_t Index = 0; Result == ESP_OK && Index < Catalog.Count; ++Index)
    {
        if (IsDirectory(Index) && strcmp(NameAt(Index), Previous) == 0)
        {
            *pSelected = Index;
            break;
        }
    }
    return Result;
}

static void SaveAutoBeforeSwitch(void);
static esp_err_t StartPath(const char *pPath)
{
    const esp_err_t Result = VirtualCart_Start(pPath);
    if (Result == ESP_OK) BootResume_GameStarted();
    return Result;
}

static esp_err_t StartRom(const char *pName)
{
    printf("ROM_BROWSER_LOAD name=\"%s\"\n", pName != NULL ? pName : "");

    if (pName == NULL) return ESP_ERR_INVALID_ARG;
    char Path[kPathSize];
    const int Length = snprintf(Path, sizeof(Path), "%s/%s", CartView ? CART_STORE_ROOT : CurrentDirectory, pName);
    if (Length < 0 || Length + kSavePathReserve >= (int)sizeof(Path)) return ESP_ERR_INVALID_SIZE;
    SaveAutoBeforeSwitch();
    return StartPath(Path);
}

esp_err_t RomBrowser_CloseMenu(void)
{
    return OSD_IsVisible()
        ? FPGA_Tx_PulseButtons(kButtonBits_MenuEnAlt) : ESP_OK;
}

static void Remember(size_t Index)
{
    const char *pName;
    if (BigRow(Index) != kNoGame) pName = BigPath(Index);   /* NULL until its name is read */
    else {
        Index = Raw(Index);
        pName = Index >= Catalog.Count ? NULL :
            Catalog.pEntries[Index].pPath ? Catalog.pEntries[Index].pPath : Catalog.pEntries[Index].pName;
    }
    if (!pName) return;
    unsigned Slot;
    for (Slot = 0; Slot < 8; ++Slot)
        if (Locations[Slot].Mode==ViewMode() && Locations[Slot].Range==RangeKey() && !strcmp(Locations[Slot].Directory, LocationKey())) break;
    if (Slot == 8) Slot = NextLocation++ % 8;
    snprintf(Locations[Slot].Directory, kPathSize, "%s", LocationKey());
    Locations[Slot].Mode=ViewMode();
    Locations[Slot].Range=RangeKey();
    snprintf(Locations[Slot].Name, sizeof(Locations[Slot].Name), "%s", pName);
}

static size_t Restore(void)
{
    const char *pName = Remembered();
    for (size_t I = 0; pName && I < Catalog.Count; ++I)
        if (!strcmp(pName, Catalog.pEntries[I].pPath ? Catalog.pEntries[I].pPath : Catalog.pEntries[I].pName)) return Visible(I);
    return Big.pIndex && Big.Restore != kNoGame ? BigPosition(Big.Restore) : 0;
}

static bool RomPath(size_t Index, char *Path, size_t Size)
{
    if (BigRow(Index) != kNoGame) {
        const char *pRelative = BigPath(Index);
        return pRelative && BigFullPath(pRelative, Path, Size);
    }
    Index = Raw(Index);
    if(Index>=Catalog.Count || Catalog.pEntries[Index].Directory) return false;
    int Length=Catalog.pEntries[Index].pPath ? snprintf(Path,Size,"%s",Catalog.pEntries[Index].pPath) :
        snprintf(Path,Size,"%s/%s",CurrentDirectory,Catalog.pEntries[Index].pName);
    return Length>=0 && (size_t)Length<Size;
}

static esp_err_t StartIndex(size_t Index)
{
    char Path[kPathSize];
    if (!RomPath(Index,Path,sizeof(Path))) return ESP_ERR_INVALID_ARG;
    SaveAutoBeforeSwitch();
    return StartPath(Path);
}

static bool ArtFor(const char *Rom, char *Path, size_t Size)
{
    if (CartStore_IsCartPath(Rom)) {
        /* Cart games, and the cart's own game ("/cart/.cartridge/<name>"): art copied off the cartridge. */
        const char *pName = CartStore_IsOwnGamePath(Rom) ? Rom + sizeof(CART_STORE_OWN_ROOT) : Rom + sizeof(CART_STORE_ROOT);
        const int Length = snprintf(Path, Size, "%s/%s.cma", CART_STORE_ART_ROOT, pName);
        return Length >= 0 && (size_t)Length < Size;
    }
    if (strncmp(Rom,RomDirectory,strlen(RomDirectory))) return false;
    const int Length = snprintf(Path, Size, "/sdcard/CHROMAGIC/ART%s.cma", Rom+strlen(RomDirectory));
    return Length >= 0 && (size_t)Length < Size;
}

static bool ArtPath(size_t Index, char *Path, size_t Size)
{
    char Rom[kPathSize];
    return RomPath(Index,Rom,sizeof(Rom)) && ArtFor(Rom,Path,Size);
}

static bool VideoPath(size_t Index, char *Path, size_t Size)
{
    char Rom[kPathSize];
    if (!RomPath(Index,Rom,sizeof(Rom)) || strncmp(Rom,RomDirectory,strlen(RomDirectory))) return false;
    const int Length = snprintf(Path, Size, "/sdcard/CHROMAGIC/VIDEO%s.cmv", Rom+strlen(RomDirectory));
    return Length >= 0 && (size_t)Length < Size;
}

/* From a system's folder name; most games' file types are the same. */
static RomPlatform_t PlatformNamed(const char *Name, size_t Length)
{
    static const struct { const char *Name; RomPlatform_t Platform; } kAll[] = {
        {"GB", kRomPlatformGB}, {"GBC", kRomPlatformGBC}, {"GG", kRomPlatformGG}, {"SMS", kRomPlatformSMS},
        {"NES", kRomPlatformNES}, {"LYNX", kRomPlatformLynx}, {"SG", kRomPlatformSG},
    };
    for (unsigned I = 0; I < sizeof(kAll) / sizeof(kAll[0]); ++I)
        if (Length == strlen(kAll[I].Name) && !strncasecmp(Name, kAll[I].Name, Length)) return kAll[I].Platform;
    return kRomPlatformUnknown;
}

/* By the system's folder, else by file type. */
static RomPlatform_t PathPlatform(const char *pRom)
{
    const size_t Root = strlen(RomDirectory);
    RomPlatform_t Platform = kRomPlatformUnknown;
    if (!strncmp(pRom, RomDirectory, Root)) Platform = PlatformNamed(pRom + Root + 1, strcspn(pRom + Root + 1, "/"));
    const char *pType = strrchr(pRom, '.');
    if (Platform != kRomPlatformUnknown || !pType) return Platform;
    return !strcasecmp(pType, ".lnx") || !strcasecmp(pType, ".lyx") || !strcasecmp(pType, ".o") ? kRomPlatformLynx
         : PlatformNamed(pType + 1, strlen(pType + 1));
}

static RomPlatform_t GamePlatform(size_t Index)
{
    char Path[kPathSize];
    return RomPath(Index, Path, sizeof(Path)) ? PathPlatform(Path) : kRomPlatformUnknown;
}

static RomPlatform_t Place(char *Name, size_t Size)
{
    Name[0] = '\0';
    if (AllFavorites) return kRomPlatformUnknown;
    if (CartView || CartLibrary) return kRomPlatformCart;
    const char *pBelow = CurrentDirectory + strlen(RomDirectory), *pLast = strrchr(pBelow, '/');
    const RomPlatform_t Platform = *pBelow ? PlatformNamed(pBelow + 1, strcspn(pBelow + 1, "/")) : kRomPlatformUnknown;
    if (RecentView) snprintf(Name, Size, "Recent");
    else if (FavoritesView) snprintf(Name, Size, "%s", kFavoritesFolder);
    else if (Range.Active) RangeName(Range.Lo, Range.Hi, Name, Size);
    else if (pLast && (pLast != pBelow || Platform == kRomPlatformUnknown)) snprintf(Name, Size, "%s", pLast + 1);
    return Platform;
}

static RomPlatform_t FolderPlatform(size_t Index)
{
    if (!IsDirectory(Index) || CartView) return kRomPlatformUnknown;
    Index = Raw(Index);
    if (Catalog.pEntries[Index].Cart) return kRomPlatformCart;
    /* Use the top-level system, so every range/nested folder inherits it. */
    const char *Name = AtRoot() ? Catalog.pEntries[Index].pName : CurrentDirectory + strlen(RomDirectory) + 1;
    const size_t Length = strcspn(Name, "/");
    return PlatformNamed(Name, Length);
}

static esp_err_t CheatMenu(CheatAction_t Action, size_t Index, CheatView_t *View)
{
    char Path[kPathSize];
    if(Action == kCheatOpen) {
        if(!NameAt(Index) || IsDirectory(Index)) return ESP_ERR_INVALID_ARG;
        if(!RomPath(Index,Path,sizeof(Path))) return ESP_ERR_INVALID_SIZE;
    }
    return Cheats_Menu(Action,Action==kCheatOpen?Path:NULL,Action==kCheatOpen?0:Index,View);
}

/* Hashes of the stems ("Game" for "Game.sav") of every file in Folder whose
 * name ends in one of the suffixes; sorted. Caller frees. */
static uint32_t *FolderStems(const char *pFolder, const char *const *pSuffixes, size_t *pCount)
{
    *pCount = 0;
    size_t Capacity = 64;
    uint32_t *pHashes = malloc(Capacity * sizeof(*pHashes));
    DIR *pDirectory = pHashes ? opendir(pFolder) : NULL;
    if (!pDirectory) return pHashes;
    for (struct dirent *pEntry; (pEntry = readdir(pDirectory)) != NULL;) {
        const size_t Length = strlen(pEntry->d_name);
        for (const char *const *pSuffix = pSuffixes; *pSuffix; ++pSuffix) {
            const size_t SuffixLength = strlen(*pSuffix);
            if (Length <= SuffixLength || strcasecmp(pEntry->d_name + Length - SuffixLength, *pSuffix)) continue;
            if (*pCount == Capacity) {
                uint32_t *pMore = realloc(pHashes, Capacity * 2 * sizeof(*pHashes));
                if (!pMore) break;
                pHashes = pMore; Capacity *= 2;
            }
            pHashes[(*pCount)++] = RomView_Hash(pEntry->d_name, Length - SuffixLength);
            break;
        }
    }
    closedir(pDirectory);
    RomView_SortHashes(pHashes, *pCount);
    return pHashes;
}

/* A cartridge game's save is on the SD card, in a folder of its own. */
static bool PathHasSave(const char *pRom)
{
    char Path[kPathSize];
    if (CartStore_IsCartPath(pRom)) {
        if (CartStore_SidecarBase(pRom, Path, sizeof(Path)) != ESP_OK) return false;
    } else if (snprintf(Path, sizeof(Path), "%s", pRom) >= (int)sizeof(Path)) return false;
    const size_t Stem = RomView_StemLength(Path);
    if (Stem + 7 >= sizeof(Path)) return false;
    strcpy(Path + Stem, ".sav"); if (FileExists(Path)) return true;
    strcpy(Path + Stem, ".state"); return FileExists(Path);
}

/* Saves sit beside the game as "<stem>.sav" / "<stem>.state"; cheat packs at
 * CHEATS/<path below BACKUPS>/<file name>.cmc. Games listed by path (Recent,
 * Favourites, cartridge) are checked one by one; a folder in one pass. */
static bool HasSave(size_t RawIndex, const uint32_t *pStems, size_t Stems)
{
    const RomEntry_t *pEntry = &Catalog.pEntries[RawIndex];
    return pEntry->pPath ? PathHasSave(pEntry->pPath) :
        RomView_HasHash(pStems, Stems, RomView_Hash(pEntry->pName, RomView_StemLength(pEntry->pName)));
}

static bool CheatPackPath(const char *pRom, char *Path, size_t Size)
{
    const size_t Root = strlen(RomDirectory);
    if (strncmp(pRom, RomDirectory, Root)) return false;
    const int Length = snprintf(Path, Size, "%s%s.cmc", ROM_BROWSER_CHEATS, pRom + Root);
    return Length >= 0 && (size_t)Length < Size;
}

static bool HasCheats(size_t RawIndex, const uint32_t *pPacks, size_t Packs)
{
    const RomEntry_t *pEntry = &Catalog.pEntries[RawIndex];
    if (!pEntry->pPath) return RomView_HasHash(pPacks, Packs, RomView_Hash(pEntry->pName, (size_t)-1));
    char Path[kPathSize];
    return CheatPackPath(pEntry->pPath, Path, sizeof(Path)) && FileExists(Path);
}

typedef struct {
    RomFilter_t Filter;
    const char *pQuery;
    uint32_t *pFavorites; size_t Favorites;   /* path hashes, for kRomFilterFavorites */
} ViewRule_t;

static esp_err_t AddToView(size_t RawIndex)
{
    if (View.Count == View.Capacity) {
        const size_t Capacity = !View.Capacity ? 64 :
            View.Capacity < 256 ? View.Capacity * 2 : View.Capacity + 64;   /* as AppendName */
        size_t *pMore = realloc(View.pMap, Capacity * sizeof(*pMore));
        if (!pMore) return ESP_ERR_NO_MEM;
        View.pMap = pMore; View.Capacity = Capacity;
    }
    View.pMap[View.Count++] = RawIndex;
    return ESP_OK;
}

static bool TitleMatches(const char *pName, const char *pQuery)
{
    if (!pQuery || !*pQuery) return true;
    char Title[256];
    RomTitle_Make(pName, false, Title, sizeof(Title));
    return RomView_Matches(Title, pQuery);
}

/* The hash set a filter needs for one folder: save stems beside the games, or
 * cheat-pack names in the CHEATS mirror of that folder. */
static uint32_t *FilterSet(RomFilter_t Filter, const char *pFolder, size_t *pCount)
{
    *pCount = 0;
    if (Filter == kRomFilterSaves) {
        static const char *const kSaves[] = {".sav", ".state", NULL};
        return FolderStems(pFolder, kSaves, pCount);
    }
    if (Filter == kRomFilterCheats) {
        static const char *const kPacks[] = {".cmc", NULL};
        char Folder[kPathSize];
        const int Length = snprintf(Folder, sizeof(Folder), "%s%s", ROM_BROWSER_CHEATS, pFolder + strlen(RomDirectory));
        return Length > 0 && (size_t)Length < sizeof(Folder) ? FolderStems(Folder, kPacks, pCount) : NULL;
    }
    return NULL;
}

/* The Translated and Unlicensed filters go by the path alone (folder names
 * and file name tags, RomView_PathFlags): no SD access. */
static bool PathPasses(RomFilter_t Filter, const char *pPath)
{
    if (Filter == kRomFilterTranslations) return RomView_PathFlags(pPath) & kRomFlagTranslation;
    if (Filter == kRomFilterUnlicensed) return RomView_PathFlags(pPath) & kRomFlagUnlicensed;
    return true;
}

/* Adds the games in a subfolder (and its subfolders, up to Depth more levels)
 * that pass the rule; each keeps its full path. */
static esp_err_t ViewSubfolder(const char *pFolder, const ViewRule_t *pRule, unsigned Depth)
{
    size_t Hashes = 0;
    uint32_t *pHashes = FilterSet(pRule->Filter, pFolder, &Hashes);
    DIR *pDirectory = opendir(pFolder);
    if (!pDirectory) { free(pHashes); return ESP_OK; }   /* a folder we cannot read adds nothing */
    esp_err_t Result = ESP_OK;
    for (struct dirent *pEntry; Result == ESP_OK && (pEntry = readdir(pDirectory)) != NULL;) {
        if (pEntry->d_name[0] == '.') continue;
        char Path[kPathSize];
        const int Length = snprintf(Path, sizeof(Path), "%s/%s", pFolder, pEntry->d_name);
        if (Length < 0 || (size_t)Length + kSavePathReserve >= sizeof(Path)) continue;
        if (pEntry->d_type == DT_DIR) {
            if (Depth) Result = ViewSubfolder(Path, pRule, Depth - 1);
            continue;
        }
        if (!IsRomName(pEntry->d_name) || !TitleMatches(pEntry->d_name, pRule->pQuery)) continue;
        if (pRule->Filter == kRomFilterFavorites &&
            !RomView_HasHash(pRule->pFavorites, pRule->Favorites, RomView_Hash(Path, sizeof(Path)))) continue;
        if (pRule->Filter == kRomFilterSaves &&
            !RomView_HasHash(pHashes, Hashes, RomView_Hash(pEntry->d_name, RomView_StemLength(pEntry->d_name)))) continue;
        if (pRule->Filter == kRomFilterCheats &&
            !RomView_HasHash(pHashes, Hashes, RomView_Hash(pEntry->d_name, (size_t)-1))) continue;
        if (!PathPasses(pRule->Filter, Path)) continue;
        if ((Result = AppendName(pEntry->d_name, false)) != ESP_OK) break;
        RomEntry_t *pAdded = &Catalog.pEntries[Catalog.Count - 1];
        pAdded->Favorite = pRule->Filter == kRomFilterFavorites;
        if (!(pAdded->pPath = strdup(Path))) Result = ESP_ERR_NO_MEM;
        else Result = AddToView(Catalog.Count - 1);
    }
    closedir(pDirectory);
    free(pHashes);
    return Result;
}

/* Played games first (larger key first), then the rest by title. Keys are 0
 * unless a played sort is on. */
static int CompareViewTitles(const void *pLeft, const void *pRight)
{
    const RomEntry_t *Left = &Catalog.pEntries[*(const size_t *)pLeft], *Right = &Catalog.pEntries[*(const size_t *)pRight];
    if (Left->Played != Right->Played) return Left->Played > Right->Played ? -1 : 1;
    return RomTitle_Compare(Left->pName, Right->pName, false);
}

/* Sets each shown game's sort key from the play counts file. With no file,
 * or no memory for it, every key stays 0 and the list is by title. */
static void SetPlayed(RomSort_t Sort)
{
    for (size_t I = 0; I < View.Count; ++I) Catalog.pEntries[View.pMap[I]].Played = 0;
    if (Sort == kRomSortName) return;
    PlayKey_t *pKeys = NULL;
    const size_t Keys = PlayCounts_Load(Sort, &pKeys);
    char Path[kPathSize];
    for (size_t I = 0; Keys && I < View.Count; ++I)
        if (EntryPath(View.pMap[I], Path, sizeof(Path)))
            Catalog.pEntries[View.pMap[I]].Played = PlayCounts_Find(pKeys, Keys, RomView_Hash(Path, sizeof(Path)));
    free(pKeys);
}

/* ---- Halcyon: the same view over an index ---- */
typedef struct {
    ViewRule_t Rule;
    uint32_t *pStems; size_t Stems, Capacity;   /* relative path hashes of the saves or cheat packs */
    const char *const *pSuffixes;
    bool Failed;
    PlayKey_t *pKeys; size_t Keys;
} BigRule_t;

static void AddStem(const char *pRelative, void *pArg)
{
    BigRule_t *pRule = pArg;
    const size_t Length = strlen(pRelative);
    for (const char *const *pSuffix = pRule->pSuffixes; *pSuffix; ++pSuffix) {
        const size_t Suffix = strlen(*pSuffix);
        if (Length <= Suffix || strcasecmp(pRelative + Length - Suffix, *pSuffix)) continue;
        if (pRule->Stems == pRule->Capacity) {
            uint32_t *pMore = realloc(pRule->pStems, (pRule->Capacity + 256) * sizeof(*pMore));
            if (!pMore) { pRule->Failed = true; return; }
            pRule->pStems = pMore; pRule->Capacity += 256;
        }
        pRule->pStems[pRule->Stems++] = RomView_Hash(pRelative, Length - Suffix);
        return;
    }
}

static bool KeepGame(const char *pRelative, unsigned Flags, uint32_t *pKey, void *pArg)
{
    BigRule_t *pRule = pArg;
    const RomFilter_t Filter = pRule->Rule.Filter;
    const char *pSlash = strrchr(pRelative, '/');
    if (Filter == kRomFilterTranslations && !(Flags & kRomFlagTranslation)) return false;
    if (Filter == kRomFilterUnlicensed && !(Flags & kRomFlagUnlicensed)) return false;
    if (!TitleMatches(pSlash ? pSlash + 1 : pRelative, pRule->Rule.pQuery)) return false;
    if ((Filter == kRomFilterSaves || Filter == kRomFilterCheats) &&
        !RomView_HasHash(pRule->pStems, pRule->Stems, RomView_Hash(pRelative,
            Filter == kRomFilterSaves ? RomView_StemLength(pRelative) : (size_t)-1))) return false;
    if (Filter != kRomFilterFavorites && !pRule->Keys) return true;
    char Path[kPathSize];
    if (!BigFullPath(pRelative, Path, sizeof(Path))) return false;
    const uint32_t Hash = RomView_Hash(Path, sizeof(Path));
    if (Filter == kRomFilterFavorites && !RomView_HasHash(Big.pFavorites, Big.Favorites, Hash)) return false;
    if (pRule->Keys) *pKey = PlayCounts_Find(pRule->pKeys, pRule->Keys, Hash);
    return true;
}

static esp_err_t SetBigView(RomFilter_t Filter, RomSort_t Sort, const char *pQuery, size_t Selected, size_t *pCount, size_t *pSelected)
{
    static const char *const kSaves[] = {".sav", ".state", NULL}, *const kPacks[] = {".cmc", NULL};
    const bool All = Filter == kRomFilterAll && Sort == kRomSortName && !(pQuery && *pQuery);
    sdmmc_card_t *pCard = NULL;
    esp_err_t Result = SDCard_Mount(&pCard);
    if (Result != ESP_OK) return Result;
    size_t Row = BigRow(Selected);
    const size_t Folder = Row == kNoGame ? Selected : 0;
    BigRule_t Rule = {.Rule = {.Filter = Filter, .pQuery = pQuery}, .pSuffixes = Filter == kRomFilterSaves ? kSaves : kPacks};
    if (Filter == kRomFilterSaves || Filter == kRomFilterCheats) {
        char Path[kPathSize];
        const int Length = snprintf(Path, sizeof(Path), "%s%s", Filter == kRomFilterSaves ? RomDirectory : ROM_BROWSER_CHEATS,
                                    CurrentDirectory + strlen(RomDirectory));
        if (Length > 0 && (size_t)Length < sizeof(Path)) Walk(Path, (size_t)Length, (size_t)Length + 1, kGameIndexDepth, AddStem, &Rule);
        RomView_SortHashes(Rule.pStems, Rule.Stems);
        if (Rule.Failed) Result = ESP_ERR_NO_MEM;
    }
    if (Sort != kRomSortName) Rule.Keys = PlayCounts_Load(Sort, &Rule.pKeys);
    ++Big.List;   /* from here the names on the UI task belong to an older list */
    Big.Viewing = false;
    if (Result == ESP_OK) Result = GameIndex_SetView(Big.pIndex, All ? NULL : KeepGame, &Rule, &Row);
    else (void)GameIndex_SetView(Big.pIndex, NULL, NULL, &Row);
    free(Rule.pStems); free(Rule.pKeys);
    Big.Viewing = Result == ESP_OK && !All;
    GameWindow_t *pNames = NULL;
    const esp_err_t Names = ReadNames(Row, &pNames);
    GameWindow_Free(atomic_exchange(&NextNames, pNames));
    if (Result == ESP_OK) Result = Names;
    const esp_err_t Unmount = SDCard_Unmount(pCard);
    if (Result == ESP_OK) Result = Unmount;
    *pCount = (Big.Viewing ? 0 : Catalog.Count) + GameIndex_Rows(Big.pIndex);
    *pSelected = Row != kNoGame ? BigPosition(Row) : Big.Viewing ? 0 : Folder;
    return Result;
}

/* UI task: whether names should be read around Index, before the list reaches
 * the edge of those in memory. */
static bool NamesWanted(size_t Index)
{
    if (!Big.pIndex) return false;
    enum { kMargin = 14 };
    const size_t Row = BigRow(Index) == kNoGame ? 0 : BigRow(Index), Rows = GameIndex_Rows(Big.pIndex);
    const GameWindow_t *pNames = Big.pNames;
    if (!Rows) return false;
    if (!pNames || pNames->View != Big.List || Row < pNames->First || Row >= pNames->First + pNames->Count) return true;
    return (pNames->First && Row - pNames->First < kMargin) ||
           (pNames->First + pNames->Count < Rows && pNames->First + pNames->Count - Row <= kMargin);
}

/* Worker: reads the names around Index for TakeNames. */
static void LoadNames(size_t Index)
{
    if (!Big.pIndex) return;
    sdmmc_card_t *pCard = NULL;
    GameWindow_t *pNames = NULL;
    esp_err_t Result = SDCard_Mount(&pCard);
    if (Result == ESP_OK) {
        Result = ReadNames(BigRow(Index), &pNames);
        (void)SDCard_Unmount(pCard);
    }
    if (Result != ESP_OK) {
        printf("GAME_INDEX names_error=%s\n", esp_err_to_name(Result));
        atomic_store(&NamesFailed, true);
        return;
    }
    GameWindow_Free(atomic_exchange(&NextNames, pNames));
}

/* UI task: puts newly read names in use. */
static esp_err_t TakeNames(bool *pTaken)
{
    *pTaken = false;
    if (atomic_exchange(&NamesFailed, false)) return ESP_FAIL;
    GameWindow_t *pNames = atomic_exchange(&NextNames, NULL);
    if (!pNames) return ESP_OK;
    GameWindow_Free(Big.pNames);
    Big.pNames = pNames;
    *pTaken = true;
    return ESP_OK;
}

/* UI task, no SD access: false where the list has no index. */
static bool JumpLetter(size_t *pIndex, int Direction)
{
    if (!Big.pIndex) return false;
    const size_t Row = GameIndex_Jump(Big.pIndex, BigRow(*pIndex), Direction);
    if (Row != kNoGame) *pIndex = BigPosition(Row);
    return true;
}

/* Halcyon: the games that pass Filter and match every word of Query (by
 * display title), from this folder and, in an ordinary folder, its
 * subfolders too, so searching inside GB finds games in GB/Unlicensed.
 * Folders are hidden while a view is active. Sort orders the games by title
 * or by the play counts file (a sort other than by name is a view too).
 * Selected is the UI's current position; *pSelected keeps that game if it is
 * still shown. */
static esp_err_t SetView(RomFilter_t Filter, RomSort_t Sort, const char *pQuery, size_t Selected, size_t *pCount, size_t *pSelected)
{
    if (!pCount || !pSelected) return ESP_ERR_INVALID_ARG;
    if (Big.pIndex) return SetBigView(Filter, Sort, pQuery, Selected, pCount, pSelected);
    size_t Keep = Raw(Selected);
    char KeepPath[kPathSize] = "";
    if (Keep < Catalog.Count) (void)EntryPath(Keep, KeepPath, sizeof(KeepPath));
    ResetView();
    const bool Searching = pQuery && *pQuery;
    if (Filter == kRomFilterAll && Sort == kRomSortName && !Searching) {
        *pCount = Catalog.Count;
        *pSelected = Keep < Catalog.Count ? Keep : 0;
        return ESP_OK;
    }
    sdmmc_card_t *pCard = NULL;
    esp_err_t Result = SDCard_Mount(&pCard);
    if (Result != ESP_OK) return Result;
    View.Base = Catalog.Count;
    View.Active = true;   /* from here ResetView also drops the subfolder games */
    ViewRule_t Rule = {.Filter = Filter, .pQuery = pQuery};
    char *pText = NULL; size_t Length = 0;
    if (Filter == kRomFilterFavorites && ReadFavorites(&pText, &Length, 0, NULL) == ESP_OK && Length) {
        enum { kMaxFavorites = 512 };
        if ((Rule.pFavorites = malloc(kMaxFavorites * sizeof(*Rule.pFavorites)))) {
            Rule.Favorites = RomView_FavoriteHashes(pText, Length, Rule.pFavorites, kMaxFavorites);
            RomView_SortHashes(Rule.pFavorites, Rule.Favorites);
        }
    }
    free(pText);
    /* This folder's own games, from the catalog already read. */
    char Path[kPathSize];
    size_t Hashes = 0;
    uint32_t *pHashes = FilterSet(Filter, CurrentDirectory, &Hashes);
    const size_t Own = Catalog.Count;
    for (size_t I = 0; Result == ESP_OK && I < Own; ++I) {
        const RomEntry_t *pEntry = &Catalog.pEntries[I];
        if (pEntry->Directory) continue;
        if (Filter == kRomFilterFavorites && !pEntry->Favorite) continue;
        if (Filter == kRomFilterSaves && !HasSave(I, pHashes, Hashes)) continue;
        if (Filter == kRomFilterCheats && !HasCheats(I, pHashes, Hashes)) continue;
        if ((Filter == kRomFilterTranslations || Filter == kRomFilterUnlicensed) &&
            (!EntryPath(I, Path, sizeof(Path)) || !PathPasses(Filter, Path))) continue;
        if (!TitleMatches(pEntry->pName, pQuery)) continue;
        Result = AddToView(I);
    }
    free(pHashes);
    /* Subfolders of an ordinary folder (not Recent, Favourites, a letter range or the cartridge). */
    for (size_t I = 0; Result == ESP_OK && I < Own && !RecentView && !FavoritesView && !CartView && !Range.Active; ++I) {
        const RomEntry_t *pEntry = &Catalog.pEntries[I];
        if (!pEntry->Directory || pEntry->Recent || pEntry->Favorites || pEntry->Cart || pEntry->Range) continue;
        char Folder[kPathSize];
        const int FolderLength = snprintf(Folder, sizeof(Folder), "%s/%s", CurrentDirectory, pEntry->pName);
        if (FolderLength > 0 && (size_t)FolderLength < sizeof(Folder)) Result = ViewSubfolder(Folder, &Rule, 1);
    }
    free(Rule.pFavorites);
    if (Result == ESP_OK) SetPlayed(Sort);
    const esp_err_t Unmount = SDCard_Unmount(pCard);
    if (Result == ESP_OK) Result = Unmount;
    if (Result != ESP_OK) { ResetView(); return Result; }
    if (View.Count > 1) qsort(View.pMap, View.Count, sizeof(*View.pMap), CompareViewTitles);
    *pCount = View.Count;
    *pSelected = 0;
    for (size_t I = 0; KeepPath[0] && I < View.Count; ++I)
        if (EntryPath(View.pMap[I], Path, sizeof(Path)) && !strcmp(Path, KeepPath)) *pSelected = I;
    return ESP_OK;
}

static bool IsFavorite(size_t Index)
{
    if (BigRow(Index) != kNoGame) {
        const size_t Slot = BigSlot(Index);
        return Slot < kGameWindow && Big.pNames->Favorite[Slot];
    }
    Index = Raw(Index);
    return Index < Catalog.Count && Catalog.pEntries[Index].Favorite;
}

/* Adds or removes the game at Index in the favourites file: written to a
 * temporary file first, so a failed write leaves the old list in place. */
static esp_err_t ToggleFavorite(size_t Index)
{
    const size_t RawIndex = Raw(Index);
    char Path[kPathSize];
    if (!RomPath(Index, Path, sizeof(Path))) return ESP_ERR_INVALID_ARG;
    sdmmc_card_t *pCard = NULL;
    esp_err_t Result = SDCard_Mount(&pCard);
    if (Result != ESP_OK) return Result;
    char *pText = NULL; size_t Length = 0;
    size_t Capacity = 0;
    /* Room for this path, its newline and one for an unterminated last line. */
    Result = ReadFavorites(&pText, &Length, strlen(Path) + 2, &Capacity);
    int Added = -1;
    if (Result == ESP_OK) {
        Added = RomView_ToggleFavorite(pText, &Length, Capacity, Path);
        if (Added < 0) Result = ESP_ERR_NO_MEM;
    }
    if (Result == ESP_OK) {
        static const char kTemporary[] = ROM_BROWSER_FAVORITES ".TMP";
        FILE *pFile = fopen(kTemporary, "wb");
        if (!pFile) Result = ESP_FAIL;
        else {
            const bool Written = fwrite(pText, 1, Length, pFile) == Length;
            if (fclose(pFile) != 0 || !Written) Result = ESP_FAIL;
        }
        if (Result == ESP_OK) {
            /* FAT rename does not replace an existing file. */
            (void)remove(ROM_BROWSER_FAVORITES);
            if (rename(kTemporary, ROM_BROWSER_FAVORITES)) Result = ESP_FAIL;
        } else (void)remove(kTemporary);
    }
    free(pText);
    if (Result == ESP_OK && Big.pIndex) ReadBigFavorites();
    const esp_err_t Unmount = SDCard_Unmount(pCard);
    if (Result == ESP_OK) Result = Unmount;
    if (Result != ESP_OK) return Result;
    if (BigSlot(Index) < kGameWindow) Big.pNames->Favorite[BigSlot(Index)] = Added == 1;
    else if (RawIndex < Catalog.Count) Catalog.pEntries[RawIndex].Favorite = Added == 1;
    return Result;
}

/* ---- Halcyon: Continue card and in-game quick menu ---- */
static bool LastGameTitle(char *Title, size_t Size, bool *Running, bool *Auto)
{
    char Path[LAST_GAME_PATH_SIZE], ActivePath[kPathSize];
    if (Running) *Running = false;
    if (Auto) *Auto = false;
    const bool Active = VirtualCart_ActiveRomPath(ActivePath, sizeof(ActivePath));
    /* The running game is the one to continue; else the last game started. */
    if (Active) snprintf(Path, sizeof(Path), "%s", ActivePath);
    else if (LastGame_Read(Path) != ESP_OK) return false;
    if (Running) *Running = Active;
    if (Auto) *Auto = !Active && AutoState_Has(Path);
    const char *Name = strrchr(Path, '/');
    RomTitle_Show(Name ? Name + 1 : Path, false, Title, Size);
    return Title[0] != '\0';
}

/* Leaving a running game for another: its slot A first (best effort). */
static void SaveAutoBeforeSwitch(void)
{
    if (VirtualCart_IsActive()) (void)AutoState_Save();
}

/* From a button press in the menu: the press is still held here, so this waits
 * for its release (RomBrowser_CloseMenu pulses at once and would be dropped). */
static void ResumeGame(void) { if (OSD_IsVisible()) NativeStateControl_CloseMenu(); }
static esp_err_t ContinueLast(void)
{
    char Path[LAST_GAME_PATH_SIZE];
    if (VirtualCart_IsActive()) { ResumeGame(); return ESP_OK; }
    esp_err_t Result = LastGame_Read(Path);
    if (Result != ESP_OK) return ESP_ERR_NOT_FOUND;
    printf("ROM_BROWSER_CONTINUE path=\"%s\"\n", Path);
    return StartPath(Path);
}

/* Start on the Continue card: the last game, then its slot A once it runs
 * (the save-state controller loads it, also after a core switch's restart). */
static esp_err_t ContinueAuto(void)
{
    char Path[LAST_GAME_PATH_SIZE];
    if (VirtualCart_IsActive()) { ResumeGame(); return ESP_OK; }
    if (LastGame_Read(Path) != ESP_OK) return ESP_ERR_NOT_FOUND;
    if (!AutoState_Has(Path)) return ESP_ERR_NOT_FOUND;
    printf("ROM_BROWSER_CONTINUE_AUTO path=\"%s\"\n", Path);
    esp_err_t Result = AutoState_SetPendingLoad(Path);
    if (Result == ESP_OK) Result = StartPath(Path);
    if (Result != ESP_OK) AutoState_ClearPendingLoad();
    return Result;
}

static bool AutoStatePath(const char *pRom, char *Path, size_t Size);

/* From Games or Favourites: the game, then its auto save once it runs (as ContinueAuto). */
static esp_err_t StartAutoIndex(size_t Index)
{
    char Path[kPathSize], State[kPathSize];
    if (!RomPath(Index, Path, sizeof(Path))) return ESP_ERR_INVALID_ARG;
    if (!AutoStatePath(Path, State, sizeof(State))) return ESP_ERR_NOT_FOUND;
    /* The menu leaves the card unmounted after reading it: mount it to look. */
    sdmmc_card_t *pCard = NULL;
    const esp_err_t Mounted = SDCard_Mount(&pCard);
    if (Mounted != ESP_OK) return Mounted;
    const bool Found = FileExists(State);
    const esp_err_t Unmounted = SDCard_Unmount(pCard);
    if (!Found) return ESP_ERR_NOT_FOUND;
    if (Unmounted != ESP_OK) return Unmounted;
    printf("ROM_BROWSER_START_AUTO path=\"%s\"\n", Path);
    SaveAutoBeforeSwitch();
    esp_err_t Result = AutoState_SetPendingLoad(Path);
    if (Result == ESP_OK) Result = StartPath(Path);
    if (Result != ESP_OK) AutoState_ClearPendingLoad();
    return Result;
}

/* The Atari Lynx and NES cores carry a stub cartridge engine: stopping their
 * game leaves the core with nothing to run and the screen froze (Lynx, as with
 * Wi-Fi Files on 2026-11-18, and from the quick menu's Quit). There, switching
 * game (a core reload) is the way out; Quit is offered on the other cores. */
static bool LastGameArt(char *Path, size_t Size, RomPlatform_t *Platform)
{
    char Rom[LAST_GAME_PATH_SIZE];
    *Platform = kRomPlatformUnknown;
    if (LastGame_Read(Rom) != ESP_OK) return false;
    *Platform = PathPlatform(Rom);
    return ArtFor(Rom, Path, Size);
}

static bool CanStopGame(void) { return !CoreSwitch_HasCartStub(); }

static esp_err_t StopGame(void)
{
    if (!VirtualCart_IsActive()) return ESP_OK;
    if (!CanStopGame()) return ESP_ERR_NOT_SUPPORTED;
    (void)AutoState_Save();   /* slot A: where you quit */
    printf("ROM_BROWSER_QUIT\n");
    return VirtualCart_Stop();
}

static esp_err_t ActiveCheats(CheatView_t *View)
{
    char Path[kPathSize];
    if (!VirtualCart_ActiveRomPath(Path, sizeof(Path))) return ESP_ERR_INVALID_STATE;
    return Cheats_Menu(kCheatOpen, Path, 0, View);
}

/* ---- Halcyon: details and numbers for the menu ---- */
/* "<stem>.state3", the auto save, for an SD card game (not a cartridge's). */
static bool AutoStatePath(const char *pRom, char *Path, size_t Size)
{
    if (CartStore_IsCartPath(pRom) || snprintf(Path, Size, "%s", pRom) >= (int)Size) return false;
    const size_t Stem = RomView_StemLength(Path);
    if (Stem + sizeof(".state3") > Size) return false;
    strcpy(Path + Stem, ".state3");
    return true;
}

/* Whether pRom has an auto save to carry on from, and the time played in it (a header
 * that fails its check still counts: loading it then says what's wrong). */
static void AutoDetails(const char *pRom, RomDetails_t *pOut)
{
    char Path[kPathSize], Active[kPathSize];
    if (VirtualCart_ActiveRomPath(Active, sizeof(Active)) && !strcmp(Active, pRom)) return;
    if (!AutoStatePath(pRom, Path, sizeof(Path)) || !FileExists(Path)) return;
    pOut->Auto = true;
    uint8_t Header[kStateFileHeaderSize];
    FILE *pFile = fopen(Path, "rb");
    if (!pFile) return;
    const bool Read = fread(Header, 1, sizeof(Header), pFile) == sizeof(Header);
    fclose(pFile);
    const uint32_t Crc = (uint32_t)Header[60] | (uint32_t)Header[61] << 8 | (uint32_t)Header[62] << 16 | (uint32_t)Header[63] << 24;
    if (!Read || Crc != StateFile_Crc32(0, Header, 60)) return;
    StateFileStamp_t Stamp;
    StateFile_GetStamp(Header, &Stamp);
    pOut->AutoTimed = Stamp.Timed;
    pOut->AutoSeconds = Stamp.Timed ? Stamp.Seconds : 0;
}

static void Details(const char *pRom, RomDetails_t *pOut)
{
    *pOut = (RomDetails_t){.Plays = PlayCounts_Of(pRom), .Save = PathHasSave(pRom)};
    if (Cheats_Badge(pRom, &pOut->Cheats) != ESP_OK) pOut->Cheats = (CheatBadge_t){0};
    AutoDetails(pRom, pOut);
}

/* The number in the first line of a system's index: "HALCYON-INDEX<tab>1<tab>GB<tab>640". */
static bool IndexCount(const char *pSystem, uint32_t *pCount)
{
    char Text[sizeof(ROM_BROWSER_INDEX) + 32], Expected[32], *pEnd;
    if (snprintf(Text, sizeof(Text), "%s/%s.TXT", ROM_BROWSER_INDEX, pSystem) >= (int)sizeof(Text)) return false;
    FILE *pFile = fopen(Text, "rb");
    if (!pFile) return false;
    const bool Read = fgets(Text, sizeof(Text), pFile) != NULL;
    fclose(pFile);
    const size_t Length = (size_t)snprintf(Expected, sizeof(Expected), "HALCYON-INDEX\t1\t%s\t", pSystem);
    if (!Read || strncmp(Text, Expected, Length) || Text[Length] < '0' || Text[Length] > '9') return false;
    *pCount = (uint32_t)strtoul(Text + Length, &pEnd, 10);
    return *pEnd == '\n' || (pEnd[0] == '\r' && pEnd[1] == '\n');
}

/* Lines with a path, read a little at a time. */
static uint32_t FavoriteLines(void)
{
    FILE *pFile = fopen(ROM_BROWSER_FAVORITES, "rb");
    if (!pFile) return 0;
    uint32_t Lines = 0;
    bool InLine = false;
    char Text[128];
    for (size_t Read; (Read = fread(Text, 1, sizeof(Text), pFile)) > 0;)
        for (size_t I = 0; I < Read; ++I) {
            if (Text[I] == '\n') InLine = false;
            else if (Text[I] != '\r' && !InLine) { InLine = true; ++Lines; }
        }
    fclose(pFile);
    return Lines;
}

static esp_err_t Counts(RomCounts_t *pOut)
{
    memset(pOut, 0, sizeof(*pOut));
    char Own[kPathSize];
    sdmmc_card_t *pCard = NULL;
    pOut->Games[kRomPlatformCart] = CartStore_Refresh(false) + (CartStore_OwnGame(Own, sizeof(Own)) ? 1 : 0);
    pOut->Listed[kRomPlatformCart] = pOut->Known[kRomPlatformCart] = pOut->Games[kRomPlatformCart] > 0;
    const esp_err_t Result = SDCard_Mount(&pCard);
    if (Result != ESP_OK) return Result;
    pOut->Favorites = FavoriteLines();
    DIR *pDirectory = SDCard_IsVirtual() ? NULL : opendir(RomDirectory);
    if (pDirectory) {
        for (struct dirent *pEntry; (pEntry = readdir(pDirectory)) != NULL;)
            if (pEntry->d_type == DT_DIR) pOut->Listed[PlatformNamed(pEntry->d_name, strlen(pEntry->d_name))] = true;
        closedir(pDirectory);
        pOut->Listed[kRomPlatformUnknown] = false;
        static const char *const kNames[] = {[kRomPlatformGB] = "GB", [kRomPlatformGBC] = "GBC", [kRomPlatformGG] = "GG",
            [kRomPlatformSMS] = "SMS", [kRomPlatformNES] = "NES", [kRomPlatformLynx] = "LYNX", [kRomPlatformSG] = "SG"};
        for (unsigned P = kRomPlatformGB; P <= kRomPlatformSG; ++P)
            if (pOut->Listed[P]) pOut->Known[P] = IndexCount(kNames[P], &pOut->Games[P]);
    }
    return SDCard_Unmount(pCard);
}

static const RomBrowserDataSource_t Source = {
    .Open = OpenCatalog, .NameAt = NameAt, .Close = CloseCatalog, .Start = StartRom,
    .IsDirectory = IsDirectory, .Enter = EnterDirectory, .Parent = ParentDirectory,
    .AtRoot = AtRoot, .Remember = Remember, .Restore = Restore, .ArtPath = ArtPath,
    .FolderPlatform = FolderPlatform, .VideoPath = VideoPath,
    .Cheats = CheatMenu, .CloseCheats = Cheats_Close, .RomPath = RomPath,
    .StartIndex = StartIndex, .StartAutoIndex = StartAutoIndex,
    .SetView = SetView, .IsFavorite = IsFavorite, .ToggleFavorite = ToggleFavorite,
    .LastGame = LastGameTitle, .Continue = ContinueLast, .ContinueAuto = ContinueAuto, .Resume = ResumeGame,
    .StopGame = StopGame, .CanStop = CanStopGame, .ActiveCheats = ActiveCheats,
    .LastGameArt = LastGameArt, .Running = VirtualCart_IsActive, .CartridgePlaying = BootResume_CartridgePlaying,
    .CartridgeWaiting = BootResume_CartridgeWaiting, .CartridgeTitle = BootResume_CartridgeTitle,
    .NamesWanted = NamesWanted, .LoadNames = LoadNames, .TakeNames = TakeNames, .JumpLetter = JumpLetter,
    .OpenTop = OpenTop, .OpenFavorites = OpenFavorites, .Place = Place, .GamePlatform = GamePlatform, .Details = Details, .Counts = Counts,
};

const RomBrowserDataSource_t *RomBrowser_GetDataSource(void) { return &Source; }

esp_err_t RomBrowser_Init(void)
{
    RomBrowserUI_RegisterDataSource(&Source);
    return ESP_OK;
}
