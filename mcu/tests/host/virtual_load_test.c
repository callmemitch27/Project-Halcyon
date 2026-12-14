#include <assert.h>
#include <stdlib.h>
#include <unistd.h>
#include "../../main/virtual_cart.c"

static bool Mounted, Bulk, Started;
static bool GGCore, GGNoFrame, GGReset, GGShortReply;
/* Game Gear battery saves: a core reporting support (status bit 6), the
 * import armed by command 17 before start, the staged save and mirror repair. */
static bool GGCartCore, GGArmed, GGImportFail;
static unsigned GGStageWrites, GGMirrorWrites;
static uint8_t GGStaged[32768];
static unsigned Writes, Prepares, Starts, GGFailWrite;
static FILE *ExpectedRom;
static uint32_t ExpectedRomSize;

static bool SwitchCapable;
static unsigned Switches;
bool CoreSwitch_IsSupported(void) { return SwitchCapable; }
bool CoreSwitch_IsTarget(bool GG) { return SwitchCapable && GG==GGCore; }
bool CoreSwitch_IsCore(CoreSystem_t S) { return SwitchCapable && (S==kCoreSystem_GG)==GGCore && S!=kCoreSystem_Lynx; }
CoreSystem_t CoreSwitch_SystemForPath(const char *P) {
 const char *E=strrchr(P,'.');
 return E && !strcasecmp(E,".gg") ? kCoreSystem_GG : E && (!strcasecmp(E,".lnx") || !strcasecmp(E,".lyx") || !strcasecmp(E,".o")) ? kCoreSystem_Lynx : kCoreSystem_GB;
}
esp_err_t CoreSwitch_Request(const char *Path) {
 assert(Path && !Mounted && !Bulk && !Active && !Started);++Switches;return ESP_ERR_TIMEOUT;
}
esp_err_t CoreSwitch_RequestVia(const char *Path, CoreSystem_t Target) { (void)Target; return CoreSwitch_Request(Path); }
esp_err_t GGCheats_Install(const CheatPlan_t *Plan) {
 assert(Plan && Bulk && Mounted && !Started && !Active);return ESP_OK;
}
static unsigned GBCheatInstalls;
esp_err_t GBCheats_Install(const CheatPlan_t *Plan) {
 /* At launch: core stopped, before the start command. At stop: NULL clears the list. */
 assert(!Plan || (Bulk && Mounted && !Started && !Active)); ++GBCheatInstalls; return ESP_OK;
}
static bool UseCheats, FailCheats, SawPatch;
esp_err_t Cheats_Prepare(const char *Path,FILE *Rom,CheatPlan_t *Plan) {
    assert(Path && Rom && Mounted && !Bulk); *Plan=(CheatPlan_t){0};
    if(FailCheats) return ESP_ERR_INVALID_CRC;
    if(UseCheats) { Plan->Patches=malloc(sizeof(*Plan->Patches)); assert(Plan->Patches); Plan->Count=1; Plan->Patches[0]=(CheatPatch_t){0x200,0,42}; }
    return ESP_OK;
}
static unsigned Completed, Errors, Closed, Remembered, RecentRemembered;
static esp_err_t RecentError;
/* Halcyon: play counts are written while the card is still mounted. */
static unsigned Plays; static esp_err_t PlayError;
esp_err_t PlayCounts_Record(const char *Path) { assert(Path && Mounted && !strcmp(Path,ActiveRomPath)); ++Plays; return PlayError; }
esp_err_t RecentGames_Remember(const char *Path) { assert(Path && Active && !Mounted && !Bulk); ++RecentRemembered; return RecentError; }
esp_err_t LastGame_Remember(const char *Path) { assert(Path && Active && !Mounted && !Bulk); ++Remembered; return ESP_OK; }
static bool SpeedAlways; bool SpeedMemory_Always(const char *Path) { assert(Path && Active && !Mounted && !Bulk); return SpeedAlways; }
static bool OnGbCore(void) { return true; }
static esp_err_t UnmountResult;
static sdmmc_card_t Card;
static unsigned SleepLocks;
void PwrMgr_InhibitSleep(void) { ++SleepLocks; }
void PwrMgr_AllowSleep(void) { assert(SleepLocks); --SleepLocks; }
/* Delays advance the clock, so time-based waits (GG first frame) end. */
static TickType_t MockTicks;
TickType_t xTaskGetTickCount(void) { return MockTicks; }
void vTaskDelay(TickType_t Ticks) { MockTicks += Ticks; }
esp_err_t SDCard_Mount(sdmmc_card_t **Out) { assert(!Mounted); Mounted=true; *Out=&Card; return ESP_OK; }
bool SDCard_IsVirtual(void) { return false; }
void SDCard_TuneWrite(FILE *pFile) { (void)pFile; }
esp_err_t SDCard_Unmount(sdmmc_card_t *Value) { assert(Mounted && Value==&Card); Mounted=false; return UnmountResult; }
esp_err_t CartBulk_Begin(void) { assert(Mounted && !Bulk); Bulk=true; return ESP_OK; }
void CartBulk_End(void) { assert(Bulk); Bulk=false; }
esp_err_t CartBulk_WritePSRAMBlock(uint32_t Address, const uint8_t *Data) {
 assert(Bulk);
 if(GGCore && Writes>=4096) {
  /* After the ROM: the staged battery save (before start), then the ROM
   * mirror under it put back (after start). */
  const uint32_t Cart=kRomBase+kGGStateRomAddress+kGGCartFirstBlock*kCartBulkBlockSize;
  if(!Started) {
   assert(GGCartCore && Address>=Cart && Address<Cart+sizeof(GGStaged) && (Address-Cart)%kCartBulkBlockSize==0);
   memcpy(GGStaged+(Address-Cart),Data,kCartBulkBlockSize);++GGStageWrites;
  } else {
   assert(Address>=kRomBase+kGGStateRomAddress && Address<kRomBase+kGGStateRomAddress+kStateFileGameGearPayload);
   uint8_t expected[kCartBulkBlockSize];
   assert(!fseek(ExpectedRom,(Address-kRomBase)%ExpectedRomSize,SEEK_SET));
   assert(fread(expected,1,sizeof(expected),ExpectedRom)==sizeof(expected) && !memcmp(expected,Data,sizeof(expected)));
   ++GGMirrorWrites;
  }
  return ESP_OK;
 }
 if(GGCore) {
  assert(Address==kRomBase+Writes*kCartBulkBlockSize && Address+kCartBulkBlockSize<=kSaveBase);
  uint8_t expected[kCartBulkBlockSize];
  assert(ExpectedRom && !fseek(ExpectedRom,(Address-kRomBase)%ExpectedRomSize,SEEK_SET));
  assert(fread(expected,1,sizeof(expected),ExpectedRom)==sizeof(expected));
  assert(!memcmp(expected,Data,sizeof(expected)));
  ++Writes;
  return GGFailWrite && Writes==GGFailWrite ? ESP_FAIL : ESP_OK;
 }
 ++Writes; if(Address==kRomBase) { assert(Data[0x200]==(UseCheats?42:0)); SawPatch=UseCheats; } return ESP_OK; }
