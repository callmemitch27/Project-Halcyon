#include "wifi_files_ui.h"
#include "tab_list/tab_list.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "menu_mgr.h"
#include "rom_browser_ui.h"
#include "cart_backup_ui.h"
#include "pc_backup_mode.h"
#include "fw.h"
#include "box_art_format.h"
#include "preview_format.h"
#include "battery.h"
#include "mutex.h"
#include "menu_theme.h"
#include "menu_theme_ctl.h"
#include "menu_theme_images.h"
#include "native_state_ui.h"
#include "quick_sheet_ui.h"

static OSD_Widget_t BatteryWidget;
static uint16_t HeldBits;
MutexResult_t Mutex_Take(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
MutexResult_t Mutex_Give(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
static OSD_Result_t DrawScreen(OSD_Widget_t *Menu, lv_obj_t *Screen)
{
    Button_Update(HeldBits);
    const OSD_Result_t Result = Menu->fnDraw(Screen);
    assert(BatteryWidget.fnDraw(Screen) == kOSD_Result_Ok);
    return Result;
}

LV_IMG_DECLARE(menu_system);
LV_IMG_DECLARE(menu_status);
LV_IMG_DECLARE(menu_display);
LV_IMG_DECLARE(menu_controls);
LV_IMG_DECLARE(menu_palette);
LV_IMG_DECLARE(menu_palette_gbc);
LV_IMG_DECLARE(img_option_en);
LV_IMG_DECLARE(img_option_dis);
LV_IMG_DECLARE(img_toggle_on);
LV_IMG_DECLARE(img_toggle_off);
static unsigned ThemeSaves; static uint32_t SavedTheme;
OSD_Result_t Settings_Update(const SettingKey_t eKey, const uint32_t Value) {
    assert(eKey==kSettingKey_MenuTheme); ++ThemeSaves; SavedTheme=Value; return kOSD_Result_Ok;
}
static uint64_t ClockMs;
static bool MenuVisible = true;
int64_t esp_timer_get_time(void) { return (int64_t)ClockMs * 1000; }
bool OSD_IsVisible(void) { return MenuVisible; }
static bool TestListOnly;   /* GAME LIST setting (game_list_mode.c isn't linked here) */
bool GameList_IsListOnly(void) { return TestListOnly; }
static const char *Names[] = {"Bomberman.gb", "Kirby.gb", "Links_Awakening_DX_An_Extra_Long_Backup_Name.gbc", "Mario.gb", "Pokemon_Crystal.gbc", "Pokemon_Gold.gbc", "Zelda_An_Extra_Long_Backup_Filename_For_Scrolling.gbc"};
static size_t Count = 7;
static int Opens, Closes, Starts;
static esp_err_t OpenResult, StartResult;
static bool CompleteImmediately;
static bool FolderFixture, SystemFixture, RecentFixture;
static size_t SystemIndex;
static bool ThreeSystems, FourSystems, FiveSystems, SixSystems, EightSystems, StrayFile;
static unsigned Depth;
static PCBackupModeState_t PCMode;
PCBackupModeState_t PCBackupMode_GetState(void) { return PCMode; }
static unsigned BackupStarts;
static esp_err_t BackupStart(void) { ++BackupStarts; return ESP_OK; }
static char StartedName[80];
static esp_err_t Open(size_t *pCount) { ++Opens; *pCount = SystemFixture ? (Depth ? (RecentFixture ? 5 : 4) : (EightSystems ? 8 : SixSystems ? 6 : FiveSystems ? 5 : FourSystems ? 4 : StrayFile ? 4 : ThreeSystems ? 3 : 2)) : FolderFixture ? (Depth == 2 ? 0 : 2) : Count; return OpenResult; }
static const char *NameAt(size_t Index) {
    if (SystemFixture && StrayFile && !Depth && Index==3) return "MR.TETRIS.gbc";
    if (SystemFixture) {
        static const char *Ranges[]={"0-F","G-L","M-R","S-Z"};
        /* Reverse catalog order verifies that logo positions do not depend on sorting. */
        return Depth ? (RecentFixture ? (Index ? Ranges[Index-1] : "Recent") : Ranges[Index]) : Index==2 ? "GG" : Index ? "GB" : "GBC";
    }
    if (FolderFixture) {
        assert(Depth < 2 && Index < 2);
        return Depth == 0 ? (Index == 0 ? "Bomberman.gb" : "Japan.v1")
                          : (Index == 0 ? "Empty.folder" : "Pokemon.gbc");
    }
    assert(Index < Count); return Names[Index];
}
static bool IsDirectory(size_t Index) { if (SystemFixture && StrayFile && !Depth && Index==3) return false; return SystemFixture || (FolderFixture && Index == (Depth == 0 ? 1 : 0)); }
static RomPlatform_t FixturePlatform;
static RomPlatform_t FolderPlatform(size_t Index) { if (!IsDirectory(Index)) return kRomPlatformUnknown; { static const RomPlatform_t Six[]={kRomPlatformCart,kRomPlatformLynx,kRomPlatformSMS,kRomPlatformGG,kRomPlatformGBC,kRomPlatformGB}, Five[]={kRomPlatformCart,kRomPlatformLynx,kRomPlatformGG,kRomPlatformGBC,kRomPlatformGB}, Eight[]={kRomPlatformCart,kRomPlatformSG,kRomPlatformLynx,kRomPlatformNES,kRomPlatformSMS,kRomPlatformGG,kRomPlatformGBC,kRomPlatformGB}; const size_t At=Depth ? SystemIndex : Index; if (SystemFixture && EightSystems) return Eight[At]; if (SystemFixture && SixSystems) return Six[At]; if (SystemFixture && FiveSystems) return Five[At]; if (SystemFixture && FourSystems) return Five[At+1]; } if (SystemFixture && (Depth ? SystemIndex : Index)==2) return kRomPlatformGG; if (SystemFixture) return (Depth ? SystemIndex : Index) ? kRomPlatformGB : kRomPlatformGBC; return IsDirectory(Index) ? FixturePlatform : kRomPlatformUnknown; }
static bool AtRoot(void) { return Depth == 0; }
static esp_err_t Enter(size_t Index, size_t *pCount) {
    assert(IsDirectory(Index)); if (SystemFixture && !Depth) SystemIndex=Index; ++Depth; return Open(pCount);
}
static esp_err_t Parent(size_t *pCount, size_t *pSelected) {
    assert(Depth > 0); --Depth; *pSelected = SystemFixture && !Depth ? SystemIndex : Depth == 0 ? 1 : 0; return Open(pCount);
}
static void Close(void) { ++Closes; Depth = 0; }
static esp_err_t Start(const char *pName) {
    ++Starts; snprintf(StartedName, sizeof(StartedName), "%s", pName);
    if (CompleteImmediately) assert(RomBrowserUI_SetComplete());
    return StartResult;
}
static bool CheatEnabled[4];
static esp_err_t CheatError;
static esp_err_t CheatMenu(CheatAction_t Action,size_t Index,CheatView_t *View) {
    if(CheatError) return CheatError;
    if(Action==kCheatOpen) Index=0;
    if(Action==kCheatToggle) CheatEnabled[Index]=!CheatEnabled[Index];
    if(Action==kCheatDisableAll) memset(CheatEnabled,0,sizeof(CheatEnabled));
    *View=(CheatView_t){.Count=4,.Selected=Index,.First=Index>1?1:0};
    for(unsigned I=1;I<4;++I) View->Enabled+=CheatEnabled[I];
    const char *Names[]={"Disable all","Infinite lives","Start with 99 lives","Infinite health"};
    for(unsigned I=0;I<CHEAT_ROWS;++I) { unsigned J=View->First+I; strcpy(View->Rows[I].Name,Names[J]); View->Rows[I].Enabled=CheatEnabled[J]; }
    return ESP_OK;
}
static lv_obj_t *Text(lv_obj_t *pObj, const char *Value) {
    if (lv_obj_check_type(pObj, &lv_label_class) && strcmp(lv_label_get_text(pObj), Value) == 0) return pObj;
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(pObj); ++i) {
        lv_obj_t *pFound = Text(lv_obj_get_child(pObj, i), Value);
        if (pFound != NULL) return pFound;
    }
    return NULL;
}
static lv_obj_t *OverlayList(lv_obj_t *Object) {
    lv_obj_update_layout(Object);
    if (lv_obj_check_type(Object, &lv_label_class) && lv_obj_get_width(Object) == 116)
        return lv_obj_get_parent(Object);
    for (uint32_t I = 0; I < lv_obj_get_child_cnt(Object); ++I) {
        lv_obj_t *Found = OverlayList(lv_obj_get_child(Object, I));
        if (Found) return Found;
    }
    return NULL;
}
/* Locate a visible system choice by its native image, not a redundant label. */
static bool VisibleText(lv_obj_t *Object, const char *Wanted) {
    if (lv_obj_check_type(Object,&lv_label_class) && lv_obj_is_visible(Object) && !strcmp(lv_label_get_text(Object),Wanted))
        return true;
    for (unsigned I=0;I<lv_obj_get_child_cnt(Object);++I)
        if (VisibleText(lv_obj_get_child(Object,I),Wanted)) return true;
    return false;
}
static lv_obj_t *SystemTile(lv_obj_t *Object, unsigned Slot) {
    lv_obj_update_layout(Object);
    /* Picker rows show plain-text system names; identify a row by its label. */
    static const char *const Names[3]={"GAME BOY","GAME BOY COLOR","GAME GEAR"};
    if (lv_obj_check_type(Object,&lv_label_class) && lv_obj_is_visible(Object) &&
        lv_obj_get_parent(Object) && lv_obj_get_width(lv_obj_get_parent(Object))==128 && lv_obj_get_height(lv_obj_get_parent(Object))==24 &&
        !strcmp(lv_label_get_text(Object),Names[Slot]))
        return lv_obj_get_parent(Object);
    for (unsigned I=0;I<lv_obj_get_child_cnt(Object);++I) {
        lv_obj_t *Found=SystemTile(lv_obj_get_child(Object,I),Slot);
        if (Found) return Found;
    }
    return NULL;
}
static lv_color_t Frame[160 * 144], Buffer[160 * 144];
static void Flush(lv_disp_drv_t *pDrv, const lv_area_t *pArea, lv_color_t *pPixels) {
    for (int y = pArea->y1; y <= pArea->y2; ++y)
        for (int x = pArea->x1; x <= pArea->x2; ++x)
            Frame[y * 160 + x] = *pPixels++;
    lv_disp_flush_ready(pDrv);
}
static void Snapshot(const char *Name) {
    lv_refr_now(NULL);
    const char *Dir = getenv("CHROMATIC_TEST_RENDER_DIR");
    if (Dir == NULL) return;
    char Path[512]; snprintf(Path, sizeof(Path), "%s/%s.ppm", Dir, Name);
    FILE *pFile = fopen(Path, "wb"); assert(pFile);
    fprintf(pFile, "P6\n160 144\n255\n");
    for (size_t i = 0; i < 160 * 144; ++i) {
        lv_color32_t c = { .full = lv_color_to32(Frame[i]) };
        const unsigned char RGB[] = {c.ch.red, c.ch.green, c.ch.blue};
        fwrite(RGB, 1, 3, pFile);
    }
    fclose(pFile);
}
/* As on the device: Palette in Game Boy games, Color Temp in color games. */
static bool ColorGame;
static bool PaletteActive(void) { return !ColorGame; }
static bool ColorTempActive(void) { return ColorGame; }
static bool JobReady, ArtReady, ArtRequested, ArtMissing;
static bool ArtMargin, VideoMargin, VideoEdgePixel;
static unsigned ArtRequests;
static uint32_t ArtToken;

/* Halcyon: view and favourites fixtures for the Start panel. */
static RomFilter_t LastFilter; static RomSort_t LastSort; static char LastQuery[32]; static unsigned Views, Toggles; static size_t FavIndex=(size_t)-1;
static bool ViewOutOfMemory;   /* a search (not the whole folder) fails as on a full heap */
static esp_err_t SetViewFixture(RomFilter_t Filter, RomSort_t Sort, const char *Query, size_t Selected, size_t *pCount, size_t *pSelected) {
    if (ViewOutOfMemory && Query && Query[0]) return ESP_ERR_NO_MEM;
    ++Views; LastFilter=Filter; LastSort=Sort; snprintf(LastQuery,sizeof(LastQuery),"%s",Query?Query:"");
    *pCount = LastQuery[0] ? 2 : Filter ? 1 : Count; *pSelected = Selected < *pCount ? Selected : 0; return ESP_OK;
}
static bool IsFavoriteFixture(size_t Index) { return Index==FavIndex; }
static esp_err_t ToggleFavoriteFixture(size_t Index) { ++Toggles; FavIndex = FavIndex==Index ? (size_t)-1 : Index; return ESP_OK; }
static unsigned AsyncBegins, AsyncCancels;
static size_t AsyncIndex;
static RomBrowserAction_t AsyncAction;
static esp_err_t AsyncError;
static esp_err_t BeginAsync(RomBrowserAction_t Action, size_t Index) {
    ++AsyncBegins; AsyncAction=Action; AsyncIndex=Index; JobReady=false; return ESP_OK;
}
static bool PollAsync(RomBrowserJobResult_t *Job) {
    if (!JobReady) return false;
    JobReady=false; *Job=(RomBrowserJobResult_t){.Action=AsyncAction,.Count=7,.Selected=0,.Error=AsyncError};
    if(AsyncAction>=kRomActionCheatsOpen && AsyncError==ESP_OK) Job->Error=CheatMenu((CheatAction_t)(AsyncAction-kRomActionCheatsOpen),AsyncIndex,&Job->Cheats);
    return true;
}
static void CancelAsync(void) { ++AsyncCancels; JobReady=ArtReady=ArtRequested=false; }
static bool ArtPath(size_t Index,char *Path,size_t Size) {
    snprintf(Path,Size,"/sample/%s.cma",NameAt(Index)); return true;
}
static void RequestArt(const char *Path,uint32_t Token) {
    ArtRequested=Path!=NULL; ArtToken=Token; ArtReady=false;
    if (Path) ++ArtRequests;
}
static bool CopyArt(uint32_t Token,uint8_t *Pixels,bool *Valid) {
    if (!ArtReady || Token!=ArtToken) return false;
    for(unsigned Y=0;Y<PREVIEW_HEIGHT;++Y) for(unsigned X=0;X<PREVIEW_WIDTH;++X) {
        const uint16_t Color=ArtMargin && X>=115 ? 0 : X<24?0xf800:X<48?0x07e0:0x001f;
        const unsigned Offset=(Y*PREVIEW_WIDTH+X)*2;
        Pixels[Offset]=(uint8_t)Color; Pixels[Offset+1]=(uint8_t)(Color>>8);
    }
    *Valid=!ArtMissing; ArtReady=false; return true;
}
static uint32_t BadgeToken;
static bool BadgeRequested, BadgeReady;
static CheatBadge_t BadgeValue;
static void RequestBadge(const char *Path,uint32_t Token) { BadgeToken=Token; BadgeRequested=Path!=NULL; BadgeReady=false; }
static bool CopyBadge(uint32_t Token,CheatBadge_t *Badge) {
    if(!BadgeReady || Token!=BadgeToken) return false;
    BadgeReady=false; *Badge=BadgeValue; return true;
}
static lv_obj_t *BadgeObject(lv_obj_t *Object) {
    if(lv_obj_check_type(Object,&lv_img_class)) {
        const lv_img_dsc_t *D=lv_img_get_src(Object);
        if(D && D->header.cf==LV_IMG_CF_ALPHA_1BIT && D->header.w==16 && D->header.h==14) return lv_obj_get_parent(Object);
    }
    for(unsigned I=0;I<lv_obj_get_child_cnt(Object);++I) { lv_obj_t *B=BadgeObject(lv_obj_get_child(Object,I)); if(B) return B; }
    return NULL;
}
static bool VideoRequested, VideoReady, VideoMissing;
static unsigned VideoRequests;
static uint32_t VideoToken;
static void RequestVideo(const char *Path,uint32_t Token) {
    VideoRequested=Path!=NULL; VideoToken=Token; VideoReady=false;
    if(Path) ++VideoRequests;
}
static bool CopyVideo(uint32_t Token,uint8_t *Pixels,bool *Valid) {
    if(!VideoReady || Token!=VideoToken) return false;
    memset(Pixels,0xff,PREVIEW_BYTES);
    if(VideoMargin) for(unsigned Y=0;Y<92;++Y) memset(Pixels+(Y*128+115)*2,0,13*2);
    if(VideoEdgePixel) Pixels[(91*128+127)*2]=1;
    *Valid=!VideoMissing; VideoReady=false; return true;
}
/* MENU THEME: the frame, a button and a switch, as the Display tab shows them. */
static lv_color_t At(int X, int Y) { return Frame[Y*160+X]; }
static lv_obj_t *ButtonImages[4];
static OSD_Result_t ButtonsDraw(void *pArg) {
    const lv_img_dsc_t *const Sources[4]={&img_option_en,&img_option_dis,&img_toggle_on,&img_toggle_off};
    for(unsigned I=0;I<4;++I) if(!ButtonImages[I]) {
        ButtonImages[I]=lv_img_create(pArg); lv_img_set_src(ButtonImages[I],Sources[I]);
        lv_obj_set_pos(ButtonImages[I],77,I==0?44:I==1?65:I==2?85:104);
    }
    return kOSD_Result_Ok;
}
static OSD_Result_t ButtonsGone(void *pArg) {
    (void)pArg; for(unsigned I=0;I<4;++I) if(ButtonImages[I]) { lv_obj_del(ButtonImages[I]); ButtonImages[I]=NULL; }
    return kOSD_Result_Ok;
}
static void GoToTab(OSD_Widget_t *Menu, lv_obj_t *Screen, unsigned Steps) {
    while(Steps--) {
        /* In the Games tab, Right only changes tab from the tab bar, above the first system. */
        for(unsigned I=0;I<8 && RomBrowserUI_HasPickerFocus();++I) { Menu->fnOnButton(kButton_Up,kButtonState_Pressed,NULL); DrawScreen(Menu,Screen); }
        Menu->fnOnButton(kButton_Right,kButtonState_Pressed,NULL);
        DrawScreen(Menu,Screen); DrawScreen(Menu,Screen);
    }
}
static void ThemeTests(OSD_Widget_t *Menu, MenuTab_t *const *Tabs) {
    lv_obj_t *Screen=lv_obj_create(NULL); lv_scr_load(Screen);
    lv_obj_set_style_bg_color(Screen,lv_color_hex(0x111111),0);
    static const char *const Names[7]={"FRAME BLEND","STREAMING","TRANSITIONS","LYNX/SMS SCREEN","LOW BATTERY","GAME LIST","MENU THEME"};
    static TabCollection_t Display; static TabItem_t Items[7]; sys_dlist_init(&Display.WidgetList);
    for(unsigned I=0;I<7;++I) {
        Items[I].Widget.Name=Names[I];
        if(I==6) { Items[I].Widget.fnDraw=MenuThemeCtl_Draw; Items[I].Widget.fnOnButton=MenuThemeCtl_OnButton; Items[I].Widget.fnOnTransition=MenuThemeCtl_OnTransition; }
        else { Items[I].Widget.fnDraw=ButtonsDraw; Items[I].Widget.fnOnTransition=ButtonsGone; }
        assert(Tab_AddItem(&Display,&Items[I],Screen)==kOSD_Result_Ok);
    }
    MenuTab_t *Tab=Tabs[kTabID_Display];
    Tab->Menu=&Display; Tab->Widget.fnDraw=TabList_Draw; Tab->Widget.fnOnButton=Tab_OnButton; Tab->Widget.fnOnTransition=TabList_OnTransition;
    static const struct { const char *Name; uint32_t Accent, Selected, Panel; } Want[kNumMenuThemes]={
        {"CLASSIC",0xffff00,0xffff00,0},{"SOFT TABS",0xe3c878,0xe3c878,0},{"KINGFISHER",0x35b6c4,0xffa34d,0x06151a},
        {"MONO",0xe4e4e4,0xffffff,0x0c0c0c},{"AMBER",0xffb02e,0xffb02e,0x140d02},{"POCKET LCD",0x9db06a,0xc9d99a,0x151c10},
        {"GRAPE",0xa98bf0,0x8ff0c4,0x100a1d}};
    char Shot[64];
    MenuVisible=true; ColorGame=false;
    DrawScreen(Menu,Screen); NativeStateUI_OnTransition(NULL); QuickSheetUI_Close();
    for(unsigned I=0;I<kNumTabIDs && !Text(Screen,"MENU THEME");++I) GoToTab(Menu,Screen,1);
    /* B from the first theme goes to the last, A back to the first. */
    Menu->fnOnButton(kButton_Up,kButtonState_Pressed,NULL); DrawScreen(Menu,Screen);
    assert(Text(Screen,"MENU THEME") && Text(Screen,"A: NEXT  B: PREV") && MenuTheme_Get()==kMenuTheme_Classic);
    Menu->fnOnButton(kButton_B,kButtonState_Pressed,NULL); assert(MenuTheme_Get()==kMenuTheme_Grape && SavedTheme==kMenuTheme_Grape);
    Menu->fnOnButton(kButton_A,kButtonState_Pressed,NULL); assert(MenuTheme_Get()==kMenuTheme_Classic && SavedTheme==0 && ThemeSaves==2);
    for(unsigned T=0;T<kNumMenuThemes;++T) {
        assert(MenuTheme_Get()==(MenuTheme_t)T);
        DrawScreen(Menu,Screen);
        snprintf(Shot,sizeof(Shot),"theme-%u-display",T); Snapshot(Shot);
        const lv_color_t Accent=lv_color_hex(Want[T].Accent), Selected=lv_color_hex(Want[T].Selected), Panel=lv_color_hex(Want[T].Panel);
        /* The chosen name is black on a bar in the theme's selection colour. */
        assert(At(142,44+T*11).full==Selected.full);
        assert(T==6 || At(142,44+6*11).full==Panel.full);
        assert(At(20,22).full==Accent.full);                          /* the line under the tabs */
        assert(At(11,60).full==(T?Accent:lv_color_hex(0xffe400)).full);  /* the frame's side, all the way down */
        assert(At(11,125).full==At(11,60).full && At(68,44).full==Panel.full);
        assert(lv_obj_get_y2(Text(Screen,"MENU THEME"))<126);
        /* Every colour the item list and the frame use is the theme's: none of the stock yellow is left. */
        if(T) for(unsigned I=0;I<160*144;++I) assert(Frame[I].full!=lv_color_hex(0xffe400).full && Frame[I].full!=lv_color_hex(0xffff00).full);
        Menu->fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(Menu,Screen);
        snprintf(Shot,sizeof(Shot),"theme-%u-buttons",T); Snapshot(Shot);
        assert(At(110,52).full==(T?Selected:lv_color_hex(0x84ff00)).full);
        Menu->fnOnButton(kButton_Up,kButtonState_Pressed,NULL);
        static const char *const Shots[]={"controls","palette","system","games","status"};
        for(unsigned I=0;I<5;++I) {
            GoToTab(Menu,Screen,1);
            snprintf(Shot,sizeof(Shot),"theme-%u-%s",T,Shots[I]); Snapshot(Shot);
        }
        GoToTab(Menu,Screen,1);
        Menu->fnOnButton(kButton_A,kButtonState_Pressed,NULL);
    }
    /* Past the last one it is Classic again, and a saved number this build doesn't know is too. */
    assert(MenuTheme_Get()==kMenuTheme_Classic);
    SettingValue_t Value={.eType=kSettingDataType_U8,.U8=kMenuTheme_Amber};
    assert(MenuThemeCtl_ApplySetting(&Value)==kOSD_Result_Ok && MenuTheme_Get()==kMenuTheme_Amber);
    Value.U8=200; assert(MenuThemeCtl_ApplySetting(&Value)==kOSD_Result_Ok && MenuTheme_Get()==kMenuTheme_Classic);
    Value.eType=kSettingDataType_U32; assert(MenuThemeCtl_ApplySetting(&Value)!=kOSD_Result_Ok);
    Menu->fnOnTransition(NULL);
}
static OSD_Result_t FirmwarePage(void *pArg) {
    return Firmware_Draw(((Tab_DrawCtx_t *)pArg)->pScreen);
}
static void CheckRowHeights(lv_obj_t *pObj, unsigned *pCount) {
    if (lv_obj_check_type(pObj, &lv_label_class) &&
        !lv_obj_has_flag(pObj, LV_OBJ_FLAG_HIDDEN) && lv_obj_get_width(pObj) == 52 &&
        lv_obj_get_y(pObj) >= 45 && lv_obj_get_y(pObj) <= 110) {
        assert(lv_obj_get_height(pObj) == 10);
        ++*pCount;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(pObj); ++i)
        CheckRowHeights(lv_obj_get_child(pObj, i), pCount);
}
static void CheckRows(lv_obj_t *Screen) {
    lv_obj_update_layout(Screen);
    unsigned Count = 0; CheckRowHeights(Screen, &Count); assert(Count == 0); /* ROM selections use the full panel. */
}

static WifiFilesStatus WifiStatus;
static bool WifiEnabled;
static unsigned SetupCalls;
static WifiScanStatus WifiScan;
static char JoinedSSID[33], JoinedPassword[65];
static bool WifiScanStart(void) { ++SetupCalls; return true; }
static void WifiScanSnapshot(WifiScanStatus *Out) { *Out=WifiScan; }
static bool WifiJoin(const char *Name,const char *Password)
{ snprintf(JoinedSSID,sizeof(JoinedSSID),"%s",Name); snprintf(JoinedPassword,sizeof(JoinedPassword),"%s",Password); return strlen(Password)>=8; }
static void WifiToggle(bool Enabled) { WifiEnabled = Enabled; }
static void WifiSnapshot(WifiFilesStatus *Out) { *Out = WifiStatus; }
#include "native_state_ui.h"
#include "quick_sheet_ui.h"
#include "fast_forward_ui.h"
/* Halcyon: Continue card and quick sheet fixtures. */
static bool FixtureRunning, FixtureHasLast, FixtureAuto;
static unsigned ContinueAutos, Continues, Resumes, Stops, ActiveCheatOpens;
static bool FixtureLastGame(char *Title, size_t Size, bool *Running, bool *Auto) {
    if (Auto) *Auto = FixtureAuto && !FixtureRunning;
    if (!FixtureHasLast && !FixtureRunning) return false;
    snprintf(Title, Size, "%s", FixtureRunning ? "KIRBY" : "ZELDA LINKS AWAKENING DX");
    *Running = FixtureRunning; return true;
}
static esp_err_t FixtureContinue(void) { ++Continues; return ESP_OK; }
static esp_err_t FixtureContinueAuto(void) { ++ContinueAutos; return ESP_OK; }
static void FixtureResume(void) { ++Resumes; }
static bool FixtureStubCore;
static bool FixtureCanStop(void) { return !FixtureStubCore; }
static esp_err_t FixtureStop(void) { ++Stops; FixtureRunning = false; return ESP_OK; }
static esp_err_t FixtureActiveCheats(CheatView_t *View) { ++ActiveCheatOpens; return CheatMenu(kCheatOpen, 0, View); }
static NativeStateView StateView;
static unsigned StateSaves, StateLoads, StateSlot;
static void StateRead(NativeStateView *V) { *V=StateView; }
static bool StateRequest(bool Load,unsigned Slot) { if(Load)StateLoads++;else StateSaves++;StateSlot=Slot;StateView.OpSlot=(uint8_t)Slot;if(Slot!=kNativeStateAutoSlot)StateView.Slot=(uint8_t)Slot;return true; }
static void StateShortcuts(bool Enabled) { StateView.Shortcuts=Enabled; }
static bool FFAvailable=true; static int FFSends=0; static bool FFLast=false;
static bool FFAvail(void){return FFAvailable;}
/* Halcyon: a 3000-game folder whose names arrive from the worker. */
enum { kBig = 3000, kBigWindow = 48 };
static size_t BigFirst, BigLoaded, BigAsked = (size_t)-1; static bool BigReady; static unsigned BigRequests; static esp_err_t BigError;
static size_t BigStarted = (size_t)-1, BigArt = (size_t)-1;
static esp_err_t BigOpen(size_t *pCount) { *pCount = kBig; BigFirst = 0; BigLoaded = kBigWindow; BigAsked = (size_t)-1; return ESP_OK; }
static const char *BigNameAt(size_t Index) {
    static char Name[32]; assert(Index < kBig);
    if (Index < BigFirst || Index >= BigFirst + BigLoaded) return NULL;
    snprintf(Name, sizeof(Name), "%c Game %04u.gb", (char)('A' + Index / 120), (unsigned)Index); return Name;
}
static bool BigDirectory(size_t Index) { (void)Index; return false; }
static bool BigRoot(void) { return false; }
static bool BigWanted(size_t Index) { return Index < BigFirst || Index >= BigFirst + BigLoaded || (BigFirst && Index - BigFirst < 14) || (BigFirst + BigLoaded < kBig && BigFirst + BigLoaded - Index <= 14); }
static void BigLoad(size_t Index) { (void)Index; assert(false); }   /* worker only */
static void BigRequest(size_t Index) { ++BigRequests; BigAsked = Index; BigReady = false; }
static esp_err_t BigTake(bool *pTaken) {
    *pTaken = false;
    if (BigError) { const esp_err_t Error = BigError; BigError = ESP_OK; return Error; }
    if (!BigReady) return ESP_OK;
    BigReady = false; *pTaken = true; BigFirst = BigAsked > 24 ? BigAsked - 24 : 0; if (BigFirst > kBig - kBigWindow) BigFirst = kBig - kBigWindow;
    return ESP_OK;
}
static bool BigJump(size_t *pIndex, int Direction) { *pIndex = (*pIndex / 120 + (Direction > 0 ? 1 : kBig / 120 - 1)) % (kBig / 120) * 120; return true; }
static esp_err_t BigStart(size_t Index) { BigStarted = Index; return ESP_OK; }
static bool BigArtPath(size_t Index, char *Path, size_t Size) { assert(BigNameAt(Index)); BigArt = Index; snprintf(Path, Size, "x"); return true; }
static void BigRequestArt(const char *Path, uint32_t Token) { (void)Path; (void)Token; }
static bool BigCopyArt(uint32_t Token, uint8_t *Pixels, bool *Valid) { (void)Token; (void)Pixels; (void)Valid; return false; }
static void TestBigFolder(lv_obj_t *Screen) {
    const RomBrowserDataSource_t Source = {.Open = BigOpen, .NameAt = BigNameAt, .Close = Close, .Start = Start, .StartIndex = BigStart,
        .IsDirectory = BigDirectory, .AtRoot = BigRoot, .ArtPath = BigArtPath,
        .NamesWanted = BigWanted, .LoadNames = BigLoad, .TakeNames = BigTake, .JumpLetter = BigJump};
    const RomBrowserAsync_t Async = {.RequestNames = BigRequest, .RequestArt = BigRequestArt, .CopyArt = BigCopyArt};
    Tab_DrawCtx_t Draw = {.pScreen = Screen, .AccentColor = lv_color_hex(0x66ff66)};
    RomBrowserUI_RegisterDataSource(&Source); RomBrowserUI_RegisterAsync(&Async);
    HeldBits = 0; Button_ResetAll(); RomBrowserUI_OnTransition(NULL);
#define BIG_DRAW() do { Button_Update(HeldBits); assert(RomBrowserUI_Draw(&Draw) == kOSD_Result_Ok); lv_refr_now(NULL); } while (0)
    BIG_DRAW(); BIG_DRAW();
    assert(Text(Screen, "1/3000") && BigRequests == 0 && BigArt == 0);
    /* Three letters on: past the names in memory. Nothing can be started or drawn from it yet. */
    for (unsigned I = 0; I < 3; ++I) assert(RomBrowserUI_HandleHorizontal(kButton_Right, kButtonState_Pressed));
    BIG_DRAW();
    assert(Text(Screen, "361/3000") && VisibleText(Screen, "...") && BigRequests == 1 && BigAsked == 360 && BigArt == 0);
    Snapshot("games-big-reading");
    for (unsigned I = 0; I < 2; ++I) RomBrowserUI_OnButton(kButton_A, kButtonState_Pressed, NULL);
    BIG_DRAW(); assert(BigStarted == (size_t)-1 && BigRequests == 1);
    BigReady = true; BIG_DRAW();
    assert(VisibleText(Screen, "D GAME 0360") && VisibleText(Screen, "C GAME 0358") && !VisibleText(Screen, "...") && BigArt == 360);
    Snapshot("games-big");
    /* Holding Down at full speed with each read taking 100 ms: never a row without a name. */
    HeldBits = kButtonBits_Down;
    unsigned Waited = 0;
    for (unsigned Frames = 0; Frames < 900; ++Frames) {
        ClockMs += 20; const unsigned Asked = BigRequests;
        BIG_DRAW();
        if (Asked != BigRequests) Waited = 0; else if (++Waited == 5 && BigAsked != (size_t)-1) BigReady = true;
        assert(!VisibleText(Screen, "..."));
    }
    HeldBits = 0; BIG_DRAW();
    assert(BigFirst > 900);
    BigReady = true; BIG_DRAW();
    /* A failed read says so. */
    BigError = ESP_FAIL; BIG_DRAW(); assert(VisibleText(Screen, "COULD NOT READ SD CARD"));
    RomBrowserUI_OnButton(kButton_A, kButtonState_Pressed, NULL); BIG_DRAW(); BIG_DRAW(); assert(Text(Screen, "1/3000"));
    for (unsigned I = 0; I < 2; ++I) RomBrowserUI_OnButton(kButton_A, kButtonState_Pressed, NULL);
    assert(BigStarted == 0);
    RomBrowserUI_OnTransition(NULL);
#undef BIG_DRAW
}
static void FFSend(bool On){++FFSends;FFLast=On;}

int main(void) {
    lv_init(); OSD_Common_Init(); Firmware_Initialize();
    assert(Battery_Init(&BatteryWidget) == kOSD_Result_Ok);
    Battery_UpdateVoltage(3.8f, kBatteryKind_AA);
    static lv_disp_draw_buf_t DrawBuffer;
    lv_disp_draw_buf_init(&DrawBuffer, Buffer, NULL, 160 * 144);
    static lv_disp_drv_t Driver; lv_disp_drv_init(&Driver);
    Driver.hor_res = 160; Driver.ver_res = 144; Driver.draw_buf = &DrawBuffer; Driver.flush_cb = Flush;
    lv_disp_drv_register(&Driver);
    lv_obj_t *Screen = lv_scr_act();
    lv_obj_set_style_bg_color(Screen, lv_color_hex(0x111111), 0);
    const RomBrowserDataSource_t Source = {
        .Open = Open, .NameAt = NameAt, .Close = Close, .Start = Start,
        .IsDirectory = IsDirectory, .Enter = Enter, .Parent = Parent, .AtRoot = AtRoot, .FolderPlatform = FolderPlatform, .ArtPath = ArtPath, .VideoPath = ArtPath, .RomPath = ArtPath, .Cheats = CheatMenu,
    };
    RomBrowserUI_RegisterDataSource(&Source);
    OSD_Widget_t Menu = { .Name = "test" };
    assert(MenuMgr_Initialize(&Menu, Screen) == kOSD_Result_Ok);
    MenuTab_t *SystemTab=NULL, *Tabs[kNumTabIDs];
    MenuThemeImages_Register();
    for (int i = 0; i < kNumTabIDs; ++i) {
        MenuTab_t *pTab = calloc(1, sizeof(*pTab));
        static const lv_img_dsc_t *const Frames[kNumTabIDs]={[kTabID_Backups]=&menu_system,[kTabID_Status]=&menu_status,[kTabID_Display]=&menu_display,
            [kTabID_Controls]=&menu_controls,[kTabID_Palette]=&menu_palette,[kTabID_ColorTemp]=&menu_palette_gbc,[kTabID_System]=&menu_system};
        static const uint32_t Accents[kNumTabIDs]={[kTabID_Status]=kMenuAccent_Status,[kTabID_Display]=kMenuAccent_Display,[kTabID_Controls]=kMenuAccent_Controls,
            [kTabID_Palette]=kMenuAccent_Palette,[kTabID_ColorTemp]=kMenuAccent_Palette,[kTabID_System]=kMenuAccent_System};
        const MenuTab_t Template = { .pImageDesc = Frames[i] };
        memcpy(pTab, &Template, sizeof(*pTab));
        Tabs[i]=pTab;
        pTab->Accent = lv_color_hex(Accents[i]);
        if (i == kTabID_System) {
            SystemTab=pTab;
            pTab->Widget.fnDraw = FirmwarePage;
            pTab->Widget.fnOnTransition = Firmware_OnTransition;
            pTab->Widget.fnOnButton = Firmware_OnButton;
        }
        if (i == kTabID_Palette) pTab->fnIsActive = PaletteActive;
        if (i == kTabID_ColorTemp) pTab->fnIsActive = ColorTempActive;
        if (i == kTabID_Backups) {
            pTab->Accent = lv_color_hex(0x66ff66);
            pTab->Widget.fnDraw = RomBrowserUI_Draw;
            pTab->Widget.fnOnTransition = RomBrowserUI_OnTransition;
            pTab->Widget.fnOnButton = RomBrowserUI_OnButton;
        }
        assert(MenuMgr_AddTab(i, pTab) == kOSD_Result_Ok);
    }
    /* Boot into Backups, but do not touch the SD library until the menu opens. */
    MenuVisible = false;
    assert(DrawScreen(&Menu, Screen) == kOSD_Result_Ok);
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL);
    assert(Opens == 0 && Starts == 0);
    MenuVisible = true;
    PCMode = kPCBackupModeState_On;
    assert(DrawScreen(&Menu, Screen) == kOSD_Result_Ok);
    assert(Opens == 0 && Starts == 0);
    assert(Text(Screen, "DISABLE USB TRANSFERS\nIN SYSTEM SETTINGS"));
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL);
    assert(Opens == 0 && Starts == 0);
    PCMode = kPCBackupModeState_Off;
    assert(DrawScreen(&Menu, Screen) == kOSD_Result_Ok);
    assert(Opens == 1 && Starts == 0);
    assert(Text(Screen, "1/7"));
    Snapshot("backups");
    assert(Frame[11 * 160 + 127].full == lv_color_hex(0x80ff00).full);
    Battery_UpdateVoltage(2.7f, kBatteryKind_AA); DrawScreen(&Menu, Screen);
    Snapshot("backups-low-battery");
    assert(Frame[11 * 160 + 127].full == lv_color_hex(0xff0000).full);
    Battery_UpdateVoltage(3.8f, kBatteryKind_AA);
    Battery_SetChargingStatus(true); DrawScreen(&Menu, Screen);
    Snapshot("backups-charging");
    assert(Frame[15 * 160 + 132].full == lv_color_white().full);
    Battery_SetChargingStatus(false); DrawScreen(&Menu, Screen);
    lv_refr_now(NULL);
    for (int Y=42; Y<130; ++Y) assert(Frame[Y*160+11].full == lv_color_hex(0x66ff66).full);
    CheckRows(Screen);
    assert(Text(Screen, "BOMBERMAN") && Text(Screen, "MARIO"));
    assert(lv_obj_get_width(Text(Screen,"BOMBERMAN"))==120);
    assert(lv_obj_has_flag(Text(Screen,"MARIO"),LV_OBJ_FLAG_HIDDEN));
    DrawScreen(&Menu, Screen); assert(Opens == 1);
    Menu.fnOnButton(kButton_Up, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen, "7/7"));
    ClockMs += 1000; DrawScreen(&Menu, Screen);
    lv_obj_t *Long = Text(Screen, "ZELDA AN EXTRA LONG BACKUP FILENAME FOR SCROLLING");
    assert(Long);
    assert(lv_label_get_long_mode(Long) == LV_LABEL_LONG_SCROLL_CIRCULAR);
    Snapshot("backups-scrolled");
    CheckRows(Screen);
    Menu.fnOnButton(kButton_Down, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen, "1/7"));
    CheckRows(Screen);
    Menu.fnOnButton(kButton_Down, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL);
    assert(Starts == 1 && strcmp(StartedName, "Kirby.gb") == 0);
    RomBrowserUI_SetProgress(1, 2); DrawScreen(&Menu, Screen);
    assert(Text(Screen, "LOADING GAME") && Text(Screen, "50%"));
    assert(lv_obj_is_visible(Text(Screen, "KIRBY")));
    lv_obj_t *LoadingPanel = lv_obj_get_parent(Text(Screen, "50%"));
    lv_obj_t *ProgressBar = lv_obj_get_child(LoadingPanel, 2);
    assert(lv_obj_check_type(ProgressBar, &lv_bar_class));
    assert(lv_bar_get_value(ProgressBar) == 50);
    Snapshot("backups-loading");
    RomBrowserUI_SetProgress(3, 2); DrawScreen(&Menu, Screen);
    assert(Text(Screen, "100%") && Text(Screen, "STARTING GAME"));
    assert(lv_bar_get_value(ProgressBar) == 100);
    Snapshot("backups-loading-complete");
    Menu.fnOnButton(kButton_Down, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); assert(Starts == 1);
    assert(RomBrowserUI_SetComplete()); DrawScreen(&Menu, Screen);
    assert(!lv_obj_is_visible(LoadingPanel));
    assert(Text(Screen, "2/7") && Opens == 1);
    Menu.fnOnButton(kButton_Down, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    Long = Text(Screen, "LINKS AWAKENING DX AN EXTRA LONG BACKUP NAME");
    assert(Long && lv_obj_is_visible(Long));
    assert(lv_label_get_long_mode(Long) == LV_LABEL_LONG_SCROLL_CIRCULAR);
    RomBrowserUI_SetProgress(1, 4); DrawScreen(&Menu, Screen);
    assert(lv_obj_is_visible(Long) && Text(Screen, "25%"));
    Snapshot("backups-loading-long-title");
    assert(RomBrowserUI_SetComplete()); DrawScreen(&Menu, Screen);
    Menu.fnOnButton(kButton_Up, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    CompleteImmediately = true;
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen, "2/7")); CompleteImmediately = false;
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL);
    Menu.fnOnButton(kButton_Left, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Closes == 1 && !RomBrowserUI_SetComplete());
    assert(Text(Screen, "1.0.0 (4.2)") && !Text(Screen, "SYSTEM    INFO"));
    Snapshot("firmware");
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen, "MCU:") && Text(Screen, "FPGA:"));
    Menu.fnOnButton(kButton_Right, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    StartResult = ESP_FAIL;
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen, "COULD NOT LOAD\nESP_FAIL"));
    StartResult = ESP_OK; Count = 0;
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen, "NO GAMES\nON SD CARD"));
    OpenResult = ESP_FAIL;
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen, "COULD NOT READ SD CARD"));
    OpenResult = ESP_ERR_NOT_FOUND;
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen, "NO SD CARD INSTALLED"));
    OpenResult = ESP_ERR_TIMEOUT;
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen, "SD CARD NOT RESPONDING"));
    OpenResult = ESP_OK; Count = 7;
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen, "1/7"));
    PCMode = kPCBackupModeState_On;
    const int PreviousStarts = Starts;
    DrawScreen(&Menu, Screen);
    assert(Text(Screen, "DISABLE USB TRANSFERS\nIN SYSTEM SETTINGS"));
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Starts == PreviousStarts);
    assert(Text(Screen, "DISABLE USB TRANSFERS\nIN SYSTEM SETTINGS"));
    Snapshot("backups-disable-magician");
    PCMode = kPCBackupModeState_Off;
    DrawScreen(&Menu, Screen);
    assert(Text(Screen, "1/7"));
    Menu.fnOnTransition(NULL);
    FolderFixture = true;
    DrawScreen(&Menu, Screen);
    const int FolderStarts = Starts, FolderOpens = Opens;
    Menu.fnOnButton(kButton_B, kButtonState_Pressed, NULL);
    assert(Depth == 0 && Opens == FolderOpens);
    Menu.fnOnButton(kButton_Down, kButtonState_Pressed, NULL);
    DrawScreen(&Menu, Screen);
    Snapshot("backups-folders");
    FixturePlatform = kRomPlatformGB;
    /* Force a selection redraw, as a real directory change does. */
    Menu.fnOnButton(kButton_Up, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    Menu.fnOnButton(kButton_Down, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    Snapshot("backups-gb-folder");
    assert(Text(Screen, Depth ? "GAME BOY COLOR" : "GAME BOY"));
    FixturePlatform = kRomPlatformGBC;

    assert(Text(Screen, "JAPAN.V1"));
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    ClockMs += 1000; DrawScreen(&Menu, Screen);
    assert(Depth == 1 && Starts == FolderStarts && Text(Screen, "EMPTY.FOLDER"));
    Snapshot("backups-inside-folder");
    assert(Text(Screen, Depth ? "GAME BOY COLOR" : "GAME BOY"));
    FixturePlatform = kRomPlatformUnknown;
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Depth == 2 && Text(Screen, "EMPTY FOLDER"));
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Depth == 2);
    Menu.fnOnButton(kButton_B, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Depth == 1 && Text(Screen, "1/2"));
    Menu.fnOnButton(kButton_Down, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Starts == FolderStarts + 1 && !strcmp(StartedName, "Pokemon.gbc"));
    Menu.fnOnButton(kButton_B, kButtonState_Pressed, NULL);
    assert(Depth == 1);
    assert(RomBrowserUI_SetComplete()); DrawScreen(&Menu, Screen);
    assert(Text(Screen, "2/2"));
    PCMode = kPCBackupModeState_On;
    Menu.fnOnButton(kButton_B, kButtonState_Pressed, NULL);
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL);
    assert(Depth == 1 && Starts == FolderStarts + 1);
    PCMode = kPCBackupModeState_Off;
    Menu.fnOnButton(kButton_B, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Depth == 0 && Text(Screen, "2/2"));
    OpenResult = ESP_ERR_NOT_FOUND;
    Menu.fnOnButton(kButton_A, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Depth == 1 && Text(Screen, "NO SD CARD INSTALLED"));
    OpenResult = ESP_OK;
    Menu.fnOnButton(kButton_B, kButtonState_Pressed, NULL); DrawScreen(&Menu, Screen);
    assert(Depth == 0 && Text(Screen, "2/2"));
    assert(Starts == FolderStarts + 1 && !Text(Screen, "B: BACK"));
    Menu.fnOnTransition(NULL);
    /* Two system logos own Left/Right only while the picker is focused. */
    FolderFixture=false; SystemFixture=true; HeldBits=0;
    DrawScreen(&Menu, Screen);
    assert(Text(Screen,"GAMES") && SystemTile(Screen,0) && SystemTile(Screen,1));
    const int PickerStarts=Starts;
    Menu.fnOnButton(kButton_Left,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    Snapshot("systems-game-boy");
    assert(kTabID_Backups == kTabID_First);
    assert(RomBrowserUI_HasPickerFocus());
    assert(Frame[8*160+24].full == lv_color_hex(0x666666).full);
    assert(Frame[22*160+24].full == lv_color_hex(0x66ff66).full);
    Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    Snapshot("games-tab-focus");
    assert(!RomBrowserUI_HasPickerFocus());
    assert(Frame[8*160+24].full == lv_color_hex(0x66ff66).full);
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    Snapshot("games-picker-focus");
    assert(RomBrowserUI_HasPickerFocus());
    assert(Frame[8*160+24].full == lv_color_hex(0x666666).full);
    assert(lv_obj_get_style_border_color(SystemTile(Screen,0),0).full==lv_color_hex(0x66ff66).full);
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    assert(Depth==1 && SystemIndex==1 && Text(Screen,"GAME BOY") && Text(Screen,"S-Z"));
    Snapshot("folders-game-boy");
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    assert(Depth==0 && Text(Screen,"GAMES"));
    Menu.fnOnButton(kButton_Right,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    Snapshot("systems-game-boy-color");
    assert(lv_obj_get_style_border_color(SystemTile(Screen,1),0).full==lv_color_hex(0x66ff66).full);
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    assert(Depth==1 && SystemIndex==0 && Text(Screen,"GAME BOY COLOR"));
    for(unsigned I=0;I<3;++I) { Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen); }
    assert(Text(Screen,"4/4")); Snapshot("folders-game-boy-color");
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen,"<>:TABS A:CHOOSE"));
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    assert(Depth==0 && Text(Screen,"UP/DN:CHOOSE A:OPEN"));
    Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    assert(Depth==0 && Text(Screen,"UP/DN:CHOOSE A:OPEN"));
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    Menu.fnOnButton(kButton_Left,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    assert(!Text(Screen,"GAMES")); /* back to the global tabs */
    Menu.fnOnButton(kButton_Right,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen,"GAMES") && Text(Screen,"UP/DN:CHOOSE A:OPEN") && Starts==PickerStarts);
    ThreeSystems=true;
    Menu.fnOnTransition(NULL); DrawScreen(&Menu,Screen);
    assert(SystemTile(Screen,2));
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    Snapshot("systems-game-gear");
    assert(lv_obj_get_style_border_color(SystemTile(Screen,2),0).full==lv_color_hex(0x66ff66).full);
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    assert(Depth==1 && SystemIndex==2 && Text(Screen,"GAME GEAR"));
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    ThreeSystems=false;
    Menu.fnOnTransition(NULL); DrawScreen(&Menu,Screen);
    /* The four systems without a cart: Atari Lynx is the fourth tile. */
    FourSystems=true;
    Menu.fnOnTransition(NULL); DrawScreen(&Menu,Screen);
    assert(VisibleText(Screen,"ATARI LYNX") && !VisibleText(Screen,"CARTRIDGE"));
    for(unsigned I=0;I<3;++I) { Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen); }
    Snapshot("systems-lynx");
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    assert(Depth==1 && Text(Screen,"ATARI LYNX"));
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    FourSystems=false;
    /* All four systems plus the cart folder: five tiles with full names,
     * sorted by system although the catalog lists the cart folder first. */
    FiveSystems=true;
    Menu.fnOnTransition(NULL); DrawScreen(&Menu,Screen);
    assert(Text(Screen,"GAMES") && Text(Screen,"GAME BOY") && Text(Screen,"GAME BOY COLOR") &&
           Text(Screen,"GAME GEAR") && Text(Screen,"ATARI LYNX") && Text(Screen,"CARTRIDGE"));
    for(unsigned I=0;I<5;++I) { Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen); }
    Snapshot("systems-cartridge");
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    assert(Depth==1 && SystemIndex==0 && Text(Screen,"CARTRIDGE"));
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    FiveSystems=false;
    /* Five systems plus the cart folder: six tiles, five shown at a time,
     * scrolling with the selection (Master System after Game Gear). */
    SixSystems=true;
    Menu.fnOnTransition(NULL); DrawScreen(&Menu,Screen);
    /* The catalog lists the cart folder first, so it starts selected. */
    assert(VisibleText(Screen,"CARTRIDGE") && VisibleText(Screen,"MASTER SYSTEM") && !VisibleText(Screen,"GAME BOY"));
    Snapshot("systems-six-cartridge");
    for(unsigned I=0;I<2;++I) { Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen); }
    Snapshot("systems-master-system");
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    assert(Depth==1 && SystemIndex==2 && Text(Screen,"MASTER SYSTEM"));
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    for(unsigned I=0;I<3;++I) { Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen); }
    Snapshot("systems-six-game-boy");
    assert(VisibleText(Screen,"GAME BOY") && !VisibleText(Screen,"CARTRIDGE"));
    SixSystems=false;
    /* Every system folder (SG-1000 included) plus the cart folder: eight tiles,
     * SG-1000 right after Atari Lynx and before Cartridge. */
    EightSystems=true;
    Menu.fnOnTransition(NULL); DrawScreen(&Menu,Screen);
    assert(VisibleText(Screen,"CARTRIDGE") && VisibleText(Screen,"SG-1000") && !VisibleText(Screen,"GAME BOY"));
    Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    Snapshot("systems-sg-1000");
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    assert(Depth==1 && SystemIndex==1 && Text(Screen,"SG-1000"));
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    for(unsigned I=0;I<7;++I) { Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen); }
    assert(VisibleText(Screen,"GAME BOY") && !VisibleText(Screen,"SG-1000"));
    EightSystems=false;
    /* A loose file at the root (e.g. a cart backup) turns the tiles into a
     * list; system folders still read as full names, never GB/GBC/GG. */
    StrayFile=true;
    Menu.fnOnTransition(NULL); DrawScreen(&Menu,Screen);
    Snapshot("systems-stray-file-list");
    assert(!Text(Screen,"GB") && !Text(Screen,"GBC") && !Text(Screen,"GG"));
    StrayFile=false;
    Menu.fnOnTransition(NULL); DrawScreen(&Menu,Screen);
    RecentFixture=true;
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    Snapshot("folders-recent-first");
    assert(Depth==1 && Text(Screen,"RECENT") && Text(Screen,"0-F") && Text(Screen,"1/5"));
    for(unsigned I=0;I<4;++I) { Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen); }
    assert(Text(Screen,"5/5") && Text(Screen,"S-Z")); Snapshot("folders-recent-last-range");
    Menu.fnOnTransition(NULL); SystemFixture=false; RecentFixture=false;
    /* Drive the production UI against delayed background jobs and art results. */
    FolderFixture=false; Count=7; HeldBits=0; ClockMs=0;
    const RomBrowserAsync_t Async={.Begin=BeginAsync,.Poll=PollAsync,.Cancel=CancelAsync,
        .RequestArt=RequestArt,.CopyArt=CopyArt,.RequestVideo=RequestVideo,.CopyVideo=CopyVideo,.RequestBadge=RequestBadge,.CopyBadge=CopyBadge};
    RomBrowserUI_RegisterAsync(&Async);
    DrawScreen(&Menu, Screen); assert(Text(Screen,"READING LIBRARY...") && AsyncBegins==1);
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); assert(AsyncBegins==1);
    JobReady=true; DrawScreen(&Menu, Screen); assert(Text(Screen,"1/7"));
    assert(lv_obj_has_flag(Text(Screen,"NO COVER"), LV_OBJ_FLAG_HIDDEN));
    assert(ClockMs==0 && ArtRequested && ArtRequests==1); /* initial selection: no timer wait */
    ArtReady=true; DrawScreen(&Menu, Screen); Snapshot("backups-color-cover");
    lv_obj_t *Lamp=BadgeObject(Screen); assert(Lamp && BadgeRequested && !lv_obj_is_visible(Lamp));
    lv_color_t Unbadged[128*92];
    for(unsigned Y=0;Y<92;++Y) memcpy(Unbadged+Y*128,Frame+(44+Y)*160+16,128*sizeof(lv_color_t));
    BadgeValue=(CheatBadge_t){true,false}; BadgeReady=true; DrawScreen(&Menu,Screen);
    assert(lv_obj_is_visible(Lamp)); Snapshot("genie-available");
    lv_area_t LampBounds; lv_obj_get_coords(Lamp,&LampBounds);
    assert(LampBounds.x1==128 && LampBounds.x2==143 && LampBounds.y1==25 && LampBounds.y2==40);
    assert(lv_obj_get_width(Text(Screen,"BOMBERMAN"))==104);
    for(unsigned Y=0;Y<92;++Y) assert(!memcmp(Unbadged+Y*128,Frame+(44+Y)*160+16,128*sizeof(lv_color_t)));
    assert(Frame[34*160+131].full!=lv_color_hex(0xffcd48).full);
    BadgeValue.Enabled=true; BadgeReady=true; DrawScreen(&Menu,Screen);
    assert(lv_obj_is_visible(Lamp)); Snapshot("genie-selected");
    assert(Frame[34*160+131].full==lv_color_hex(0xffcd48).full);
    for(unsigned Y=0;Y<92;++Y) assert(!memcmp(Unbadged+Y*128,Frame+(44+Y)*160+16,128*sizeof(lv_color_t)));
    assert(Frame[44*160+16].full==0xf800 && Frame[44*160+40].full==0x07e0 && Frame[44*160+64].full==0x001f);
    /* A padded cover docks inside the lower-right border without changing
     * any image content, and returns to the title for a full-width cover. */
    ArtMargin=true; ArtReady=true; DrawScreen(&Menu,Screen); Snapshot("genie-cover-inside");
    lv_obj_get_coords(Lamp,&LampBounds);
    assert(LampBounds.x1==132 && LampBounds.x2==147 && LampBounds.y1==119 && LampBounds.y2==134);
    assert(lv_obj_get_width(Text(Screen,"BOMBERMAN"))==120);
    for(unsigned Y=0;Y<92;++Y) for(unsigned X=0;X<115;++X)
        assert(Frame[(44+Y)*160+16+X].full==Unbadged[Y*128+X].full);
    assert(Frame[128*160+135].full==lv_color_hex(0xffcd48).full);
    ArtMargin=false; ArtReady=true; DrawScreen(&Menu,Screen);
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen,"2/7") && ArtRequested && ArtRequests==2 && ClockMs==0);
    assert(!lv_obj_is_visible(Lamp));
    Snapshot("backups-pending-cover");
    assert(lv_obj_has_flag(Text(Screen,"NO COVER"), LV_OBJ_FLAG_HIDDEN));
    assert(Frame[44*160+16].full==0xf800); /* taps retain unobscured media */
    lv_obj_t *List = OverlayList(Screen); assert(List && !lv_obj_is_visible(List));
    DrawScreen(&Menu, Screen); assert(ArtRequests==2); /* don't repeat a pending request */
    Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen,"1/7") && ArtRequests==3);
    ClockMs=160;
    HeldBits=kButtonBits_Down;
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    assert(Text(Screen,"2/7") && ArtRequested && ArtRequests==4);
    assert(!lv_obj_is_visible(List));
    ClockMs=509; DrawScreen(&Menu,Screen); assert(!lv_obj_is_visible(List) && Text(Screen,"2/7"));
    ClockMs=510; DrawScreen(&Menu,Screen); assert(lv_obj_is_visible(List) && Text(Screen,"3/7"));
    assert(lv_obj_get_style_opa(List,0)==LV_OPA_COVER);
    unsigned Visible=0;
    for(unsigned I=1;I<lv_obj_get_child_cnt(List);++I) Visible+=lv_obj_is_visible(lv_obj_get_child(List,I));
    assert(Visible==5 && lv_obj_get_height(lv_obj_get_child(List,3))==10);
    assert(lv_obj_get_style_text_color(lv_obj_get_child(List,3),0).full==lv_color_black().full);
    for(ClockMs=530;ClockMs<=1380;ClockMs+=20) DrawScreen(&Menu, Screen);
    assert(!ArtRequested); /* fast tier cancels queued slow art, including at the endpoint */
    const unsigned BeforeFast = ArtRequests;
    for(;ClockMs<=1500;ClockMs+=20) DrawScreen(&Menu, Screen);
    assert(ArtRequests==BeforeFast && !ArtRequested);
    assert(Text(Screen,"7/7"));
    assert(lv_obj_is_visible(List));
    Snapshot("backups-fast-list");
    assert(Frame[44*160+16].full>0 && Frame[44*160+16].full<0xf800);
    HeldBits=0; DrawScreen(&Menu, Screen);
    assert(ArtRequested && ArtRequests==BeforeFast+1 && lv_obj_is_visible(List));
    ArtReady=true; DrawScreen(&Menu, Screen); /* artwork must not dismiss the list early */
    assert(Text(Screen,"7/7") && lv_obj_is_visible(List));
    ClockMs+=10000; DrawScreen(&Menu,Screen);
    assert(lv_obj_is_visible(List) && lv_obj_get_style_opa(List,0)==LV_OPA_COVER);
    assert(Text(Screen,"<>:A-Z A:PREVIEW") && !VideoRequested);
    /* Halcyon: Left/Right jump letters in a game folder instead of switching tabs;
     * at the library root they still switch tabs. */
    assert(!RomBrowserUI_HandleHorizontal(kButton_Left,kButtonState_Pressed));
    Depth=1;
    assert(RomBrowserUI_HandleHorizontal(kButton_Left,kButtonState_Pressed));
    DrawScreen(&Menu,Screen); assert(Text(Screen,"5/7"));   /* Z -> first P */
    assert(RomBrowserUI_HandleHorizontal(kButton_Left,kButtonState_None));
    assert(RomBrowserUI_HandleHorizontal(kButton_Left,kButtonState_Pressed));
    DrawScreen(&Menu,Screen); assert(Text(Screen,"4/7"));   /* P -> M */
    assert(RomBrowserUI_HandleHorizontal(kButton_Right,kButtonState_Pressed));
    assert(RomBrowserUI_HandleHorizontal(kButton_Right,kButtonState_Pressed));
    DrawScreen(&Menu,Screen); assert(Text(Screen,"7/7"));   /* M -> P -> Z */
    Depth=0; ClockMs+=10000; DrawScreen(&Menu,Screen);
    const unsigned BeforePreview=AsyncBegins;
    Menu.fnOnButton(kButton_Select,kButtonState_Pressed,NULL); /* accept preview first */
    assert(AsyncBegins==BeforePreview);
    Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL);
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
    DrawScreen(&Menu,Screen);
    assert(AsyncBegins==BeforePreview && !lv_obj_is_visible(List) && Text(Screen,"7/7"));
    Snapshot("backups-confirmed-preview");
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
    assert(AsyncAction==kRomActionStart && AsyncIndex==6); /* second A launches the displayed game */
    AsyncError=ESP_FAIL; JobReady=true; DrawScreen(&Menu, Screen);
    assert(Text(Screen,"COULD NOT LOAD\nESP_FAIL"));
    RomBrowserUI_SetErrorText("GAME IS 8 MB\nSD LIMIT IS 4 MB"); DrawScreen(&Menu, Screen);
    assert(Text(Screen,"COULD NOT LOAD\nGAME IS 8 MB\nSD LIMIT IS 4 MB"));
    Snapshot("load-too-big");
    AsyncError=ESP_OK; Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
    JobReady=true; DrawScreen(&Menu, Screen);
    MenuVisible=false; HeldBits=kButtonBits_Down; DrawScreen(&Menu, Screen); assert(AsyncCancels>0);
    MenuVisible=true; DrawScreen(&Menu, Screen); JobReady=true; DrawScreen(&Menu, Screen);
    ClockMs+=1000; DrawScreen(&Menu, Screen); assert(Text(Screen,"1/7")); /* held across reopen */
    HeldBits=0; DrawScreen(&Menu, Screen);
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen); assert(Text(Screen,"2/7"));
    /* Release one millisecond after a fast selection change: no 150 ms delay.
     * A stalled frame keeps this small fixture away from its endpoint. */
    Menu.fnOnTransition(NULL); HeldBits=0; ClockMs=3000;
    DrawScreen(&Menu, Screen); JobReady=true; DrawScreen(&Menu, Screen);
    HeldBits=kButtonBits_Down; Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    ClockMs=4200; DrawScreen(&Menu, Screen); assert(Text(Screen,"2/7") && !ArtRequested);
    ClockMs=4280; DrawScreen(&Menu, Screen); assert(Text(Screen,"3/7") && !ArtRequested);
    const unsigned BeforeRelease=ArtRequests;
    ClockMs=4281; HeldBits=0; DrawScreen(&Menu, Screen);
    assert(ArtRequested && ArtRequests==BeforeRelease+1);
    List=OverlayList(Screen); assert(List && lv_obj_is_visible(List));
    ArtMissing=true; ArtReady=true; DrawScreen(&Menu, Screen);
    assert(lv_obj_has_flag(Text(Screen,"NO COVER"),LV_OBJ_FLAG_HIDDEN));
    ArtMissing=false;
    /* Slow/missing responses cannot dismiss the selector. A is required. */
    HeldBits=kButtonBits_Down; Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    ClockMs=5481; DrawScreen(&Menu, Screen);
    ClockMs=5482; HeldBits=0; DrawScreen(&Menu, Screen);
    assert(lv_obj_is_visible(List));
    ClockMs=5831; DrawScreen(&Menu, Screen); assert(lv_obj_get_style_opa(List,0)==LV_OPA_COVER);
    ClockMs=5906; DrawScreen(&Menu, Screen);
    assert(lv_obj_get_style_opa(List,0)==LV_OPA_COVER);
    ClockMs=5981; DrawScreen(&Menu, Screen); assert(lv_obj_is_visible(List));
    ArtReady=true; DrawScreen(&Menu, Screen); assert(ArtRequests==BeforeRelease+3);
    ClockMs=9000; DrawScreen(&Menu,Screen); assert(lv_obj_is_visible(List) && !VideoRequested);
    Snapshot("backups-selector-pinned");
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    assert(!lv_obj_is_visible(List) && !VideoRequested);
    /* Cover dwell, video frame updates, stream failure fallback and cancellation. */
    Menu.fnOnTransition(NULL); HeldBits=0; ClockMs=10000;
    DrawScreen(&Menu, Screen); JobReady=true; DrawScreen(&Menu, Screen);
    ArtReady=true; DrawScreen(&Menu, Screen);
    const unsigned BeforeVideo=VideoRequests;
    ClockMs=10999; DrawScreen(&Menu, Screen); assert(VideoRequests==BeforeVideo);
    ClockMs=11000; DrawScreen(&Menu, Screen); assert(VideoRequests==BeforeVideo);
    ClockMs=11499; DrawScreen(&Menu, Screen); assert(VideoRequests==BeforeVideo);
    ClockMs=11500; DrawScreen(&Menu, Screen); assert(VideoRequests==BeforeVideo+1);
    VideoReady=true; DrawScreen(&Menu, Screen); Snapshot("backups-video");
    BadgeValue=(CheatBadge_t){true,true}; BadgeReady=true; DrawScreen(&Menu,Screen);
    Lamp=BadgeObject(Screen); assert(Lamp && lv_obj_is_visible(Lamp)); Snapshot("genie-video");
    for(unsigned Y=44;Y<136;++Y) for(unsigned X=16;X<144;++X) assert(Frame[Y*160+X].full==0xffff);
    assert(Frame[44*160+16].full==0xffff);
    /* New playback may use padding; a later edge pixel forces a safe title
     * dock immediately, and black margins returning cannot cause jitter. */
    VideoMissing=true; VideoReady=true; DrawScreen(&Menu,Screen);
    VideoMissing=false; VideoMargin=true; VideoReady=true; DrawScreen(&Menu,Screen);
    Snapshot("genie-video-inside"); lv_obj_get_coords(Lamp,&LampBounds);
    assert(LampBounds.x1==132 && LampBounds.y1==119);
    for(unsigned Y=44;Y<136;++Y) for(unsigned X=16;X<131;++X) assert(Frame[Y*160+X].full==0xffff);
    VideoEdgePixel=true; VideoReady=true; DrawScreen(&Menu,Screen); Snapshot("genie-video-edge");
    lv_obj_get_coords(Lamp,&LampBounds); assert(LampBounds.x1==128 && LampBounds.y1==25);
    assert(Frame[135*160+143].full==1);
    VideoEdgePixel=false; VideoReady=true; DrawScreen(&Menu,Screen);
    lv_obj_get_coords(Lamp,&LampBounds); assert(LampBounds.y1==25);
    VideoMargin=false;
    VideoMissing=true; VideoReady=true; DrawScreen(&Menu, Screen); assert(ArtRequested);
    ArtReady=true; DrawScreen(&Menu, Screen); ClockMs+=2000; DrawScreen(&Menu, Screen);
    assert(VideoRequests==BeforeVideo+1); /* failed clips do not repeatedly retry */
    VideoMissing=false;
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    assert(!VideoRequested); /* selection cancels before another frame is consumed */
    List=OverlayList(Screen); assert(!lv_obj_is_visible(List));
    ArtReady=true; DrawScreen(&Menu, Screen);
    const uint64_t TapAt=ClockMs;
    ClockMs=TapAt+1499; DrawScreen(&Menu, Screen); assert(!VideoRequested);
    ClockMs=TapAt+1500; DrawScreen(&Menu, Screen); assert(VideoRequested);
    VideoReady=true; DrawScreen(&Menu, Screen);
    /* Short held presses and rapid taps never summon the list. */
    HeldBits=kButtonBits_Up; Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    assert(!lv_obj_is_visible(List));
    ClockMs+=349; DrawScreen(&Menu, Screen); assert(!lv_obj_is_visible(List));
    HeldBits=0; DrawScreen(&Menu, Screen); assert(!lv_obj_is_visible(List));
    for(unsigned I=0;I<4;++I) {
        Menu.fnOnButton(I%2?kButton_Up:kButton_Down,kButtonState_Pressed,NULL);
        DrawScreen(&Menu, Screen); assert(!lv_obj_is_visible(List)); ClockMs+=50;
    }
    /* A sustained hold displays five rows over the frozen video frame. */
    HeldBits=kButtonBits_Down; Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    ClockMs+=350; DrawScreen(&Menu, Screen); assert(lv_obj_is_visible(List));
    Snapshot("backups-list-frozen-video");
    assert(Frame[44*160+16].full>0 && Frame[44*160+16].full<0xffff);
    HeldBits=0; DrawScreen(&Menu, Screen);
    ClockMs+=425; DrawScreen(&Menu, Screen); assert(lv_obj_get_style_opa(List,0)==LV_OPA_COVER);
    Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
    assert(lv_obj_is_visible(List)); /* taps fine-tune the pinned selector */
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    assert(!lv_obj_is_visible(List));
    Menu.fnOnTransition(NULL);
    lv_refr_now(NULL);
    /* Select routes to cheats without launching; toggles are per option and B
     * returns to the same game. Long descriptions use the existing marquee. */
    RomBrowserUI_RegisterAsync(NULL);
    DrawScreen(&Menu,Screen);
    unsigned BeforeCheatStarts=Starts;
    Button_ResetAll(); Button_Update(1u<<kButton_Select);
    const ButtonState_t PhysicalSelect=Button_GetState(kButton_Select);
    assert(PhysicalSelect==kButtonState_Pressed);
    Menu.fnOnButton(kButton_Select,PhysicalSelect,NULL); DrawScreen(&Menu,Screen);
    assert(Text(Screen,"CHEATS") && Text(Screen,"DISABLE ALL") && Starts==BeforeCheatStarts);
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    assert(CheatEnabled[1] && Text(Screen,"1 ON - NEXT LAUNCH")); Snapshot("cheats-enabled");
    Menu.fnOnButton(kButton_Left,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen); assert(Text(Screen,"CHEATS"));
    CheatError=ESP_ERR_INVALID_STATE;
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    assert(Text(Screen,"CONFLICTING CHEATS\nTURN OTHER OPTIONS OFF")); Snapshot("cheats-conflict");
    CheatError=ESP_OK; Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    assert(Text(Screen,"1 ON - NEXT LAUNCH"));
    Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    assert(!CheatEnabled[1] && Text(Screen,"0 ON - NEXT LAUNCH"));
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    CheatError=ESP_ERR_NOT_FOUND;
    Menu.fnOnButton(kButton_Select,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    assert(Text(Screen,"NO CHEATS\nFOR THIS GAME")); Snapshot("cheats-unavailable");
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    CheatError=ESP_OK; assert(Starts==BeforeCheatStarts);
    {   /* Halcyon: Start opens find & filter in a game folder; nothing at the root. */
        RomBrowserDataSource_t Viewing=Source;
        Viewing.SetView=SetViewFixture; Viewing.IsFavorite=IsFavoriteFixture; Viewing.ToggleFavorite=ToggleFavoriteFixture;
        RomBrowserUI_RegisterDataSource(&Viewing);
        Menu.fnOnButton(kButton_Start,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(!VisibleText(Screen,"FIND & FILTER"));                /* fixture is at the root */
        Depth=1;
        Menu.fnOnButton(kButton_Start,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(Text(Screen,"FIND & FILTER") && Text(Screen,"SEARCH") && Text(Screen,"<ALL>") && Text(Screen,"7 GAMES"));
        Snapshot("halcyon-options");
        Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(LastFilter==kRomFilterFavorites && Text(Screen,"<FAVOURITES>") && Text(Screen,"1 GAME"));
        assert(RomBrowserUI_HandleHorizontal(kButton_Right,kButtonState_Pressed)); DrawScreen(&Menu,Screen);
        assert(LastFilter==kRomFilterSaves && Text(Screen,"<HAS SAVES>"));
        assert(RomBrowserUI_HandleHorizontal(kButton_Left,kButtonState_Pressed));
        assert(RomBrowserUI_HandleHorizontal(kButton_Left,kButtonState_Pressed)); DrawScreen(&Menu,Screen);
        assert(LastFilter==kRomFilterAll && Text(Screen,"<ALL>"));
        /* SHOW also offers TRANSLATED and UNLICENSED (Left wraps to the last one). */
        assert(RomBrowserUI_HandleHorizontal(kButton_Left,kButtonState_Pressed)); DrawScreen(&Menu,Screen);
        assert(LastFilter==kRomFilterUnlicensed && Text(Screen,"<UNLICENSED>"));
        assert(RomBrowserUI_HandleHorizontal(kButton_Left,kButtonState_Pressed)); DrawScreen(&Menu,Screen);
        assert(LastFilter==kRomFilterTranslations && Text(Screen,"<TRANSLATED>"));
        assert(RomBrowserUI_HandleHorizontal(kButton_Right,kButtonState_Pressed));
        assert(RomBrowserUI_HandleHorizontal(kButton_Right,kButtonState_Pressed)); DrawScreen(&Menu,Screen);
        assert(LastFilter==kRomFilterAll);
        /* SORT: name, last played, most played; the filter and query go along. */
        Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(Text(Screen,"SORT") && Text(Screen,"<NAME>"));
        const unsigned ViewsBeforeSort=Views;
        assert(RomBrowserUI_HandleHorizontal(kButton_Right,kButtonState_Pressed)); DrawScreen(&Menu,Screen);
        assert(LastSort==kRomSortLast && Views==ViewsBeforeSort+1 && Text(Screen,"<LAST PLAYED>"));
        Snapshot("halcyon-sort");
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(LastSort==kRomSortMost && Text(Screen,"<MOST PLAYED>"));
        assert(RomBrowserUI_HandleHorizontal(kButton_Right,kButtonState_Pressed)); DrawScreen(&Menu,Screen);
        assert(LastSort==kRomSortName && LastFilter==kRomFilterAll);
        Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(Text(Screen,"OFF"));
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(Toggles==1 && Text(Screen,"ON"));
        Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL);
        Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL);
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(Text(Screen,"SEARCH") && Text(Screen,"_") && VisibleText(Screen,"K L M N O P Q R S T"));
        Snapshot("halcyon-search");
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);                       /* A */
        assert(RomBrowserUI_HandleHorizontal(kButton_Right,kButtonState_Pressed));
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);   /* B */
        assert(!strcmp(LastQuery,"AB") && Text(Screen,"AB_") && Text(Screen,"2 GAMES"));
        /* Out of memory: the letter stays on screen with the reason, the list goes back
         * to the whole folder, and deleting the letter searches again. */
        ViewOutOfMemory=true;
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);   /* B again */
        assert(Text(Screen,"ABB_") && Text(Screen,"NOT ENOUGH MEMORY") && !LastQuery[0]);
        ViewOutOfMemory=false;
        Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(!strcmp(LastQuery,"AB") && Text(Screen,"AB_") && Text(Screen,"2 GAMES"));
        /* Up wraps to the bottom row; Left wraps past the first key onto OK (one stop, two keys wide). */
        Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL);
        assert(RomBrowserUI_HandleHorizontal(kButton_Left,kButtonState_Pressed));
        assert(RomBrowserUI_HandleHorizontal(kButton_Left,kButtonState_Pressed));
        assert(RomBrowserUI_HandleHorizontal(kButton_Left,kButtonState_Pressed));
        assert(RomBrowserUI_HandleHorizontal(kButton_Left,kButtonState_Pressed));  /* 5 -> 4 -> OK -> < -> _ */
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); assert(!strcmp(LastQuery,"AB "));
        assert(RomBrowserUI_HandleHorizontal(kButton_Right,kButtonState_Pressed));
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); assert(!strcmp(LastQuery,"AB"));   /* < deletes */
        Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); assert(!strcmp(LastQuery,"A"));
        Menu.fnOnButton(kButton_Start,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(!VisibleText(Screen,"FIND & FILTER") && (Text(Screen,"1/2") || Text(Screen,"2/2")));  /* list shows the 2 matches */
        Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); ClockMs+=400; DrawScreen(&Menu,Screen); Snapshot("halcyon-filtered-list");
        /* Sorted list: the hint names the sort; CLEAR ALL resets it with the search. */
        Menu.fnOnButton(kButton_Start,kButtonState_Pressed,NULL);
        for (unsigned I=0;I<2;++I) Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);
        assert(RomBrowserUI_HandleHorizontal(kButton_Left,kButtonState_Pressed)); assert(LastSort==kRomSortMost);
        Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL);
        for (unsigned I=0;I<8;++I) { ClockMs+=1000; DrawScreen(&Menu,Screen); if (Text(Screen,"FIND: A")) break; }
        assert(Text(Screen,"FIND: A"));   /* the query outranks the sort in the hint */
        Menu.fnOnButton(kButton_Start,kButtonState_Pressed,NULL);
        for (unsigned I=0;I<4;++I) Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(LastFilter==kRomFilterAll && LastSort==kRomSortName && !LastQuery[0] && !VisibleText(Screen,"FIND & FILTER"));
        Depth=0; FavIndex=(size_t)-1;
        RomBrowserUI_RegisterDataSource(&Source);
    }
    Menu.fnOnTransition(NULL);
    RomBrowserUI_RegisterAsync(&Async);
    DrawScreen(&Menu,Screen); JobReady=true; DrawScreen(&Menu,Screen);
    Menu.fnOnButton(kButton_Select,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    assert(AsyncAction==kRomActionCheatsOpen && Text(Screen,"READING CHEATS..."));
    JobReady=true; DrawScreen(&Menu,Screen); assert(Text(Screen,"DISABLE ALL"));
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    assert(AsyncAction==kRomActionCheatsView && AsyncIndex==1);
    JobReady=true; DrawScreen(&Menu,Screen);
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
    Menu.fnOnTransition(NULL);
    /* GAME LIST: LIST ONLY. The list is up without scrolling, no cover or clip is read,
     * Select opens cheats from the list and A starts the game straight away. */
    TestListOnly=true;
    { const unsigned BeforeListOnlyArt=ArtRequests;
      DrawScreen(&Menu,Screen); JobReady=true; DrawScreen(&Menu,Screen);
      ClockMs+=3000; DrawScreen(&Menu,Screen);
      lv_obj_t *OnlyList=OverlayList(Screen); assert(OnlyList && lv_obj_is_visible(OnlyList));
      assert(Text(Screen,"<>:A-Z A:PLAY") && ArtRequests==BeforeListOnlyArt && !VideoRequested);
      Snapshot("backups-list-only");
      Menu.fnOnButton(kButton_Select,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
      assert(AsyncAction==kRomActionCheatsOpen);
      JobReady=true; DrawScreen(&Menu,Screen);
      Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
      Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
      assert(lv_obj_is_visible(OverlayList(Screen)) && ArtRequests==BeforeListOnlyArt);
      Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
      assert(AsyncAction==kRomActionStart); /* no preview step */
      JobReady=true; DrawScreen(&Menu,Screen); }
    Menu.fnOnTransition(NULL); TestListOnly=false;
    lv_mem_monitor_t BeforeCycles, AfterCycles;
    lv_mem_monitor(&BeforeCycles);
    for (unsigned Cycle=0; Cycle<100; ++Cycle) {
        DrawScreen(&Menu, Screen); JobReady=true; DrawScreen(&Menu, Screen);
        ArtReady=true; DrawScreen(&Menu, Screen);
        HeldBits=kButtonBits_Down; Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu, Screen);
        ClockMs+=350; DrawScreen(&Menu, Screen);
        HeldBits=0; DrawScreen(&Menu, Screen);
        ClockMs+=425; DrawScreen(&Menu, Screen); /* close with the selector pinned */
        lv_refr_now(NULL);
        Menu.fnOnTransition(NULL);
        lv_refr_now(NULL);
    }
    lv_mem_monitor(&AfterCycles);
    assert(AfterCycles.free_size==BeforeCycles.free_size);
    RomBrowserUI_RegisterAsync(NULL);
    lv_obj_t *Background = lv_img_create(Screen);
    lv_img_set_src(Background, &menu_system);
    lv_obj_set_pos(Background, 16, 7);
    CartBackupUI_RegisterStartCallback(BackupStart);
    CartBackupUI_Draw(Screen);
    assert(Text(Screen, "BACK UP\nTO SD CARD"));
    lv_obj_t *Button = lv_obj_get_child(Screen, lv_obj_get_child_cnt(Screen) - 2);
    assert(lv_obj_get_style_radius(Button, 0) == LV_RADIUS_CIRCLE);
    assert(lv_obj_get_child_cnt(Button) == 2);
    Snapshot("cart-backup-button");
    PCMode = kPCBackupModeState_On;
    CartBackupUI_Draw(Screen);
    assert(Text(Screen, "DISABLE\nUSB TRANSFERS\nIN SYSTEM\nSETTINGS"));
    CartBackupUI_OnButton(kButton_A, kButtonState_Pressed, NULL);
    CartBackupUI_Draw(Screen);
    assert(BackupStarts == 0);
    assert(Text(Screen, "DISABLE\nUSB TRANSFERS\nIN SYSTEM\nSETTINGS"));
    Snapshot("cart-backup-disable-magician");
    PCMode = kPCBackupModeState_Off;
    CartBackupUI_Draw(Screen);
    assert(Text(Screen, "BACK UP\nTO SD CARD"));
    CartBackupUI_OnButton(kButton_A, kButtonState_Pressed, NULL);
    assert(BackupStarts == 1);
    CartBackupUI_OnTransition(NULL);
    lv_obj_del(Background);
    WifiFilesUI_Register(WifiToggle, WifiSnapshot);
    WifiFilesUI_RegisterNetwork(WifiScanStart,WifiScanSnapshot,WifiJoin);
    WifiFilesUI_Draw(Screen);Snapshot("wifi-files-inline-off");
    WifiFilesUI_OnButton(kButton_A,kButtonState_Pressed,NULL);
    WifiFilesUI_Draw(Screen);
    lv_obj_t *WifiPanel = lv_obj_get_child(Screen, -1);
    /* Reproduce the enclosing SYSTEM list raising its text on later frames. */
    lv_obj_t *SystemText = lv_label_create(Screen);
    lv_label_set_text_static(SystemText, "SYSTEM MENU UNDERLAY");
    lv_obj_set_pos(SystemText, 18, 48);
    lv_obj_move_foreground(SystemText);
    WifiFilesUI_Draw(Screen);
    assert(lv_obj_get_child(Screen, -1) == WifiPanel);
    Snapshot("wifi-files-off");
    lv_obj_del(SystemText);
    WifiFilesUI_OnButton(kButton_A,kButtonState_Pressed,NULL);assert(WifiEnabled);
    WifiStatus.Busy=WifiStatus.Ready=true;
    Menu.fnOnButton(kButton_Select,kButtonState_Pressed,NULL);
    WifiFilesUI_Draw(Screen);assert(SetupCalls==1);
    WifiScan.Count=2;
    strcpy(WifiScan.Entries[0].SSID,"Home network with long name");
    WifiScan.Entries[0].Secure=WifiScan.Entries[0].Supported=true;
    strcpy(WifiScan.Entries[1].SSID,"Guest");WifiScan.Entries[1].Supported=true;
    WifiFilesUI_Draw(Screen);Snapshot("wifi-files-networks");
    WifiFilesUI_OnButton(kButton_A,kButtonState_Pressed,NULL);
    WifiFilesUI_Draw(Screen);Snapshot("wifi-files-keyboard");
    WifiFilesUI_OnButton(kButton_Start,kButtonState_Pressed,NULL);
    WifiFilesUI_Draw(Screen);assert(Text(Screen,"8+ characters"));
    for(int I=0;I<8;I++)WifiFilesUI_OnButton(kButton_A,kButtonState_Pressed,NULL);
    WifiFilesUI_OnButton(kButton_Select,kButtonState_Pressed,NULL);
    WifiFilesUI_OnButton(kButton_A,kButtonState_Pressed,NULL);
    WifiFilesUI_OnButton(kButton_Select,kButtonState_Pressed,NULL);
    WifiFilesUI_OnButton(kButton_Right,kButtonState_Pressed,NULL);
    WifiFilesUI_OnButton(kButton_A,kButtonState_Pressed,NULL);
    WifiFilesUI_Draw(Screen);Snapshot("wifi-files-symbols");
    WifiFilesUI_OnButton(kButton_Start,kButtonState_Pressed,NULL);
    assert(!strcmp(JoinedPassword,"aaaaaaaaA!") && !strcmp(JoinedSSID,"Home network with long name"));
    /* Reach every printable ASCII character using only device controls. */
    bool Characters[127]={0};
    for(unsigned Page=0;Page<3;Page++) {
        WifiFilesUI_OnButton(kButton_Select,kButtonState_Pressed,NULL);WifiFilesUI_Draw(Screen);
        WifiFilesUI_OnButton(kButton_A,kButtonState_Pressed,NULL);
        for(unsigned I=0;I<Page;I++)WifiFilesUI_OnButton(kButton_Select,kButtonState_Pressed,NULL);
        for(unsigned I=0;I<36;I++) {
            WifiFilesUI_OnButton(kButton_A,kButtonState_Pressed,NULL);
            WifiFilesUI_OnButton(kButton_Right,kButtonState_Pressed,NULL);
        }
        WifiFilesUI_OnButton(kButton_Start,kButtonState_Pressed,NULL);
        if(Page<2)assert(strstr(JoinedPassword,"0123456789"));
        for(unsigned I=0;JoinedPassword[I];I++)Characters[(unsigned char)JoinedPassword[I]]=true;
    }
    for(unsigned C=32;C<=126;C++)assert(Characters[C]);
    WifiStatus.Network.Connected=true;strcpy(WifiStatus.Network.Address,"192.168.123.123");strcpy(WifiStatus.AccessCode,"012345");
    WifiFilesUI_Draw(Screen);Snapshot("wifi-files-router");
    assert(Text(Screen,"192.168.123.123") && Text(Screen,"Code 012345") && WifiFilesUI_IsConnected());
    assert(WifiFilesUI_IsBusy());
    assert(WifiFilesUI_HandlesButton(kButton_A));
    assert(!WifiFilesUI_HandlesButton(kButton_Left));
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL);
    assert(WifiEnabled && !WifiFilesUI_IsOpen());
    WifiFilesUI_Draw(Screen);Snapshot("wifi-files-inline-connected");
    assert(!WifiFilesUI_HandlesButton(kButton_Up) && !WifiFilesUI_HandlesButton(kButton_Right));
    /* Leaving Wi-Fi must not touch SD/art/preview/launch while its lease is held. */
    WifiFilesUI_OnTransition(NULL);
    unsigned BeforeWifiOpens=Opens,BeforeWifiStarts=Starts,BeforeWifiArts=ArtRequests;
    DrawScreen(&Menu,Screen);
    assert(Text(Screen,"WI-FI ACTIVE\nTURN WI-FI OFF TO PLAY"));
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);
    DrawScreen(&Menu,Screen);
    assert(Opens==BeforeWifiOpens && Starts==BeforeWifiStarts && ArtRequests==BeforeWifiArts);
    Snapshot("wifi-files-background-backups");
    Menu.fnOnButton(kButton_Left,kButtonState_Pressed,NULL);DrawScreen(&Menu,Screen);
    assert(WifiEnabled && WifiFilesUI_IsConnected());
    Snapshot("wifi-files-background-system");
    Menu.fnOnTransition(NULL);
    CartBackupUI_Draw(Screen);assert(Text(Screen,"TURN OFF\nWI-FI\nTO BACK UP"));
    unsigned BeforeWifiBackups=BackupStarts;CartBackupUI_OnButton(kButton_A,kButtonState_Pressed,NULL);assert(BackupStarts==BeforeWifiBackups);
    CartBackupUI_OnTransition(NULL);
    WifiFilesUI_Draw(Screen);WifiFilesUI_OnButton(kButton_A,kButtonState_Pressed,NULL);WifiFilesUI_Draw(Screen);
    WifiFilesUI_OnButton(kButton_Down,kButtonState_Pressed,NULL);
    WifiFilesUI_OnButton(kButton_A,kButtonState_Pressed,NULL);assert(!WifiEnabled);
    WifiFilesUI_OnTransition(NULL);
    /* Use the actual SYSTEM list, including Serial, for full-layout coverage. */
    Menu.fnOnTransition(NULL);
    TabCollection_t SystemList={0};sys_dlist_init(&SystemList.WidgetList);
    TabItem_t Items[6]={0};
    const char *Names[]={"FIRMWARE","PLAYER #","CART BACKUP","USB TRANSFERS","WI-FI","SERIAL #"};
    for(unsigned I=0;I<6;I++){Items[I].Widget.Name=Names[I];assert(Tab_AddItem(&SystemList,&Items[I],Screen)==kOSD_Result_Ok);}
    Items[4].Widget.fnDraw=WifiFilesUI_Draw;Items[4].Widget.fnOnButton=WifiFilesUI_OnButton;Items[4].Widget.fnOnTransition=WifiFilesUI_OnTransition;
    SystemList.pCurrent=&Items[4];SystemTab->Menu=&SystemList;
    SystemTab->Widget.fnDraw=TabList_Draw;SystemTab->Widget.fnOnButton=Tab_OnButton;SystemTab->Widget.fnOnTransition=TabList_OnTransition;
    DrawScreen(&Menu,Screen);Snapshot("wifi-system-full-list");
    assert(lv_obj_get_y(Items[5].DataObj)+lv_obj_get_height(Items[5].DataObj)<130);
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);DrawScreen(&Menu,Screen);
    assert(SystemList.pCurrent==&Items[5]);Snapshot("wifi-system-serial-selected");
    Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL);DrawScreen(&Menu,Screen);
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);DrawScreen(&Menu,Screen);
    assert(WifiFilesUI_IsOpen());Snapshot("wifi-system-connected-open");
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL);DrawScreen(&Menu,Screen);
    assert(!WifiFilesUI_IsOpen() && WifiFilesUI_IsBusy());
    Menu.fnOnTransition(NULL);
    /* Exercise the shipped seven-row System layout and actual native panel. */
    TabCollection_t StateList={0};sys_dlist_init(&StateList.WidgetList);
    TabItem_t StateItems[7]={0};
    const char *StateNames[]={"SAVE STATES","FIRMWARE","PLAYER #","CART BACKUP","USB TRANSFERS","WI-FI","SERIAL #"};
    for(unsigned I=0;I<7;I++){StateItems[I].Widget.Name=StateNames[I];assert(Tab_AddItem(&StateList,&StateItems[I],Screen)==kOSD_Result_Ok);}
    StateItems[0].Widget.fnDraw=NativeStateUI_Draw;StateItems[0].Widget.fnOnButton=NativeStateUI_OnButton;StateItems[0].Widget.fnOnTransition=NativeStateUI_OnTransition;
    StateList.pCurrent=&StateItems[0];SystemTab->Menu=&StateList;
    StateView=(NativeStateView){.Available=true,.Supported=true,.Slot=1};
    NativeStateUI_Register(StateRead,StateRequest,StateShortcuts);
    DrawScreen(&Menu,Screen);Snapshot("state-system-list");
    assert(lv_obj_get_y(StateItems[6].DataObj)+lv_obj_get_height(StateItems[6].DataObj)<=137);
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);DrawScreen(&Menu,Screen);
    assert(NativeStateUI_IsOpen());Snapshot("state-empty");
    /* An empty slot opens on Save; Load is skipped; Cancel and B change nothing. */
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);DrawScreen(&Menu,Screen);Snapshot("state-slot-empty");
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);DrawScreen(&Menu,Screen);
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);assert(StateSaves==0 && StateLoads==0);
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL);
    assert(NativeStateUI_IsOpen() && StateSaves==0);
    /* Save into slot 1, then slot 2 (Up from Cancel skips the empty Load). */
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
    assert(StateSaves==1 && StateSlot==1);
    StateView.ValidMask=1;StateView.Valid=true;DrawScreen(&Menu,Screen);Snapshot("state-ready");
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL);
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);assert(StateSaves==2 && StateSlot==2);
    StateView.ValidMask=3;StateView.Valid=true;DrawScreen(&Menu,Screen);Snapshot("state-two-slots");
    /* A saved slot opens on Load, so A, A never overwrites it. */
    Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL);Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
    DrawScreen(&Menu,Screen);Snapshot("state-slot-saved");
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);assert(StateLoads==1 && StateSlot==1 && StateSaves==2);
    /* Slot A is read-only: empty, it opens on Cancel and neither Save nor Load can be chosen. */
    Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);
    DrawScreen(&Menu,Screen);assert(VisibleText(Screen,"Slot A: Empty"));
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);
    DrawScreen(&Menu,Screen);assert(VisibleText(Screen,"SLOT A"));Snapshot("state-slot-auto-empty");
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);assert(StateLoads==1 && StateSaves==2);
    /* Saved, it opens on Load; Save stays out of reach. */
    StateView.ValidMask=7;Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
    Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL);Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);
    DrawScreen(&Menu,Screen);assert(VisibleText(Screen,"Where you last quit"));Snapshot("state-slot-auto");
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL);StateView.ValidMask=3;
    assert(StateLoads==1 && StateSaves==2);
    Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL);Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL);
    StateView.Phase=kStateUIWaiting;DrawScreen(&Menu,Screen);Snapshot("state-waiting");
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL);
    assert(StateSaves==2 && NativeStateUI_IsOpen());
    StateView.Phase=kStateUISaved;DrawScreen(&Menu,Screen);Snapshot("state-saved");
    StateView.Phase=kStateUILoaded;DrawScreen(&Menu,Screen);Snapshot("state-restored");
    StateView.Available=false;StateView.Phase=kStateUIError;strcpy(StateView.Message,"Power off to recover");DrawScreen(&Menu,Screen);Snapshot("state-error");
    StateView.Available=true;StateView.Phase=kStateUIIdle;
    Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL);
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);assert(StateView.Shortcuts && StateSaves==2 && StateLoads==1);
    DrawScreen(&Menu,Screen);Snapshot("state-shortcuts");
    {   /* Color games swap Palette for Color Temp in the same tab cell and
         * icon, so the tab bar (rows 7-22) looks the same in both kinds. */
        static lv_color_t GameBoyTabs[160*16];
        memcpy(GameBoyTabs,&Frame[7*160],sizeof(GameBoyTabs));
        ColorGame=true;DrawScreen(&Menu,Screen);Snapshot("state-shortcuts-color-game");
        assert(memcmp(GameBoyTabs,&Frame[7*160],sizeof(GameBoyTabs))==0);
        ColorGame=false;DrawScreen(&Menu,Screen);
    }
    Menu.fnOnButton(kButton_Left,kButtonState_Pressed,NULL);DrawScreen(&Menu,Screen);assert(NativeStateUI_IsOpen());
    Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL);DrawScreen(&Menu,Screen);assert(!NativeStateUI_IsOpen());
    NativeStateUI_RequestOpen();Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);assert(StateSaves==2 && !NativeStateUI_IsOpen());DrawScreen(&Menu,Screen);assert(NativeStateUI_IsOpen());
    /* The panel stays expanded after shortcut feedback closes the menu.
     * Gameplay presses must neither operate it nor queue actions for reopening. */
    MenuVisible=false;
    for(unsigned Flag=0x100;Flag<=0x200;Flag<<=1) {
        for(unsigned Key=0;Key<8;++Key) {
            Button_ResetAll();Button_Update(1u<<Key); /* Old queued UI event. */
            uint16_t Raw=Flag|(1u<<Key),SnapshotBits=0;
            /* The shortcut controller suppresses game bits, but physical
             * levels must survive to distinguish a release tail from a press. */
            Button_UpdateRouted(Raw,Flag);assert(Button_GetSnapshot(&SnapshotBits)>0 && SnapshotBits==Raw);
            assert(Button_GetState((Button_t)Key)==kButtonState_None);
            Menu.fnOnButton((Button_t)Key,kButtonState_Pressed,NULL);
            Button_Update(1u<<Key); /* Menu opens with the key still held. */
            assert(Button_GetState((Button_t)Key)==kButtonState_None);
            Button_Update(0);Button_Update(1u<<Key);
            assert(Button_GetState((Button_t)Key)==kButtonState_Pressed);
        }
    }
    assert(StateSaves==2 && StateLoads==1 && StateView.Shortcuts && NativeStateUI_IsOpen());
    assert(StateList.pCurrent==&StateItems[0]);
    Button_ResetAll();MenuVisible=true;
    Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
    assert(StateLoads==2 && StateSlot==1);
    StateView.Supported=false;StateView.Valid=false;StateView.ValidMask=0;DrawScreen(&Menu,Screen);Snapshot("state-unsupported");
    Menu.fnOnTransition(NULL);
    {   /* Halcyon: the Continue card on the games root, then the in-game quick sheet. */
        static RomBrowserDataSource_t Quick;
        Quick = Source;
        Quick.LastGame = FixtureLastGame; Quick.Continue = FixtureContinue; Quick.ContinueAuto = FixtureContinueAuto; Quick.Resume = FixtureResume;
        Quick.StopGame = FixtureStop; Quick.CanStop = FixtureCanStop; Quick.ActiveCheats = FixtureActiveCheats;
        RomBrowserUI_RegisterDataSource(&Quick);
        FolderFixture=false; SystemFixture=true; Depth=0; StrayFile=false;
        ThreeSystems=true; FourSystems=FiveSystems=SixSystems=false; CheatError=ESP_OK;
        FixtureHasLast=true; FixtureRunning=false;
        WifiStatus=(WifiFilesStatus){0}; WifiEnabled=false;   /* Wi-Fi blocks the Games tab */
        for (unsigned I=0; I<8 && !VisibleText(Screen,"CONTINUE"); ++I) {
            Menu.fnOnButton(kButton_Left,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        }
        /* A fresh open lands on Continue: the headline names the game. */
        assert(VisibleText(Screen,"CONTINUE") && VisibleText(Screen,"ZELDA LINKS AWAKENING DX"));
        assert(VisibleText(Screen,"A:PLAY DN:SYSTEMS") && RomBrowserUI_HasPickerFocus());
        Snapshot("games-continue");
        Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen); DrawScreen(&Menu,Screen);
        assert(VisibleText(Screen,"GAMES") && VisibleText(Screen,"CONTINUE"));
        Snapshot("games-continue-system");
        Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(VisibleText(Screen,"ZELDA LINKS AWAKENING DX"));
        Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(!RomBrowserUI_HasPickerFocus());   /* Up again: back to the tabs */
        Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        const int Before = Starts;
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(Continues==1 && Starts==Before && VisibleText(Screen,"LOADING GAME"));
        Snapshot("games-continue-loading");
        /* The game runs; opening the menu shows the quick sheet. */
        FixtureRunning=true;
        StateView=(NativeStateView){.Available=true,.Supported=true,.Slot=1,.ValidMask=1,.Valid=true};
        const unsigned Saves=StateSaves, Loads=StateLoads;
        MenuVisible=false; DrawScreen(&Menu,Screen); MenuVisible=true; DrawScreen(&Menu,Screen);
        assert(QuickSheetUI_IsOpen() && VisibleText(Screen,"RESUME") && VisibleText(Screen,"KIRBY"));
        assert(VisibleText(Screen,"A: OK   B: BACK TO GAME"));
        Snapshot("quick-sheet");
        /* Fast forward: the row under Resume toggles it; Resume keeps it on. */
        FastForwardUI_Register(FFAvail,FFSend);
        Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(VisibleText(Screen,"2X SPEED  OFF") && VisibleText(Screen,"2X CLOCK SPEED"));
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(FastForwardUI_IsOn() && FFSends==1 && FFLast && QuickSheetUI_IsOpen() && VisibleText(Screen,"2X SPEED  ON"));
        Snapshot("quick-sheet-fast-forward-on");
        Menu.fnOnButton(kButton_Right,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(!FastForwardUI_IsOn() && FFSends==2 && !FFLast && VisibleText(Screen,"2X SPEED  OFF"));
        Menu.fnOnButton(kButton_Left,kButtonState_Pressed,NULL);
        assert(FastForwardUI_IsOn() && FFSends==3);
        Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
        assert(Resumes==1 && FastForwardUI_IsOn() && FFSends==3);   /* Resume keeps it */
        /* The sheet covers the full menu until the menu has really closed. */
        DrawScreen(&Menu,Screen); assert(QuickSheetUI_IsOpen() && VisibleText(Screen,"A: OK   B: BACK TO GAME"));
        MenuVisible=false; DrawScreen(&Menu,Screen); MenuVisible=true; DrawScreen(&Menu,Screen);
        Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(QuickSheetUI_IsOpen() && VisibleText(Screen,"2X SPEED  ON"));
        /* B goes back to the game too, and keeps it. */
        Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL);
        assert(Resumes==2 && QuickSheetUI_IsOpen() && FastForwardUI_IsOn() && FFSends==3);
        MenuVisible=false; DrawScreen(&Menu,Screen); MenuVisible=true; DrawScreen(&Menu,Screen);
        /* Anything else in the menu ends it: the full menu here. */
        for (unsigned I=0;I<6;++I) Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);
        DrawScreen(&Menu,Screen); assert(VisibleText(Screen,"FULL MENU") && VisibleText(Screen,"SETTINGS AND ALL TABS"));
        Snapshot("quick-sheet-full-menu-row");
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
        assert(!QuickSheetUI_IsOpen() && Resumes==2 && !FastForwardUI_IsOn() && FFSends==4 && !FFLast);
        MenuVisible=false; DrawScreen(&Menu,Screen); MenuVisible=true; DrawScreen(&Menu,Screen);
        /* Not on this core: greyed out, A does nothing. */
        FFAvailable=false;
        Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(VisibleText(Screen,"GAME BOY GAMES ONLY"));
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); assert(!FastForwardUI_IsOn() && FFSends==4);
        FFAvailable=true;
        /* Save state with fast forward on: it turns off. */
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); FastForwardUI_Set(true); assert(FFSends==5);
        Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        Snapshot("quick-sheet-save");
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
        assert(StateSaves==Saves+1 && StateSlot==1);
        assert(!FastForwardUI_IsOn() && FFSends==6 && !FFLast);
        StateView.Phase=kStateUISaved; DrawScreen(&Menu,Screen);
        assert(VisibleText(Screen,"SAVED TO SLOT 1")); Snapshot("quick-sheet-saved");
        StateView.Phase=kStateUIIdle;
        /* Load: slot 2 is empty and cannot load; slot 1 can. */
        Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL); Menu.fnOnButton(kButton_Right,kButtonState_Pressed,NULL);
        DrawScreen(&Menu,Screen); assert(VisibleText(Screen,"SLOT IS EMPTY  <>: SLOT")); Snapshot("quick-sheet-load-empty");
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); assert(StateLoads==Loads);
        Menu.fnOnButton(kButton_Left,kButtonState_Pressed,NULL); Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
        assert(StateLoads==Loads+1 && StateSlot==1);
        /* Slot A loads from the sheet; saving goes only to 1 or 2. */
        StateView.ValidMask=5;
        Menu.fnOnButton(kButton_Left,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(VisibleText(Screen,"LOAD STATE  A"));
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); assert(StateLoads==Loads+2 && StateSlot==3 && StateView.Slot==1);
        StateView.Phase=kStateUILoaded; DrawScreen(&Menu,Screen);
        assert(VisibleText(Screen,"LOADED SLOT A")); Snapshot("quick-sheet-loaded-auto");
        StateView.Phase=kStateUIIdle;
        Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); Menu.fnOnButton(kButton_Right,kButtonState_Pressed,NULL);
        DrawScreen(&Menu,Screen); assert(VisibleText(Screen,"SAVE STATE  2"));
        Menu.fnOnButton(kButton_Right,kButtonState_Pressed,NULL);
        DrawScreen(&Menu,Screen); assert(VisibleText(Screen,"SAVE STATE  1"));
        /* With slot A saved, a fresh sheet's Load starts on A. */
        MenuVisible=false; DrawScreen(&Menu,Screen); MenuVisible=true; DrawScreen(&Menu,Screen);
        for (unsigned I=0;I<3;++I) Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);
        DrawScreen(&Menu,Screen); assert(QuickSheetUI_IsOpen() && VisibleText(Screen,"LOAD STATE  A"));
        Snapshot("quick-sheet-load-default-auto");
        StateView.ValidMask=1;
        /* Left/Right never switch tabs under the sheet; FULL MENU gives the full menu. */
        for (unsigned I=0;I<3;++I) Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(!QuickSheetUI_IsOpen() && !VisibleText(Screen,"A: OK   B: BACK TO GAME") && VisibleText(Screen,"RESUME"));
        Snapshot("quick-sheet-full-menu");
        /* Resume closes the menu. */
        MenuVisible=false; DrawScreen(&Menu,Screen); MenuVisible=true; DrawScreen(&Menu,Screen);
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); assert(Resumes==3 && QuickSheetUI_IsOpen());
        /* Cheats: the running game's list in the Games tab; B returns to the library. */
        MenuVisible=false; DrawScreen(&Menu,Screen); MenuVisible=true; DrawScreen(&Menu,Screen);
        /* All games: the library on the systems, the running game still on its card. */
        for (unsigned I=0;I<4;++I) Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen); DrawScreen(&Menu,Screen);
        lv_refr_now(NULL);
        assert(!QuickSheetUI_IsOpen() && VisibleText(Screen,"GAMES") && VisibleText(Screen,"RESUME") && RomBrowserUI_HasPickerFocus());
        assert(Stops==0); Snapshot("quick-sheet-all-games");
        MenuVisible=false; DrawScreen(&Menu,Screen); MenuVisible=true; DrawScreen(&Menu,Screen);
        for (unsigned I=0;I<5;++I) Menu.fnOnButton(kButton_Down,kButtonState_Pressed,NULL);
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen); DrawScreen(&Menu,Screen);
        lv_refr_now(NULL);
        assert(ActiveCheatOpens==1 && VisibleText(Screen,"CHEATS") && VisibleText(Screen,"INFINITE LIVES"));
        Snapshot("quick-sheet-cheats");
        Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(VisibleText(Screen,"RESUME"));   /* the library again, with the running game's card */
        /* Lynx / NES core: Quit is greyed out and does nothing. */
        FixtureStubCore=true;
        MenuVisible=false; DrawScreen(&Menu,Screen); MenuVisible=true; DrawScreen(&Menu,Screen);
        Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen); lv_refr_now(NULL);
        assert(Stops==0 && QuickSheetUI_IsOpen() && VisibleText(Screen,"SWITCH GAME IN ALL GAMES") && VisibleText(Screen,"QUIT GAME"));
        Snapshot("quick-sheet-quit-lynx");
        Menu.fnOnButton(kButton_B,kButtonState_Pressed,NULL); FixtureStubCore=false;
        /* Quit asks once more, then stops the game from the Games tab. */
        MenuVisible=false; DrawScreen(&Menu,Screen); MenuVisible=true; DrawScreen(&Menu,Screen);
        Menu.fnOnButton(kButton_Up,kButtonState_Pressed,NULL); Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL);
        DrawScreen(&Menu,Screen); assert(Stops==0 && VisibleText(Screen,"QUIT? A: YES")); Snapshot("quick-sheet-quit");
        FixtureAuto=true;   /* quitting wrote slot A */
        Menu.fnOnButton(kButton_A,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen); DrawScreen(&Menu,Screen);
        lv_refr_now(NULL);
        assert(Stops==1 && !QuickSheetUI_IsOpen() && VisibleText(Screen,"CONTINUE"));
        /* The card offers slot A: A plays from the game save, Start resumes. */
        assert(VisibleText(Screen,"A:PLAY START:RESUME")); Snapshot("games-continue-auto");
        Menu.fnOnButton(kButton_Start,kButtonState_Pressed,NULL); DrawScreen(&Menu,Screen);
        assert(ContinueAutos==1 && Continues==1 && VisibleText(Screen,"LOADING GAME"));
        FixtureAuto=false;
        /* No game running: no sheet. A save-state shortcut opening the menu skips it too. */
        MenuVisible=false; DrawScreen(&Menu,Screen); MenuVisible=true; DrawScreen(&Menu,Screen);
        assert(!QuickSheetUI_IsOpen());
        FixtureRunning=true; MenuVisible=false; NativeStateUI_RequestOpen();
        DrawScreen(&Menu,Screen); MenuVisible=true; DrawScreen(&Menu,Screen);
        assert(!QuickSheetUI_IsOpen() && NativeStateUI_IsOpen());
        Menu.fnOnTransition(NULL);
        /* Home's Continue arrives at this screen, which loads the game and shows how far it is. */
        {
            Tab_DrawCtx_t Games = {.pScreen=Screen};
            FixtureRunning=false; FixtureAuto=true; Continues=ContinueAutos=0;
            RomBrowserUI_OnTransition(NULL); RomBrowserUI_RequestContinue(false); RomBrowserUI_Draw(&Games);
            assert(Continues==1 && !ContinueAutos && VisibleText(Screen,"LOADING GAME"));
            RomBrowserUI_OnTransition(NULL); RomBrowserUI_RequestContinue(true); RomBrowserUI_Draw(&Games);
            assert(Continues==1 && ContinueAutos==1);
            /* Refused while files are in use: it must not start by itself later. */
            RomBrowserUI_OnTransition(NULL); WifiStatus.Busy=true; RomBrowserUI_RequestContinue(false); RomBrowserUI_Draw(&Games);
            WifiStatus.Busy=false; RomBrowserUI_Draw(&Games); assert(Continues==1);
            RomBrowserUI_OnTransition(NULL); FixtureAuto=false;
        }
        RomBrowserUI_RegisterDataSource(&Source);
    }
    ThemeTests(&Menu,Tabs);
    Menu.fnOnTransition(NULL);
    Screen=lv_obj_create(NULL); lv_obj_set_style_bg_color(Screen,lv_color_hex(0x111111),0); lv_scr_load(Screen);
    TestBigFolder(Screen);
    puts("PASS: menu routing, list scrolling, exact file selection, progress, immediate completion, errors, cleanup, firmware layout, continue card, quick sheet");
    return 0;
}
