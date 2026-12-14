#pragma once

#include "button.h"
#include "rom_browser_scroll.h"
#include "rom_browser_ui.h"
#include "ui_nav.h"

/* The open list of games, shared by Games, Favourites and Find. While State is
 * kGamesReading the worker has the list, so nothing may be asked about its games. */
typedef struct {
    enum { kGamesIdle, kGamesReading, kGamesList, kGamesError } State;
    bool Favourites;                /* the favourites of all systems, not a folder */
    bool Top;                       /* a main menu: not inside a folder */
    bool Saving;                    /* a star is being written */
    size_t Count, Selected;         /* Selected: the data source's index */
    unsigned NumSystems;            /* at the top: these rows come first, in order */
    size_t System[kRomPlatformCart + 1];
    RomPlatform_t Platform;
    char Title[64];
    const char *Error, *Note;
    UiList_t List;                  /* for the selected row's scrolling */
    uint32_t ReadingMs;
    /* What Find asks for, and what the list shows now: one that fails goes back to it. */
    struct { RomFilter_t Filter; RomSort_t Sort; char Query[kRomQuerySize]; } Want, Shown;
    bool FindOpen, Resetting;
    /* The cover, the clip and the details of the selected game. */
    uint16_t *Pixels;
    lv_img_dsc_t Image;
    uint32_t Token, Version, MovedMs, CoverMs;
    bool Asked, Resolved, HasCover, ClipAsked, ClipPlays, HasDetails, NamesAsked;
    RomDetails_t Details;
    /* A was pressed before the details came: act on them, or start after kStartWaitMs. */
    bool DetailsAsked, StartWaiting; uint32_t StartSinceMs;
    RomBrowserScroll_t Scroll;
    unsigned Pressed;
} GamesState_t;
extern GamesState_t G;

void Games_Poll(void);                /* takes the worker's results */
void Games_ApplyView(void);           /* reads the list as Want says */
void Games_ToggleStar(void);
bool Games_ViewActive(void);
void Games_ClearView(void);
bool Games_CanStar(void);             /* a game is selected, and its name is read */

/* Up and Down held now, for RomBrowserScroll. */
static inline unsigned HeldScroll(void)
{
    const uint16_t Bits = Button_GetHeldBits();
    return (Bits & kButtonBits_Up ? kScrollUp : 0) | (Bits & kButtonBits_Down ? kScrollDown : 0);
}