esp_err_t CartBulk_ReadVirtualBlock(uint16_t Sequence, uint8_t *Data) { (void)Sequence; (void)Data; assert(false); return ESP_FAIL; }
esp_err_t CartLink_VirtualCommand(uint8_t Command, uint16_t Config, uint8_t High, CartLinkResponse_t *Out) {
    (void)Config; (void)High;
    if(Command==kVirtualCommandPrepare) ++Prepares;
    if(Command==kVirtualCommandStart) ++Starts;
    if(Command==kVirtualCommandPrepare || Command==kVirtualCommandStop) { Started=false; GGArmed=false; }
    if(GGCore && Command==kVirtualCommandGGCartImport) { assert(GGCartCore && !Started && High==1); GGArmed=true; }
    if(GGCore && GGCartCore && Command==12) {
        const uint32_t S=0x53530048u | (Started && GGArmed && !GGImportFail ? 0x80u : 0u);
        memset(Out,0,sizeof(*Out)); Out->Count=4;
        for(int I=0;I<4;I++) Out->Data[I]=(uint8_t)(S>>(8*I));
        return ESP_OK;
    }
    if(!GGCore && Command==12) {   /* Game Boy native status: signature, state layout 0 */
        memset(Out,0,sizeof(*Out)); Out->Count=4; Out->Data[2]=0x53; Out->Data[3]=0x53;
        return ESP_OK;
    }
    if(Command==kVirtualCommandStart) Started=true;
    memset(Out,0,sizeof(*Out)); Out->Count=4;
    Out->Data[0]=Started ? 0xff : kVirtualStatusDisableSeen|kVirtualStatusResetAsserted;
    Out->Data[1]=Started ? kVirtualStatusPostExitFrame>>8 : 0;
    if(GGCore) {
        Out->Data[3]=0x47;Out->Data[2]=1;
        Out->Data[0]=Started ? 0x3b : 0x18;
        Out->Data[1]=Started ? (GGReset ? 0x20 : GGNoFrame ? 0 : 0x40) : 0;
        if(GGShortReply) Out->Count=3;
    }
    return ESP_OK;
}
void RomBrowserUI_SetProgress(uint32_t Value, uint32_t Total) { assert(Value<=Total); }
bool RomBrowserUI_SetComplete(void) { assert(!Mounted && !Bulk); ++Completed; return true; }
void RomBrowserUI_SetError(esp_err_t Error) { assert(Error!=ESP_OK && !Mounted && !Bulk); ++Errors; }
void RomBrowserUI_SetErrorText(const char *Detail) { assert(Detail && Detail[0] && !Mounted && !Bulk); ++Errors; }
esp_err_t RomBrowser_CloseMenu(void) { assert(Completed && !Mounted && !Bulk); ++Closed; return ESP_OK; }

