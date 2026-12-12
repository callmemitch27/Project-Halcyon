#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#include "rom_browser_ui.h"
#include "rom_browser_scroll.h"
#include "rom_title.h"
#include "box_art_format.h"
#include "preview_format.h"
LV_FONT_DECLARE(chromatic_banner);
LV_FONT_DECLARE(chromatic_progress);
#include "pc_backup_mode.h"
#include "game_list_mode.h"
#include "menu_theme.h"
#include "wifi_files_ui.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "lvgl.h"
#include "genie_lamp.h"
#include "tab_shared.h"
#include <ctype.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#if LV_COLOR_DEPTH != 16 || LV_COLOR_16_SWAP
#error "Box art requires native unswapped RGB565; update the converter for other formats."
#endif

enum { kCoverDwellMs = 1500, kBadgeMarginX = 132, kBadgeMarginY = 119,
       kBadgeTitleX = 128, kBadgeTitleY = 25, kBadgePaddingStart = 115,
       kOverlayRows = 5, kFolderRows = 4,
       kVisibleRows = 6, kRowHeight = 13, kListX = 92, kSystems = 8, kShownSystems = 5,
       kListWidth = 52, kCoverWidth = BOX_ART_WIDTH, kCoverHeight = BOX_ART_HEIGHT };
typedef enum { kIdle, kCatalog, kSelecting, kEmpty, kLoading, kError, kBlocked, kCheats, kCheatBusy,
               kOptions, kSearch /* Halcyon */ } State_t;
typedef struct {
    lv_obj_t *Rows[kVisibleRows], *Selection, *Status, *Hint, *Position, *List;
    lv_obj_t *Cover, *Image, *Placeholder, *Headline, *Title;
    lv_obj_t *Systems, *SystemTiles[kSystems], *SystemNames[kSystems], *Arrows[kVisibleRows];
    lv_obj_t *Loading, *LoadingText, *Percent, *ProgressBar;
    lv_obj_t *Badge, *BadgeLamp, *HeaderLamp;
    CheatBadge_t BadgeState;
    lv_img_dsc_t Art;
    uint8_t *Pixels;
    RomBrowserDataSource_t Source;
    RomBrowserAsync_t Async;
    CheatView_t Cheats;
    char CheatError[64];
    RomBrowserScroll_t Scroll;
    State_t State;
    size_t Count, Selected;
    size_t PendingSystem;
    unsigned Pressed;
    uint64_t ChangedAt, OverlayUntil, CoverAt;
    uint32_t ArtToken;
    bool CatalogOpen, TrackingLoad, RenderValid, RenderedBlocked;
    bool ArtRequested, ArtValid, ArtResolved, Fast, Marquee, VideoRequested, VideoPlaying;
    bool SystemFocus, SystemPending, BadgeMargin, ListPinned;
    uint8_t Progress, ListOpacity;
    char CurrentName[256], Error[56];
    /* Halcyon: search, filter and favourites panel. */
    RomFilter_t Filter;
    RomSort_t Sort;
    char Query[kRomQuerySize], Note[24];
    /* The view the list shows now: a failed search or filter goes back to it. */
    RomFilter_t ShownFilter;
    RomSort_t ShownSort;
    char ShownQuery[kRomQuerySize];
    bool ViewReset;   /* the request in flight is the unfiltered list after a failure */
    unsigned OptRow, KeyRow, KeyCol, HintPhase;
    bool ViewBusy;
    bool NamesAsked;   /* names around the selection are being read (big folders) */
    /* Halcyon: Continue card (picker tile 0) and quick-sheet requests. */
    lv_obj_t *ContinueTile, *ContinueName;
    char ContinueTitle[64];
    bool HasContinue, ContinueRunning, ContinueAuto, ContinueFocus, FreshOpen, Stopping, CheatsFromGame;
} Context_t;
static Context_t C;
static atomic_bool QuitRequested, CheatsRequested, BrowseRequested;
static atomic_int ContinueRequested;   /* 1: from the game save, 2: from slot A */
static void StartContinue(bool Auto);
static portMUX_TYPE ContextLock = portMUX_INITIALIZER_UNLOCKED;

static uint64_t Now(void) { return (uint64_t)esp_timer_get_time() / 1000u; }
static unsigned Held(void) {
    const uint16_t Bits = Button_GetHeldBits();
    return ((Bits & kButtonBits_Up) ? kScrollUp : 0) | ((Bits & kButtonBits_Down) ? kScrollDown : 0);
}
static bool AtRoot(void) { return !C.Source.AtRoot || C.Source.AtRoot(); }
/* Plain-text names (no third-party logos), indexed from kRomPlatformGB. */
static const char *const kSystemNames[kSystems]={"GAME BOY","GAME BOY COLOR","GAME GEAR","MASTER SYSTEM","NES","ATARI LYNX","SG-1000","CARTRIDGE"};
static bool Directory(size_t Index) { return C.Source.IsDirectory && C.Source.IsDirectory(Index); }
/* The root shows one tile per system folder (plus the Cartridge folder) when
 * every entry is one, in a fixed order; otherwise it falls back to the list. */
