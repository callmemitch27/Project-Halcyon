#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "rom_browser.h"
#include "rom_browser_ui.h"
#include "sd_card.h"
#include "recent_games.h"
#include "play_counts.h"
#include "last_game.h"
#include "core_switch.h"
#include <strings.h>

static RomBrowserDataSource_t Source;
static RecentGames_t History[3];
static char CheatPath[320];
esp_err_t RecentGames_Read(RecentSystem_t System,RecentGames_t *Games) {
    if (System==kRecentSG) { memset(Games,0,sizeof(*Games)); return ESP_OK; }   /* SG folder: no history */
    assert(System==kRecentGB || System==kRecentGBC || System==kRecentGG); *Games=History[System-1]; return ESP_OK; }
static bool Mounted;
static unsigned Mounts, Unmounts, Starts;
static esp_err_t MountResult;
static char StartedPath[320];

void RomBrowserUI_RegisterDataSource(const RomBrowserDataSource_t *pSource) { Source = *pSource; }
esp_err_t SDCard_Mount(sdmmc_card_t **ppCard) {
    assert(!Mounted);
    if (MountResult != ESP_OK) return MountResult;
    Mounted = true; ++Mounts; *ppCard = (sdmmc_card_t *)&Mounted;
    return ESP_OK;
}
esp_err_t SDCard_Unmount(sdmmc_card_t *pCard) {
    assert(Mounted && pCard == (sdmmc_card_t *)&Mounted);
    Mounted = false; ++Unmounts; return ESP_OK;
}
bool SDCard_IsVirtual(void) { return false; }
void SDCard_TuneWrite(FILE *pFile) { (void)pFile; }
bool OSD_IsVisible(void) { return false; }
void NativeStateControl_CloseMenu(void) { assert(false); }
esp_err_t FPGA_Tx_PulseButtons(uint16_t Buttons) { assert(false); return ESP_FAIL; }
esp_err_t VirtualCart_Start(const char *pPath) {
    assert(!Mounted && Mounts == Unmounts);
    ++Starts; snprintf(StartedPath, sizeof(StartedPath), "%s", pPath);
    return ESP_OK;
}
/* Halcyon: the last game and the running game, for Continue and the quick sheet. */
static char LastPath[320], ActivePath[320];
static unsigned Stops;
static CoreSystem_t Core = kCoreSystem_GB;
bool CoreSwitch_IsCore(CoreSystem_t System) { return System == Core; }
esp_err_t LastGame_Read(char Path[LAST_GAME_PATH_SIZE]) {
    snprintf(Path, LAST_GAME_PATH_SIZE, "%s", LastPath);
    return LastPath[0] ? ESP_OK : ESP_ERR_NOT_FOUND;
}
bool VirtualCart_IsActive(void) { return ActivePath[0] != '\0'; }
bool VirtualCart_ActiveRomPath(char *pPath, size_t Size) {
    snprintf(pPath, Size, "%s", ActivePath);
    return ActivePath[0] != '\0';
}
esp_err_t VirtualCart_Stop(void) { ++Stops; ActivePath[0] = '\0'; return ESP_OK; }
/* Slot A (auto save state). */
static unsigned AutoSaves; static char AutoSaved[320], AutoPending[320];
esp_err_t AutoState_Save(void) { ++AutoSaves; snprintf(AutoSaved, sizeof(AutoSaved), "%s", ActivePath); return ESP_OK; }
bool AutoState_Has(const char *Path) { return Path && AutoSaved[0] && !strcmp(Path, AutoSaved); }
esp_err_t AutoState_SetPendingLoad(const char *Path) { snprintf(AutoPending, sizeof(AutoPending), "%s", Path); return ESP_OK; }
void AutoState_ClearPendingLoad(void) { AutoPending[0] = '\0'; }
static void TestContinue(void) {
    char Title[64]; bool Running = true; CheatView_t View;
    LastPath[0] = ActivePath[0] = '\0';
    assert(!Source.LastGame(Title, sizeof(Title), &Running, NULL) && !Running);
    assert(Source.Continue() == ESP_ERR_NOT_FOUND);
    /* Nothing running: Continue starts the last game. */
    strcpy(LastPath, "/sdcard/CHROMAGIC/BACKUPS/GB/Alpha (USA).gb");
    assert(Source.LastGame(Title, sizeof(Title), &Running, NULL) && !Running && strcasestr(Title, "alpha"));
    unsigned Before = Starts;
    assert(Source.Continue() == ESP_OK && Starts == Before + 1 && !strcmp(StartedPath, LastPath));
    /* A game running: the card names it, and Continue goes back to it without a restart. */
    strcpy(ActivePath, "/sdcard/CHROMAGIC/BACKUPS/GB/Beta.gb");
    assert(Source.LastGame(Title, sizeof(Title), &Running, NULL) && Running && strcasestr(Title, "beta"));
    Before = Starts;
    assert(Source.Continue() == ESP_OK && Starts == Before);
    /* Quit stops (and so saves) only a running game. */
    /* Not on the Lynx or NES core: stopping there froze the screen. */
    Core = kCoreSystem_Lynx;
    assert(!Source.CanStop() && Source.StopGame() == ESP_ERR_NOT_SUPPORTED && Stops == 0 && ActivePath[0]);
    Core = kCoreSystem_NES; assert(!Source.CanStop());
    Core = kCoreSystem_GB; assert(Source.CanStop());
    assert(Source.StopGame() == ESP_OK && Stops == 1 && !ActivePath[0]);
    /* Quit wrote slot A for that game: the card can resume it, which arms the load. */
    assert(AutoSaves == 1 && !strcmp(AutoSaved, "/sdcard/CHROMAGIC/BACKUPS/GB/Beta.gb"));
    bool Auto = false;
    strcpy(LastPath, AutoSaved);
    assert(Source.LastGame(Title, sizeof(Title), &Running, &Auto) && Auto && !Running);
    Before = Starts;
    assert(Source.ContinueAuto() == ESP_OK && Starts == Before + 1 && !strcmp(AutoPending, AutoSaved));
    strcpy(LastPath, "/sdcard/CHROMAGIC/BACKUPS/GB/Alpha (USA).gb");
    assert(Source.LastGame(Title, sizeof(Title), &Running, &Auto) && !Auto);
    assert(Source.ContinueAuto() == ESP_ERR_NOT_FOUND);
    ActivePath[0] = '\0'; AutoPending[0] = '\0';
    assert(Source.StopGame() == ESP_OK && Stops == 1);
    assert(Source.ActiveCheats(&View) == ESP_ERR_INVALID_STATE);
    LastPath[0] = '\0';
}
static void FileAt(const char *pName) {
    FILE *pFile = fopen(pName, "wb"); assert(pFile); assert(fclose(pFile) == 0);
}
static void Row(size_t Index, const char *pName, bool Directory) {
    if (!Source.NameAt(Index) || strcmp(Source.NameAt(Index), pName)) fprintf(stderr, "row %zu: want \"%s\" got \"%s\"\n", Index, pName, Source.NameAt(Index) ? Source.NameAt(Index) : "(none)");
    assert(strcmp(Source.NameAt(Index), pName) == 0);
    assert(Source.IsDirectory(Index) == Directory);
}