/* Sideways Lynx games: header byte 58 wins; headerless dumps by the CRC of
 * their first 4 KiB; homebrew and unknown games are not turned. */
static uint8_t RotationOf(const uint8_t *pData, size_t Size) {
    FILE *File=tmpfile(); assert(File && fwrite(pData,1,Size,File)==Size);
    VirtualCartInfo_t Info; memset(&Info,0,sizeof(Info)); Info.Lynx=true;
    assert(LynxRom_Inspect(File,&Info.LynxRom)==ESP_OK);
    const uint8_t Rotation=LynxRotation(File,&Info); fclose(File); return Rotation;
}
static void TestLynxRotation(void) {
    static uint8_t Cart[128*1024+64];
    memset(Cart,0x5a,sizeof(Cart));
    assert(RotationOf(Cart+64,128*1024)==kLynxRotationNone);
    memcpy(Cart,"LYNX",4); Cart[4]=0; Cart[5]=2; /* 512-byte pages */
    Cart[58]=kLynxRotationRight; assert(RotationOf(Cart,sizeof(Cart))==kLynxRotationRight);
    Cart[58]=kLynxRotationLeft; assert(RotationOf(Cart,sizeof(Cart))==kLynxRotationLeft);
    Cart[58]=7; assert(RotationOf(Cart,sizeof(Cart))==kLynxRotationNone);
    uint8_t Bs93[64]={0}; memcpy(Bs93+6,"BS93",4); Bs93[2]=2;
    assert(RotationOf(Bs93,sizeof(Bs93))==kLynxRotationNone);
    assert(LynxRom_KnownRotation(0x20aa76d2u)==kLynxRotationLeft && LynxRom_KnownRotation(0x33c4180au)==kLynxRotationRight);
    /* A real dump, when the set is on this machine (LYNX_ROM_DIR). */
    const char *Dir=getenv("LYNX_ROM_DIR");
    if(Dir) {
        static const struct { const char *Name; uint8_t Want; } Games[]={
            {"Centipede (USA) (Proto).lnx",kLynxRotationRight},{"Klax (USA, Europe).lnx",kLynxRotationLeft},
            {"Gauntlet - The Third Encounter (USA, Europe).lnx",kLynxRotationLeft},{"Raiden (USA) (v3.0).lnx",kLynxRotationRight},
            {"Lexis (USA, Europe).lnx",kLynxRotationRight},{"NFL Football (USA, Europe).lnx",kLynxRotationRight},
            {"Blue Lightning (USA, Europe).lnx",kLynxRotationNone}};
        for(size_t I=0;I<sizeof(Games)/sizeof(Games[0]);++I) {
            char Full[512]; snprintf(Full,sizeof(Full),"%s/%s",Dir,Games[I].Name);
            FILE *File=fopen(Full,"rb"); assert(File);
            VirtualCartInfo_t Info; memset(&Info,0,sizeof(Info)); Info.Lynx=true;
            assert(LynxRom_Inspect(File,&Info.LynxRom)==ESP_OK);
            assert(LynxRotation(File,&Info)==Games[I].Want); fclose(File);
        }
        puts("PASS: Lynx rotation of the real sideways dumps");
    }
    puts("PASS: Lynx rotation from the header, the known-dump list, none for homebrew");
}