static bool SystemPicker(size_t Indices[kSystems], RomPlatform_t pPlatforms[kSystems]) {
    if (C.State != kSelecting || C.Count < 2 || C.Count > kSystems || !AtRoot() || !C.Source.FolderPlatform) return false;
    bool Found[kSystems] = {false};
    size_t ByPlatform[kSystems];
    for (size_t I=0; I<C.Count; ++I) {
        const RomPlatform_t Platform = Directory(I) ? C.Source.FolderPlatform(I) : kRomPlatformUnknown;
        if (Platform < kRomPlatformGB || Platform > kRomPlatformCart) return false;
        const unsigned Slot = Platform - kRomPlatformGB;
        if (Found[Slot]) return false;
        Found[Slot]=true; ByPlatform[Slot]=I;
    }
    size_t Tile=0;
    for (unsigned Slot=0; Slot<kSystems; ++Slot) {
        if (!Found[Slot]) continue;
        Indices[Tile]=ByPlatform[Slot];
        if (pPlatforms) pPlatforms[Tile]=(RomPlatform_t)(kRomPlatformGB+Slot);
        ++Tile;
    }
    return true;
}
bool RomBrowserUI_HasPickerFocus(void)
{ size_t Systems[kSystems];return C.SystemFocus && SystemPicker(Systems,NULL); }
static void Hide(lv_obj_t *Object, bool Hidden) {
    if (Hidden) lv_obj_add_flag(Object, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(Object, LV_OBJ_FLAG_HIDDEN);
}
static void ResetScroll(void) {
    RomBrowserScroll_Reset(&C.Scroll, Held());
    C.Pressed = 0; C.OverlayUntil = 0; C.Fast = false;
    C.ListPinned = false; C.ListOpacity = 0;
    C.SystemPending = false;
}
/* The cover/clip pixels live in instruction RAM when it's free: after a Wi-Fi Files
 * session the byte-addressable heap is too fragmented for a 23 KB block (covers then
 * silently stopped showing until a restart, 2026-11-18). Instruction RAM only allows
 * aligned 32-bit access, so every read and write of C.Pixels goes through words and
 * LVGL draws it line by line through PreviewDecoder. */
static uint8_t *AllocatePreview(void) {
#ifdef ESP_PLATFORM
    uint8_t *Pixels = heap_caps_malloc(PREVIEW_BYTES, MALLOC_CAP_EXEC | MALLOC_CAP_32BIT);
    if (Pixels) return Pixels;
#endif
    return malloc(PREVIEW_BYTES);
}
static uint16_t PreviewPixel(const uint8_t *Pixels, unsigned Index) {
    const uint32_t Word = ((const volatile uint32_t *)Pixels)[Index >> 1];
    return (uint16_t)(Index & 1 ? Word >> 16 : Word);
}
static lv_res_t PreviewInfo(lv_img_decoder_t *Decoder, const void *Src, lv_img_header_t *Header) {
    (void)Decoder;
    if (lv_img_src_get_type(Src) != LV_IMG_SRC_VARIABLE) return LV_RES_INV;
    const lv_img_dsc_t *Image = Src;
    if (Image->header.cf != LV_IMG_CF_USER_ENCODED_0) return LV_RES_INV;
    *Header = Image->header;
    return LV_RES_OK;
}
static lv_res_t PreviewOpen(lv_img_decoder_t *Decoder, lv_img_decoder_dsc_t *Dsc) {
    (void)Decoder;
    if (Dsc->src_type != LV_IMG_SRC_VARIABLE ||
        ((const lv_img_dsc_t *)Dsc->src)->header.cf != LV_IMG_CF_USER_ENCODED_0) return LV_RES_INV;
    Dsc->img_data = NULL;   /* no direct access: LVGL reads it line by line */
    return LV_RES_OK;
}
static lv_res_t PreviewReadLine(lv_img_decoder_t *Decoder, lv_img_decoder_dsc_t *Dsc,
                                lv_coord_t X, lv_coord_t Y, lv_coord_t Length, uint8_t *Buffer) {
    (void)Decoder;
    const lv_img_dsc_t *Image = Dsc->src;
    if (X < 0 || Y < 0 || Length < 0 || X + Length > Image->header.w || Y >= Image->header.h) return LV_RES_INV;
    const unsigned First = (unsigned)Y * Image->header.w + (unsigned)X;
    for (lv_coord_t I = 0; I < Length; ++I) {
        const uint16_t Pixel = PreviewPixel(Image->data, First + (unsigned)I);
        Buffer[I * 2] = (uint8_t)Pixel; Buffer[I * 2 + 1] = (uint8_t)(Pixel >> 8);
    }
    return LV_RES_OK;
}
static void PreviewClose(lv_img_decoder_t *Decoder, lv_img_decoder_dsc_t *Dsc) { (void)Decoder; (void)Dsc; }
static void RegisterPreviewDecoder(void) {
    static lv_img_decoder_t *Decoder;
    if (Decoder) return;
    Decoder = lv_img_decoder_create();
    if (!Decoder) return;
    lv_img_decoder_set_info_cb(Decoder, PreviewInfo);
    lv_img_decoder_set_open_cb(Decoder, PreviewOpen);
    lv_img_decoder_set_read_line_cb(Decoder, PreviewReadLine);
    lv_img_decoder_set_close_cb(Decoder, PreviewClose);
}
static lv_img_dsc_t PreviewImage(void) {
    return (lv_img_dsc_t){ .header = {.cf = LV_IMG_CF_USER_ENCODED_0, .w = PREVIEW_WIDTH, .h = PREVIEW_HEIGHT},
        .data_size = PREVIEW_BYTES, .data = C.Pixels };
}
static bool HasBadgeMargin(void) {
    if (!C.Pixels) return false;
    /* Preview converters center media on pure black. Check the whole strip,
     * not just a dark corner of a picture. Never alter or rescale the pixels. */
    for (unsigned Y=0; Y<PREVIEW_HEIGHT; ++Y)
        for (unsigned X=kBadgePaddingStart; X<PREVIEW_WIDTH; ++X)
            if (PreviewPixel(C.Pixels, Y*PREVIEW_WIDTH+X)) return false;
    return true;
}
static void ForgetArt(void) {
    ++C.ArtToken;
    C.ArtRequested = C.ArtValid = C.ArtResolved = false;
    C.VideoRequested = C.VideoPlaying = false;
    C.CoverAt = 0;
    C.BadgeState=(CheatBadge_t){0}; C.BadgeMargin=false;
    if(C.Badge) Hide(C.Badge,true);
    if(C.Async.RequestBadge) C.Async.RequestBadge(NULL,C.ArtToken);
    if (C.Async.RequestVideo) C.Async.RequestVideo(NULL, C.ArtToken);
    if (C.Image) Hide(C.Image, true);
    if (C.Async.RequestArt) C.Async.RequestArt(NULL, C.ArtToken);
}
static void SelectionChanged(void) {
    C.ChangedAt = Now(); C.RenderValid = false; C.Marquee = false;
    const bool KeepCover = C.ArtValid && C.Count && !Directory(C.Selected);
    ForgetArt();
    /* Leave the last pixels in place until this selection's lookup completes. */
    C.ArtValid = KeepCover;
    if (C.Source.Remember && C.Count) C.Source.Remember(C.Selected);
}
/* False while a game in a big folder has no name yet (it is being read). */
static bool NamesReady(size_t Index) {
    return !C.Source.LoadNames || Directory(Index) || C.Source.NameAt(Index);
}
static void DisplayName(size_t Index, char Output[256]) {
    const bool Folder = Directory(Index);
    if (!NamesReady(Index)) { strcpy(Output, "..."); return; }
    /* System folders at the root read as their full names (GAME BOY, not GB),
     * also when stray files there turn the tiles into a list. */
    static const char *const kSystemFolders[kSystems-1]={"GB","GBC","GG","SMS","NES","LYNX","SG"};
    if (Folder && AtRoot() && C.Source.FolderPlatform) {
        const RomPlatform_t Platform = C.Source.FolderPlatform(Index);
        if (Platform >= kRomPlatformGB && Platform <= kRomPlatformSG &&
            !strcasecmp(C.Source.NameAt(Index), kSystemFolders[Platform - kRomPlatformGB])) {
            snprintf(Output, 256, "%s", kSystemNames[Platform - kRomPlatformGB]);
            return;
        }
    }
    if (!Folder && C.Source.IsFavorite && C.Source.IsFavorite(Index)) {
        /* Halcyon: favourites carry a leading star (the menu font has '*', not a glyph). */
        Output[0] = '*'; Output[1] = ' ';
        RomTitle_Make(C.Source.NameAt(Index), Folder, Output + 2, 254);
        return;
    }
    RomTitle_Make(C.Source.NameAt(Index), Folder, Output, 256);
}
static void SetCatalog(esp_err_t Error, size_t Count, size_t Selected) {
    C.NamesAsked = false;
    C.CatalogOpen = true;
    C.Count = Error == ESP_OK ? Count : 0;
    C.Selected = Selected < C.Count ? Selected : 0;
    C.State = Error != ESP_OK ? kError : Count ? kSelecting : kEmpty;
    if (Error != ESP_OK) snprintf(C.Error, sizeof(C.Error), "%s",
        Error == ESP_ERR_NOT_FOUND ? "NO SD CARD INSTALLED" :
        Error == ESP_ERR_TIMEOUT ? "SD CARD NOT RESPONDING" :
        Error == ESP_ERR_NO_MEM ? "TOO MANY GAMES HERE:\nSPLIT THIS FOLDER" : "COULD NOT READ SD CARD");
    ResetScroll(); C.SystemFocus = true;
    /* Halcyon: a fresh open of the library lands on Continue. */
    C.ContinueFocus = C.FreshOpen && C.HasContinue; C.FreshOpen = false;
    SelectionChanged();
}
/* Big folders: puts newly read names on the list and asks for the next ones
 * before scrolling reaches them. */
static void TickNames(void) {
    if (!C.Source.LoadNames || C.ViewBusy) return;
    for (unsigned Try = 0; Try < 2; ++Try) {
        bool Taken = false;
        const esp_err_t Error = C.Source.TakeNames(&Taken);
        if (Error != ESP_OK) { SetCatalog(Error, 0, 0); return; }
        if (Taken) {
            C.NamesAsked = false; C.RenderValid = false;
            if (C.Source.Remember) C.Source.Remember(C.Selected);
        }
        if (C.NamesAsked || !C.Source.NamesWanted(C.Selected)) return;
        C.NamesAsked = true;
        if (C.Async.RequestNames) { C.Async.RequestNames(C.Selected); return; }
        C.Source.LoadNames(C.Selected);
    }
}
static void CheatResult(esp_err_t Error, const CheatView_t *View) {
    C.State=kCheats; C.RenderValid=false;
    if(Error==ESP_OK && View) { C.Cheats=*View; C.CheatError[0]=0; }
    else snprintf(C.CheatError,sizeof(C.CheatError),"%s",
        Error==ESP_ERR_NOT_FOUND ? "NO CHEATS\nFOR THIS GAME" :
        Error==ESP_ERR_INVALID_STATE ? "CONFLICTING CHEATS\nTURN OTHER OPTIONS OFF" :
        Error==ESP_ERR_INVALID_CRC ? "CHEAT PACK DOES NOT\nMATCH THIS GAME" :
        Error==ESP_ERR_INVALID_SIZE ? "TOO MANY PATCHES OR\nINVALID CHEAT PACK" : "COULD NOT READ OR\nSAVE CHEAT OPTIONS");
}
static void BeginCheats(RomBrowserAction_t Action,size_t Index) {
    C.NamesAsked=false;   /* a worker job drops a request not started yet */
    C.CheatError[0]=0; C.RenderValid=false;
    if(Action==kRomActionCheatsOpen) {
        ResetScroll(); ForgetArt(); C.Cheats=(CheatView_t){0};
        lv_img_cache_invalidate_src(&C.Art);
        free(C.Pixels); C.Pixels=NULL; C.Art=(lv_img_dsc_t){0};
    }
    C.State=kCheatBusy;
    if(C.Async.Begin) {
        esp_err_t Error=C.Async.Begin(Action,Index);
        if(Error!=ESP_OK) CheatResult(Error,NULL);
    } else {
        CheatView_t View;
        esp_err_t Error=C.Source.Cheats ? C.Source.Cheats((CheatAction_t)(Action-kRomActionCheatsOpen),Index,&View) : ESP_ERR_NOT_SUPPORTED;
        CheatResult(Error,&View);
    }
}
static void TickCheats(void) {
    if(C.CheatError[0] || !C.Cheats.Count) return;
    RomBrowserScrollStep_t Step=RomBrowserScroll_Update(&C.Scroll,Now(),Held(),C.Pressed);
    C.Pressed=0;
    if(!Step.Steps) return;
    int Next=(int)C.Cheats.Selected+Step.Steps;
    if(Step.Wrap) { if(Next<0) Next=C.Cheats.Count-1; else if(Next>=C.Cheats.Count) Next=0; }
    if(Next<0) Next=0;
    if(Next>=C.Cheats.Count) Next=C.Cheats.Count-1;
    if(Next!=C.Cheats.Selected) BeginCheats(kRomActionCheatsView,(size_t)Next);
}
/* Not RomBrowserUI_SetErrorText: that one is for a game being loaded, and says so. */
static void StopFailed(void) { strcpy(C.Error, "COULD NOT CLOSE\nTHE GAME"); C.State = kError; C.RenderValid = false; }
static void Open(void);
static void ClearView(void);
static void ViewShown(void);
static void Begin(RomBrowserAction_t Action) {
    ResetScroll(); ForgetArt(); C.RenderValid = false;
    /* A new folder listing starts unfiltered (the data source drops its view too). */
    const bool Launch = Action == kRomActionStart || Action == kRomActionContinue || Action == kRomActionContinueAuto;
    if (!Launch) { ClearView(); ViewShown(); }
    if (Launch) {
        lv_img_cache_invalidate_src(&C.Art);
        free(C.Pixels); C.Pixels = NULL; C.Art = (lv_img_dsc_t){0};
    }
    if (C.Async.Begin) {
        C.State = Launch ? kLoading : Action == kRomActionActiveCheats ? kCheatBusy : kCatalog;
        C.CatalogOpen = true;
        const esp_err_t Error = C.Async.Begin(Action, C.Selected);
        if (Error != ESP_OK) {
            if (Launch) RomBrowserUI_SetError(Error);
            else if (Action == kRomActionActiveCheats) CheatResult(Error, NULL);
            else SetCatalog(Error, 0, 0);
        }
        return;
    }
    /* Synchronous fallback is used by host fixtures and simple data sources. */
    size_t Count = 0, Selected = 0;
    esp_err_t Error;
    if (Launch) {
        C.State = kLoading;
        Error = Action == kRomActionContinue ? (C.Source.Continue ? C.Source.Continue() : ESP_ERR_NOT_SUPPORTED) :
                Action == kRomActionContinueAuto ? (C.Source.ContinueAuto ? C.Source.ContinueAuto() : ESP_ERR_NOT_SUPPORTED) :
                C.Source.StartIndex ? C.Source.StartIndex(C.Selected) : C.Source.Start(C.Source.NameAt(C.Selected));
        if (Error != ESP_OK) RomBrowserUI_SetError(Error);
        return;
    }
    if (Action == kRomActionActiveCheats) {
        CheatView_t View = {0};
        Error = C.Source.ActiveCheats ? C.Source.ActiveCheats(&View) : ESP_ERR_NOT_SUPPORTED;
        CheatResult(Error, &View);
        return;
    }
    if (Action == kRomActionStop) {
        Error = C.Source.StopGame ? C.Source.StopGame() : ESP_ERR_NOT_SUPPORTED;
        C.Stopping = false;
        if (Error != ESP_OK) StopFailed();
        else Open();
        return;
    }
    if (Action == kRomActionEnter) Error = C.Source.Enter(C.Selected, &Count);
    else if (Action == kRomActionParent) Error = C.Source.Parent(&Count, &Selected);
    else Error = C.Source.Open(&Count);
    if (Error == ESP_OK && Action != kRomActionParent && C.Source.Restore) Selected = C.Source.Restore();
    SetCatalog(Error, Count, Selected);
}
static void Open(void) {
    if (!C.Source.Open || !C.Source.NameAt || !C.Source.Close || !C.Source.Start) {
        strcpy(C.Error, "NOT READY"); C.State = kError; C.RenderValid = false; return;
    }
    C.HasContinue = C.ContinueRunning = C.ContinueAuto = false;
    if (C.Source.LastGame)
        C.HasContinue = C.Source.LastGame(C.ContinueTitle, sizeof(C.ContinueTitle), &C.ContinueRunning, &C.ContinueAuto);
    if (!C.Source.ContinueAuto) C.ContinueAuto = false;
    C.FreshOpen = !atomic_exchange(&BrowseRequested, false);
    Begin(kRomActionOpen);
}
/* ---- Halcyon: options panel (search, filters, favourites) ---- */
/* On-screen keyboard: 4 rows x 10 keys. "_" types a space, "<" deletes, "OK" (two keys wide) finishes. */
enum { kKeyRows = 4, kKeyCols = 10 };
static const char *const kKeys[kKeyRows][kKeyCols] = {
    {"A","B","C","D","E","F","G","H","I","J"},
    {"K","L","M","N","O","P","Q","R","S","T"},
    {"U","V","W","X","Y","Z","0","1","2","3"},
    {"4","5","6","7","8","9","_","<","OK","OK"},
};
enum { kOptSearch, kOptShow, kOptSort, kOptFavourite, kOptClear, kOptRows };
static bool ViewActive(void) { return C.Filter != kRomFilterAll || C.Sort != kRomSortName || C.Query[0]; }
static void ClearView(void) { C.Filter = kRomFilterAll; C.Sort = kRomSortName; C.Query[0] = '\0'; }
static void ViewShown(void) { C.ShownFilter = C.Filter; C.ShownSort = C.Sort; memcpy(C.ShownQuery, C.Query, sizeof(C.Query)); }
static bool InGameFolder(void) {
    size_t Systems[kSystems];
    return !AtRoot() && !SystemPicker(Systems, NULL) && C.Source.SetView;
}
static void RequestView(RomFilter_t Filter, RomSort_t Sort, const char *pQuery);
static void ViewResult(esp_err_t Error, size_t Count, size_t Selected) {
    C.ViewBusy = C.NamesAsked = false; C.RenderValid = false;
    bool Taken;
    if (C.Source.TakeNames) (void)C.Source.TakeNames(&Taken);   /* the names read for this view */
    const bool Reset = C.ViewReset;
    C.ViewReset = false;
    if (Error != ESP_OK && !Reset) {
        /* The data source is back on the whole folder. The search text stays, so a
         * letter typed is not lost: the next key tries again. Fetch the whole
         * folder's count; closing the panel drops the unapplied text. */
        snprintf(C.Note, sizeof(C.Note), "%s", Error == ESP_ERR_NO_MEM ? "NOT ENOUGH MEMORY" : "COULD NOT FILTER");
        C.ViewReset = true;
        RequestView(kRomFilterAll, kRomSortName, "");
        return;
    }
    if (Reset) {
        C.ShownFilter = kRomFilterAll; C.ShownSort = kRomSortName; C.ShownQuery[0] = '\0';
        if (C.State != kSearch && C.State != kOptions) ClearView();   /* the panel closed meanwhile */
    } else ViewShown();
    if (C.State == kSearch || C.State == kOptions) {
        /* Results update under the open panel; the list shows when it closes. */
        C.Count = Error == ESP_OK ? Count : C.Count;
        C.Selected = Selected < C.Count ? Selected : 0;
        return;
    }
    SetCatalog(Error, Count, Selected);
}
static void RequestView(RomFilter_t Filter, RomSort_t Sort, const char *pQuery) {
    if (C.Async.BeginView) {
        C.ViewBusy = true;
        const esp_err_t Error = C.Async.BeginView(Filter, Sort, pQuery, C.Selected);
        if (Error != ESP_OK) ViewResult(Error, 0, 0);
        return;
    }
    size_t Count = 0, Selected = 0;
    const esp_err_t Error = C.Source.SetView(Filter, Sort, pQuery, C.Selected, &Count, &Selected);
    ViewResult(Error, Count, Selected);
}
static void ApplyView(void) {
    C.Note[0] = '\0'; C.RenderValid = false;
    if (!C.Source.SetView) return;
    C.ViewReset = false;
    RequestView(C.Filter, C.Sort, C.Query);
}
static void FavoriteResult(esp_err_t Error) {
    C.ViewBusy = C.NamesAsked = false; C.RenderValid = false;
    if (Error != ESP_OK) snprintf(C.Note, sizeof(C.Note), "%s", "COULD NOT SAVE");
}
static void ToggleFavorite(void) {
    if (!C.Count || Directory(C.Selected) || !C.Source.ToggleFavorite || C.ViewBusy) return;
    C.Note[0] = '\0'; C.RenderValid = false;
    if (C.Async.Begin) {
        C.ViewBusy = true;
        const esp_err_t Error = C.Async.Begin(kRomActionFavorite, C.Selected);
        if (Error != ESP_OK) FavoriteResult(Error);
        return;
    }
    FavoriteResult(C.Source.ToggleFavorite(C.Selected));
}
static void OpenOptions(void) {
    ResetScroll(); ForgetArt();
    C.State = kOptions; C.OptRow = kOptSearch; C.Note[0] = '\0'; C.RenderValid = false;
}
static void CloseOptions(void) {
    ResetScroll();
    /* Text or a choice that could not be applied goes; the list shows what is in it.
     * A request still running settles this when its result comes back. */
    if (!C.ViewBusy) { C.Filter = C.ShownFilter; C.Sort = C.ShownSort; memcpy(C.Query, C.ShownQuery, sizeof(C.Query)); }
    /* Hand the shared rows and value labels back to the list without the panel's styles. */
    for (unsigned I=0;I<kVisibleRows;++I) {
        if (C.Rows[I]) { lv_obj_remove_local_style_prop(C.Rows[I],LV_STYLE_TEXT_ALIGN,0);
                         lv_label_set_recolor(C.Rows[I],false);
                         lv_obj_remove_local_style_prop(C.Rows[I],LV_STYLE_TEXT_FONT,0); }
        if (C.Arrows[I]) lv_obj_remove_local_style_prop(C.Arrows[I],LV_STYLE_TEXT_ALIGN,0);
    }
    C.State = C.Count ? kSelecting : kEmpty;
    C.SystemFocus = true; SelectionChanged();
}
static void CycleFilter(int Step) {
    C.Filter = (RomFilter_t)((C.Filter + kRomFilterCount + Step) % kRomFilterCount);
    ApplyView();
}
static void CycleSort(int Step) {
    C.Sort = (RomSort_t)((C.Sort + kRomSortCount + Step) % kRomSortCount);
    ApplyView();
}
static void OptionsButton(Button_t Button) {
    if (C.ViewBusy && Button != kButton_B) return;
    switch (Button) {
        case kButton_Up: C.OptRow = (C.OptRow + kOptRows - 1) % kOptRows; break;
        case kButton_Down: C.OptRow = (C.OptRow + 1) % kOptRows; break;
        case kButton_Left: case kButton_Right:
            if (C.OptRow == kOptShow) CycleFilter(Button == kButton_Right ? 1 : -1);
            else if (C.OptRow == kOptSort) CycleSort(Button == kButton_Right ? 1 : -1);
            break;
        case kButton_A:
            if (C.OptRow == kOptSearch) { C.State = kSearch; C.KeyRow = C.KeyCol = 0; }
            else if (C.OptRow == kOptShow) CycleFilter(1);
            else if (C.OptRow == kOptSort) CycleSort(1);
            else if (C.OptRow == kOptFavourite) ToggleFavorite();
            else { ClearView(); ApplyView(); CloseOptions(); return; }
            break;
        case kButton_B: case kButton_Start: CloseOptions(); return;
        default: return;
    }
    C.RenderValid = false;
}
static void TypeKey(const char *Key) {
    const size_t Length = strlen(C.Query);
    if (!strcmp(Key, "OK")) { CloseOptions(); return; }
    if (!strcmp(Key, "<")) { if (Length) { C.Query[Length - 1] = '\0'; ApplyView(); } return; }
    const char Ch = !strcmp(Key, "_") ? ' ' : Key[0];
    if (Length + 1 >= sizeof(C.Query) || (Ch == ' ' && (!Length || C.Query[Length - 1] == ' '))) return;
    C.Query[Length] = Ch; C.Query[Length + 1] = '\0';
    ApplyView();
}
static void SearchButton(Button_t Button) {
    const size_t Length = strlen(C.Query);
    switch (Button) {
        case kButton_Left:
            /* "OK" spans the last two keys: step over it as one. */
            do C.KeyCol = (C.KeyCol + kKeyCols - 1) % kKeyCols;
            while (C.KeyCol && !strcmp(kKeys[C.KeyRow][C.KeyCol], kKeys[C.KeyRow][C.KeyCol - 1]));
            break;
        case kButton_Right: {
            const char *From = kKeys[C.KeyRow][C.KeyCol];
            do C.KeyCol = (C.KeyCol + 1) % kKeyCols;
            while (C.KeyCol && !strcmp(kKeys[C.KeyRow][C.KeyCol], From));
            break;
        }
        case kButton_Up: case kButton_Down:
            C.KeyRow = (C.KeyRow + (Button == kButton_Up ? kKeyRows - 1 : 1)) % kKeyRows;
            while (C.KeyCol && !strcmp(kKeys[C.KeyRow][C.KeyCol], kKeys[C.KeyRow][C.KeyCol - 1])) --C.KeyCol;
            break;
        case kButton_A: TypeKey(kKeys[C.KeyRow][C.KeyCol]); if (C.State != kSearch) return; break;
        case kButton_B:
            if (!Length) { C.State = kOptions; break; }
            C.Query[Length - 1] = '\0';
            ApplyView();
            break;
        case kButton_Start: CloseOptions(); return;
        default: return;
    }
    C.RenderValid = false;
}
static void DrawOptions(const Tab_DrawCtx_t *Draw, State_t State) {
    Hide(C.Headline,false); Hide(C.Systems,true); Hide(C.Loading,true); Hide(C.Cover,true); Hide(C.Badge,true);
    Hide(C.HeaderLamp,true); Hide(C.Status,true); Hide(C.Image,true); Hide(C.Placeholder,true);
    lv_obj_set_pos(C.Headline,16,25); lv_obj_set_size(C.Headline,128,18);
    lv_obj_set_style_bg_color(C.Headline,MenuTheme_Panel(),0);
    lv_obj_set_pos(C.Title,4,4); lv_obj_set_width(C.Title,120);
    lv_obj_set_style_text_color(C.Title,Draw->AccentColor,0);
    lv_label_set_long_mode(C.Title,LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_letter_space(C.Title,-1,0);
    lv_label_set_text_static(C.Title,State==kSearch?"SEARCH":"FIND & FILTER");
    Hide(C.List,false); Hide(C.Selection,false); Hide(C.Hint,false); Hide(C.Position,false);
    lv_obj_set_pos(C.List,16,44); lv_obj_set_size(C.List,128,70);
    lv_obj_set_style_bg_opa(C.List,LV_OPA_COVER,0); lv_obj_set_style_opa(C.List,LV_OPA_COVER,0);
    lv_obj_set_pos(C.Position,16,116); lv_obj_set_width(C.Position,128);
    lv_obj_set_pos(C.Hint,16,128); lv_obj_set_width(C.Hint,128);
    lv_obj_set_style_text_align(C.Hint,LV_TEXT_ALIGN_CENTER,0);
    if (C.Note[0]) lv_label_set_text(C.Position,C.Note);
    else if (C.ViewBusy) lv_label_set_text_static(C.Position,"PLEASE WAIT");
    else lv_label_set_text_fmt(C.Position,"%u GAME%s",(unsigned)C.Count,C.Count==1?"":"S");
    for (unsigned I=0;I<kVisibleRows;++I) {
        Hide(C.Rows[I],true); Hide(C.Arrows[I],true);
        lv_obj_remove_local_style_prop(C.Rows[I],LV_STYLE_TEXT_FONT,0);
        lv_obj_remove_local_style_prop(C.Rows[I],LV_STYLE_TEXT_LETTER_SPACE,0);
        lv_obj_remove_local_style_prop(C.Rows[I],LV_STYLE_TEXT_ALIGN,0);
        lv_label_set_recolor(C.Rows[I],false);
    }
    if (State==kSearch) {
        lv_label_set_text_static(C.Hint,"A:TYPE B:DEL ST:DONE");
        /* Row 0: the query; row 2: the letter wheel, current letter in brackets. */
        char Line[48];
        snprintf(Line,sizeof(Line),"%s_",C.Query);
        Hide(C.Rows[0],false);
        lv_obj_set_pos(C.Rows[0],6,8); lv_obj_set_size(C.Rows[0],116,12);
        lv_obj_set_style_text_font(C.Rows[0],&chromatic_banner,0);
        lv_label_set_long_mode(C.Rows[0],LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_align(C.Rows[0],LV_TEXT_ALIGN_LEFT,0);
        lv_label_set_text(C.Rows[0],Line);
        lv_obj_set_style_text_color(C.Rows[0],MenuTheme_Text(),0);
        /* The keyboard: one label per row (LVGL's heap has no room for a label per
         * key); the selection bar is placed under the chosen key by measuring the
         * row's text up to it. */
        for (unsigned R=0;R<kKeyRows;++R) {
            lv_obj_t *Row=C.Rows[1+R];
            char Text[64]; size_t N=0, Start=0, Width=0;
            for (unsigned K=0;K<kKeyCols;++K) {
                if (K && !strcmp(kKeys[R][K],kKeys[R][K-1])) continue;
                if (N) Text[N++]=' ';
                if (K==C.KeyCol && R==C.KeyRow) { Start=N; Width=strlen(kKeys[R][K]); }
                N+=(size_t)snprintf(Text+N,sizeof(Text)-N,"%s",kKeys[R][K]);
            }
            Hide(Row,false);
            lv_obj_set_pos(Row,6,24+R*11); lv_obj_set_size(Row,122,10);
            lv_obj_set_style_text_letter_space(Row,2,0);
            lv_label_set_long_mode(Row,LV_LABEL_LONG_CLIP);
            lv_label_set_text(Row,Text);
            lv_obj_set_style_text_color(Row,MenuTheme_Text(),0);
            if (R==C.KeyRow) {
                const lv_font_t *Font=lv_obj_get_style_text_font(Row,0);
                const lv_coord_t Space=lv_obj_get_style_text_letter_space(Row,0);
                const lv_coord_t X=lv_txt_get_width(Text,Start,Font,Space,LV_TEXT_FLAG_NONE);
                const lv_coord_t W=lv_txt_get_width(Text+Start,Width,Font,Space,LV_TEXT_FLAG_NONE);
                lv_obj_set_size(C.Selection,W+4,11); lv_obj_set_pos(C.Selection,6+X-2,23+R*11);
                /* The chosen key reads black on the bar: recolour just that span. */
                char Marked[96];
                snprintf(Marked,sizeof(Marked),"%.*s#000000 %.*s#%s",(int)Start,Text,(int)Width,Text+Start,Text+Start+Width);
                lv_label_set_recolor(Row,true);
                lv_label_set_text(Row,Marked);
            }
            else lv_label_set_recolor(Row,false);
        }
        return;

    }
    lv_label_set_text_static(C.Hint,C.ViewBusy?"PLEASE WAIT":"A:SELECT B:BACK");
    static const char *const kLabels[kOptRows]={"SEARCH","SHOW","SORT","FAVOURITE","CLEAR ALL"};
    const bool Game=C.Count && !Directory(C.Selected);
    for (unsigned I=0;I<kOptRows;++I) {
        const bool Selected=I==C.OptRow;
        Hide(C.Rows[I],false); Hide(C.Arrows[I],I==kOptClear);
        /* SHOW and SORT have short labels and long values: their values start further left. */
        const lv_coord_t ValueX=I==kOptShow || I==kOptSort ? 30 : 62;
        lv_obj_set_pos(C.Rows[I],6,4+I*13); lv_obj_set_size(C.Rows[I],56,10);
        lv_label_set_long_mode(C.Rows[I],LV_LABEL_LONG_CLIP);
        lv_label_set_text_static(C.Rows[I],kLabels[I]);
        lv_obj_set_pos(C.Arrows[I],ValueX,4+I*13); lv_obj_set_width(C.Arrows[I],124-ValueX);
        lv_label_set_long_mode(C.Arrows[I],LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_align(C.Arrows[I],LV_TEXT_ALIGN_RIGHT,0);
        if (I==kOptSearch) lv_label_set_text(C.Arrows[I],C.Query[0]?C.Query:"-");
        else if (I==kOptShow) lv_label_set_text_fmt(C.Arrows[I],"<%s>",RomView_FilterName(C.Filter));
        else if (I==kOptSort) lv_label_set_text_fmt(C.Arrows[I],"<%s>",RomView_SortName(C.Sort));
        else if (I==kOptFavourite) lv_label_set_text_static(C.Arrows[I],!Game?"-":C.Source.IsFavorite && C.Source.IsFavorite(C.Selected)?"ON":"OFF");
        lv_obj_set_style_text_color(C.Rows[I],Selected?lv_color_black():MenuTheme_Text(),0);
        lv_obj_set_style_text_color(C.Arrows[I],Selected?lv_color_black():Draw->AccentColor,0);
        if (Selected) { lv_obj_set_size(C.Selection,128,13); lv_obj_set_pos(C.Selection,0,2+I*13); }
    }
}

void RomBrowserUI_RegisterDataSource(const RomBrowserDataSource_t *Source) { if (Source) C.Source = *Source; }
void RomBrowserUI_RegisterAsync(const RomBrowserAsync_t *Backend) { C.Async = Backend ? *Backend : (RomBrowserAsync_t){0}; }
void RomBrowserUI_SetProgress(uint32_t Completed, uint32_t Total) {
    portENTER_CRITICAL(&ContextLock);
    if (C.TrackingLoad && C.State == kLoading && Total) {
        const uint8_t Progress = (uint8_t)(((uint64_t)(Completed < Total ? Completed : Total) * 100u) / Total);
        if (C.Progress != Progress) { C.Progress = Progress; C.RenderValid = false; }
    }
    portEXIT_CRITICAL(&ContextLock);
}
bool RomBrowserUI_SetComplete(void) {
    portENTER_CRITICAL(&ContextLock);
    const bool Close = C.TrackingLoad;
    if (Close) { C.TrackingLoad = false; C.State = kSelecting; C.Progress = 0; C.RenderValid = false; }
    portEXIT_CRITICAL(&ContextLock);
    return Close;
}
void RomBrowserUI_SetErrorText(const char *pDetail) {
    portENTER_CRITICAL(&ContextLock);
    if (C.TrackingLoad) {
        snprintf(C.Error, sizeof(C.Error), "COULD NOT LOAD\n%s", pDetail ? pDetail : "");
        C.State = kError; C.RenderValid = false;
    }
    portEXIT_CRITICAL(&ContextLock);
}
void RomBrowserUI_SetError(esp_err_t Error) { RomBrowserUI_SetErrorText(esp_err_to_name(Error)); }
static lv_obj_t *Label(lv_obj_t *Parent, int X, int Y, int Width) {
    lv_obj_t *Object = lv_label_create(Parent);
    lv_obj_add_style(Object, OSD_GetStyleTextWhite(), 0);
    lv_obj_set_pos(Object, X, Y); lv_obj_set_width(Object, Width);
    return Object;
}
static void Create(lv_obj_t *Screen, lv_color_t Accent) {
    C.Headline = lv_obj_create(Screen); lv_obj_remove_style_all(C.Headline);
    lv_obj_set_pos(C.Headline,16,27); lv_obj_set_size(C.Headline,128,12);
    lv_obj_clear_flag(C.Headline,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(C.Headline,Accent,0);
    lv_obj_set_style_bg_opa(C.Headline,LV_OPA_COVER,0);
    C.Title=Label(C.Headline,4,2,120);
    lv_obj_set_height(C.Title,8);
    lv_obj_set_style_text_font(C.Title,&chromatic_banner,0);
    lv_obj_set_style_text_color(C.Title,lv_color_black(),0);
    lv_obj_set_style_anim_speed(C.Title,24,0);
    lv_label_set_long_mode(C.Title,LV_LABEL_LONG_CLIP);
    C.HeaderLamp=lv_img_create(C.Headline);
    lv_img_set_src(C.HeaderLamp,&GenieLampLogo); lv_obj_set_pos(C.HeaderLamp,0,1);
    lv_obj_set_style_img_recolor(C.HeaderLamp,lv_color_hex(0xffcd48),0);
    lv_obj_set_style_img_recolor_opa(C.HeaderLamp,LV_OPA_COVER,0);
    Hide(C.HeaderLamp,true);
    Hide(C.Headline,true);
    C.Status = Label(Screen, 18, 48, 124);
    lv_obj_set_height(C.Status, 76);
    lv_label_set_long_mode(C.Status, LV_LABEL_LONG_WRAP);
    C.Hint = Label(Screen, kListX, 128, kListWidth);
    C.Position = Label(Screen, 16, 128, kCoverWidth);
    lv_obj_set_style_text_align(C.Position, LV_TEXT_ALIGN_CENTER, 0);
    C.Selection = lv_obj_create(Screen); lv_obj_remove_style_all(C.Selection);
    lv_obj_set_size(C.Selection, kListWidth + 4, 12);
    lv_obj_set_style_bg_color(C.Selection, MenuTheme_Selected(Accent), 0);
    lv_obj_set_style_bg_opa(C.Selection, LV_OPA_COVER, 0);
    for (size_t I = 0; I < kVisibleRows; ++I) {
        C.Rows[I] = Label(Screen, kListX, 45 + I * kRowHeight, kListWidth);
        lv_obj_set_height(C.Rows[I], 10);
        lv_label_set_long_mode(C.Rows[I], LV_LABEL_LONG_DOT);
    }
    C.Cover = lv_obj_create(Screen); lv_obj_remove_style_all(C.Cover);
    lv_obj_set_pos(C.Cover, 16, 44); lv_obj_set_size(C.Cover, kCoverWidth, kCoverHeight);
    lv_obj_clear_flag(C.Cover, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(C.Cover, MenuTheme_Panel(), 0);
    lv_obj_set_style_bg_opa(C.Cover, LV_OPA_COVER, 0);
    C.Placeholder = Label(C.Cover, 0, 34, kCoverWidth);
    lv_obj_set_style_text_align(C.Placeholder, LV_TEXT_ALIGN_CENTER, 0);
    RegisterPreviewDecoder();
    C.Image = lv_img_create(C.Cover); lv_obj_set_pos(C.Image, 0, 0); Hide(C.Image, true);
    lv_img_set_pivot(C.Image, 0, 0);
    lv_img_set_zoom(C.Image, LV_IMG_ZOOM_NONE);
    lv_img_set_antialias(C.Image, false);
    C.Badge=lv_obj_create(Screen); lv_obj_remove_style_all(C.Badge);
    lv_obj_clear_flag(C.Badge,LV_OBJ_FLAG_SCROLLABLE);
    /* Both docks stay inside the frame. Only use the lower dock when the
     * full-height black media margin leaves room for the lamp plus a gap. */
    lv_obj_set_pos(C.Badge,kBadgeTitleX,kBadgeTitleY); lv_obj_set_size(C.Badge,16,16);
    lv_obj_set_style_bg_color(C.Badge,lv_color_black(),0);
    lv_obj_set_style_bg_opa(C.Badge,LV_OPA_COVER,0);
    C.BadgeLamp=lv_img_create(C.Badge); lv_obj_set_pos(C.BadgeLamp,0,1);
    lv_img_set_src(C.BadgeLamp,&GenieLampOutline);
    lv_obj_set_style_img_recolor(C.BadgeLamp,lv_color_hex(0xffcd48),0);
    lv_obj_set_style_img_recolor_opa(C.BadgeLamp,LV_OPA_COVER,0);
    Hide(C.Badge,true);
    /* Reuse the folder rows in a single overlay, above the media. */
    C.List = lv_obj_create(Screen); lv_obj_remove_style_all(C.List);
    lv_obj_clear_flag(C.List, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(C.List, MenuTheme_Panel(), 0);
    lv_obj_set_parent(C.Selection, C.List);
    for (size_t I = 0; I < kVisibleRows; ++I) lv_obj_set_parent(C.Rows[I], C.List);
    for (size_t I = 0; I < kVisibleRows; ++I) {
        C.Arrows[I] = Label(C.List,116,0,8);
        lv_label_set_text_static(C.Arrows[I], ">");
    }

    Hide(C.List, true);
    C.Systems=lv_obj_create(Screen); lv_obj_remove_style_all(C.Systems);
    lv_obj_set_pos(C.Systems,16,44); lv_obj_set_size(C.Systems,128,80);
    lv_obj_clear_flag(C.Systems,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(C.Systems,MenuTheme_Panel(),0);
    lv_obj_set_style_bg_opa(C.Systems,LV_OPA_COVER,0);
    for (unsigned I=0;I<kSystems;++I) {
        C.SystemTiles[I]=lv_obj_create(C.Systems); lv_obj_remove_style_all(C.SystemTiles[I]);
        lv_obj_set_pos(C.SystemTiles[I],0,I*26); lv_obj_set_size(C.SystemTiles[I],128,24);
        lv_obj_clear_flag(C.SystemTiles[I],LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_opa(C.SystemTiles[I],LV_OPA_COVER,0);
        lv_obj_set_style_border_width(C.SystemTiles[I],2,0);
        lv_obj_set_style_border_post(C.SystemTiles[I],true,0);
        /* Plain-text system names (no third-party logos) inside the 2 px
         * border, which shows the selection in the accent colour. */
        C.SystemNames[I]=Label(C.SystemTiles[I],0,6,124);
        lv_obj_set_style_text_font(C.SystemNames[I],&chromatic_banner,0);
        lv_obj_set_style_text_letter_space(C.SystemNames[I],-1,0);
        lv_label_set_long_mode(C.SystemNames[I],LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_align(C.SystemNames[I],LV_TEXT_ALIGN_CENTER,0);
        lv_label_set_text_static(C.SystemNames[I],kSystemNames[I]);
    }
    /* Halcyon: the Continue card, styled as a tile, above the systems. */
    C.ContinueTile=lv_obj_create(C.Systems); lv_obj_remove_style_all(C.ContinueTile);
    lv_obj_set_size(C.ContinueTile,128,24);
    lv_obj_clear_flag(C.ContinueTile,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(C.ContinueTile,LV_OPA_COVER,0);
    lv_obj_set_style_border_width(C.ContinueTile,2,0);
    lv_obj_set_style_border_post(C.ContinueTile,true,0);
    C.ContinueName=Label(C.ContinueTile,0,6,124);
    lv_obj_set_style_text_font(C.ContinueName,&chromatic_banner,0);
    lv_obj_set_style_text_letter_space(C.ContinueName,-1,0);
    lv_label_set_long_mode(C.ContinueName,LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_align(C.ContinueName,LV_TEXT_ALIGN_CENTER,0);
    Hide(C.ContinueTile,true);
    Hide(C.Systems,true);
    C.Loading = lv_obj_create(Screen); lv_obj_remove_style_all(C.Loading);
    lv_obj_set_pos(C.Loading, 16, 44); lv_obj_set_size(C.Loading, 128, 92);
    lv_obj_clear_flag(C.Loading, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(C.Loading, MenuTheme_Panel(), 0);
    lv_obj_set_style_bg_opa(C.Loading, LV_OPA_COVER, 0);
    C.LoadingText = Label(C.Loading, 0, 10, 128);
    lv_obj_set_style_text_font(C.LoadingText, &chromatic_banner, 0);
    lv_obj_set_style_text_align(C.LoadingText, LV_TEXT_ALIGN_CENTER, 0);
    C.Percent = Label(C.Loading, 0, 31, 128);
    lv_obj_set_style_text_font(C.Percent, &chromatic_progress, 0);
    lv_obj_set_style_text_color(C.Percent, Accent, 0);
    lv_obj_set_style_text_align(C.Percent, LV_TEXT_ALIGN_CENTER, 0);
    C.ProgressBar = lv_bar_create(C.Loading); lv_obj_remove_style_all(C.ProgressBar);
    lv_obj_set_pos(C.ProgressBar, 8, 68); lv_obj_set_size(C.ProgressBar, 112, 9);
    lv_bar_set_range(C.ProgressBar, 0, 100);
    lv_obj_set_style_border_color(C.ProgressBar, Accent, LV_PART_MAIN);
    lv_obj_set_style_border_width(C.ProgressBar, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_all(C.ProgressBar, 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(C.ProgressBar, Accent, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(C.ProgressBar, LV_OPA_COVER, LV_PART_INDICATOR);
    Hide(C.Loading, true);
    C.RenderValid = false;
}
static void TickSelection(uint64_t Time) {
    {   /* Halcyon: alternate the hint line every 3 s (the panel's name / the active view). */
        const unsigned Phase = (unsigned)((Time / 3000u) & 1u);
        if (Phase != C.HintPhase) { C.HintPhase = Phase; C.RenderValid = false; }
    }
    size_t Systems[kSystems];
    if (SystemPicker(Systems,NULL)) {
        if (C.SystemPending) {
            const size_t Selected=C.PendingSystem; C.SystemPending=false;
            if (Selected!=C.Selected) { C.Selected=Selected; SelectionChanged(); }
        }
        return;
    }
    TickNames();
    if (C.State != kSelecting) return;
    const unsigned Buttons = Held();
    const bool WasFast = C.Scroll.Rate >= 12;
    const RomBrowserScrollStep_t Step = RomBrowserScroll_Update(&C.Scroll, Time, Buttons, C.Pressed);
    C.Pressed = 0;
    const bool FastScrolling = C.Scroll.Rate >= 12;
    /* Invalidate queued/late slow-scroll art even at a list endpoint, where
     * the selection itself might not change when acceleration starts. */
    if (!WasFast && FastScrolling) {
        const bool KeepFrame = C.ArtValid && !Directory(C.Selected);
        ForgetArt(); C.ArtValid = KeepFrame;
    }
    /* A held scroll opens the selector. Releasing or tapping to fine-tune
     * keeps it open; A explicitly accepts the displayed game for preview. */
    if (C.Scroll.Direction && C.Scroll.Rate && !Directory(C.Selected))
        C.ListPinned = true;
    /* GAME LIST: LIST ONLY keeps the list up in game folders; no cover or clip is shown. */
    if (GameList_IsListOnly()) C.ListPinned = true;
    const uint8_t Opacity = C.ListPinned ? LV_OPA_COVER : 0;
    if (Opacity != C.ListOpacity) {
        /* Give the unobscured cover its full dwell after the list disappears. */
        if (!Opacity && C.ArtResolved) C.CoverAt = Time;
        C.ListOpacity = Opacity; C.RenderValid = false;
    }
    if (WasFast && !C.Scroll.Direction) C.OverlayUntil = Time + 250;
    if (C.Scroll.Direction && C.Scroll.Rate < 12) C.OverlayUntil = 0;
    if (Step.Steps && C.Count) {
        C.OverlayUntil = 0;
        size_t Selected = C.Selected;
        if (Step.Wrap && Step.Steps == -1 && !Selected) Selected = C.Count - 1;
        else if (Step.Wrap && Step.Steps == 1 && Selected + 1 == C.Count) Selected = 0;
        else if (Step.Steps < 0) Selected = (size_t)(-Step.Steps) > Selected ? 0 : Selected - (size_t)(-Step.Steps);
        else Selected = (size_t)Step.Steps >= C.Count - Selected ? C.Count - 1 : Selected + (size_t)Step.Steps;
        if (Selected != C.Selected) { C.Selected = Selected; SelectionChanged(); }
    }
    /* Queue immediately for taps, initial selection and release. The worker
     * still performs all SD access off the UI task; fast repeats request none. */
    if (!C.ArtRequested && !FastScrolling && !Directory(C.Selected) && GameList_IsListOnly()) {
        /* List only: no cover, clip or cheat lamp is drawn, so none is read from the SD card. */
        C.ArtRequested = true; C.ArtResolved = true; C.ArtValid = false;
    }
    if (!C.ArtRequested && !FastScrolling && !Directory(C.Selected) && NamesReady(C.Selected)) {
        char Path[320];
        C.ArtRequested = true;
        if(C.Async.RequestBadge && C.Source.RomPath && C.Source.RomPath(C.Selected,Path,sizeof(Path)))
            C.Async.RequestBadge(Path,C.ArtToken);
        if (!C.Pixels && C.Async.RequestArt && C.Async.CopyArt && C.Source.ArtPath)
            C.Pixels = AllocatePreview();
        if (C.Pixels && C.Async.RequestArt && C.Async.CopyArt && C.Source.ArtPath &&
            C.Source.ArtPath(C.Selected, Path, sizeof(Path))) C.Async.RequestArt(Path, C.ArtToken);
        else { C.ArtResolved = true; C.ArtValid = false; C.RenderValid = false; }
    }
    if(C.Async.CopyBadge && C.Async.CopyBadge(C.ArtToken,&C.BadgeState)) C.RenderValid=false;
    bool Valid;
    if (C.Pixels && C.Async.CopyArt && C.Async.CopyArt(C.ArtToken, C.Pixels, &Valid)) {
        lv_img_cache_invalidate_src(&C.Art);
        C.ArtValid = Valid;
        C.BadgeMargin = Valid && HasBadgeMargin();
        C.ArtResolved = true;
        C.CoverAt = Time;
        if (Valid) {
            /* Both ESP32 and the host fixture use unswapped little-endian RGB565. */
            C.Art = PreviewImage();
            lv_img_set_src(C.Image, &C.Art);
            /* Setting a source resets LVGL's pivot to the source center. */
            lv_img_set_pivot(C.Image, 0, 0);
        }
        /* A completed lookup (including missing art) ends the release overlay
         * in this frame. 250 ms is only the maximum linger while waiting. */
        if (!FastScrolling) C.OverlayUntil = 0;
        C.RenderValid = false;
    }
    if (!C.VideoRequested && !C.ListOpacity && !FastScrolling && !C.Scroll.Direction && C.ArtResolved &&
        Time-C.CoverAt >= kCoverDwellMs && !Directory(C.Selected) && C.Pixels &&
        C.Async.RequestVideo && C.Source.VideoPath) {
        char Path[320]; C.VideoRequested=true;
        if (C.Source.VideoPath(C.Selected,Path,sizeof(Path))) C.Async.RequestVideo(Path,C.ArtToken);
    }
    if (C.Pixels && C.Async.CopyVideo && C.Async.CopyVideo(C.ArtToken,C.Pixels,&Valid)) {
        if (Valid) {
            /* Once a clip needs the title dock, keep it there for the rest of
             * playback so dark frames cannot make the lamp bounce around. */
            const bool Margin=(!C.VideoPlaying || C.BadgeMargin) && HasBadgeMargin();
            if (Margin!=C.BadgeMargin) C.RenderValid=false;
            C.BadgeMargin=Margin;
            if (!C.VideoPlaying || !C.ArtValid) C.RenderValid=false;
            C.VideoPlaying=true; C.ArtValid=true;
            C.Art=PreviewImage();
            lv_img_cache_invalidate_src(&C.Art); lv_img_set_src(C.Image,&C.Art);
            lv_img_set_pivot(C.Image,0,0); lv_obj_invalidate(C.Image);
        } else if (C.VideoPlaying) {
            /* A failed stream restores the cover once; don't retry the clip. */
            C.VideoPlaying=false; C.ArtValid=false; C.RenderValid=false;
            char Path[320];
            if (C.Source.ArtPath && C.Source.ArtPath(C.Selected,Path,sizeof(Path)))
                C.Async.RequestArt(Path,C.ArtToken);
        }
    }
    const bool Fast = FastScrolling || Time < C.OverlayUntil;
    const bool Marquee = !C.Scroll.Direction && Time - C.ChangedAt >= 1000;
    if (Fast != C.Fast || Marquee != C.Marquee) C.RenderValid = false;
    C.Fast = Fast; C.Marquee = Marquee;
}
static bool FilesBusy(void)
{
#ifdef CONFIG_CHROMAGIC_WIFI_FILES
    if(WifiFilesUI_IsBusy())return true;
#endif
    return PCBackupMode_GetState()==kPCBackupModeState_On;
}
bool RomBrowserUI_AtTop(void)
{
    if (FilesBusy()) return true;
    if (C.Stopping || !AtRoot()) return false;
    return C.State == kIdle || C.State == kCatalog || C.State == kSelecting || C.State == kEmpty || C.State == kError;
}
bool RomBrowserUI_IsStopping(void) { return C.Stopping; }
bool RomBrowserUI_CheatsFromGame(void) { return C.CheatsFromGame; }
OSD_Result_t RomBrowserUI_Draw(void *Arg) {
    if (!Arg || !((Tab_DrawCtx_t *)Arg)->pScreen) return kOSD_Result_Err_NullDataPtr;
    const Tab_DrawCtx_t *Draw = Arg;
    const bool Blocked = FilesBusy();
    if (Blocked && !C.RenderedBlocked) {
        ResetScroll(); ForgetArt();
        if (C.Async.Cancel) C.Async.Cancel();
        else if (C.CatalogOpen) C.Source.Close();
        C.CatalogOpen = false; C.State = kIdle; C.TrackingLoad = false;
    }
    if (Blocked) atomic_store(&ContinueRequested, 0);
    int Request;
    if (!Blocked && C.State == kIdle) {
        /* Halcyon: the quick sheet's Quit and Cheats arrive through this tab. */
        if (atomic_exchange(&QuitRequested, false)) { printf("ROM_BROWSER_UI quit\n"); C.Stopping = true; Begin(kRomActionStop); }
        else if (atomic_exchange(&CheatsRequested, false)) { C.CheatsFromGame = true; Begin(kRomActionActiveCheats); }
        else if ((Request = atomic_exchange(&ContinueRequested, 0)) != 0 && C.Source.LastGame &&
                 C.Source.LastGame(C.ContinueTitle, sizeof(C.ContinueTitle), &C.ContinueRunning, NULL)) StartContinue(Request == 2);
        else Open();
    }
    if (!C.Status) Create(Draw->pScreen, Draw->AccentColor);
    if (!Blocked && C.Async.Poll) {
        RomBrowserJobResult_t Job;
        if (C.Async.Poll(&Job)) {
            if (Job.Action >= kRomActionCheatsOpen || Job.Action == kRomActionActiveCheats) CheatResult(Job.Error,&Job.Cheats);
            else if (Job.Action == kRomActionView) ViewResult(Job.Error, Job.Count, Job.Selected);
            else if (Job.Action == kRomActionFavorite) FavoriteResult(Job.Error);
            else if (Job.Action == kRomActionStart) { if (Job.Error != ESP_OK) RomBrowserUI_SetError(Job.Error); }
            else if (Job.Action == kRomActionContinue || Job.Action == kRomActionContinueAuto) {
                if (Job.Error == ESP_ERR_NOT_FOUND) RomBrowserUI_SetErrorText("LAST GAME NOT\nON SD CARD");
                else if (Job.Error != ESP_OK) RomBrowserUI_SetError(Job.Error);
            }
            else if (Job.Action == kRomActionStop) {
                printf("ROM_BROWSER_UI stopped error=%s\n", esp_err_to_name(Job.Error));
                C.Stopping = false;
                if (Job.Error != ESP_OK) StopFailed();
                else Open();
            }
            else SetCatalog(Job.Error, Job.Count, Job.Selected);
        }
    }
    if (!Blocked && C.State == kSelecting) TickSelection(Now());
    if (!Blocked && C.State == kCheats) TickCheats();
    portENTER_CRITICAL(&ContextLock);
    const State_t State = Blocked ? kBlocked : C.State;
    const bool Dirty = !C.RenderValid || C.RenderedBlocked != Blocked;
    C.RenderValid = true; C.RenderedBlocked = Blocked;
    const uint8_t Progress = C.Progress;
    char Error[56]; memcpy(Error, C.Error, sizeof(Error));
    portEXIT_CRITICAL(&ContextLock);
    if (!Dirty) return kOSD_Result_Ok;
    if (State==kOptions || State==kSearch) { DrawOptions(Draw,State); return kOSD_Result_Ok; }
    if(State==kCheats || State==kCheatBusy) {
        Hide(C.Headline,false); Hide(C.Systems,true); Hide(C.Loading,true); Hide(C.Cover,true); Hide(C.Badge,true);
        lv_obj_set_pos(C.Headline,16,25); lv_obj_set_size(C.Headline,128,18);
        lv_obj_set_style_bg_color(C.Headline,MenuTheme_Panel(),0);
        lv_obj_set_pos(C.Title,28,4); lv_obj_set_width(C.Title,100);
        lv_obj_set_style_text_color(C.Title,lv_color_hex(0xffcd48),0);
        Hide(C.HeaderLamp,false);
        lv_label_set_text_static(C.Title,"CHEATS");
        lv_label_set_long_mode(C.Title,LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_letter_space(C.Title,-1,0);
        const bool Busy=State==kCheatBusy, Error=C.CheatError[0]!=0;
        const bool List=!Error && C.Cheats.Count;
        Hide(C.Status,List); Hide(C.List,!List); Hide(C.Selection,!List);
        Hide(C.Hint,false); Hide(C.Position,false);
        lv_obj_set_pos(C.Position,16,116); lv_obj_set_width(C.Position,128);
        lv_obj_set_pos(C.Hint,16,128); lv_obj_set_width(C.Hint,128);
        lv_obj_set_style_text_align(C.Hint,LV_TEXT_ALIGN_CENTER,0);
        lv_label_set_text_static(C.Hint,Busy?"PLEASE WAIT":"A:TOGGLE B:BACK");
        if(Error) lv_label_set_text(C.Status,C.CheatError);
        else if(!List) lv_label_set_text_static(C.Status,"READING CHEATS...");
        lv_label_set_text_fmt(C.Position,"%u ON - NEXT LAUNCH",C.Cheats.Enabled);
        lv_obj_set_pos(C.List,16,44); lv_obj_set_size(C.List,128,68);
        lv_obj_set_style_bg_opa(C.List,LV_OPA_COVER,0); lv_obj_set_style_opa(C.List,LV_OPA_COVER,0);
        lv_obj_set_size(C.Selection,128,20);
        for(unsigned I=0;I<kVisibleRows;++I) {
            const bool Show=List && I<CHEAT_ROWS && C.Cheats.First+I<C.Cheats.Count;
            Hide(C.Rows[I],!Show); Hide(C.Arrows[I],!Show);
            if(!Show) continue;
            bool Selected=C.Cheats.First+I==C.Cheats.Selected;
            lv_obj_set_pos(C.Rows[I],4,6+I*22); lv_obj_set_size(C.Rows[I],92,10);
            lv_obj_remove_local_style_prop(C.Rows[I],LV_STYLE_TEXT_FONT,0);
            lv_obj_set_style_anim_speed(C.Rows[I],20,0);
            lv_label_set_long_mode(C.Rows[I],Selected?LV_LABEL_LONG_SCROLL_CIRCULAR:LV_LABEL_LONG_DOT);
            /* Names in capitals: the menu font's lowercase is hard to read at this size. */
            char Upper[CHEAT_NAME_SIZE]; size_t N=0;
            for(;N+1<sizeof(Upper) && C.Cheats.Rows[I].Name[N];++N) Upper[N]=(char)toupper((unsigned char)C.Cheats.Rows[I].Name[N]);
            Upper[N]='\0';
            if(strcmp(lv_label_get_text(C.Rows[I]),Upper)) lv_label_set_text(C.Rows[I],Upper);
            lv_obj_set_pos(C.Arrows[I],101,6+I*22); lv_obj_set_width(C.Arrows[I],26);
            lv_label_set_text_static(C.Arrows[I],C.Cheats.First+I==0?"ALL":C.Cheats.Rows[I].Enabled?"ON":"OFF");
            lv_obj_set_style_text_color(C.Rows[I],Selected?lv_color_black():MenuTheme_Text(),0);
            lv_obj_set_style_text_color(C.Arrows[I],Selected?lv_color_black():Draw->AccentColor,0);
            if(Selected) lv_obj_set_pos(C.Selection,0,2+I*22);
        }
        return kOSD_Result_Ok;
    }
    Hide(C.HeaderLamp,true);
    lv_obj_set_pos(C.Headline,16,27); lv_obj_set_size(C.Headline,128,12);
    lv_obj_set_style_bg_color(C.Headline,Draw->AccentColor,0);
    lv_obj_set_pos(C.Title,4,2);
    lv_obj_set_style_text_color(C.Title,lv_color_black(),0);
    lv_obj_set_pos(C.Position,16,128);
    for(unsigned I=0;I<kVisibleRows;++I) { lv_obj_set_width(C.Arrows[I],8); lv_label_set_text_static(C.Arrows[I],">"); }
    const bool Selecting = State == kSelecting;
    const bool Game = Selecting && !Directory(C.Selected);
    size_t Systems[kSystems];
    RomPlatform_t Platforms[kSystems];
    const bool Picker = Selecting && SystemPicker(Systems,Platforms);
    if (!C.HasContinue) C.ContinueFocus = false;
    const bool ContinueSel = Picker && C.SystemFocus && C.ContinueFocus;
    const bool Folders = Selecting && !Game && !Picker;
    const bool Loading = State == kLoading;
    const bool Overlay = Game && C.ListOpacity;
    const bool GameHeading = Game || Loading || (State == kError && C.TrackingLoad);
    Hide(C.Headline,!GameHeading && !Folders && !Picker);
    Hide(C.Systems,!Picker);
    Hide(C.Loading,!Loading);
    Hide(C.Position,Game || Picker); Hide(C.Hint,Game && !Overlay);
    if (Overlay) lv_obj_move_foreground(C.Hint);
    if (GameHeading || Folders || Picker) {
        lv_obj_set_style_text_letter_space(C.Title,Folders?-1:0,0);
        char Title[256];
        if (Game) DisplayName(C.Selected,Title);
        else if (ContinueSel) snprintf(Title,sizeof(Title),"%s",C.ContinueTitle);
        else if (Picker) strcpy(Title,"GAMES");
        else if (Folders) {
            const RomPlatform_t Platform=C.Source.FolderPlatform ? C.Source.FolderPlatform(C.Selected) : kRomPlatformUnknown;
            strcpy(Title,Platform>=kRomPlatformGB && Platform<=kRomPlatformCart?kSystemNames[Platform-kRomPlatformGB]:"FOLDERS");
        } else snprintf(Title,sizeof(Title),"%s",C.CurrentName);
        /* Replacing identical text restarts LVGL's marquee every video frame. */
        const lv_label_long_mode_t Mode=(GameHeading && (C.Marquee || !Game)) || ContinueSel ? LV_LABEL_LONG_SCROLL_CIRCULAR : LV_LABEL_LONG_CLIP;
        if (lv_label_get_long_mode(C.Title)!=Mode) lv_label_set_long_mode(C.Title,Mode);
        if (strcmp(lv_label_get_text(C.Title),Title)) lv_label_set_text(C.Title,Title);
    }
    lv_obj_set_size(C.Cover,Game?PREVIEW_WIDTH:kCoverWidth,Game?PREVIEW_HEIGHT:kCoverHeight);
    lv_obj_set_width(C.Placeholder,Game?PREVIEW_WIDTH:kCoverWidth);
    lv_obj_set_pos(C.Hint,Folders?50:16,128);
    lv_obj_set_width(C.Hint,Folders?94:128);
    lv_obj_set_style_text_align(C.Hint,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_set_width(C.Position,Folders?32:kCoverWidth);
    Hide(C.Status, Selecting || Loading);
    Hide(C.List, !Selecting || Picker || (Game && !Overlay));
    Hide(C.Selection, !Selecting || (Game && !Overlay));
    lv_obj_set_pos(C.List,16,44);
    lv_obj_set_size(C.List,128,Game?92:80);
    lv_obj_set_style_bg_opa(C.List,Game?LV_OPA_70:LV_OPA_COVER,0);
    lv_obj_set_style_opa(C.List, Game ? C.ListOpacity : LV_OPA_COVER, 0);
    lv_obj_set_size(C.Selection,Game?120:128,Game?14:18);
    Hide(C.Cover,!Game);
    const bool ShowBadge=Game && !Overlay && !C.Fast && C.BadgeState.Available;
    const bool TitleBadge=ShowBadge && !C.BadgeMargin;
    Hide(C.Badge,!ShowBadge);
    lv_obj_set_pos(C.Badge,TitleBadge?kBadgeTitleX:kBadgeMarginX,
                   TitleBadge?kBadgeTitleY:kBadgeMarginY);
    lv_obj_set_width(C.Headline,TitleBadge?108:128);
    lv_obj_set_width(C.Title,TitleBadge?104:120);
    lv_img_set_src(C.BadgeLamp,C.BadgeState.Enabled?&GenieLampFilled:&GenieLampOutline);
    if (Selecting) {
        if (Picker) {
            /* Up to three tiles: 24 px, 26 apart; four: 18 px, 20 apart;
             * five: 14 px, 16 apart (all inside the 80 px panel). With more
             * systems, five show at a time and scroll with the selection. */
            /* Halcyon: with a last game, the Continue card is tile 0. */
            const unsigned Hc=C.HasContinue?1:0, Total=(unsigned)C.Count+Hc;
            const unsigned Shown=Total>kShownSystems?kShownSystems:Total;
            const unsigned Height=Shown>4?14:Shown>3?18:24;
            unsigned SelectedTile=0;
            for(unsigned I=0;I<C.Count && I<kSystems;++I) if (Systems[I]==C.Selected) SelectedTile=I;
            SelectedTile=ContinueSel?0:SelectedTile+Hc;
            unsigned FirstTile=SelectedTile>2?SelectedTile-2:0;
            if (FirstTile+Shown>Total) FirstTile=Total-Shown;
            {
                const bool Visible=Hc && FirstTile==0;
                Hide(C.ContinueTile,!Visible);
                if (Visible) {
                    lv_obj_set_pos(C.ContinueTile,0,0); lv_obj_set_height(C.ContinueTile,Height);
                    lv_obj_set_y(C.ContinueName,(Height-8)/2-2);
                    lv_label_set_text_static(C.ContinueName,C.ContinueRunning?"RESUME":"CONTINUE");
                    lv_obj_set_style_border_color(C.ContinueTile,ContinueSel?MenuTheme_Selected(Draw->AccentColor):MenuTheme_Grey(0x44),0);
                    lv_obj_set_style_bg_color(C.ContinueTile,ContinueSel?MenuTheme_Selected(Draw->AccentColor):MenuTheme_Grey(0x20),0);
                    lv_obj_set_style_text_color(C.ContinueName,ContinueSel?lv_color_black():lv_color_hex(0xffcd48),0);
                }
            }
            for(unsigned I=0;I<kSystems;++I) {
                const unsigned Tile=I+Hc;
                const bool Visible=I<C.Count && Tile>=FirstTile && Tile<FirstTile+Shown;
                lv_obj_set_pos(C.SystemTiles[I],0,Visible?(Tile-FirstTile)*(Height+2):0);
                lv_obj_set_height(C.SystemTiles[I],Height);
                lv_obj_set_y(C.SystemNames[I],(Height-8)/2-2);
                Hide(C.SystemTiles[I],!Visible);
                if (!Visible) continue;
                const char *Name=kSystemNames[Platforms[I]-kRomPlatformGB];
                if (lv_label_get_text(C.SystemNames[I])!=Name) lv_label_set_text_static(C.SystemNames[I],Name);
                const bool Active=I<C.Count && C.SystemFocus && !ContinueSel && C.Selected==Systems[I];
                lv_obj_set_style_border_color(C.SystemTiles[I],Active?MenuTheme_Selected(Draw->AccentColor):MenuTheme_Grey(0x44),0);
                lv_obj_set_style_bg_color(C.SystemTiles[I],Active?MenuTheme_Selected(Draw->AccentColor):MenuTheme_Grey(0x20),0);
                lv_obj_set_style_text_color(C.SystemNames[I],Active?lv_color_black():MenuTheme_Text(),0);
            }
        }
        const size_t VisibleRows = Game ? kOverlayRows : kFolderRows;
        size_t First = C.Selected > 2 ? C.Selected - 2 : 0;
        if (C.Count > VisibleRows && First > C.Count - VisibleRows) First = C.Count - VisibleRows;
        if (C.Count <= VisibleRows) First = 0;
        for (size_t Row = 0; Row < kVisibleRows; ++Row) {
            const size_t Index = First + Row;
            Hide(C.Rows[Row], Picker || (Game && !Overlay) || Row >= VisibleRows || Index >= C.Count);
            Hide(C.Arrows[Row],!Folders || Row>=VisibleRows || Index>=C.Count);
            if (Picker || Row >= VisibleRows || Index >= C.Count) continue;
            lv_obj_set_pos(C.Rows[Row],Game?6:8,Game?8+Row*16:6+Row*20);
            /* Folder rows run up to the arrow, letters 1 px tighter like the
             * heading, so names such as GAME BOY COLOR fit without dots. */
            lv_obj_set_width(C.Rows[Row],Game?116:107);
            lv_obj_set_height(C.Rows[Row],10);
            if (Folders) {
                lv_obj_set_style_text_font(C.Rows[Row],&chromatic_banner,0);
                lv_obj_set_style_text_letter_space(C.Rows[Row],-1,0);
            } else {
                lv_obj_remove_local_style_prop(C.Rows[Row],LV_STYLE_TEXT_FONT,0);
                lv_obj_remove_local_style_prop(C.Rows[Row],LV_STYLE_TEXT_LETTER_SPACE,0);
            }
            lv_obj_set_pos(C.Arrows[Row],116,6+Row*20);
            char Name[256]; DisplayName(Index, Name);
            if (Folders) {
                /* A folder name too long for the row (GAME BOY COLOR) takes the
                 * arrow's space too, as the heading does, instead of dots. */
                const lv_coord_t Width = lv_txt_get_width(Name, strlen(Name), &chromatic_banner, -1, LV_TEXT_FLAG_NONE);
                const bool Wide = Width > 107 && Width <= 120;
                lv_obj_set_pos(C.Rows[Row], Wide ? 4 : 8, 6+Row*20);
                lv_obj_set_width(C.Rows[Row], Wide ? 120 : 107);
                if (Wide) Hide(C.Arrows[Row], true);
            }
            const bool Selected = Index == C.Selected;
            lv_label_set_long_mode(C.Rows[Row], Selected && C.Marquee && (!Game || C.ListPinned)
                ? LV_LABEL_LONG_SCROLL_CIRCULAR : LV_LABEL_LONG_DOT);
            lv_label_set_text(C.Rows[Row], Name);
            lv_obj_set_style_text_color(C.Rows[Row], Selected ? lv_color_black() : MenuTheme_Text(), 0);
            lv_obj_set_style_text_color(C.Arrows[Row],Selected?lv_color_black():MenuTheme_Grey(0x88),0);
            if (Selected) lv_obj_set_pos(C.Selection,Game?4:0,Game?6+Row*16:2+Row*20);
        }
        Hide(C.Image,!Game || !C.ArtValid);
        Hide(C.Placeholder, Overlay || C.Fast || C.ArtValid ||
            (!Directory(C.Selected) && !C.ArtResolved));
        lv_label_set_text_static(C.Placeholder, Directory(C.Selected) ? "FOLDER" : "NO COVER");
        if (Game && C.HintPhase && InGameFolder()) {
            /* Halcyon: every other few seconds the hint names Start's panel, or the active view. */
            char Hint[40];
            if (C.Query[0]) snprintf(Hint, sizeof(Hint), "FIND: %.12s", C.Query);
            else if (C.Filter != kRomFilterAll) snprintf(Hint, sizeof(Hint), "SHOW: %s", RomView_FilterName(C.Filter));
            else if (C.Sort != kRomSortName) snprintf(Hint, sizeof(Hint), "SORT: %s", RomView_SortName(C.Sort));
            else snprintf(Hint, sizeof(Hint), "%s", "START: FIND/FAVS");
            lv_label_set_text(C.Hint, Hint);
        } else
        lv_label_set_text_static(C.Hint,Game ? (GameList_IsListOnly() ? "<>:A-Z A:PLAY" : "<>:A-Z A:PREVIEW") : Picker ? (ContinueSel?(C.ContinueRunning?"A:BACK TO GAME":C.ContinueAuto?"A:PLAY START:RESUME":"A:PLAY DN:SYSTEMS"):C.SystemFocus?"UP/DN:CHOOSE A:OPEN":"<>:TABS A:CHOOSE") : AtRoot()?"A:OPEN":"A:OPEN B:BACK");
        lv_label_set_text_fmt(C.Position, "%u/%u", (unsigned)C.Selected + 1, (unsigned)C.Count);
    } else {
        for (size_t I = 0; I < kVisibleRows; ++I) Hide(C.Rows[I], true);
        lv_label_set_text_static(C.Position, "");
        lv_label_set_text_static(C.Hint, State == kLoading || State == kCatalog || Blocked ? "" :
            AtRoot() ? "A: REFRESH" : "A: REFRESH B: UP");
        switch (State) {
            case kCatalog: lv_label_set_text_static(C.Status, C.Stopping ? "SAVING AND\nCLOSING GAME..." : "READING LIBRARY..."); break;
            case kEmpty: lv_label_set_text_static(C.Status, ViewActive() ? "NO MATCHES\nSTART: CHANGE  B: CLEAR" :
                                                  AtRoot() ? "NO GAMES\nON SD CARD" : "EMPTY FOLDER"); break;
            case kLoading:
                lv_label_set_text_static(C.LoadingText, Progress == 100 ? "STARTING GAME" : "LOADING GAME");
                lv_label_set_text_fmt(C.Percent, "%u%%", (unsigned)Progress);
                lv_bar_set_value(C.ProgressBar, Progress, LV_ANIM_OFF);
                break;
            case kError: lv_label_set_text(C.Status, Error); break;
            case kBlocked:
#ifdef CONFIG_CHROMAGIC_WIFI_FILES
                if(WifiFilesUI_IsBusy())lv_label_set_text_static(C.Status,"WI-FI ACTIVE\nTURN WI-FI OFF TO PLAY");
                else
#endif
                lv_label_set_text_static(C.Status,"TURN OFF USB TRANSFERS\nIN SETTINGS");
                break;
            default: break;
        }
    }
    return kOSD_Result_Ok;
}
bool RomBrowserUI_HandleHorizontal(Button_t Button, ButtonState_t State) {
    if(C.State==kCheats || C.State==kCheatBusy) return true;
    if(C.State==kOptions || C.State==kSearch) {
        if((Button==kButton_Left || Button==kButton_Right) && State==kButtonState_Pressed && !FilesBusy()) {
            if(C.State==kOptions) OptionsButton(Button); else SearchButton(Button);
        }
        return true;
    }
    size_t Systems[kSystems];
    if (Button!=kButton_Left && Button!=kButton_Right) return false;
    if (FilesBusy()) return false;
    /* Halcyon: inside a game folder Left/Right jump between letters instead of
     * switching menu tabs (B goes back up to where tabs switch as before). */
    if (C.State==kSelecting && !AtRoot() && !SystemPicker(Systems,NULL) && C.Count && C.Source.NameAt) {
        if (State==kButtonState_Pressed) {
            const int Direction=Button==kButton_Right?1:-1;
            size_t Target=C.Selected;
            if (!C.Source.JumpLetter || !C.Source.JumpLetter(&Target,Direction))
                Target=RomBrowserScroll_JumpLetter(C.Count,C.Selected,Direction,C.Source.NameAt,C.Source.IsDirectory);
            if (Target!=C.Selected) {
                ResetScroll();
                C.Selected=Target; C.ListPinned=true; SelectionChanged();
            }
        }
        return true;
    }
    if (!C.SystemFocus || !SystemPicker(Systems,NULL)) return false;
    if (C.ContinueFocus && C.HasContinue) {
        /* Right steps off the Continue card onto the first system. */
        if (State==kButtonState_Pressed && Button==kButton_Right) {
            C.ContinueFocus=false; C.PendingSystem=Systems[0]; C.SystemPending=true; C.RenderValid=false;
        }
        return true;
    }
    if (State==kButtonState_Pressed) {
        size_t Slot=0;
        while (Slot+1<C.Count && Systems[Slot]!=C.Selected) ++Slot;
        if (Button==kButton_Right && Slot+1<C.Count) ++Slot;
        if (Button==kButton_Left && Slot) --Slot;
        C.PendingSystem=Systems[Slot]; C.SystemPending=true;
    }
    return true;
}
/* A: the last game from its game save. Start (Auto): resume from slot A. */
static void StartContinue(bool Auto) {
    ResetScroll();
    if (C.ContinueRunning) { RomBrowserUI_Resume(); return; }
    snprintf(C.CurrentName, sizeof(C.CurrentName), "%s", C.ContinueTitle);
    portENTER_CRITICAL(&ContextLock);
    C.TrackingLoad = true; C.Progress = 0;
    portEXIT_CRITICAL(&ContextLock);
    Begin(Auto ? kRomActionContinueAuto : kRomActionContinue);
}
void RomBrowserUI_RequestQuit(void) { atomic_store(&CheatsRequested, false); atomic_store(&QuitRequested, true); }
void RomBrowserUI_RequestActiveCheats(void) { atomic_store(&QuitRequested, false); atomic_store(&CheatsRequested, true); }
void RomBrowserUI_RequestBrowse(void) { atomic_store(&BrowseRequested, true); }
void RomBrowserUI_RequestContinue(bool Auto) { atomic_store(&ContinueRequested, Auto ? 2 : 1); }
const RomBrowserDataSource_t *RomBrowserUI_GetSource(void) { return &C.Source; }
const RomBrowserAsync_t *RomBrowserUI_GetAsync(void) { return &C.Async; }
void RomBrowserUI_Resume(void) { if (C.Source.Resume) C.Source.Resume(); }
bool RomBrowserUI_CanQuit(void) { return C.Source.StopGame && (!C.Source.CanStop || C.Source.CanStop()); }
bool RomBrowserUI_RunningGame(char *Title, size_t Size) {
    bool Running = false;
    if (!C.Source.LastGame || !C.Source.LastGame(Title, Size, &Running, NULL)) return false;
    return Running;
}
OSD_Result_t RomBrowserUI_OnButton(Button_t Button, ButtonState_t State, void *Arg) {
    (void)Arg;
    if (State != kButtonState_Pressed || FilesBusy()) return kOSD_Result_Ok;
    if(C.State==kCheatBusy) return kOSD_Result_Ok;
    if(C.State==kOptions) { OptionsButton(Button); return kOSD_Result_Ok; }
    if(C.State==kSearch) { SearchButton(Button); return kOSD_Result_Ok; }
    /* A game whose name is still being read takes no action yet. */
    if(C.State==kSelecting && C.Count && (Button==kButton_A || Button==kButton_Select || Button==kButton_Start) && !NamesReady(C.Selected))
        return kOSD_Result_Ok;
    /* Halcyon: Start opens search & filters in a game folder (or on an empty result). */
    if(Button==kButton_Start) {
        size_t Picked[kSystems];
        if(C.SystemFocus && C.ContinueFocus && C.HasContinue && C.ContinueAuto && !C.ContinueRunning && SystemPicker(Picked,NULL)) {
            StartContinue(true); return kOSD_Result_Ok;
        }
        if((C.State==kSelecting || (C.State==kEmpty && ViewActive())) && InGameFolder()) OpenOptions();
        return kOSD_Result_Ok;
    }
    /* B on an empty result clears the search and filter instead of leaving the folder. */
    if(Button==kButton_B && C.State==kEmpty && ViewActive()) {
        ClearView(); C.State=kCatalog; ApplyView(); return kOSD_Result_Ok;
    }
    if(C.State==kCheats) {
        if(Button==kButton_B) {
            ResetScroll();
            if(C.CheatError[0] && C.Cheats.Count) { C.CheatError[0]=0; C.RenderValid=false; }
            else if(C.CheatsFromGame) { C.CheatsFromGame=false; if(C.Source.CloseCheats) C.Source.CloseCheats(); Open(); }
            else { C.State=kSelecting; SelectionChanged(); }
        } else if(!C.CheatError[0]) {
            if(Button==kButton_Up || Button==kButton_Down) C.Pressed|=Button==kButton_Up?kScrollUp:kScrollDown;
            if(Button==kButton_A && C.Cheats.Count) { ResetScroll(); BeginCheats(C.Cheats.Selected?kRomActionCheatsToggle:kRomActionCheatsDisableAll,C.Cheats.Selected); }
        }
        return kOSD_Result_Ok;
    }
    if(C.State==kSelecting && Button==kButton_Select && (!C.ListPinned || GameList_IsListOnly()) && C.Count && !Directory(C.Selected) && C.Source.Cheats) {
        BeginCheats(kRomActionCheatsOpen,C.Selected); return kOSD_Result_Ok;
    }
    size_t Systems[kSystems];
    if (SystemPicker(Systems,NULL)) {
        if (C.SystemFocus && C.ContinueFocus && C.HasContinue) {
            if (Button==kButton_Up || Button==kButton_B) { ResetScroll(); C.SystemFocus=false; C.RenderValid=false; }
            else if (Button==kButton_Down) { C.ContinueFocus=false; C.PendingSystem=Systems[0]; C.SystemPending=true; C.RenderValid=false; }
            else if (Button==kButton_A) StartContinue(false);
            return kOSD_Result_Ok;
        }
        if (C.SystemFocus && (Button==kButton_Up || Button==kButton_Down)) {
            size_t Slot=0;
            while (Slot+1<C.Count && Systems[Slot]!=C.Selected) ++Slot;
            if (Button==kButton_Up && Slot==0 && C.HasContinue) {
                C.ContinueFocus=true; C.RenderValid=false;
                return kOSD_Result_Ok;
            }
            if (Button==kButton_Up && Slot==0) {
                ResetScroll(); C.SystemFocus=false; C.RenderValid=false;
                return kOSD_Result_Ok;
            }
            if (Button==kButton_Up) --Slot;
            else if (Slot+1<C.Count) ++Slot;
            C.PendingSystem=Systems[Slot]; C.SystemPending=true;
            return kOSD_Result_Ok;
        }
        if (Button==kButton_B) {
            ResetScroll(); C.SystemFocus=false; C.RenderValid=false; return kOSD_Result_Ok;
        }
        if (!C.SystemFocus && (Button==kButton_Down || Button==kButton_A)) {
            ResetScroll(); C.SystemFocus=true; C.RenderValid=false; return kOSD_Result_Ok;
        }
    }
    if (Button == kButton_B && C.State != kLoading && C.State != kCatalog) {
        C.TrackingLoad = false;
        if (!AtRoot() && C.Source.Parent) Begin(kRomActionParent);
        else if (C.State == kError) Open();
        return kOSD_Result_Ok;
    }
    if (C.State == kSelecting) {
        if (Button == kButton_Up || Button == kButton_Down)
            C.Pressed |= Button == kButton_Up ? kScrollUp : kScrollDown;
        else if (Button == kButton_A) {
            /* Selection advances only in Draw. A freezes the last displayed item. */
            /* With covers, A on the open list first shows the game's cover; list only starts it. */
            const bool Preview = C.ListPinned && !Directory(C.Selected) && !GameList_IsListOnly();
            ResetScroll();
            if (Preview) {
                C.CoverAt=Now(); C.RenderValid=false;
                return kOSD_Result_Ok;
            }
            if (Directory(C.Selected) && C.Source.Enter) Begin(kRomActionEnter);
            else {
                RomTitle_Make(C.Source.NameAt(C.Selected), false, C.CurrentName, sizeof(C.CurrentName));
                portENTER_CRITICAL(&ContextLock);
                C.TrackingLoad = true; C.Progress = 0;
                portEXIT_CRITICAL(&ContextLock);
                Begin(kRomActionStart);
            }
        }
    } else if (C.State != kLoading && C.State != kCatalog && Button == kButton_A) {
        C.TrackingLoad = false; Open();
    }
    return kOSD_Result_Ok;
}
OSD_Result_t RomBrowserUI_OnTransition(void *Arg) {
    (void)Arg;
    printf("ROM_BROWSER_UI transition state=%d stopping=%u\n", (int)C.State, C.Stopping ? 1u : 0u);
    ResetScroll(); ForgetArt();
    portENTER_CRITICAL(&ContextLock);
    C.TrackingLoad = false; C.State = kIdle; C.RenderValid = false;
    portEXIT_CRITICAL(&ContextLock);
    C.Stopping = C.CheatsFromGame = false;
    /* A request never outlives the tab: set it after switching to Games. */
    atomic_store(&QuitRequested, false); atomic_store(&CheatsRequested, false); atomic_store(&BrowseRequested, false); atomic_store(&ContinueRequested, 0);
    if (C.Async.Cancel) C.Async.Cancel();
    else if (C.CatalogOpen && C.Source.Close) C.Source.Close();
    C.CatalogOpen = false; C.Count = C.Selected = 0;
    lv_obj_t **Objects[] = {&C.Status, &C.Hint, &C.Position, &C.List, &C.Cover, &C.Headline, &C.Loading, &C.Systems, &C.Badge};
    for (size_t I = 0; I < ARRAY_SIZE(Objects); ++I) {
        if (*Objects[I]) lv_obj_del(*Objects[I]);
        *Objects[I] = NULL;
    }
    C.Image = C.Placeholder = C.Title = NULL;
    C.Badge = C.BadgeLamp = C.HeaderLamp = NULL;
    for (unsigned I=0;I<kSystems;++I) C.SystemTiles[I]=C.SystemNames[I]=NULL;
    C.ContinueTile = C.ContinueName = NULL;
    C.LoadingText = C.Percent = C.ProgressBar = NULL;
    C.Selection = NULL;
    for (size_t I = 0; I < kVisibleRows; ++I) C.Rows[I] = C.Arrows[I] = NULL;
    lv_img_cache_invalidate_src(&C.Art);
    free(C.Pixels); C.Pixels = NULL; C.Art = (lv_img_dsc_t){0};
    return kOSD_Result_Ok;
}