/* Halcyon: search, filters and on-device favourites. */
static size_t FindRow(const char *pName) {
    size_t Count = 0;
    for (size_t I = 0; Source.NameAt(I); ++I, ++Count) if (!strcmp(Source.NameAt(I), pName)) return I;
    fprintf(stderr, "row \"%s\" not found in %zu rows\n", pName, Count); assert(false); return 0;
}
static void TestViewsAndFavorites(void) {
    size_t Count = 0, Selected = 0;
    char Path[320];
    (void)remove(ROM_BROWSER_FAVORITES);
    assert(mkdir(ROM_BROWSER_ROOT "/GB", 0700) == 0);
    assert(mkdir(ROM_BROWSER_ROOT "/GB/Sub", 0700) == 0);
    FileAt(ROM_BROWSER_ROOT "/GB/Alpha (USA).gb");
    FileAt(ROM_BROWSER_ROOT "/GB/Alpha (USA).SAV");          /* FAT names keep any case */
    FileAt(ROM_BROWSER_ROOT "/GB/Beta (USA).gb");
    FileAt(ROM_BROWSER_ROOT "/GB/Gamma (Japan).gb");
    FileAt(ROM_BROWSER_ROOT "/GB/Sub/Delta.gb");
    assert(mkdir(ROM_BROWSER_CHEATS, 0700) == 0 && mkdir(ROM_BROWSER_CHEATS "/GB", 0700) == 0);
    FileAt(ROM_BROWSER_CHEATS "/GB/Beta (USA).gb.cmc");

    assert(Source.Open(&Count) == ESP_OK && Source.Enter(FindRow("GB"), &Count) == ESP_OK);
    assert(Count == 4); Row(0, "Sub", true);                  /* no favourites yet: no Favourites folder */
    const size_t Beta = FindRow("Beta (USA).gb");
    /* Filters hide folders and keep the selected game when it still shows. */
    assert(Source.SetView(kRomFilterSaves, kRomSortName, "", Beta, &Count, &Selected) == ESP_OK && Count == 1 && Selected == 0);
    Row(0, "Alpha (USA).gb", false);
    assert(Source.RomPath(0, Path, sizeof(Path)) && !strcmp(Path, ROM_BROWSER_ROOT "/GB/Alpha (USA).gb"));
    assert(Source.SetView(kRomFilterCheats, kRomSortName, "", 0, &Count, &Selected) == ESP_OK && Count == 1);
    Row(0, "Beta (USA).gb", false);
    /* Search also covers subfolders (GB/Sub), sorted by title with the folder's own games. */
    assert(Source.SetView(kRomFilterAll, kRomSortName, "a", 0, &Count, &Selected) == ESP_OK && Count == 4 && Selected == 1);
    Row(0, "Alpha (USA).gb", false); Row(1, "Beta (USA).gb", false); Row(2, "Delta.gb", false); Row(3, "Gamma (Japan).gb", false);
    assert(Source.RomPath(2, Path, sizeof(Path)) && !strcmp(Path, ROM_BROWSER_ROOT "/GB/Sub/Delta.gb"));
    assert(Source.SetView(kRomFilterAll, kRomSortName, "del", 2, &Count, &Selected) == ESP_OK && Count == 1 && Selected == 0);
    assert(Source.StartIndex(0) == ESP_OK && !strcmp(StartedPath, ROM_BROWSER_ROOT "/GB/Sub/Delta.gb"));
    /* A favourite in a subfolder shows under the Favourites filter of the system folder. */
    assert(Source.ToggleFavorite(0) == ESP_OK);
    assert(Source.SetView(kRomFilterFavorites, kRomSortName, "", 0, &Count, &Selected) == ESP_OK && Count == 1);
    Row(0, "Delta.gb", false); assert(Source.IsFavorite(0));
    assert(Source.ToggleFavorite(0) == ESP_OK && !Source.IsFavorite(0));
    assert(Source.SetView(kRomFilterAll, kRomSortName, "amm", 0, &Count, &Selected) == ESP_OK && Count == 1);
    Row(0, "Gamma (Japan).gb", false);
    assert(Source.SetView(kRomFilterAll, kRomSortName, "zzz", 0, &Count, &Selected) == ESP_OK && Count == 0 && !Source.NameAt(0));
    assert(Source.SetView(kRomFilterAll, kRomSortName, "", 0, &Count, &Selected) == ESP_OK && Count == 4);
    /* Favourite a game from a search result: the view index maps to the real game. */
    assert(Source.SetView(kRomFilterAll, kRomSortName, "gamma", 0, &Count, &Selected) == ESP_OK && Count == 1);
    assert(!Source.IsFavorite(0) && Source.ToggleFavorite(0) == ESP_OK && Source.IsFavorite(0));
    assert(Source.SetView(kRomFilterFavorites, kRomSortName, "", 0, &Count, &Selected) == ESP_OK && Count == 1);
    Row(0, "Gamma (Japan).gb", false);
    /* Re-reading the folder shows the virtual Favourites folder first and marks the game. */
    assert(Source.Parent(&Count, &Selected) == ESP_OK && Source.Enter(FindRow("GB"), &Count) == ESP_OK);
    assert(Count == 5); Row(0, "Favourites", true); Row(1, "Sub", true);
    assert(Source.FolderPlatform(0) == kRomPlatformGB);
    assert(Source.IsFavorite(FindRow("Gamma (Japan).gb")) && !Source.IsFavorite(FindRow("Alpha (USA).gb")));
    assert(Source.Enter(0, &Count) == ESP_OK && Count == 1);
    Row(0, "Gamma (Japan).gb", false); assert(Source.IsFavorite(0));
    assert(Source.RomPath(0, Path, sizeof(Path)) && !strcmp(Path, ROM_BROWSER_ROOT "/GB/Gamma (Japan).gb"));
    assert(Source.StartIndex(0) == ESP_OK && !strcmp(StartedPath, ROM_BROWSER_ROOT "/GB/Gamma (Japan).gb"));
    assert(Source.Parent(&Count, &Selected) == ESP_OK && Selected == 0 && Count == 5);
    /* Unfavourite: the file empties and the folder disappears on the next read. */
    assert(Source.ToggleFavorite(FindRow("Gamma (Japan).gb")) == ESP_OK);
    assert(Source.Parent(&Count, &Selected) == ESP_OK && Source.Enter(FindRow("GB"), &Count) == ESP_OK && Count == 4);
    FILE *pFile = fopen(ROM_BROWSER_FAVORITES, "rb"); assert(pFile);
    assert(fgetc(pFile) == EOF); fclose(pFile);
    assert(Source.Parent(&Count, &Selected) == ESP_OK);
    Source.Close();
    assert(Mounts == Unmounts && !Mounted);

    assert(unlink(ROM_BROWSER_CHEATS "/GB/Beta (USA).gb.cmc") == 0);
    assert(rmdir(ROM_BROWSER_CHEATS "/GB") == 0 && rmdir(ROM_BROWSER_CHEATS) == 0);
    const char *const Files[] = {"/GB/Alpha (USA).gb", "/GB/Alpha (USA).SAV", "/GB/Beta (USA).gb", "/GB/Gamma (Japan).gb", "/GB/Sub/Delta.gb"};
    for (size_t I = 0; I < sizeof(Files) / sizeof(Files[0]); ++I) {
        snprintf(Path, sizeof(Path), "%s%s", ROM_BROWSER_ROOT, Files[I]); assert(unlink(Path) == 0);
    }
    assert(rmdir(ROM_BROWSER_ROOT "/GB/Sub") == 0 && rmdir(ROM_BROWSER_ROOT "/GB") == 0);
    assert(remove(ROM_BROWSER_FAVORITES) == 0);
}