int main(void) {
    TestLynxRotation();
    char Path[]="/tmp/chromagic-load-XXXXXX.gb"; int FD=mkstemps(Path,3); assert(FD>=0);
    uint8_t ROM[32768]={0}; memcpy(ROM+0x104,NintendoLogo,sizeof(NintendoLogo));
    memcpy(ROM+0x134,"LOAD TEST",9);
    for(unsigned I=0x134;I<=0x14c;++I) ROM[0x14d]=(uint8_t)(ROM[0x14d]-ROM[I]-1);
    uint16_t Sum=0; for(unsigned I=0;I<sizeof(ROM);++I) Sum+=ROM[I]; ROM[0x14e]=Sum>>8; ROM[0x14f]=Sum;
    FILE *File=fdopen(FD,"wb"); assert(File); assert(fwrite(ROM,1,sizeof(ROM),File)==sizeof(ROM)); assert(!fclose(File));
    FastForwardUI_Register(OnGbCore,NULL,NULL); SpeedAlways=true;
    assert(RunLoad(Path)==ESP_OK && FastForwardUI_Mode()==kSpeedAlways);
    assert(Completed==1 && Closed==1 && Errors==0 && Active && Remembered==1 && RecentRemembered==1 && Plays==1);
    StateFileGame_t Game; ActiveStateGame(&Game);
    SetActive(false); ClearActiveSave(); Completed=Closed=Errors=0;
    /* A power cut while an auto save was replaced: the start puts the older one back. */
    { char Latest[64], Older[kAutoHistoryPathSize]; snprintf(Latest,sizeof(Latest),"%.*s.state3",(int)sizeof(Path)-4,Path);
      const unsigned Was=Remembered; const int WasRecent=RecentRemembered, WasPlays=Plays;
      assert(!StateOnSdMask); uint8_t Header[kStateFileHeaderSize];
      StateFile_EncodeHeader(&Game,StateFile_GamePayloadLength(&Game),0,Header);
      mkdir(AUTO_HISTORY_ROOT,0775); assert(AutoHistory_Path(Path,2,Older)); *strrchr(Older,'/')=0; mkdir(Older,0775); assert(AutoHistory_Path(Path,2,Older));
      FILE *F=fopen(Older,"wb"); assert(F && fwrite(Header,sizeof(Header),1,F)==1); fclose(F);
      assert(RunLoad(Path)==ESP_OK && StateOnSdMask==1u<<(kAutoStateSlot-1)); struct stat S; assert(!stat(Latest,&S) && stat(Older,&S));
      assert(!unlink(Latest)); *strrchr(Older,'/')=0; assert(!rmdir(Older) && !rmdir(AUTO_HISTORY_ROOT));
      SetActive(false); ClearActiveSave(); Completed=Closed=Errors=0; Remembered=Was; RecentRemembered=WasRecent; Plays=WasPlays; }
    UnmountResult=ESP_FAIL;
    assert(RunLoad(Path)==ESP_FAIL);
    assert(FastForwardUI_Mode()==kSpeedOff); SpeedAlways=false;   /* the failed load took the old game down */
    assert(Completed==0 && Closed==0 && Errors==1 && !Active && Remembered==1 && RecentRemembered==1);
    assert(!Mounted && !Bulk && !Started);
    assert(!SleepLocks);
    UnmountResult=ESP_OK; UseCheats=true; assert(RunLoad(Path)==ESP_OK && SawPatch);
    File=fopen(Path,"rb"); assert(File && !fseek(File,0x200,SEEK_SET) && fgetc(File)==0); assert(!fclose(File));
    /* No game runs any more: a load that fails early leaves normal speed as well. */
    { const bool Was=Active; Active=false; FailCheats=true; FastForwardUI_SetMode(kSpeedOn); assert(RunLoad(Path)!=ESP_OK && FastForwardUI_Mode()==kSpeedOff); Active=Was; FailCheats=false; }
    unsigned OldRemembered=Remembered; FailCheats=true; FastForwardUI_SetMode(kSpeedOn);
    assert(RunLoad(Path)==ESP_ERR_INVALID_CRC && Active && FastForwardUI_Mode()==kSpeedOn && Remembered==OldRemembered && RecentRemembered==OldRemembered);
    SetActive(false); ClearActiveSave();
    FailCheats=false; RecentError=ESP_FAIL; PlayError=ESP_FAIL; unsigned OldCompleted=Completed, OldPlays=Plays;
    assert(RunLoad(Path)==ESP_OK && Active && Completed==OldCompleted+1); /* history failure must not fail a game */
    assert(Plays==OldPlays+1); PlayError=ESP_OK;
    SetActive(false);ClearActiveSave();GGCore=true;SwitchCapable=true;
    unsigned BeforeWrites=Writes,BeforePrepares=Prepares;
    assert(RunLoad(Path)==ESP_ERR_TIMEOUT && Switches==1 && Writes==BeforeWrites && Prepares==BeforePrepares);
    UnmountResult=ESP_FAIL;
    assert(RunLoad(Path)==ESP_FAIL && Switches==1 && !Mounted && !Bulk);
    assert(!unlink(Path));
    puts("PASS: load success follows SD cleanup; cleanup errors retain the menu and stop the failed launch");
    return 0;
}
