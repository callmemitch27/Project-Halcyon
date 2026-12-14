#pragma once

#include "esp_err.h"
#include "osd_shared.h"
#include "cheat_types.h"
#include "rom_view.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { kRomPlatformUnknown, kRomPlatformGB, kRomPlatformGBC, kRomPlatformGG, kRomPlatformSMS, kRomPlatformNES, kRomPlatformLynx, kRomPlatformSG,
               kRomPlatformCart /* the library root's "Cartridge" folder */ } RomPlatform_t;

/* Beside the selected game. */
typedef struct {
    uint32_t Plays; bool Save; CheatBadge_t Cheats;
    /* Halcyon: an auto save to carry on from (not for the game that runs), and the
     * time played when it was made (AutoTimed: the auto save recorded one). */
    bool Auto, AutoTimed; uint32_t AutoSeconds;
} RomDetails_t;
/* Numbers for the list of systems and the first menu. Listed: the system has a folder
 * (or a cartridge with games is in). Known: its number of games is. Favorites counts
 * the lines of the favourites file, so games that are gone are included. */
typedef struct {
    uint32_t Games[kRomPlatformCart + 1], Favorites;
    bool Listed[kRomPlatformCart + 1], Known[kRomPlatformCart + 1];
} RomCounts_t;

typedef struct RomBrowserDataSource {
    /* Reads the folder Games was last in. */
    esp_err_t (*Open)(size_t *pCount);
    const char *(*NameAt)(size_t Index);
    void (*Close)(void);
    esp_err_t (*Start)(const char *pName);
    esp_err_t (*StartIndex)(size_t Index);
    esp_err_t (*StartAutoIndex)(size_t Index);   /* Halcyon: start, then load its auto save */
    bool (*IsDirectory)(size_t Index);
    esp_err_t (*Enter)(size_t Index, size_t *pCount);
    esp_err_t (*Parent)(size_t *pCount, size_t *pSelected);
    bool (*AtRoot)(void);
    void (*Remember)(size_t Index);
    size_t (*Restore)(void);
    bool (*VideoPath)(size_t Index, char *Path, size_t Size);
    bool (*RomPath)(size_t Index, char *Path, size_t Size);
    bool (*ArtPath)(size_t Index, char *Path, size_t Size);
    RomPlatform_t (*FolderPlatform)(size_t Index);
    esp_err_t (*Cheats)(CheatAction_t Action, size_t Index, CheatView_t *View);
    void (*CloseCheats)(void);
    /* Halcyon: search, filters, sort and favourites (all optional). */
    esp_err_t (*SetView)(RomFilter_t Filter, RomSort_t Sort, const char *Query, size_t Selected, size_t *pCount, size_t *pSelected);
    bool (*IsFavorite)(size_t Index);
    esp_err_t (*ToggleFavorite)(size_t Index);
    /* Halcyon: Continue card and the in-game quick menu (all optional).
     * LastGame runs on the UI task (no SD access): the last game's title,
     * whether it is the game running now, and whether it has an automatic
     * save state (slot A) to resume from. The rest run on the worker. */
    bool (*LastGame)(char *Title, size_t Size, bool *Running, bool *Auto);
    esp_err_t (*Continue)(void);
    esp_err_t (*ContinueAuto)(void);   /* start the last game, then load slot A */
    void (*Resume)(void);          /* UI task: close the menu, back to the running game. */
    esp_err_t (*StopGame)(void);
    bool (*CanStop)(void);         /* UI task: false where stopping a game is unsafe */
    esp_err_t (*ActiveCheats)(CheatView_t *View);
    /* For the first menu (UI task, no SD access): the last game's cover file and
     * system, and whether a game from here, or a cartridge, is playing now. */
    bool (*LastGameArt)(char *Path, size_t Size, RomPlatform_t *Platform);
    bool (*Running)(void);
    bool (*CartridgePlaying)(void);
    /* Halcyon (optional): the cartridge only runs under the menu opened at
     * power-on, not played yet (Home then offers it as a row), and its title. */
    bool (*CartridgeWaiting)(void);
    bool (*CartridgeTitle)(char *Title, size_t Size);
    /* Halcyon: a big folder listed from its index keeps only the names near the
     * selection (all optional, together). NameAt is NULL for a game whose name
     * is not read yet. NamesWanted, TakeNames and JumpLetter run on the UI task
     * without SD access: whether to read names around Index; put names that were
     * read in use (*Taken); move *Index to the next or previous letter (false:
     * not such a list). LoadNames runs on the worker. */
    bool (*NamesWanted)(size_t Index);
    void (*LoadNames)(size_t Index);
    esp_err_t (*TakeNames)(bool *Taken);
    bool (*JumpLetter)(size_t *Index, int Direction);
    /* The systems, wherever Games was last (optional: Open). */
    esp_err_t (*OpenTop)(size_t *pCount);
    /* Every starred game that is still there, from all systems, in place of a folder. */
    esp_err_t (*OpenFavorites)(size_t *pCount);
    /* UI task: the open folder's system, and its own name ("" for the top of one). */
    RomPlatform_t (*Place)(char *Name, size_t Size);
    RomPlatform_t (*GamePlatform)(size_t Index);
    /* Worker, with the SD card mounted. */
    void (*Details)(const char *RomPath, RomDetails_t *Out);
    /* Worker; mounts the SD card itself. All zero when it cannot. */
    esp_err_t (*Counts)(RomCounts_t *Out);
} RomBrowserDataSource_t;