/* Halcyon: Translated / Unlicensed filters (folder names and file name tags)
 * and the played sorts (play counts file). */
static void TestTagsAndSort(void) {
    size_t Count = 0, Selected = 0;
    char Path[320];
    (void)remove(PLAY_COUNTS_FILE);
    assert(mkdir(ROM_BROWSER_ROOT "/GBC", 0700) == 0);
    assert(mkdir(ROM_BROWSER_ROOT "/GBC/Fan Translations", 0700) == 0);
    assert(mkdir(ROM_BROWSER_ROOT "/GBC/Unlicensed", 0700) == 0);
    const char *const Files[] = {"/GBC/Apple (USA).gbc", "/GBC/Berry (Japan) [T+Eng].gbc", "/GBC/Cherry (USA) (Unl).gbc",
                                 "/GBC/Fan Translations/Date (Japan).gbc", "/GBC/Unlicensed/Elder (Asia).gbc"};
    enum { kFiles = sizeof(Files) / sizeof(Files[0]) };
    for (size_t I = 0; I < kFiles; ++I) { snprintf(Path, sizeof(Path), "%s%s", ROM_BROWSER_ROOT, Files[I]); FileAt(Path); }
    assert(Source.Open(&Count) == ESP_OK && Source.Enter(FindRow("GBC"), &Count) == ESP_OK && Count == 5);
    assert(Source.SetView(kRomFilterTranslations, kRomSortName, "", 0, &Count, &Selected) == ESP_OK && Count == 2);
    Row(0, "Berry (Japan) [T+Eng].gbc", false); Row(1, "Date (Japan).gbc", false);
    assert(Source.SetView(kRomFilterUnlicensed, kRomSortName, "", 0, &Count, &Selected) == ESP_OK && Count == 2);
    Row(0, "Cherry (USA) (Unl).gbc", false); Row(1, "Elder (Asia).gbc", false);
    assert(Source.SetView(kRomFilterUnlicensed, kRomSortName, "eld", 0, &Count, &Selected) == ESP_OK && Count == 1);
    /* No play counts yet: a played sort lists every game (subfolders too) by title. */
    assert(Source.SetView(kRomFilterAll, kRomSortMost, "", 0, &Count, &Selected) == ESP_OK && Count == 5);
    Row(0, "Apple (USA).gbc", false); Row(4, "Elder (Asia).gbc", false);
    /* Elder twice, then Cherry once, then Apple once (Apple is the latest). */
    const char *const Plays[] = {"/GBC/Unlicensed/Elder (Asia).gbc", "/GBC/Cherry (USA) (Unl).gbc",
                                 "/GBC/Unlicensed/Elder (Asia).gbc", "/GBC/Apple (USA).gbc"};
    for (size_t I = 0; I < sizeof(Plays) / sizeof(Plays[0]); ++I) {
        snprintf(Path, sizeof(Path), "%s%s", ROM_BROWSER_ROOT, Plays[I]); assert(PlayCounts_Record(Path) == ESP_OK);
    }
    assert(Source.SetView(kRomFilterAll, kRomSortMost, "", 0, &Count, &Selected) == ESP_OK && Count == 5);
    Row(0, "Elder (Asia).gbc", false); Row(1, "Apple (USA).gbc", false); Row(2, "Cherry (USA) (Unl).gbc", false);
    Row(3, "Berry (Japan) [T+Eng].gbc", false); Row(4, "Date (Japan).gbc", false);   /* never played: by title */
    assert(Source.RomPath(0, Path, sizeof(Path)) && !strcmp(Path, ROM_BROWSER_ROOT "/GBC/Unlicensed/Elder (Asia).gbc"));
    assert(Source.SetView(kRomFilterAll, kRomSortLast, "", 2, &Count, &Selected) == ESP_OK && Count == 5);
    Row(0, "Apple (USA).gbc", false); Row(1, "Elder (Asia).gbc", false); Row(2, "Cherry (USA) (Unl).gbc", false);
    assert(Selected == 2);   /* Cherry stayed selected */
    /* Sort and filter together. */
    assert(Source.SetView(kRomFilterUnlicensed, kRomSortLast, "", 0, &Count, &Selected) == ESP_OK && Count == 2);
    Row(0, "Elder (Asia).gbc", false); Row(1, "Cherry (USA) (Unl).gbc", false);
    /* Back to by name: the folder as read, folders shown again. */
    assert(Source.SetView(kRomFilterAll, kRomSortName, "", 0, &Count, &Selected) == ESP_OK && Count == 5);
    Row(0, "Fan Translations", true);
    /* A damaged play counts file never stops the folder from sorting by name. */
    FILE *pFile = fopen(PLAY_COUNTS_FILE, "wb"); assert(pFile); fputs("junk", pFile); fclose(pFile);
    assert(Source.SetView(kRomFilterAll, kRomSortMost, "", 0, &Count, &Selected) == ESP_OK && Count == 5);
    Row(0, "Apple (USA).gbc", false);
    assert(Source.Parent(&Count, &Selected) == ESP_OK);
    Source.Close();
    assert(Mounts == Unmounts && !Mounted);
    for (size_t I = 0; I < kFiles; ++I) { snprintf(Path, sizeof(Path), "%s%s", ROM_BROWSER_ROOT, Files[I]); assert(unlink(Path) == 0); }
    assert(rmdir(ROM_BROWSER_ROOT "/GBC/Fan Translations") == 0 && rmdir(ROM_BROWSER_ROOT "/GBC/Unlicensed") == 0);
    assert(rmdir(ROM_BROWSER_ROOT "/GBC") == 0 && remove(PLAY_COUNTS_FILE) == 0);
}