typedef enum {
    kRomActionOpen, kRomActionEnter, kRomActionParent, kRomActionStart, kRomActionClose,
    kRomActionView, kRomActionFavorite,   /* Halcyon; must stay before the cheat actions */
    kRomActionContinue, kRomActionStop, kRomActionActiveCheats, kRomActionContinueAuto,   /* Halcyon */
    kRomActionOpenTop, kRomActionOpenFavorites, kRomActionStartAuto,   /* Halcyon */
    kRomActionCheatsOpen, kRomActionCheatsView, kRomActionCheatsToggle, kRomActionCheatsDisableAll
} RomBrowserAction_t;
typedef struct {
    RomBrowserAction_t Action;
    esp_err_t Error;
    size_t Count, Selected;
    CheatView_t Cheats;
} RomBrowserJobResult_t;
/* Optional asynchronous backend. All LVGL operations stay on the UI task. */
typedef struct {
    esp_err_t (*Begin)(RomBrowserAction_t Action, size_t Index);
    bool (*Poll)(RomBrowserJobResult_t *Result);
    void (*Cancel)(void);
    void (*RequestArt)(const char *Path, uint32_t Token);
    /* The cover asked for, at 64x46. */
    bool (*CopyArtHalf)(uint32_t Token, uint16_t *Pixels, bool *Valid);
    void (*RequestVideo)(const char *Path, uint32_t Token);
    /* Halcyon: apply a filter, sort and search query on the worker (may read the SD card). */
    esp_err_t (*BeginView)(RomFilter_t Filter, RomSort_t Sort, const char *Query, size_t Selected);
    /* Halcyon: run the data source's LoadNames on the worker. */
    void (*RequestNames)(size_t Index);
    /* Read after the same moment's cover; NULL drops an earlier request. */
    void (*RequestDetails)(const char *RomPath, uint32_t Token);
    bool (*CopyDetails)(uint32_t Token, RomDetails_t *Out);
    /* The clip's newest picture at 64x46. */
    bool (*CopyVideoHalf)(uint32_t Token, uint16_t *Pixels, bool *Valid);
    /* Once nothing else is waiting; Begin drops the request. */
    void (*RequestCounts)(void);
    bool (*CopyCounts)(RomCounts_t *Out);
} RomBrowserAsync_t;
void RomBrowserUI_RegisterAsync(const RomBrowserAsync_t *Backend);
/* What was registered, for the menu's other screens. Never NULL; members may be. */
const RomBrowserDataSource_t *RomBrowserUI_GetSource(void);
const RomBrowserAsync_t *RomBrowserUI_GetAsync(void);
void RomBrowserUI_RegisterDataSource(const RomBrowserDataSource_t *pSource);
void RomBrowserUI_SetProgress(uint32_t Completed, uint32_t Total);
bool RomBrowserUI_SetComplete(void);
void RomBrowserUI_SetError(esp_err_t Error);
/* Like SetError, with a plain-language reason (up to 3 short lines) in place
 * of the error name. */
void RomBrowserUI_SetErrorText(const char *pDetail);

/* Close the menu and return to the running game (no-op without a data source hook). */
void RomBrowserUI_Resume(void);
/* True with the title when an SD game is running (the quick menu's cue). */
bool RomBrowserUI_RunningGame(char *Title, size_t Size);
/* Whether the running game can be quit to the library (not on every core). */
bool RomBrowserUI_CanQuit(void);
/* Why the SD card's games can't be used now (Wi-Fi or USB transfers), or NULL. */
const char *RomBrowserUI_Blocked(void);