int main(void) {
    assert(mkdir(ROM_BROWSER_ROOT, 0700) == 0);
    assert(mkdir(ROM_BROWSER_ROOT "/Empty.folder", 0700) == 0);
    assert(mkdir(ROM_BROWSER_ROOT "/Japan.v1", 0700) == 0);
    assert(mkdir(ROM_BROWSER_ROOT "/Japan.v1/Deeper", 0700) == 0);
    FileAt(ROM_BROWSER_ROOT "/Pokemon.gbc");
    FileAt(ROM_BROWSER_ROOT "/Pokemon.sav");
    FileAt(ROM_BROWSER_ROOT "/._Pokemon.gbc");
    FileAt(ROM_BROWSER_ROOT "/.DS_Store");
    assert(mkdir(ROM_BROWSER_ROOT "/.hidden", 0700) == 0);
    FileAt(ROM_BROWSER_ROOT "/Japan.v1/Pokemon.gbc");
    FileAt(ROM_BROWSER_ROOT "/Japan.v1/Pokemon.rtc");
    FileAt(ROM_BROWSER_ROOT "/Japan.v1/Deeper/Pokemon.gbc");
    assert(RomBrowser_Init() == ESP_OK);
    size_t Count = 0, Selected = 99;
    assert(Source.AtRoot());
    assert(Source.Open(&Count) == ESP_OK && Count == 3);
    Row(0, "Empty.folder", true); Row(1, "Japan.v1", true); Row(2, "Pokemon.gbc", false);
    assert(Source.Enter(2, &Count) == ESP_ERR_INVALID_ARG);
    assert(Source.Parent(&Count, &Selected) == ESP_ERR_INVALID_ARG);
    assert(Source.Enter(0, &Count) == ESP_OK && Count == 0 && !Source.AtRoot());
    assert(Starts == 0 && !Mounted);
    assert(Source.Parent(&Count, &Selected) == ESP_OK && Count == 3 && Selected == 0);
    assert(Source.Enter(1, &Count) == ESP_OK && Count == 2);
    Row(0, "Deeper", true); Row(1, "Pokemon.gbc", false);
    Source.Remember(1);
    char Art[320];
    assert(Source.ArtPath(1, Art, sizeof(Art)));
    assert(!strcmp(Art, "/sdcard/CHROMAGIC/ART/Japan.v1/Pokemon.gbc.cma"));
    assert(!Source.ArtPath(0, Art, sizeof(Art)) && !Source.ArtPath(1, Art, 4));
    Source.Close();
    assert(!Source.AtRoot() && Source.NameAt(0) == NULL && !Mounted);
    assert(Source.Open(&Count) == ESP_OK && Count == 2);
    Row(0, "Deeper", true); Row(1, "Pokemon.gbc", false);
    assert(Source.Restore() == 1);
    assert(Source.Start(Source.NameAt(1)) == ESP_OK);
    assert(strcmp(StartedPath, ROM_BROWSER_ROOT "/Japan.v1/Pokemon.gbc") == 0);
    assert(Source.Enter(0, &Count) == ESP_OK && Count == 1);
    for (unsigned Reopen = 0; Reopen < 3; ++Reopen) {
        Source.Close();
        assert(!Source.AtRoot() && Source.NameAt(0) == NULL && !Mounted);
        assert(Source.Open(&Count) == ESP_OK && Count == 1);
        Row(0, "Pokemon.gbc", false);
    }
    assert(Source.Start(Source.NameAt(0)) == ESP_OK);
    assert(strcmp(StartedPath, ROM_BROWSER_ROOT "/Japan.v1/Deeper/Pokemon.gbc") == 0);
    assert(Source.Parent(&Count, &Selected) == ESP_OK && Count == 2 && Selected == 0);
    assert(Source.Parent(&Count, &Selected) == ESP_OK && Count == 3 && Selected == 1);
    assert(Source.AtRoot());
    assert(Source.Start(Source.NameAt(2)) == ESP_OK);
    assert(strcmp(StartedPath, ROM_BROWSER_ROOT "/Pokemon.gbc") == 0 && Starts == 3);

    MountResult = ESP_ERR_INVALID_STATE;
    assert(Source.Enter(1, &Count) == ESP_ERR_INVALID_STATE);
    assert(!Mounted && Starts == 3);
    MountResult = ESP_ERR_NOT_FOUND;
    assert(Source.Open(&Count) == ESP_ERR_NOT_FOUND);
    MountResult = ESP_OK;
    assert(Source.Open(&Count) == ESP_OK && Count == 2);
    assert(Source.Parent(&Count, &Selected) == ESP_OK && Selected == 1);
    assert(rmdir(ROM_BROWSER_ROOT "/Empty.folder") == 0);
    assert(Source.Enter(0, &Count) == ESP_FAIL);
    assert(Source.Parent(&Count, &Selected) == ESP_OK && Count == 2);
    assert(Source.Enter(0, &Count) == ESP_OK);
    Source.Close();
    assert(!Source.AtRoot() && Source.NameAt(0) == NULL);
    MountResult = ESP_ERR_INVALID_STATE;
    assert(Source.Open(&Count) == ESP_ERR_INVALID_STATE && !Source.AtRoot());
    MountResult = ESP_OK;
    assert(Source.Open(&Count) == ESP_OK && Count == 2);
    assert(Source.Parent(&Count, &Selected) == ESP_OK && Source.AtRoot());

    char Folder[512], LongRom[512], ShortRom[512];
    char Name[181]; memset(Name, 'x', 180); Name[180] = '\0';
    snprintf(Folder, sizeof(Folder), "%s/%s", ROM_BROWSER_ROOT, Name);
    assert(mkdir(Folder, 0700) == 0);
    char LongName[256];
    const size_t Stem = 315 - strlen(Folder) - 1 - strlen(".gb");
    assert(Stem > 0 && Stem + 4 < sizeof(LongName));
    memset(LongName, 'L', Stem); strcpy(LongName + Stem, ".gb");
    snprintf(LongRom, sizeof(LongRom), "%s/%s", Folder, LongName);
    assert(strlen(LongRom) == 315);
    snprintf(ShortRom, sizeof(ShortRom), "%s/a.gb", Folder);
    FileAt(LongRom); FileAt(ShortRom);
    assert(Source.Open(&Count) == ESP_OK && Count == 3);
    assert(Source.Enter(1, &Count) == ESP_OK && Count == 1);
    Row(0, "a.gb", false);
    assert(Source.Start(Source.NameAt(0)) == ESP_OK && strcmp(StartedPath, ShortRom) == 0);
    Source.Close();
    assert(unlink(LongRom) == 0 && unlink(ShortRom) == 0 && rmdir(Folder) == 0);
    assert(!Source.AtRoot());
    assert(Source.Open(&Count) == ESP_OK && Count == 2 && Source.AtRoot());
    assert(mkdir(Folder, 0700) == 0);
    assert(Source.Open(&Count) == ESP_OK && Count == 3);
    assert(Source.Enter(1, &Count) == ESP_OK && Count == 0);
    Source.Close();
    assert(rmdir(Folder) == 0);
    FileAt(Folder);
    assert(Source.Open(&Count) == ESP_OK && Count == 2 && Source.AtRoot());
    assert(unlink(Folder) == 0);
    Source.Close();
    assert(unlink(ROM_BROWSER_ROOT "/Pokemon.gbc") == 0);
    assert(unlink(ROM_BROWSER_ROOT "/Pokemon.sav") == 0);
    assert(unlink(ROM_BROWSER_ROOT "/._Pokemon.gbc") == 0);
    assert(unlink(ROM_BROWSER_ROOT "/.DS_Store") == 0);
    assert(rmdir(ROM_BROWSER_ROOT "/.hidden") == 0);
    assert(unlink(ROM_BROWSER_ROOT "/Japan.v1/Pokemon.gbc") == 0);
    assert(unlink(ROM_BROWSER_ROOT "/Japan.v1/Pokemon.rtc") == 0);
    assert(unlink(ROM_BROWSER_ROOT "/Japan.v1/Deeper/Pokemon.gbc") == 0);
    assert(rmdir(ROM_BROWSER_ROOT "/Japan.v1/Deeper") == 0);
    assert(rmdir(ROM_BROWSER_ROOT "/Japan.v1") == 0);
    for (unsigned I = 0; I < 2000; ++I) {
        char Path[320]; snprintf(Path, sizeof(Path), "%s/Game_%04u.gb", ROM_BROWSER_ROOT, I);
        FileAt(Path);
        snprintf(Path, sizeof(Path), "%s/._Game_%04u.gb", ROM_BROWSER_ROOT, I);
        FileAt(Path);
    }
    /* Over the list limit, all under one letter: a single "G" range holding them all. */
    assert(Source.Open(&Count) == ESP_OK && Count == 1 && Source.AtRoot());
    Row(0, "G", true);
    assert(Source.Enter(0, &Count) == ESP_OK && Count == 2000 && !Source.AtRoot());
    Row(0, "Game_0000.gb", false); Row(1999, "Game_1999.gb", false);
    Source.Remember(1955); Source.Close();
    assert(Source.Open(&Count) == ESP_OK && Count == 2000 && Source.Restore() == 1955);
    assert(Source.Parent(&Count, &Selected) == ESP_OK && Count == 1 && Selected == 0 && Source.AtRoot());
    Source.Close();
    for (unsigned I = 0; I < 2000; ++I) {
        char Path[320]; snprintf(Path, sizeof(Path), "%s/Game_%04u.gb", ROM_BROWSER_ROOT, I);
        assert(unlink(Path) == 0);
        snprintf(Path, sizeof(Path), "%s/._Game_%04u.gb", ROM_BROWSER_ROOT, I);
        assert(unlink(Path) == 0);
    }
    assert(mkdir(ROM_BROWSER_ROOT "/gb", 0700) == 0);
    assert(mkdir(ROM_BROWSER_ROOT "/GBC", 0700) == 0);
    assert(mkdir(ROM_BROWSER_ROOT "/gb/0-F", 0700) == 0);
    assert(mkdir(ROM_BROWSER_ROOT "/gb/0-F/Nested", 0700) == 0);
    assert(mkdir(ROM_BROWSER_ROOT "/GBC/M-R", 0700) == 0);
    FileAt(ROM_BROWSER_ROOT "/gb/0-F/Game.gb");
    assert(Source.Open(&Count) == ESP_OK && Count == 2);
    assert(Source.FolderPlatform(0) == kRomPlatformGB);
    assert(Source.FolderPlatform(1) == kRomPlatformGBC);
    assert(Source.FolderPlatform(99) == kRomPlatformUnknown);
    assert(Source.Enter(0, &Count) == ESP_OK && Count == 1);
    assert(Source.FolderPlatform(0) == kRomPlatformGB);
    assert(Source.Enter(0, &Count) == ESP_OK && Count == 2);
    assert(Source.FolderPlatform(0) == kRomPlatformGB);
    assert(Source.FolderPlatform(1) == kRomPlatformUnknown);
    assert(Source.Parent(&Count, &Selected) == ESP_OK);
    assert(Source.Parent(&Count, &Selected) == ESP_OK);
    assert(Source.Enter(1, &Count) == ESP_OK && Count == 1);
    assert(Source.FolderPlatform(0) == kRomPlatformGBC);
    assert(Source.Parent(&Count, &Selected) == ESP_OK);
    assert(Source.FolderPlatform(0) == kRomPlatformGB);
    Source.Close();
    /* An SG folder is the SG-1000 system, and lists .sg games. */
    assert(mkdir(ROM_BROWSER_ROOT "/SG", 0700) == 0);
    FileAt(ROM_BROWSER_ROOT "/SG/Flicky.sg");
    assert(Source.Open(&Count) == ESP_OK && Count == 3);
    {
        size_t Sg = Count;
        for (size_t I = 0; I < Count; ++I) if (!strcmp(Source.NameAt(I), "SG")) Sg = I;
        assert(Sg < Count && Source.FolderPlatform(Sg) == kRomPlatformSG);
        assert(Source.Enter(Sg, &Count) == ESP_OK && Count == 1 && !strcmp(Source.NameAt(0), "Flicky.sg"));
    }
    Source.Close();
    assert(unlink(ROM_BROWSER_ROOT "/SG/Flicky.sg") == 0 && rmdir(ROM_BROWSER_ROOT "/SG") == 0);
    /* Recent is first, newest-first across real folders, and keeps full paths
     * even when two games have identical filenames. */
    FileAt(ROM_BROWSER_ROOT "/gb/0-F/Nested/Game.gb");
    FileAt(ROM_BROWSER_ROOT "/GBC/M-R/Color.gbc");
    FileAt(ROM_BROWSER_ROOT "/gb/0-F/Game (Demo).gb");
    History[0].Count=4;
    strcpy(History[0].Paths[0],ROM_BROWSER_ROOT "/gb/0-F/Nested/Game.gb");
    strcpy(History[0].Paths[1],ROM_BROWSER_ROOT "/gb/0-F/Game.gb");
    strcpy(History[0].Paths[2],ROM_BROWSER_ROOT "/gb/Missing.gb");
    strcpy(History[0].Paths[3],ROM_BROWSER_ROOT "/gb/0-F/Game (Demo).gb");
    History[1].Count=1; strcpy(History[1].Paths[0],ROM_BROWSER_ROOT "/GBC/M-R/Color.gbc");
    assert(Source.Open(&Count)==ESP_OK && Count==2);
    assert(Source.Enter(0,&Count)==ESP_OK && Count==2);
    Row(0,"Recent",true); Row(1,"0-F",true);
    assert(Source.FolderPlatform(0)==kRomPlatformGB && !Source.RomPath(0,Art,sizeof(Art)));
    assert(Source.Enter(0,&Count)==ESP_OK && Count==2);
    Row(0,"Game.gb",false); Row(1,"Game.gb",false);
    assert(Source.RomPath(0,Art,sizeof(Art)) && !strcmp(Art,History[0].Paths[0]));
    assert(Source.RomPath(1,Art,sizeof(Art)) && !strcmp(Art,History[0].Paths[1]));
    assert(Source.StartIndex(0)==ESP_OK && !strcmp(StartedPath,History[0].Paths[0]));
    assert(Source.StartIndex(1)==ESP_OK && !strcmp(StartedPath,History[0].Paths[1]));
    assert(Source.ArtPath(0,Art,sizeof(Art)) && !strcmp(Art,"/sdcard/CHROMAGIC/ART/gb/0-F/Nested/Game.gb.cma"));
    assert(Source.VideoPath(1,Art,sizeof(Art)) && !strcmp(Art,"/sdcard/CHROMAGIC/VIDEO/gb/0-F/Game.gb.cmv"));
    CheatView_t View;
    assert(Source.Cheats(kCheatOpen,0,&View)==ESP_ERR_NOT_FOUND && !strcmp(CheatPath,History[0].Paths[0]));
    Source.Remember(1); Source.Close();
    assert(Source.Open(&Count)==ESP_OK && Count==2 && Source.Restore()==1);
    assert(Source.Parent(&Count,&Selected)==ESP_OK && Count==2 && Selected==0);
    Row(0,"Recent",true);
    assert(Source.Enter(1,&Count)==ESP_OK && Count==2); /* physical range still works */
    assert(Source.Parent(&Count,&Selected)==ESP_OK && Selected==1);
    assert(Source.Parent(&Count,&Selected)==ESP_OK && Count==2);
    assert(Source.Enter(1,&Count)==ESP_OK && Count==2);
    Row(0,"Recent",true); assert(Source.FolderPlatform(0)==kRomPlatformGBC);
    assert(Source.Enter(0,&Count)==ESP_OK && Count==1); Row(0,"Color.gbc",false);
    assert(Source.StartIndex(0)==ESP_OK && !strcmp(StartedPath,History[1].Paths[0]));
    assert(unlink(ROM_BROWSER_ROOT "/GBC/M-R/Color.gbc")==0);
    Source.Close(); assert(Source.Open(&Count)==ESP_OK && Count==0);
    assert(Source.Parent(&Count,&Selected)==ESP_OK && Count==1); Row(0,"M-R",true);
    assert(Source.Parent(&Count,&Selected)==ESP_OK);
    Source.Close();
    assert(unlink(ROM_BROWSER_ROOT "/gb/0-F/Nested/Game.gb")==0);
    assert(unlink(ROM_BROWSER_ROOT "/gb/0-F/Game (Demo).gb")==0);
    memset(History,0,sizeof(History));
    assert(unlink(ROM_BROWSER_ROOT "/gb/0-F/Game.gb") == 0);
    assert(rmdir(ROM_BROWSER_ROOT "/gb/0-F/Nested") == 0);
    assert(rmdir(ROM_BROWSER_ROOT "/gb/0-F") == 0);
    assert(rmdir(ROM_BROWSER_ROOT "/gb") == 0);
    assert(rmdir(ROM_BROWSER_ROOT "/GBC/M-R") == 0);
    assert(rmdir(ROM_BROWSER_ROOT "/GBC") == 0);
    /* Game Gear has its own Recent row in the GG folder. */
    assert(mkdir(ROM_BROWSER_ROOT "/GG",0700)==0 && mkdir(ROM_BROWSER_ROOT "/GG/S",0700)==0);
    FileAt(ROM_BROWSER_ROOT "/GG/S/Sonic.gg");
    History[2].Count=1; strcpy(History[2].Paths[0],ROM_BROWSER_ROOT "/GG/S/Sonic.gg");
    assert(Source.Open(&Count)==ESP_OK && Count==1); Row(0,"GG",true);
    assert(Source.Enter(0,&Count)==ESP_OK && Count==2);
    Row(0,"Recent",true); Row(1,"S",true); assert(Source.FolderPlatform(0)==kRomPlatformGG);
    assert(Source.Enter(0,&Count)==ESP_OK && Count==1); Row(0,"Sonic.gg",false);
    assert(Source.StartIndex(0)==ESP_OK && !strcmp(StartedPath,History[2].Paths[0]));
    assert(Source.Parent(&Count,&Selected)==ESP_OK && Count==2 && Selected==0);
    assert(Source.Parent(&Count,&Selected)==ESP_OK && Count==1);
    Source.Close(); memset(History,0,sizeof(History));
    assert(unlink(ROM_BROWSER_ROOT "/GG/S/Sonic.gg")==0);
    assert(rmdir(ROM_BROWSER_ROOT "/GG/S")==0 && rmdir(ROM_BROWSER_ROOT "/GG")==0);
    /* Filter metadata-tagged demos/kiosks, without hiding similarly named full games. */
    const char *Demos[]={"Game (Demo).gb","Game (Kiosk).gbc","Game [dEmO].gb","Game (Demo v2).gbc"};
    for(unsigned I=0;I<4;++I) { char P[320]; snprintf(P,sizeof(P),"%s/%s",ROM_BROWSER_ROOT,Demos[I]); FileAt(P); }
    FileAt(ROM_BROWSER_ROOT "/Demolition Man (World).gb");
    assert(Source.Open(&Count)==ESP_OK && Count==1); Row(0,"Demolition Man (World).gb",false);
    Source.Close();
    for(unsigned I=0;I<4;++I) { char P[320]; snprintf(P,sizeof(P),"%s/%s",ROM_BROWSER_ROOT,Demos[I]); assert(unlink(P)==0); }
    assert(unlink(ROM_BROWSER_ROOT "/Demolition Man (World).gb")==0);
    /* BIOS dumps must not become game entries; the filter is only a leading
     * tag on files, so similarly named games and directories stay accessible. */
    const char *BiosFiles[] = {
        ROM_BROWSER_ROOT "/[BIOS] Nintendo Game Boy Pocket Boot ROM (World).gb",
        ROM_BROWSER_ROOT "/[bIoS] Nintendo Game Boy Color Boot ROM (World).GBC",
        ROM_BROWSER_ROOT "/[BIOS].gb",
    };
    for (unsigned I=0;I<sizeof(BiosFiles)/sizeof(BiosFiles[0]);++I) FileAt(BiosFiles[I]);
    FileAt(ROM_BROWSER_ROOT "/Bio Sensor.gb");
    FileAt(ROM_BROWSER_ROOT "/Game [BIOS] Mode.gbc");
    assert(mkdir(ROM_BROWSER_ROOT "/[BIOS] Reference",0700)==0);
    FileAt(ROM_BROWSER_ROOT "/[BIOS] Reference/Playable.gb");
    FileAt(ROM_BROWSER_ROOT "/[BIOS] Reference/[BIOS] Stub.gb");
    assert(Source.Open(&Count)==ESP_OK && Count==3);
    Row(0,"[BIOS] Reference",true); Row(1,"Bio Sensor.gb",false); Row(2,"Game [BIOS] Mode.gbc",false);
    assert(Source.Enter(0,&Count)==ESP_OK && Count==1);
    Row(0,"Playable.gb",false);
    assert(Source.Parent(&Count,&Selected)==ESP_OK && Count==3 && Selected==0);
    Source.Close();
    for (unsigned I=0;I<sizeof(BiosFiles)/sizeof(BiosFiles[0]);++I) {
        assert(access(BiosFiles[I],F_OK)==0); /* hidden, never deleted */
        assert(unlink(BiosFiles[I])==0);
    }
    assert(unlink(ROM_BROWSER_ROOT "/Bio Sensor.gb")==0);
    assert(unlink(ROM_BROWSER_ROOT "/Game [BIOS] Mode.gbc")==0);
    assert(unlink(ROM_BROWSER_ROOT "/[BIOS] Reference/Playable.gb")==0);
    assert(unlink(ROM_BROWSER_ROOT "/[BIOS] Reference/[BIOS] Stub.gb")==0);
    assert(rmdir(ROM_BROWSER_ROOT "/[BIOS] Reference")==0);
    FileAt(ROM_BROWSER_ROOT "/Sonic Chaos.GG");
    FileAt(ROM_BROWSER_ROOT "/._Sonic Chaos.GG");
    FileAt(ROM_BROWSER_ROOT "/[BIOS] Gear.gg");
    assert(Source.Open(&Count)==ESP_OK && Count==1);
    Row(0,"Sonic Chaos.GG",false);
    assert(Source.ArtPath(0,Art,sizeof(Art)));
    assert(!strcmp(Art,"/sdcard/CHROMAGIC/ART/Sonic Chaos.GG.cma"));
    assert(Source.VideoPath(0,Art,sizeof(Art)));
    assert(!strcmp(Art,"/sdcard/CHROMAGIC/VIDEO/Sonic Chaos.GG.cmv"));
    CheatView_t ggView={0};
    assert(Source.Cheats(kCheatOpen,0,&ggView)==ESP_ERR_NOT_FOUND);
    assert(!strcmp(CheatPath,ROM_BROWSER_ROOT "/Sonic Chaos.GG"));
    assert(Source.Start("Sonic Chaos.GG")==ESP_OK);
    assert(!strcmp(StartedPath,ROM_BROWSER_ROOT "/Sonic Chaos.GG"));
    Source.Close();
    assert(!unlink(ROM_BROWSER_ROOT "/Sonic Chaos.GG"));
    assert(!unlink(ROM_BROWSER_ROOT "/._Sonic Chaos.GG"));
    assert(!unlink(ROM_BROWSER_ROOT "/[BIOS] Gear.gg"));
    assert(mkdir(ROM_BROWSER_ROOT "/GG",0700)==0);
    assert(Source.Open(&Count)==ESP_OK && Count==1);
    assert(Source.FolderPlatform(0)==kRomPlatformGG);
    Source.Close();
    assert(rmdir(ROM_BROWSER_ROOT "/GG")==0);

    /* A folder over the 600-game list limit shows letter ranges (at most 400 games
     * each unless one letter has more); entering a range lists only its games. */
    assert(mkdir(ROM_BROWSER_ROOT "/Big",0700)==0);
    assert(mkdir(ROM_BROWSER_ROOT "/Big/Hacks",0700)==0);
    char BigName[512];
    for (unsigned I=0;I<1000;++I) {
        const char Letter = I<100 ? '9' : I<400 ? 'S' : (char)('a' + (I-400)%18);   /* lower case: titles are upper-cased */
        snprintf(BigName,sizeof(BigName),ROM_BROWSER_ROOT "/Big/%c%03u game.gb",Letter,I);
        FileAt(BigName);
    }
    assert(Source.Open(&Count)==ESP_OK && Count==1);
    assert(Source.Enter(0,&Count)==ESP_OK && !Source.AtRoot());
    const size_t Ranges=Count;
    Row(Ranges-1,"Hacks",true);                       /* ranges first, then real folders */
    assert(Ranges>=4 && Ranges<=6);
    assert(Source.NameAt(0)[0]=='0');
    size_t Total=0;
    char Labels[8][8];
    char Previous=0;
    for (size_t R=0;R+1<Ranges;++R) {
        assert(Source.IsDirectory(R));
        snprintf(Labels[R],sizeof(Labels[R]),"%s",Source.NameAt(R));
        assert(Labels[R][0]>Previous); Previous=Labels[R][0];
        assert(Source.Enter(R,&Count)==ESP_OK && Count>0 && !Source.AtRoot());
        assert(Count<=400 || !strcmp(Labels[R],"S"));
        const char Lo=Labels[R][0]=='0' ? '0' : Labels[R][0], Hi=Labels[R][1]=='-' ? Labels[R][2] : Labels[R][0];
        for (size_t I=0;I<Count;++I) {
            assert(!Source.IsDirectory(I));
            char First=Source.NameAt(I)[0]; if (First>='a' && First<='z') First-=32;
            if (Lo=='0') assert((First>='0' && First<='9') || First<=Hi);
            else assert(First>=Lo && First<=Hi);
        }
        Total+=Count;
        if (R==Ranges-2) {
            Source.Remember(Count-1);
            assert(Source.Start(Source.NameAt(Count-1))==ESP_OK);
            assert(!strncmp(StartedPath,ROM_BROWSER_ROOT "/Big/",strlen(ROM_BROWSER_ROOT "/Big/")));
            Source.Close();                                  /* back from the game */
            size_t Again=0;
            assert(Source.Open(&Again)==ESP_OK && Again==Count && Source.Restore()==Count-1);
        }
        assert(Source.Parent(&Count,&Selected)==ESP_OK && Count==Ranges && Selected==R);
    }
    assert(Total==1000);
    assert(Source.Parent(&Count,&Selected)==ESP_OK && Source.AtRoot() && Count==1);
    Source.Close();
    for (unsigned I=0;I<1000;++I) {
        const char Letter = I<100 ? '9' : I<400 ? 'S' : (char)('a' + (I-400)%18);
        snprintf(BigName,sizeof(BigName),ROM_BROWSER_ROOT "/Big/%c%03u game.gb",Letter,I);
        assert(unlink(BigName)==0);
    }
    /* Exactly at the limit: an ordinary list. */
    for (unsigned I=0;I<600;++I) { snprintf(BigName,sizeof(BigName),ROM_BROWSER_ROOT "/Big/g%03u.gb",I); FileAt(BigName); }
    assert(Source.Open(&Count)==ESP_OK && Source.Enter(0,&Count)==ESP_OK && Count==601);
    Row(0,"Hacks",true); Row(1,"g000.gb",false);
    assert(Source.Parent(&Count,&Selected)==ESP_OK && Source.AtRoot());
    Source.Close();
    for (unsigned I=0;I<600;++I) { snprintf(BigName,sizeof(BigName),ROM_BROWSER_ROOT "/Big/g%03u.gb",I); assert(unlink(BigName)==0); }
    assert(rmdir(ROM_BROWSER_ROOT "/Big/Hacks")==0 && rmdir(ROM_BROWSER_ROOT "/Big")==0);
    TestViewsAndFavorites();
    TestTagsAndSort();
    TestContinue();
    assert(rmdir(ROM_BROWSER_ROOT) == 0);
    assert(Mounts == Unmounts && !Mounted);
    puts("PASS: real folder enumeration, full ROM paths, back selection, SD ownership and path limits, continue and quit");
}

#include "cheats.h"
esp_err_t Cheats_Menu(CheatAction_t Action,const char *Path,size_t Selected,CheatView_t *View) { (void)Selected; (void)View; if(Action==kCheatOpen) snprintf(CheatPath,sizeof(CheatPath),"%s",Path); return ESP_ERR_NOT_FOUND; }
void Cheats_Close(void) {}
