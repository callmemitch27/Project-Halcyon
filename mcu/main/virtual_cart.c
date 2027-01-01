#include "gg_cheats.h"
#include "lynx_step.h"
#include "core_switch.h"
#include "boot_resume.h"
#include "virtual_cart.h"
#include "native_state_control.h"
#include "gg_rom.h"
#include "lynx_rom.h"
#include "nes_rom.h"
#include "lynx_hle.h"
#ifdef ESP_PLATFORM
#include "diag_log.h"
#include "trade_partner.h"
#endif
#include "state_save_branch.h"
#include "state_file.h"
#include "last_game.h"
#include "recent_games.h"
#include "play_counts.h"
#include "play_time.h"
#include "auto_state.h"
#include "cheats.h"
#include "cart_backup.h"

#include "cart_bulk.h"
#include "cart_store.h"
#include "cart_link.h"
#include "cart_mapper.h"
#include "cart_rtc.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_console.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "pwrmgr.h"
#include "pc_backup.h"
#include "rom_browser.h"
#include "rom_browser_ui.h"
#include "fast_forward_ui.h"
#include "speed_memory.h"
#include "sd_card.h"
#ifdef ESP_PLATFORM
#include "mbedtls/base64.h"
#endif

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

enum {
    kRomBase = 0x020000,
    kSaveBase = 0x420000,
    kMaximumRomSize = 4 * 1024 * 1024,
    kMaximumSaveSize = 128 * 1024,
    kHeaderSize = 0x150,
    kRomBankSize = 16 * 1024,
    kPathSize = 320,
    kLoadTaskStack = 8 * 1024,
    kLoadTaskPriority = 4,
    kVirtualCommandStop = 0,
    kVirtualCommandStart = 1,
    kVirtualCommandStatus = 2,
    kVirtualCommandPrepare = 3,
    kVirtualCommandSaveBlock = 4,
    kVirtualCommandRtcRestoreLow = 5,
    kVirtualCommandRtcRestoreHigh = 6,
    kVirtualCommandRtcSnapshot = 7,
    kVirtualCommandQuiesce = 8,
    kVirtualCommandResume = 9,
    /* Native states: 10 save, 11 load, 12 status, 13 debug (below). */
    kVirtualCommandStateBlock = 14,
    kVirtualCommandStateImport = 15,
    kStateSlotBase = 0x440000,
    /* Game Gear save states (gg_state_engine.sv): 10 freezes, 14 reads a block,
     * 11 restores a payload staged at ROM address 0x3F0000 (inside the 4 MiB ROM
     * window, above any Game Gear ROM; the MCU rewrites the ROM mirror there
     * afterwards), 16 releases. Status bit 1 = frozen, bit 4 = load complete. */
    kVirtualCommandGGFreeze = 10,
    kVirtualCommandGGLoad = 11,
    kVirtualCommandGGRelease = 16,
    kGGStateRomAddress = 0x3F0000,
    /* Atari Lynx (lynx_board_core.sv, lynx_state_engine.sv): the ROM window
     * holds an info block at 0, the boot ROM at 0x200 and the game file at
     * 0x1000; save states are staged at 0x200000 (65 KiB). */
    kLynxInfoAddress = 0x000000,
    kLynxBiosAddress = 0x000200,
    kLynxFileAddress = 0x001000,
    kLynxStateRomAddress = 0x200000,
    /* NES (nes_state_engine.sv): 21 KiB state image staged at 0x3F0000. */
    kNesStateRomAddress = 0x3F0000,
    /* State blocks are 0-64; the panel framebuffer (diagnostics) is 80-124. */
    kLynxScreenBlock = 80,
    kLynxFlagBios = 0x01,
    kLynxFlagLock60 = 0x02,
    kLynxFlagRotationShift = 2, /* bits 3:2: 0 none, 1 left, 2 right */
    kGGStatusFrozen = 0x02,
    kGGStatusFault = 0x04,
    kGGStatusLoaded = 0x10,
    /* Game Gear battery saves (32 KiB cartridge RAM, also EEPROM games'
     * storage): 17 (before start) arms the import of blocks 9-40 staged at the
     * state address, which the core writes before its first instruction;
     * blocks 9-40 can be read while the game runs. Status bit 5: written since the
     * last block 9 read; bit 6: supported; bit 7: imported at start. */
    kVirtualCommandGGCartImport = 17,
    kGGCartFirstBlock = 9,
    kGGCartBytes = 32 * 1024,
    kGGStatusCartDirty = 0x20,
    kGGStatusCartSave = 0x40,
    kGGStatusImported = 0x80,
    /* 18: 1 KiB cartridge RAM blocks written since the current copy started;
     * 19: blocks written before it (a block 9 command while running starts a
     * copy and moves the flags). */
    kVirtualCommandGGCartWritten = 18,
    kVirtualCommandGGCartSnapshot = 19,
    kGGFullSavePeriod_ms = 30000,
    kVirtualCapabilityRtcState = 1 << 7,
    kVirtualStartMbc1m = 0x80,
    kVirtualStatusEnabled = 1 << 0,
    kVirtualStatusInitialized = 1 << 1,
    kVirtualStatusSavePending = 1 << 2,
    kVirtualStatusDisableSeen = 1 << 3,
    kVirtualStatusResetAsserted = 1 << 4,
    kVirtualStatusResetReleased = 1 << 5,
    kVirtualStatusBootRomHigh = 1 << 6,
    kVirtualStatusBootRomExited = 1 << 7,
    kVirtualStatusPostExitFrame = 1 << 8,
    kVirtualStatusQuiesced = 1 << 9,
    kVirtualBootAttempts = 3,
    kVirtualBootPolls = 200,
    kVirtualFrameWaitMs = 12000, /* GG/Lynx: first displayed frame */
    kVirtualPreparePolls = 100,
    kSaveTaskStack = 6 * 1024,
    kSaveTaskPriority = 3,
    kSavePollPeriod_ms = 250,
    kNativeAutosaveWait_ms = 5000,
    kRtcPersistPeriod_ms = 60 * 1000,
    kForcedSavePasses = 3,
    kRtcStateSize = 4,
};

typedef struct {
    CartMapperInfo_t Mapper;
    uint32_t RomSize;
    uint32_t MappedRomSize;
    uint32_t RamSize;
    uint16_t GlobalChecksum;
    uint16_t Configuration;
    uint8_t ConfigurationHigh;
    uint8_t MapperSelect;
    bool Mbc1m;
    bool GameGear;  /* Game Gear core: .gg, and .sms/.sg (Master System mode) */
    bool Sms;
    bool Lynx;
    LynxRomInfo_t LynxRom;
    bool Nes;
    NesRomInfo_t NesRom;
    char Title[17];
} VirtualCartInfo_t;

/* Core identity byte in the status response (byte 3): 0 GB/GBC, 'G' Game
 * Gear, 'L' Atari Lynx, 'N' NES. */
static uint8_t CoreTag(const VirtualCartInfo_t *pInfo)
{
    return pInfo->GameGear ? 0x47 : pInfo->Lynx ? 0x4c : pInfo->Nes ? 0x4e : 0;
}

static const char *TAG = "VirtualCart";
static const char *RomDirectory = "/sdcard/CHROMAGIC/BACKUPS/";
static portMUX_TYPE StateLock = portMUX_INITIALIZER_UNLOCKED;
static bool Running;
static bool AutosaveRunning;
static bool NativeRequested;
static void (*StateWaitCallback)(void);
void VirtualCart_RegisterStateWait(void (*Callback)(void)) { StateWaitCallback=Callback; }
static bool StateUncertain;
static bool LoadRequested;
static bool Active;
static bool ActiveSavePending;
/* Game Gear: battery save kept in ActiveSavePath, written at the size of the
 * file found at start (128 B EEPROM, 8, 16 or 32 KiB; 32 KiB when new). */
static bool GGCartSave;
/* Battery RAM read and imported through the core's state engine: Game Gear
 * (32 KiB cartridge RAM, blocks 9-40, staged at 0x3F0000 + 9 KiB) and NES
 * games with a battery (8 KiB PRG RAM, blocks 64-71, staged at 0x3F8000;
 * nes_state_engine.sv). Set per game before the save is prepared. */
static uint8_t CartFirstBlock = 9;
static uint32_t CartBytes = 32 * 1024;
static uint32_t CartImportAddress = 0x3F0000 + 9 * 1024;
#define ENGINE_SAVE(Info) ((Info).GameGear || ((Info).Nes && (Info).NesRom.Battery))
static uint32_t GGCartFileSize;
/* Blocks written and not yet saved, and the blocks written in each of the
 * last 40 checks (10 seconds at the 250 ms poll). A block written in 3 or
 * more of them is the game's scratch memory (Shining Force rewrites some
 * every few frames, irregularly); a real in-game save is one burst. Scratch
 * blocks never trigger a save or hold one back; they are still written with
 * any save, and on their own at most every 30 seconds. */
enum { kGGHistory = 40, kGGScratchHits = 3 };
static uint32_t GGPendingBlocks, GGHistory[kGGHistory];
static unsigned GGHistoryNext;
static TickType_t GGLastSave;
static VirtualCartInfo_t ActiveInfo;
static char ActiveSavePath[kPathSize];
static char ActiveRtcPath[kPathSize];
static char ActiveRomPath[kPathSize];
static uint32_t GGRomCrc;
/* SD copy of the native state ("<rom>.state"); empty when unavailable. */
/* Three save-state slots per game: "<rom>.state", ".state2", ".state3". The
 * FPGA has one working slot; FpgaStateOwner names the slot it holds (0: none). */
enum { kStateSlots = 3 };
/* Slots 4 to 7 are the auto saves before the latest (auto_history.h): only
 * loaded, and only once VirtualCart_AutoSaves has found them. */
enum { kStateLoadSlots = kStateSlots + kAutoHistoryFiles };
static char ActiveStatePath[kStateSlots][kPathSize];
static uint8_t StateOnSdMask, FpgaStateOwner;
static bool LastStateSdFailed;
/* The last load found a Game Boy state from a core with another state layout (the
 * standard core's state on gb-gbc-next, or the other way round): not damaged. */
static bool LastStateOtherCore;
static uint32_t ActiveRtcPersistedState;
static bool ActiveRtcPersistedValid;
static bool ActiveRtcSupported;
static TickType_t ActiveRtcLastCheck;
static char PendingPath[kPathSize];
static DRAM_ATTR uint8_t TransferBuffer[kCartBulkBlockSize];
static uint16_t SaveSequence;

static const uint8_t NintendoLogo[48] = {
    0xce, 0xed, 0x66, 0x66, 0xcc, 0x0d, 0x00, 0x0b,
    0x03, 0x73, 0x00, 0x83, 0x00, 0x0c, 0x00, 0x0d,
    0x00, 0x08, 0x11, 0x1f, 0x88, 0x89, 0x00, 0x0e,
    0xdc, 0xcc, 0x6e, 0xe6, 0xdd, 0xdd, 0xd9, 0x99,
    0xbb, 0xbb, 0x67, 0x63, 0x6e, 0x0e, 0xec, 0xcc,
    0xdd, 0xdc, 0x99, 0x9f, 0xbb, 0xb9, 0x33, 0x3e,
};

_Static_assert(kCartMapper_RomOnly == 0 && kCartMapper_Mbc1 == 1 &&
               kCartMapper_Mbc2 == 2 && kCartMapper_Mbc3 == 3 &&
               kCartMapper_Mbc5 == 4 && kCartMapper_Huc1 == 5,
               "FPGA and MCU mapper selectors must agree");

static void ActiveStateGame(StateFileGame_t *pGame);

static bool SetRunning(bool Value)
{
    bool Changed = false;
    portENTER_CRITICAL(&StateLock);
    if (Running != Value && (!Value || (!LoadRequested && !StateUncertain && !NativeRequested)))
    {
        Running = Value;
        if (!Value) AutosaveRunning = false;
        Changed = true;
    }
    portEXIT_CRITICAL(&StateLock);
    return Changed;
}

// Short work that others may wait for (the background save, the state check),
// as opposed to Stop, a ROM load, or another snapshot.
static bool BeginAutosave(void)
{
    portENTER_CRITICAL(&StateLock);
    const bool Available = !Running && !LoadRequested && !StateUncertain && !NativeRequested;
    if (Available) { Running = true; AutosaveRunning = true; }
    portEXIT_CRITICAL(&StateLock);
    return Available;
}

static esp_err_t BeginNativeOperation(void)
{
    const TickType_t Started = xTaskGetTickCount();
    const char *Reason = NULL;
    bool Wait = false;
    portENTER_CRITICAL(&StateLock);
    if (StateUncertain) Reason = "uncertain_restore";
    else if (LoadRequested) Reason = "rom_change";
    else if (NativeRequested) Reason = "native_request_pending";
    else if (Running && !AutosaveRunning) Reason = "operation_busy";
    else {
        // Reserve the next operation so neither autosave nor a ROM change can
        // overtake this request between cleanup and acquiring Running.
        NativeRequested = true;
        Wait = Running;
    }
    portEXIT_CRITICAL(&StateLock);
    if (Reason) {
        printf("STATE_REJECT=%s\n", Reason);
#ifdef ESP_PLATFORM
        if (CoreSwitch_IsCore(kCoreSystem_Lynx)) DiagLog_Append("state reject %s", Reason);
#endif
        return ESP_ERR_INVALID_STATE;
    }
    if (Wait) { printf("STATE_WAIT=autosave\n");if(StateWaitCallback)StateWaitCallback(); }
    for (;;) {
        esp_err_t Result = ESP_ERR_NOT_FINISHED;
        const TickType_t Now = xTaskGetTickCount();
        portENTER_CRITICAL(&StateLock);
        if (StateUncertain || LoadRequested) {
            NativeRequested = false;
            Result = ESP_ERR_INVALID_STATE;
        } else if (!Running) {
            Running = true;
            NativeRequested = false;
            Result = ESP_OK;
        } else if ((TickType_t)(Now - Started) >= pdMS_TO_TICKS(kNativeAutosaveWait_ms)) {
            NativeRequested = false;
            Result = ESP_ERR_TIMEOUT;
        }
        portEXIT_CRITICAL(&StateLock);
        if (Result != ESP_ERR_NOT_FINISHED) {
            if (Result == ESP_ERR_TIMEOUT) printf("STATE_REJECT=autosave_timeout\n");
            if (Result == ESP_ERR_INVALID_STATE) printf("STATE_REJECT=state_changed_while_waiting\n");
            return Result;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static bool SetLoadRequested(bool Value)
{
    portENTER_CRITICAL(&StateLock);
    const bool Changed = LoadRequested != Value && (!Value || (!StateUncertain && !NativeRequested));
    if (Changed) LoadRequested = Value;
    portEXIT_CRITICAL(&StateLock);
    return Changed;
}

static bool BeginRequestedLoad(void)
{
    portENTER_CRITICAL(&StateLock);
    const bool Available = LoadRequested && !Running && !StateUncertain && !NativeRequested;
    if (Available) Running = true;
    portEXIT_CRITICAL(&StateLock);
    return Available;
}

bool VirtualCart_IsBusy(void)
{
    portENTER_CRITICAL(&StateLock);
    const bool Busy = Running || LoadRequested || StateUncertain || NativeRequested;
    portEXIT_CRITICAL(&StateLock);
    return Busy;
}

static uint32_t NativeSession=1;
static void SetActive(bool Value)
{
    bool Changed;
    portENTER_CRITICAL(&StateLock);
    Changed = Active != Value;
    Active = Value;
    if(++NativeSession==0)++NativeSession;
    portEXIT_CRITICAL(&StateLock);

    if (Changed)
    {
        if (Value)
        {
            PwrMgr_InhibitSleep();
        }
        else
        {
            PwrMgr_AllowSleep();
        }
    }
#if defined(ESP_PLATFORM) && defined(CONFIG_CHROMAGIC_WIFI_FILES)
    TradePartner_OnGameChanged();       /* a trade with the game before is over */
#endif
}

bool VirtualCart_ActiveRomPath(char *pPath, size_t Size)
{
    if (!pPath || !Size) return false;
    portENTER_CRITICAL(&StateLock);
    const size_t Length = Active ? strnlen(ActiveRomPath, sizeof(ActiveRomPath)) : 0;
    const bool Fits = Length && Length < Size;
    if (Fits) { memcpy(pPath, ActiveRomPath, Length); pPath[Length] = '\0'; }
    portEXIT_CRITICAL(&StateLock);
    if (!Fits) pPath[0] = '\0';
    return Fits;
}

bool VirtualCart_IsActive(void)
{
    bool Value;
    portENTER_CRITICAL(&StateLock);
    Value = Active;
    portEXIT_CRITICAL(&StateLock);
    return Value;
}

static esp_err_t ResolvePath(const char *pInput, char Output[kPathSize])
{
    if (pInput == NULL || pInput[0] == '\0')
    {
        return ESP_ERR_INVALID_ARG;
    }
    const int Length = pInput[0] == '/'
        ? snprintf(Output, kPathSize, "%s", pInput)
        : snprintf(Output, kPathSize, "%s%s", RomDirectory, pInput);
    if (Length < 0 || Length >= kPathSize)
    {
        return ESP_ERR_INVALID_SIZE;
    }

    const char *pSlash = strrchr(Output, '/');
    const char *pDot = strrchr(Output, '.');
    if (pDot == NULL || (pSlash != NULL && pDot < pSlash) ||
        (strcasecmp(pDot, ".gb") != 0 && strcasecmp(pDot, ".gbc") != 0 && strcasecmp(pDot, ".gg") != 0 &&
         strcasecmp(pDot, ".sms") != 0 && strcasecmp(pDot, ".sg") != 0 && strcasecmp(pDot, ".nes") != 0 &&
         strcasecmp(pDot, ".lnx") != 0 && strcasecmp(pDot, ".lyx") != 0 && strcasecmp(pDot, ".o") != 0))
    {
        return ESP_ERR_NOT_SUPPORTED;
    }
    return ESP_OK;
}

/* Plain-language reason for the last load failure, shown instead of the error
 * name when set (cleared at the start of each load). */
static char LoadFailDetail[56];

static esp_err_t DecodeRomSize(uint8_t Code, uint32_t *pSize)
{
    if (Code <= 8)
    {
        *pSize = 32u * 1024u << Code;
        return ESP_OK;
    }
    if (Code >= 0x52 && Code <= 0x54)
    {
        static const uint8_t Banks[] = {72, 80, 96};
        *pSize = (uint32_t)Banks[Code - 0x52] * kRomBankSize;
        return ESP_OK;
    }
    return ESP_ERR_NOT_SUPPORTED;
}

static esp_err_t ResolveGeometry(const CartMapperInfo_t *pMapper,
                                 uint8_t RomCode, uint8_t RamCode,
                                 uint32_t RomSize, uint32_t *pRamSize)
{
    static const uint32_t RamSizes[] = {
        0, 2u * 1024u, 8u * 1024u, 32u * 1024u,
        128u * 1024u, 64u * 1024u,
    };
    if (RomSize > kMaximumRomSize)
    {
        /* Bigger than the 4 MiB PSRAM ROM window (8 MiB in all, shared with
         * saves and states): say so on the error screen. */
        (void)snprintf(LoadFailDetail, sizeof(LoadFailDetail),
                       "This game is %lu MB.\nThe limit is %u MB.",
                       (unsigned long)(RomSize >> 20),
                       (unsigned)(kMaximumRomSize >> 20));
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (RamCode >= sizeof(RamSizes) / sizeof(RamSizes[0]))
    {
        return ESP_ERR_NOT_SUPPORTED;
    }

    uint32_t MaximumRom;
    uint32_t MaximumRam;
    switch (pMapper->Kind)
    {
        case kCartMapper_RomOnly:
            MaximumRom = 32u * 1024u;
            MaximumRam = 8u * 1024u;
            break;
        case kCartMapper_Mbc1:
            MaximumRom = 2u * 1024u * 1024u;
            MaximumRam = 32u * 1024u;
            break;
        case kCartMapper_Mbc2:
            MaximumRom = 256u * 1024u;
            MaximumRam = 512u;
            break;
        case kCartMapper_Mbc3:
            MaximumRom = (RomCode == 7 || RamCode == 5)
                ? 4u * 1024u * 1024u : 2u * 1024u * 1024u;
            MaximumRam = (RomCode == 7 || RamCode == 5)
                ? 64u * 1024u : 32u * 1024u;
            break;
        case kCartMapper_Mbc5:
            MaximumRom = kMaximumRomSize;
            MaximumRam = pMapper->HasRumble
                ? 64u * 1024u : 128u * 1024u;
            break;
        case kCartMapper_Huc1:
            MaximumRom = 1024u * 1024u;
            MaximumRam = 32u * 1024u;
            break;
        default:
            return ESP_ERR_NOT_SUPPORTED;
    }
    if (RomSize > MaximumRom)
    {
        return ESP_ERR_NOT_SUPPORTED;
    }

    uint32_t RamSize = 0;
    if (pMapper->Kind == kCartMapper_Mbc2)
    {
        RamSize = 512;
    }
    else if (pMapper->HasRam)
    {
        RamSize = RamSizes[RamCode];
        if (RamSize == 0 || RamSize > MaximumRam)
        {
            return ESP_ERR_NOT_SUPPORTED;
        }
    }
    *pRamSize = RamSize;
    return ESP_OK;
}

static uint8_t RamMask(uint32_t RamSize)
{
    switch (RamSize)
    {
        case 2u * 1024u: return 1;
        case 32u * 1024u: return 3;
        case 64u * 1024u: return 7;
        case 128u * 1024u: return 15;
        default: return 0;
    }
}

static void ReadTitle(const uint8_t Header[kHeaderSize], char Title[17])
{
    const size_t Maximum = (Header[0x143] & 0x80) != 0 ? 15 : 16;
    size_t Length = 0;
    while (Length < Maximum)
    {
        const uint8_t Character = Header[0x134 + Length];
        if (Character < 0x20 || Character > 0x7e)
        {
            break;
        }
        Title[Length++] = (char)Character;
    }
    Title[Length] = '\0';
    if (Length == 0)
    {
        memcpy(Title, "UNTITLED", 9);
    }
}

static esp_err_t DecodeHeader(FILE *pRom, VirtualCartInfo_t *pInfo)
{
    uint8_t Header[kHeaderSize];
    if (fseek(pRom, 0, SEEK_SET) != 0 ||
        fread(Header, sizeof(Header), 1, pRom) != 1 ||
        memcmp(&Header[0x104], NintendoLogo, sizeof(NintendoLogo)) != 0)
    {
        return ESP_ERR_INVALID_RESPONSE;
    }

    uint8_t HeaderChecksum = 0;
    for (size_t i = 0x134; i <= 0x14c; ++i)
    {
        HeaderChecksum = (uint8_t)(HeaderChecksum - Header[i] - 1);
    }
    if (HeaderChecksum != Header[0x14d])
    {
        return ESP_ERR_INVALID_CRC;
    }
    if (!CartMapper_Decode(Header[0x147], &pInfo->Mapper))
    {
        return ESP_ERR_NOT_SUPPORTED;
    }

    ESP_RETURN_ON_ERROR(DecodeRomSize(Header[0x148], &pInfo->RomSize),
                        TAG, "unsupported ROM size code");
    ESP_RETURN_ON_ERROR(ResolveGeometry(&pInfo->Mapper, Header[0x148],
                                        Header[0x149], pInfo->RomSize,
                                        &pInfo->RamSize),
                        TAG, "unsupported mapper geometry");
    if (fseek(pRom, 0, SEEK_END) != 0 || ftell(pRom) != (long)pInfo->RomSize)
    {
        return ESP_ERR_INVALID_SIZE;
    }

    pInfo->GlobalChecksum = ((uint16_t)Header[0x14e] << 8) | Header[0x14f];
    pInfo->MapperSelect = (uint8_t)pInfo->Mapper.Kind;
    pInfo->MappedRomSize = 32u * 1024u;
    while (pInfo->MappedRomSize < pInfo->RomSize) pInfo->MappedRomSize <<= 1;
    const uint16_t RomMask = (uint16_t)(pInfo->MappedRomSize / kRomBankSize - 1);
    pInfo->Configuration = pInfo->MapperSelect |
        ((uint16_t)pInfo->Mapper.Type << 3) | ((RomMask & 0x1f) << 11);
    pInfo->ConfigurationHigh = (uint8_t)((RomMask >> 5) & 0x0f) |
        (uint8_t)(RamMask(pInfo->RamSize) << 4);
    ReadTitle(Header, pInfo->Title);

    pInfo->Mbc1m = false;
    if (pInfo->Mapper.Kind == kCartMapper_Mbc1 &&
        pInfo->RomSize >= 0x40114u && fseek(pRom, 0x40104, SEEK_SET) == 0)
    {
        uint8_t Candidate[16];
        pInfo->Mbc1m = fread(Candidate, sizeof(Candidate), 1, pRom) == 1 &&
            memcmp(Candidate, NintendoLogo, sizeof(Candidate)) == 0;
    }
    return fseek(pRom, 0, SEEK_SET) == 0 ? ESP_OK : ESP_FAIL;
}

static esp_err_t VirtualCommandRaw(uint8_t Command, uint16_t Configuration,
                                   uint8_t ConfigurationHigh,
                                   CartLinkResponse_t *pResponse)
{
    const esp_err_t Result = CartLink_VirtualCommand(
        Command, Configuration, ConfigurationHigh, pResponse);
    if (Result != ESP_OK)
    {
        return Result;
    }
    return pResponse->Status == 0 && pResponse->Count == 4
        ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

static esp_err_t VirtualCommand(uint8_t Command,
                                const VirtualCartInfo_t *pInfo,
                                CartLinkResponse_t *pResponse)
{
    return VirtualCommandRaw(
        Command, pInfo != NULL ? pInfo->Configuration : 0,
        pInfo != NULL ? pInfo->ConfigurationHigh : 0, pResponse);
}

/* The Lynx boot ROM (512 bytes, not included): the Lynx folder, the
 * CHROMAGIC/BIOS folder, or next to the game. */
static bool ReadLynxBios(const char *pRomPath, uint8_t Bios[kLynxBiosSize])
{
    char Beside[kPathSize];
    const char *pSlash = strrchr(pRomPath, '/');
    const int Length = pSlash ? (int)(pSlash - pRomPath) : 0;
    snprintf(Beside, sizeof(Beside), "%.*s/lynxboot.img", Length, pRomPath);
    const char *const Paths[] = {
        "/sdcard/CHROMAGIC/BACKUPS/LYNX/lynxboot.img",
        "/sdcard/CHROMAGIC/BIOS/lynxboot.img",
        "/sdcard/CHROMAGIC/BACKUPS/LYNX/[BIOS] Atari Lynx (World).lyx",
        "/sdcard/CHROMAGIC/BIOS/[BIOS] Atari Lynx (World).lyx",
        Beside,
    };
    for (unsigned i = 0; i < sizeof(Paths) / sizeof(Paths[0]); ++i)
    {
        FILE *f = fopen(Paths[i], "rb");
        if (!f) continue;
        const size_t n = fread(Bios, 1, kLynxBiosSize, f);
        const bool Exact = n == kLynxBiosSize && fgetc(f) == EOF;
        fclose(f);
        if (Exact)
        {
            printf("LYNX_BIOS=%s\n", Paths[i]);
            return true;
        }
    }
    return false;
}

/* 60 Hz frame lock for the next Lynx game (lynx_board_core.sv flag bit 1). */
static bool LynxLock60 = true;

/* Normal: SD or cartridge file to PSRAM. Capture: the same, also keeping the
 * blocks the next core's PSRAM self-test overwrites (cart_store.c), before a
 * core switch. Replay: in the Lynx core, the game is already in PSRAM; write
 * the info block and the kept blocks only. */
typedef enum { kUploadNormal, kUploadCapture, kUploadReplay } UploadMode_t;

static esp_err_t ReplayStaged(uint32_t ReplayCrc, uint32_t Size)
{
    for (size_t i = 0; i < CartStore_ReplayCount(); ++i)
    {
        uint32_t Address;
        const uint8_t *pData;
        if (!CartStore_ReplayBlock(i, &Address, &pData)) return ESP_FAIL;
        memcpy(TransferBuffer, pData, sizeof(TransferBuffer));
        ESP_RETURN_ON_ERROR(CartBulk_WritePSRAMBlock(Address, TransferBuffer), TAG, "staged replay");
    }
    printf("VIRTUAL_CART_REPLAY blocks=%u\n", (unsigned)CartStore_ReplayCount());
    GGRomCrc = ReplayCrc;
    RomBrowserUI_SetProgress(Size, Size);
    return ESP_OK;
}

/* Sideways games: the core turns the picture upright and the D-pad with it
 * (lynx_video_bridge.sv). From the .lnx header, else the list of known
 * headerless dumps in lynx_rom.h. */
static uint8_t LynxRotation(FILE *pRom, const VirtualCartInfo_t *pInfo)
{
    const LynxRomInfo_t *pLynx = &pInfo->LynxRom;
    if (pLynx->Bs93) return kLynxRotationNone;
    if (pLynx->Header && (pLynx->Rotation == kLynxRotationLeft || pLynx->Rotation == kLynxRotationRight))
        return pLynx->Rotation;
    const long Start = pLynx->Header ? kLynxHeaderSize : 0;
    if (pLynx->Size < (uint32_t)Start + kLynxRotationProbe || fseek(pRom, Start, SEEK_SET)) return kLynxRotationNone;
    uint8_t Chunk[256];
    uint32_t Crc = 0;
    for (unsigned Done = 0; Done < kLynxRotationProbe; Done += sizeof(Chunk))
    {
        if (fread(Chunk, 1, sizeof(Chunk), pRom) != sizeof(Chunk)) return kLynxRotationNone;
        Crc = StateFile_Crc32(Crc, Chunk, sizeof(Chunk));
    }
    return LynxRom_KnownRotation(Crc);
}

static esp_err_t UploadLynx(FILE *pRom, const VirtualCartInfo_t *pInfo, const char *pPath, UploadMode_t Mode, uint32_t ReplayCrc)
{
    /* Block 0: info block, then the boot ROM at 0x200. */
    memset(TransferBuffer, 0, sizeof(TransferBuffer));
    bool Bios = ReadLynxBios(pPath, TransferBuffer + kLynxBiosAddress);
    uint8_t Stage2[kLynxHleStage2Max];
    size_t Stage2Length = 0;
    uint32_t Stage2Offset = 0;
    if (!Bios && !pInfo->LynxRom.Bs93)
    {
        /* No boot ROM: decrypt the cartridge's loader here and boot it with
         * Halcyon's replacement stub (lynx_hle.c). */
        /* 512 bytes: the loader and, for two-stage loaders, the second chunk. */
        uint8_t Page[512];
        memset(Page, 0, sizeof(Page));
        const long Start = pInfo->LynxRom.Header ? kLynxHeaderSize : 0;
        const size_t Got = fseek(pRom, Start, SEEK_SET) == 0 ? fread(Page, 1, sizeof(Page), pRom) : 0;
        const esp_err_t Hle = LynxHle_BuildBoot(Page, Got, TransferBuffer + kLynxBiosAddress);
        if (Hle != ESP_OK)
        {
            printf("LYNX_BIOS=missing hle=%s (put lynxboot.img in CHROMAGIC/BACKUPS/LYNX)\n", esp_err_to_name(Hle));
            return ESP_ERR_NOT_FOUND;
        }
        printf("LYNX_BIOS=hle blocks=%u\n", 256u - Page[0]);
        size_t Offset = 0;
        if (LynxHle_BuildStage2(Page, Got, &Offset, Stage2, &Stage2Length) == ESP_OK)
        {
            Stage2Offset = (uint32_t)(Start + Offset);
            printf("LYNX_BIOS=hle stage2 offset=%lu bytes=%u\n", (unsigned long)Stage2Offset, (unsigned)Stage2Length);
        }
        Bios = true;
    }
    uint8_t *Info = TransferBuffer + kLynxInfoAddress;
    memcpy(Info, "LXC1", 4);
    const uint32_t Size = pInfo->LynxRom.Size;
    Info[4] = (uint8_t)Size; Info[5] = (uint8_t)(Size >> 8);
    Info[6] = (uint8_t)(Size >> 16); Info[7] = (uint8_t)(Size >> 24);
    /* A cartridge game replayed in the Lynx core: the GB core found the
     * rotation while staging (only the file's first 1 KiB is readable here). */
    const uint8_t Rotation = Mode == kUploadReplay ? CartStore_ReplayRotation() : LynxRotation(pRom, pInfo);
    if (Mode == kUploadCapture) CartStore_StageSetRotation(Rotation);
    if (Rotation) printf("LYNX_ROTATION=%s\n", Rotation == kLynxRotationLeft ? "left" : "right");
    Info[8] = (Bios ? kLynxFlagBios : 0) | (LynxLock60 ? kLynxFlagLock60 : 0) | Rotation << kLynxFlagRotationShift;
    /* The core takes the header's results from here (lynx_board_core.sv). */
    Info[9] = (uint8_t)pInfo->LynxRom.Bank0; Info[10] = (uint8_t)(pInfo->LynxRom.Bank0 >> 8);
    Info[11] = (pInfo->LynxRom.Header ? 1 : 0) | (pInfo->LynxRom.Bs93 ? 2 : 0);
    Info[12] = (uint8_t)pInfo->LynxRom.Load; Info[13] = (uint8_t)(pInfo->LynxRom.Load >> 8);
    ESP_RETURN_ON_ERROR(CartBulk_WritePSRAMBlock(kRomBase, TransferBuffer), TAG, "Lynx info");
    GGRomCrc = 0;
    if (Mode == kUploadReplay) return ReplayStaged(ReplayCrc, Size);
    if (fseek(pRom, 0, SEEK_SET)) return ESP_FAIL;
    for (uint32_t Offset = 0; Offset < Size; Offset += sizeof(TransferBuffer))
    {
        const size_t Count = Size - Offset < sizeof(TransferBuffer) ? Size - Offset : sizeof(TransferBuffer);
        memset(TransferBuffer, 0xff, sizeof(TransferBuffer));
        if (fread(TransferBuffer, 1, Count, pRom) != Count) return ESP_FAIL;
        GGRomCrc = StateFile_Crc32(GGRomCrc, TransferBuffer, Count);
        /* Boot stub without the boot ROM: the second-stage chunk goes in
         * decrypted (after the CRC, which identifies the original file). */
        for (size_t i = 0; i < Stage2Length; ++i)
            if (Stage2Offset + i >= Offset && Stage2Offset + i < Offset + Count)
                TransferBuffer[Stage2Offset + i - Offset] = Stage2[i];
        if (Mode == kUploadCapture)
            CartStore_StageBlock(kRomBase + kLynxFileAddress + Offset, TransferBuffer);
        ESP_RETURN_ON_ERROR(CartBulk_WritePSRAMBlock(kRomBase + kLynxFileAddress + Offset, TransferBuffer),
                            TAG, "Lynx ROM upload");
        RomBrowserUI_SetProgress(Offset + Count, Size);
    }
    return ESP_OK;
}

/* NES: the info block (nes_rom.h) at the start of the ROM window, then PRG
 * and CHR ROM from window offset 0x1000 (nes_board_core.sv). */
/* NES: the 16-byte info block (nes_rom.h) at the window start, PRG + CHR
 * from window offset 0x1000. From a cartridge in another core the GB core
 * stages it all (Capture) and the NES core replays the kept blocks. */
static esp_err_t UploadNes(FILE *pRom, const VirtualCartInfo_t *pInfo, UploadMode_t Mode, uint32_t ReplayCrc)
{
    if (Mode == kUploadReplay) return ReplayStaged(ReplayCrc, pInfo->NesRom.PrgBytes + pInfo->NesRom.ChrBytes);
    memset(TransferBuffer, 0, sizeof(TransferBuffer));
    NesRom_InfoBlock(&pInfo->NesRom, TransferBuffer);
    if (Mode == kUploadCapture) CartStore_StageBlock(kRomBase, TransferBuffer);
    ESP_RETURN_ON_ERROR(CartBulk_WritePSRAMBlock(kRomBase, TransferBuffer), TAG, "NES info");
    const uint32_t Size = pInfo->NesRom.PrgBytes + pInfo->NesRom.ChrBytes;
    printf("NES_ROM mapper=%u.%u prg=%lu chr=%lu flags=0x%02x\n", (unsigned)pInfo->NesRom.Mapper,
           (unsigned)pInfo->NesRom.Submapper, (unsigned long)pInfo->NesRom.PrgBytes,
           (unsigned long)pInfo->NesRom.ChrBytes, (unsigned)pInfo->NesRom.Flags);
    GGRomCrc = 0;
    if (fseek(pRom, (long)pInfo->NesRom.DataOffset, SEEK_SET)) return ESP_FAIL;
    for (uint32_t Offset = 0; Offset < Size; Offset += sizeof(TransferBuffer))
    {
        const size_t Count = Size - Offset < sizeof(TransferBuffer) ? Size - Offset : sizeof(TransferBuffer);
        memset(TransferBuffer, 0xff, sizeof(TransferBuffer));
        if (fread(TransferBuffer, 1, Count, pRom) != Count) return ESP_FAIL;
        /* The ROM's CRC identifies the game in its save-state files. */
        GGRomCrc = StateFile_Crc32(GGRomCrc, TransferBuffer, Count);
        if (Mode == kUploadCapture) CartStore_StageBlock(kRomBase + kNesFileAddress + Offset, TransferBuffer);
        ESP_RETURN_ON_ERROR(CartBulk_WritePSRAMBlock(kRomBase + kNesFileAddress + Offset, TransferBuffer),
                            TAG, "NES ROM upload");
        RomBrowserUI_SetProgress(Offset + Count, Size);
    }
    return ESP_OK;
}

/* Game Gear from a cartridge: read each ROM block once and write it to
 * every mirror position (the SD path rereads the file for each mirror, too
 * slow over the cartridge bus). Same PSRAM contents as UploadRomPatched. */
static esp_err_t UploadGGOnce(FILE *pRom, const VirtualCartInfo_t *pInfo, UploadMode_t Mode, uint32_t ReplayCrc)
{
    if (Mode == kUploadReplay) return ReplayStaged(ReplayCrc, pInfo->RomSize);
    GGRomCrc = 0;
    if (pInfo->RomSize == 0 || (pInfo->RomSize % sizeof(TransferBuffer)) || fseek(pRom, 0, SEEK_SET)) return ESP_FAIL;
    for (uint32_t Offset = 0; Offset < pInfo->RomSize; Offset += sizeof(TransferBuffer))
    {
        if (fread(TransferBuffer, 1, sizeof(TransferBuffer), pRom) != sizeof(TransferBuffer)) return ESP_FAIL;
        GGRomCrc = StateFile_Crc32(GGRomCrc, TransferBuffer, sizeof(TransferBuffer));
        for (uint32_t Base = 0; Base + Offset < kMaximumRomSize; Base += pInfo->RomSize)
        {
            if (Mode == kUploadCapture) CartStore_StageBlock(kRomBase + Base + Offset, TransferBuffer);
            ESP_RETURN_ON_ERROR(CartBulk_WritePSRAMBlock(kRomBase + Base + Offset, TransferBuffer), TAG, "GG ROM upload");
        }
        RomBrowserUI_SetProgress(Offset + sizeof(TransferBuffer), pInfo->RomSize);
    }
    return ESP_OK;
}

static esp_err_t UploadRomPatched(FILE *pRom, const VirtualCartInfo_t *pInfo, const CheatPlan_t *Cheats)
{
    if (pInfo->GameGear) {
        /* Fill the entire bounded region, matching the simulator's mirroring.
         * Rewind only at ROM boundaries; never upload GB cheats or save bytes. */
        GGRomCrc=0;
        for (uint32_t offset=0;offset<kMaximumRomSize;offset+=sizeof(TransferBuffer)) {
            if (offset % pInfo->RomSize == 0 && fseek(pRom,0,SEEK_SET)) return ESP_FAIL;
            if (fread(TransferBuffer,1,sizeof(TransferBuffer),pRom)!=sizeof(TransferBuffer)) return ESP_FAIL;
            /* The ROM's CRC identifies the game in its save-state files. */
            if (offset<pInfo->RomSize) GGRomCrc=StateFile_Crc32(GGRomCrc,TransferBuffer,sizeof(TransferBuffer));
            ESP_RETURN_ON_ERROR(CartBulk_WritePSRAMBlock(kRomBase+offset,TransferBuffer), TAG,"GG ROM upload");
            RomBrowserUI_SetProgress(offset+sizeof(TransferBuffer),kMaximumRomSize);
        }
        return ESP_OK;
    }
    uint32_t Sum = 0;
    const uint32_t Total = pInfo->MappedRomSize + pInfo->RamSize;
    for (uint32_t Offset = 0; Offset < pInfo->MappedRomSize;
         Offset += sizeof(TransferBuffer))
    {
        if (Offset < pInfo->RomSize)
        {
            if (fread(TransferBuffer, sizeof(TransferBuffer), 1, pRom) != 1)
                return ESP_FAIL;
        }
        else
        {
            memset(TransferBuffer, 0xff, sizeof(TransferBuffer));
        }
        for (size_t i = 0; i < sizeof(TransferBuffer); ++i)
        {
            const uint32_t Address = Offset + i;
            if (Address < pInfo->RomSize && Address != 0x14e && Address != 0x14f)
            {
                Sum += TransferBuffer[i];
            }
        }
        if (Cheats && Offset < pInfo->RomSize)
            ESP_RETURN_ON_ERROR(Cheats_Apply(Cheats, Offset, TransferBuffer, sizeof(TransferBuffer)), TAG, "cheat original bytes");
        ESP_RETURN_ON_ERROR(CartBulk_WritePSRAMBlock(kRomBase + Offset,
                                                     TransferBuffer),
                            TAG, "ROM QSPI upload");
        RomBrowserUI_SetProgress(Offset + sizeof(TransferBuffer), Total);
        if ((Offset & ((512u * 1024u) - 1u)) == 0)
        {
            printf("VIRTUAL_CART_PROGRESS loaded=%lu total=%lu\n",
                   (unsigned long)(Offset + sizeof(TransferBuffer)),
                   (unsigned long)pInfo->MappedRomSize);
        }
    }
    /* The boot ROM checks the header checksum, not this optional whole-ROM
     * checksum. Prototypes, homebrew and rereleases often leave it stale.
     * CartBulk_WritePSRAMBlock still checks transfer completion, and all
     * read/transport errors remain fatal. This sum covers source bytes only. */
    if ((uint16_t)Sum != pInfo->GlobalChecksum)
    {
        /* This build disables ESP_LOG macros. Keep this diagnostic visible
         * on the console, like the other VIRTUAL_CART status messages. */
        printf("VIRTUAL_CART_CHECKSUM_WARNING stored=%04x actual=%04x\n",
               (unsigned)pInfo->GlobalChecksum, (unsigned)(uint16_t)Sum);
    }
    return ESP_OK;
}

#ifndef ESP_PLATFORM
static esp_err_t UploadRom(FILE *Rom, const VirtualCartInfo_t *Info)
{ return UploadRomPatched(Rom, Info, NULL); }
#endif

static esp_err_t MakeCompanionPath(const char *pRomPath,
                                   const char Extension[5],
                                   char Output[kPathSize])
{
    /* Cartridge games keep their saves on the SD card. */
    char Base[kPathSize];
    if (CartStore_IsCartPath(pRomPath))
    {
        ESP_RETURN_ON_ERROR(CartStore_SidecarBase(pRomPath, Base, sizeof(Base)), TAG, "cart save path");
        pRomPath = Base;
    }
    const int Length = snprintf(Output, kPathSize, "%s", pRomPath);
    if (Length < 0 || Length >= kPathSize)
    {
        return ESP_ERR_INVALID_SIZE;
    }
    char *pDot = strrchr(Output, '.');
    if (pDot == NULL || (size_t)(pDot - Output) + 5 > kPathSize)
    {
        return ESP_ERR_INVALID_ARG;
    }
    memcpy(pDot, Extension, 5);
    return ESP_OK;
}

static esp_err_t MakeSavePath(const char *pRomPath, bool Lowercase,
                              char SavePath[kPathSize])
{
    return MakeCompanionPath(pRomPath, Lowercase ? ".sav" : ".SAV",
                             SavePath);
}

static esp_err_t MakeStatePath(const char *pRomPath, unsigned Slot,
                               char StatePath[kPathSize])
{
    static const char *const Extensions[kStateSlots] = {".state", ".state2", ".state3"};
    char Base[kPathSize];
    if (CartStore_IsCartPath(pRomPath))
    {
        if (CartStore_SidecarBase(pRomPath, Base, sizeof(Base)) != ESP_OK) { StatePath[0] = '\0'; return ESP_ERR_INVALID_SIZE; }
        pRomPath = Base;
    }
    const int Length = snprintf(StatePath, kPathSize, "%s", pRomPath);
    char *pDot = Length > 0 && Length < kPathSize ? strrchr(StatePath, '.') : NULL;
    /* Leave room for the ".tmp"/".old" publication sidecars. */
    if (Slot < 1 || Slot > kStateSlots || pDot == NULL ||
        (size_t)(pDot - StatePath) + strlen(Extensions[Slot - 1]) + 1 + 4 > kPathSize)
    {
        StatePath[0] = '\0';
        return ESP_ERR_INVALID_SIZE;
    }
    strcpy(pDot, Extensions[Slot - 1]);
    return ESP_OK;
}

static esp_err_t MakeRtcPath(const char *pRomPath, bool Lowercase,
                             char RtcPath[kPathSize])
{
    return MakeCompanionPath(pRomPath, Lowercase ? ".rtc" : ".RTC",
                             RtcPath);
}

static esp_err_t MakeSidecarPath(const char *pPath, const char *pSuffix,
                                 char Output[kPathSize]);

static esp_err_t ReadRtcFile(const char *pPath, uint32_t *pState)
{
    FILE *pRtc = fopen(pPath, "rb");
    if (pRtc == NULL)
    {
        return errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;
    }

    uint8_t Encoded[kRtcStateSize];
    esp_err_t Result = ESP_OK;
    if (fseek(pRtc, 0, SEEK_END) != 0 ||
        ftell(pRtc) != kRtcStateSize ||
        fseek(pRtc, 0, SEEK_SET) != 0 ||
        fread(Encoded, sizeof(Encoded), 1, pRtc) != 1)
    {
        Result = ESP_ERR_INVALID_SIZE;
    }
    if (fclose(pRtc) != 0 && Result == ESP_OK)
    {
        Result = ESP_FAIL;
    }
    if (Result != ESP_OK)
    {
        return Result;
    }

    const uint32_t State = (uint32_t)Encoded[0] |
        ((uint32_t)Encoded[1] << 8) |
        ((uint32_t)Encoded[2] << 16) |
        ((uint32_t)Encoded[3] << 24);
    if (!CartRtc_IsStateValid(State))
    {
        return ESP_ERR_INVALID_RESPONSE;
    }
    *pState = State;
    return ESP_OK;
}

static esp_err_t TryRtcFile(const char *pFinal, uint32_t *pState,
                            bool *pPresent, bool *pInvalid)
{
    *pPresent = false;
    *pInvalid = false;

    char Old[kPathSize];
    ESP_RETURN_ON_ERROR(MakeSidecarPath(pFinal, ".old", Old), TAG,
                        "RTC recovery path");

    const esp_err_t FinalResult = ReadRtcFile(pFinal, pState);
    if (FinalResult == ESP_OK)
    {
        *pPresent = true;
        if (unlink(Old) != 0 && errno != ENOENT)
        {
            printf("VIRTUAL_CART_RTC cleanup=deferred path=%s\n", Old);
        }
        return ESP_OK;
    }
    if (FinalResult != ESP_ERR_NOT_FOUND &&
        FinalResult != ESP_ERR_INVALID_SIZE &&
        FinalResult != ESP_ERR_INVALID_RESPONSE)
    {
        return FinalResult;
    }

    uint32_t OldState = 0;
    const esp_err_t OldResult = ReadRtcFile(Old, &OldState);
    if (OldResult == ESP_OK)
    {
        if (FinalResult != ESP_ERR_NOT_FOUND && unlink(pFinal) != 0)
        {
            return ESP_FAIL;
        }
        if (rename(Old, pFinal) != 0)
        {
            return ESP_FAIL;
        }
        *pState = OldState;
        *pPresent = true;
        printf("VIRTUAL_CART_RTC recovered=%s\n", pFinal);
        return ESP_OK;
    }
    if (OldResult != ESP_ERR_NOT_FOUND &&
        OldResult != ESP_ERR_INVALID_SIZE &&
        OldResult != ESP_ERR_INVALID_RESPONSE)
    {
        return OldResult;
    }

    *pInvalid = FinalResult != ESP_ERR_NOT_FOUND ||
                OldResult != ESP_ERR_NOT_FOUND;
    return ESP_OK;
}

static esp_err_t MakeSidecarPath(const char *pPath, const char *pSuffix,
                                 char Output[kPathSize])
{
    const int Length = snprintf(Output, kPathSize, "%s%s", pPath, pSuffix);
    return Length >= 0 && Length < kPathSize
        ? ESP_OK : ESP_ERR_INVALID_SIZE;
}

static esp_err_t RecoverSavePublish(const char *pFinal)
{
    char Old[kPathSize];
    ESP_RETURN_ON_ERROR(MakeSidecarPath(pFinal, ".old", Old), TAG,
                        "save recovery path");

    struct stat Stat;
    if (stat(Old, &Stat) != 0)
    {
        return errno == ENOENT ? ESP_OK : ESP_FAIL;
    }
    if (stat(pFinal, &Stat) == 0)
    {
        return unlink(Old) == 0 ? ESP_OK : ESP_FAIL;
    }
    if (errno != ENOENT)
    {
        return ESP_FAIL;
    }
    return rename(Old, pFinal) == 0 ? ESP_OK : ESP_FAIL;
}

static esp_err_t ActiveStateLayout(StateFileGame_t *pGame);

/* SD mounted, the auto save of the game just loaded is missing. */
static bool RecoverAutoState(void)
{
    const char *const pPath = ActiveStatePath[kAutoStateSlot - 1];
    char Temp[kPathSize];
    StateFileGame_t Game;
    struct stat Stat;
    if (!pPath[0] || RecoverSavePublish(pPath) != ESP_OK || MakeSidecarPath(pPath, ".tmp", Temp) != ESP_OK) return false;
    if (stat(pPath, &Stat) == 0) return true;
    ActiveStateGame(&Game);
    if (ActiveStateLayout(&Game) != ESP_OK) return false;
    return AutoHistory_Recover(ActiveRomPath, pPath, Temp, &Game);
}

static esp_err_t FinishSaveFile(FILE **ppFile)
{
    if (ppFile == NULL || *ppFile == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    FILE *pFile = *ppFile;
    esp_err_t Result = ESP_OK;
    if (fflush(pFile) != 0 || fsync(fileno(pFile)) != 0)
    {
        Result = ESP_FAIL;
    }
    if (fclose(pFile) != 0)
    {
        Result = ESP_FAIL;
    }
    *ppFile = NULL;
    return Result;
}

static esp_err_t PublishSaveTemp(const char *pFinal, const char *pTemp,
                                 uint32_t ExpectedSize)
{
    char Old[kPathSize];
    ESP_RETURN_ON_ERROR(MakeSidecarPath(pFinal, ".old", Old), TAG,
                        "save old path");
    ESP_RETURN_ON_ERROR(RecoverSavePublish(pFinal), TAG,
                        "recover prior save publication");

    bool Staged = false;
    struct stat Stat;
    if (stat(pFinal, &Stat) == 0)
    {
        if (rename(pFinal, Old) != 0)
        {
            return ESP_FAIL;
        }
        Staged = true;
    }
    else if (errno != ENOENT)
    {
        return ESP_FAIL;
    }

    if (rename(pTemp, pFinal) != 0)
    {
        if (Staged) (void)rename(Old, pFinal);
        return ESP_FAIL;
    }
    if (stat(pFinal, &Stat) != 0 || Stat.st_size != (off_t)ExpectedSize)
    {
        (void)unlink(pFinal);
        if (Staged) (void)rename(Old, pFinal);
        return ESP_ERR_INVALID_SIZE;
    }
    if (Staged && unlink(Old) != 0)
    {
        return ESP_FAIL;
    }
    return ESP_OK;
}

static esp_err_t LoadRtcState(const char *pRomPath,
                              const VirtualCartInfo_t *pInfo,
                              char SelectedPath[kPathSize],
                              uint32_t *pState, bool *pPresent)
{
    if (SelectedPath == NULL || pState == NULL || pPresent == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    SelectedPath[0] = '\0';
    *pState = 0;
    *pPresent = false;
    if (!pInfo->Mapper.HasRtc)
    {
        return ESP_OK;
    }

    char UpperPath[kPathSize];
    char LowerPath[kPathSize];
    ESP_RETURN_ON_ERROR(MakeRtcPath(pRomPath, false, UpperPath), TAG,
                        "RTC path");
    ESP_RETURN_ON_ERROR(MakeRtcPath(pRomPath, true, LowerPath), TAG,
                        "RTC path");

    bool UpperPresent = false;
    bool UpperInvalid = false;
    ESP_RETURN_ON_ERROR(TryRtcFile(UpperPath, pState, &UpperPresent,
                                   &UpperInvalid),
                        TAG, "read uppercase RTC");
    if (UpperPresent)
    {
        (void)snprintf(SelectedPath, kPathSize, "%s", UpperPath);
        *pPresent = true;
        printf("VIRTUAL_CART_RTC source=%s state=%08lx\n", UpperPath,
               (unsigned long)*pState);
        return ESP_OK;
    }

    bool LowerPresent = false;
    bool LowerInvalid = false;
    ESP_RETURN_ON_ERROR(TryRtcFile(LowerPath, pState, &LowerPresent,
                                   &LowerInvalid),
                        TAG, "read lowercase RTC");
    if (LowerPresent)
    {
        (void)snprintf(SelectedPath, kPathSize, "%s", LowerPath);
        *pPresent = true;
        printf("VIRTUAL_CART_RTC source=%s state=%08lx\n", LowerPath,
               (unsigned long)*pState);
        return ESP_OK;
    }

    const char *pSelected = UpperInvalid ? UpperPath :
                            LowerInvalid ? LowerPath : UpperPath;
    (void)snprintf(SelectedPath, kPathSize, "%s", pSelected);
    *pState = 0;
    if (UpperInvalid || LowerInvalid)
    {
        printf("VIRTUAL_CART_RTC source=invalid-reset path=%s state=00000000\n",
               pSelected);
    }
    else
    {
        printf("VIRTUAL_CART_RTC source=new state=00000000\n");
    }
    return ESP_OK;
}

static esp_err_t RestoreRtcState(const VirtualCartInfo_t *pInfo,
                                 uint32_t State, bool RtcSupported)
{
    if (!pInfo->Mapper.HasRtc || !RtcSupported)
    {
        return ESP_OK;
    }
    if (!CartRtc_IsStateValid(State))
    {
        return ESP_ERR_INVALID_ARG;
    }

    CartLinkResponse_t Response = {0};
    ESP_RETURN_ON_ERROR(
        VirtualCommandRaw(kVirtualCommandRtcRestoreLow,
                          (uint16_t)State, 0, &Response),
        TAG, "restore RTC low word");
    return VirtualCommandRaw(kVirtualCommandRtcRestoreHigh,
                             (uint16_t)(State >> 16), 0, &Response);
}

static esp_err_t QueryRtcState(uint32_t *pState)
{
    if (pState == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    CartLinkResponse_t Response = {0};
    ESP_RETURN_ON_ERROR(
        VirtualCommandRaw(kVirtualCommandRtcSnapshot, 0, 0, &Response),
        TAG, "snapshot RTC");
    const uint32_t State = (uint32_t)Response.Data[0] |
        ((uint32_t)Response.Data[1] << 8) |
        ((uint32_t)Response.Data[2] << 16) |
        ((uint32_t)Response.Data[3] << 24);
    if (!CartRtc_IsStateValid(State))
    {
        return ESP_ERR_INVALID_RESPONSE;
    }
    *pState = State;
    return ESP_OK;
}

static esp_err_t PersistActiveRtc(void)
{
    if (!Active || !ActiveInfo.Mapper.HasRtc || !ActiveRtcSupported ||
        ActiveRtcPath[0] == '\0')
    {
        return ESP_OK;
    }

    uint32_t State;
    ESP_RETURN_ON_ERROR(QueryRtcState(&State), TAG, "read active RTC");
    ActiveRtcLastCheck = xTaskGetTickCount();
    if (ActiveRtcPersistedValid && State == ActiveRtcPersistedState)
    {
        return ESP_OK;
    }

    char Temp[kPathSize];
    ESP_RETURN_ON_ERROR(MakeSidecarPath(ActiveRtcPath, ".tmp", Temp), TAG,
                        "RTC temporary path");
    ESP_RETURN_ON_ERROR(RecoverSavePublish(ActiveRtcPath), TAG,
                        "recover RTC publication");
    if (unlink(Temp) != 0 && errno != ENOENT)
    {
        return ESP_FAIL;
    }

    FILE *pRtc = fopen(Temp, "wb");
    SDCard_TuneWrite(pRtc);
    if (pRtc == NULL)
    {
        return ESP_FAIL;
    }
    if (setvbuf(pRtc, NULL, _IONBF, 0) != 0)
    {
        (void)fclose(pRtc);
        (void)unlink(Temp);
        return ESP_FAIL;
    }
    const uint8_t Encoded[kRtcStateSize] = {
        (uint8_t)State,
        (uint8_t)(State >> 8),
        (uint8_t)(State >> 16),
        (uint8_t)(State >> 24),
    };
    esp_err_t Result = fwrite(Encoded, sizeof(Encoded), 1, pRtc) == 1
        ? ESP_OK : ESP_FAIL;
    if (Result == ESP_OK)
    {
        Result = FinishSaveFile(&pRtc);
    }
    else
    {
        (void)fclose(pRtc);
        pRtc = NULL;
    }
    if (Result == ESP_OK)
    {
        Result = PublishSaveTemp(ActiveRtcPath, Temp, kRtcStateSize);
    }
    if (Result != ESP_OK)
    {
        (void)unlink(Temp);
        return Result;
    }

    ActiveRtcPersistedState = State;
    ActiveRtcPersistedValid = true;
    printf("VIRTUAL_CART_RTC=PASS path=%s state=%08lx\n", ActiveRtcPath,
           (unsigned long)State);
    return ESP_OK;
}

static esp_err_t UploadSave(const char *pRomPath,
                            const VirtualCartInfo_t *pInfo,
                            char SelectedPath[kPathSize])
{
    SelectedPath[0] = '\0';
    if (pInfo->RamSize == 0)
    {
        return ESP_OK;
    }

    char SavePath[kPathSize] = {0};
    FILE *pSave = NULL;
    if (pInfo->Mapper.HasBattery)
    {
        ESP_RETURN_ON_ERROR(MakeSavePath(pRomPath, false, SavePath), TAG,
                            "save path");
        ESP_RETURN_ON_ERROR(RecoverSavePublish(SavePath), TAG,
                            "recover uppercase save");
        pSave = fopen(SavePath, "rb");
        if (pSave == NULL && errno == ENOENT)
        {
            ESP_RETURN_ON_ERROR(MakeSavePath(pRomPath, true, SavePath), TAG,
                                "save path");
            ESP_RETURN_ON_ERROR(RecoverSavePublish(SavePath), TAG,
                                "recover lowercase save");
            pSave = fopen(SavePath, "rb");
        }
    }

    if (pSave != NULL)
    {
        if (fseek(pSave, 0, SEEK_END) != 0 ||
            ftell(pSave) != (long)pInfo->RamSize ||
            fseek(pSave, 0, SEEK_SET) != 0)
        {
            fclose(pSave);
            return ESP_ERR_INVALID_SIZE;
        }
        printf("VIRTUAL_CART_SAVE source=%s bytes=%lu\n", SavePath,
               (unsigned long)pInfo->RamSize);
    }
    else if (pInfo->Mapper.HasBattery && errno != ENOENT)
    {
        return ESP_FAIL;
    }
    else if (pInfo->Mapper.HasBattery)
    {
        printf("VIRTUAL_CART_SAVE source=new bytes=%lu\n",
               (unsigned long)pInfo->RamSize);
    }
    else
    {
        printf("VIRTUAL_CART_SAVE source=volatile bytes=%lu\n",
               (unsigned long)pInfo->RamSize);
    }

    if (pInfo->Mapper.HasBattery)
    {
        (void)snprintf(SelectedPath, kPathSize, "%s", SavePath);
    }

    esp_err_t Result = ESP_OK;
    for (uint32_t Offset = 0; Offset < pInfo->RamSize;
         Offset += sizeof(TransferBuffer))
    {
        memset(TransferBuffer, 0xff, sizeof(TransferBuffer));
        if (pSave != NULL && Offset < pInfo->RamSize)
        {
            const size_t Remaining = pInfo->RamSize - Offset;
            const size_t Count = Remaining < sizeof(TransferBuffer)
                ? Remaining : sizeof(TransferBuffer);
            if (fread(TransferBuffer, Count, 1, pSave) != 1)
            {
                Result = ESP_FAIL;
                break;
            }
        }
        Result = CartBulk_WritePSRAMBlock(kSaveBase + Offset,
                                          TransferBuffer);
        if (Result != ESP_OK)
        {
            break;
        }
        const uint32_t SaveComplete =
            (Offset + sizeof(TransferBuffer) < pInfo->RamSize)
                ? Offset + sizeof(TransferBuffer) : pInfo->RamSize;
        RomBrowserUI_SetProgress(pInfo->MappedRomSize + SaveComplete,
                                 pInfo->MappedRomSize + pInfo->RamSize);
    }
    if (pSave != NULL && fclose(pSave) != 0 && Result == ESP_OK)
    {
        Result = ESP_FAIL;
    }
    return Result;
}

static esp_err_t ReadNativeStatus(uint32_t *status);
static esp_err_t RestoreGGRomMirror(void);
#ifdef ESP_PLATFORM
static void LynxDiagMaybeStart(void);
#endif

static esp_err_t QueryVirtualSaveDirty(bool *pDirty)
{
    if (pDirty == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (ENGINE_SAVE(ActiveInfo))
    {
        uint32_t Status = 0;
        ESP_RETURN_ON_ERROR(ReadNativeStatus(&Status), TAG, "GG save status");
        *pDirty = (Status & kGGStatusCartDirty) != 0;
        return ESP_OK;
    }
    CartLinkResponse_t Response = {0};
    ESP_RETURN_ON_ERROR(VirtualCommand(kVirtualCommandStatus, NULL,
                                       &Response),
                        TAG, "virtual save status");
    *pDirty = (Response.Data[0] & kVirtualStatusSavePending) != 0;
    return ESP_OK;
}

static esp_err_t ReadGGCartBlocks(uint8_t Command, uint32_t *pBlocks)
{
    CartLinkResponse_t Response = {0};
    ESP_RETURN_ON_ERROR(VirtualCommandRaw(Command, 0, 0, &Response), TAG, "GG cart blocks");
    *pBlocks = (uint32_t)Response.Data[0] | (uint32_t)Response.Data[1] << 8 |
               (uint32_t)Response.Data[2] << 16 | (uint32_t)Response.Data[3] << 24;
    return ESP_OK;
}

static uint32_t GGChronicBlocks(void)
{
    uint32_t Scratch = 0;
    for (unsigned Block = 0; Block < 32; ++Block)
    {
        unsigned Hits = 0;
        for (unsigned i = 0; i < kGGHistory; ++i) Hits += (GGHistory[i] >> Block) & 1u;
        if (Hits >= kGGScratchHits) Scratch |= 1u << Block;
    }
    return Scratch;
}

static void GGRecordCheck(uint32_t Written)
{
    GGHistory[GGHistoryNext] = Written;
    GGHistoryNext = (GGHistoryNext + 1) % kGGHistory;
}

/* Game Gear: decide whether the battery save needs writing. Needs no SD card:
 * while the game runs, a block 9 command (its data is not fetched) moves the
 * written-block flags into the snapshot, which is added to the pending set.
 * Force: save anything pending (game switch, state load). */
static esp_err_t GGCartSaveDue(bool Force, bool *pDue)
{
    *pDue = false;
    if (!GGCartSave || ActiveSavePath[0] == '\0') { ActiveSavePending = false; return ESP_OK; }
    uint32_t Status = 0;
    ESP_RETURN_ON_ERROR(ReadNativeStatus(&Status), TAG, "GG save status");
    const bool Frozen = (Status & kGGStatusFrozen) != 0;
    if ((Status & kGGStatusCartDirty) && !Frozen)
    {
        if (++SaveSequence == 0) ++SaveSequence;
        CartLinkResponse_t Response = {0};
        uint32_t Snapshot = 0;
        ESP_RETURN_ON_ERROR(VirtualCommandRaw(kVirtualCommandStateBlock, SaveSequence,
                                              CartFirstBlock, &Response), TAG, "GG save latch");
        ESP_RETURN_ON_ERROR(ReadGGCartBlocks(kVirtualCommandGGCartSnapshot, &Snapshot), TAG, "GG snapshot");
        GGPendingBlocks |= Snapshot;
        GGRecordCheck(Snapshot);
    }
    else if (!(Status & kGGStatusCartDirty))
    {
        GGRecordCheck(0);
    }
    /* Frozen (state load): the game cannot write; a forced save covers it. */
    if (Frozen && (Status & kGGStatusCartDirty)) GGPendingBlocks |= 0xffffffffu;
    const bool Stale = GGPendingBlocks &&
        (TickType_t)(xTaskGetTickCount() - GGLastSave) >= pdMS_TO_TICKS(kGGFullSavePeriod_ms);
    *pDue = ActiveSavePending || (GGPendingBlocks & ~GGChronicBlocks()) ||
            ((Force || Stale) && GGPendingBlocks);
    return ESP_OK;
}

/* Game Gear: copy cartridge RAM (blocks 9-40) to the .SAV while the game runs,
 * streamed 1 KiB at a time into a temporary file (no heap buffer). The copy
 * is refused and retried when a block that is not scratch memory was written
 * during it; while frozen the game cannot write, so the copy is complete. A
 * file smaller than the RAM grows to 32 KiB once the game writes past it. */
static esp_err_t GGCartCopy(void)
{
    uint32_t Status = 0;
    ESP_RETURN_ON_ERROR(ReadNativeStatus(&Status), TAG, "GG save status");
    const bool Frozen = (Status & kGGStatusFrozen) != 0;
    const uint32_t FileBlocks = GGCartFileSize < kCartBulkBlockSize ? 1 : GGCartFileSize / kCartBulkBlockSize;
    if (FileBlocks < CartBytes / kCartBulkBlockSize && (GGPendingBlocks >> FileBlocks) != 0 && GGPendingBlocks != 0xffffffffu)
    {
        printf("VIRTUAL_CART_SAVE grow=%lu->%u\n", (unsigned long)GGCartFileSize, (unsigned)CartBytes);
        GGCartFileSize = CartBytes;
    }
    char Temp[kPathSize];
    ESP_RETURN_ON_ERROR(MakeSidecarPath(ActiveSavePath, ".tmp", Temp), TAG, "save temporary path");
    ESP_RETURN_ON_ERROR(RecoverSavePublish(ActiveSavePath), TAG, "recover save publication");
    if (unlink(Temp) != 0 && errno != ENOENT) return ESP_FAIL;
    FILE *pSave = fopen(Temp, "wb");
    SDCard_TuneWrite(pSave);
    if (pSave == NULL) return ESP_FAIL;
    esp_err_t Result = ESP_OK;
    uint32_t Copied = 0;
    for (uint32_t Offset = 0; Result == ESP_OK && Offset < GGCartFileSize; Offset += kCartBulkBlockSize)
    {
        if (++SaveSequence == 0) ++SaveSequence;
        CartLinkResponse_t Response = {0};
        Result = VirtualCommandRaw(kVirtualCommandStateBlock, SaveSequence,
                                   (uint8_t)(CartFirstBlock + Offset / kCartBulkBlockSize), &Response);
        if (Result == ESP_OK)
            Result = CartBulk_ReadVirtualBlock(SaveSequence, TransferBuffer);
        if (Result == ESP_OK && Offset == 0 && !Frozen)
        {
            /* This first read started the copy: what was written since the
             * decision is pending too. */
            uint32_t Snapshot = 0;
            Result = ReadGGCartBlocks(kVirtualCommandGGCartSnapshot, &Snapshot);
            GGPendingBlocks |= Snapshot;
        }
        const uint32_t Count = GGCartFileSize - Offset < kCartBulkBlockSize
            ? GGCartFileSize - Offset : kCartBulkBlockSize;
        if (Result == ESP_OK && fwrite(TransferBuffer, 1, Count, pSave) != Count) Result = ESP_FAIL;
        Copied |= 1u << (Offset / kCartBulkBlockSize);
    }
    if (Result == ESP_OK && !Frozen)
    {
        uint32_t During = 0;
        Result = ReadGGCartBlocks(kVirtualCommandGGCartWritten, &During);
        if (Result == ESP_OK && (During & Copied & ~GGChronicBlocks())) Result = ESP_ERR_NOT_FINISHED;
    }
    if (Result == ESP_OK) Result = FinishSaveFile(&pSave);
    else { (void)fclose(pSave); pSave = NULL; }
    if (Result == ESP_OK) Result = PublishSaveTemp(ActiveSavePath, Temp, GGCartFileSize);
    if (Result != ESP_OK)
    {
        (void)unlink(Temp);
        return Result;
    }
    printf("VIRTUAL_CART_SAVE blocks=%08lx scratch=%08lx\n",
           (unsigned long)GGPendingBlocks, (unsigned long)GGChronicBlocks());
    /* Blocks written during the copy stay flagged in the FPGA for the next one. */
    GGPendingBlocks = 0;
    ActiveSavePending = false;
    GGLastSave = xTaskGetTickCount();
    printf("VIRTUAL_CART_SAVE=PASS path=%s bytes=%lu\n", ActiveSavePath,
           (unsigned long)GGCartFileSize);
    return ESP_OK;
}

static esp_err_t PersistGGCartSave(bool Force)
{
    bool Due = false;
    ESP_RETURN_ON_ERROR(GGCartSaveDue(Force, &Due), TAG, "GG save check");
    return Due ? GGCartCopy() : ESP_OK;
}

/* Game Gear: find the battery save, stage it and arm the import (before
 * start). Saving is enabled only when the core supports it and the existing
 * save, if any, will be imported, so a save is never replaced by blank RAM. */
static esp_err_t PrepareGGCartSave(const char *pRomPath, char SelectedPath[kPathSize],
                                   bool *pArmed, bool *pEnabled, uint32_t *pFileSize)
{
    *pArmed = *pEnabled = false;
    SelectedPath[0] = '\0';
    uint32_t Status = 0;
    if (ReadNativeStatus(&Status) != ESP_OK || !(Status & kGGStatusCartSave))
    {
        printf("VIRTUAL_CART_SAVE source=unsupported-core\n");
        return ESP_OK;
    }
    char SavePath[kPathSize] = {0};
    ESP_RETURN_ON_ERROR(MakeSavePath(pRomPath, false, SavePath), TAG, "save path");
    ESP_RETURN_ON_ERROR(RecoverSavePublish(SavePath), TAG, "recover uppercase save");
    FILE *pSave = fopen(SavePath, "rb");
    if (pSave == NULL && errno == ENOENT)
    {
        ESP_RETURN_ON_ERROR(MakeSavePath(pRomPath, true, SavePath), TAG, "save path");
        ESP_RETURN_ON_ERROR(RecoverSavePublish(SavePath), TAG, "recover lowercase save");
        pSave = fopen(SavePath, "rb");
    }
    if (pSave == NULL)
    {
        if (errno != ENOENT) return ESP_FAIL;
        printf("VIRTUAL_CART_SAVE source=new bytes=%u\n", (unsigned)CartBytes);
        (void)snprintf(SelectedPath, kPathSize, "%s", SavePath);
        *pFileSize = CartBytes;
        *pEnabled = true;
        return ESP_OK;
    }
    long Size = -1;
    if (fseek(pSave, 0, SEEK_END) == 0) Size = ftell(pSave);
    /* NES: 2, 4 or 8 KiB PRG RAM images. */
    if (CartBytes == 8192 ? (Size != 2048 && Size != 4096 && Size != 8192) :
        (Size != 128 && Size != 8192 && Size != 16384 && Size != 32768))
    {
        fclose(pSave);
        printf("VIRTUAL_CART_SAVE=REJECT path=%s bytes=%ld\n", SavePath, Size);
        return ESP_ERR_INVALID_SIZE;
    }
    /* 128 B (EEPROM) fills the start; 8 and 16 KiB repeat through the 32 KiB,
     * like a smaller chip mirrored across the address space. Streamed 1 KiB
     * at a time (no heap buffer). */
    esp_err_t Result = ESP_OK;
    for (uint32_t Offset = 0; Result == ESP_OK && Offset < CartBytes; Offset += kCartBulkBlockSize)
    {
        memset(TransferBuffer, 0xff, kCartBulkBlockSize);
        const size_t Count = Size < kCartBulkBlockSize ? (size_t)Size : kCartBulkBlockSize;
        if ((Size >= kCartBulkBlockSize || Offset == 0) &&
            (fseek(pSave, (long)(Offset % (uint32_t)Size), SEEK_SET) != 0 ||
             fread(TransferBuffer, 1, Count, pSave) != Count))
            Result = ESP_FAIL;
        if (Result == ESP_OK)
            Result = CartBulk_WritePSRAMBlock(kRomBase + CartImportAddress + Offset, TransferBuffer);
    }
    fclose(pSave);
    if (Result != ESP_OK) return Result;
    CartLinkResponse_t Response = {0};
    ESP_RETURN_ON_ERROR(VirtualCommandRaw(kVirtualCommandGGCartImport, 0, 1, &Response),
                        TAG, "GG save import");
    printf("VIRTUAL_CART_SAVE source=%s bytes=%ld\n", SavePath, Size);
    (void)snprintf(SelectedPath, kPathSize, "%s", SavePath);
    *pFileSize = (uint32_t)Size;
    *pArmed = *pEnabled = true;
    return ESP_OK;
}

static esp_err_t PersistActiveSave(void)
{
    /* Callers hold the SD card: a game switch or a state load, so anything
     * pending is written. */
    if (Active && ENGINE_SAVE(ActiveInfo)) return PersistGGCartSave(true);
    if (!Active || ActiveInfo.RamSize == 0 ||
        !ActiveInfo.Mapper.HasBattery || ActiveSavePath[0] == '\0')
    {
        ActiveSavePending = false;
        return ESP_OK;
    }

    bool Dirty = false;
    ESP_RETURN_ON_ERROR(QueryVirtualSaveDirty(&Dirty), TAG,
                        "check virtual save");
    ActiveSavePending |= Dirty;
    if (!ActiveSavePending)
    {
        return ESP_OK;
    }

    char Temp[kPathSize];
    ESP_RETURN_ON_ERROR(MakeSidecarPath(ActiveSavePath, ".tmp", Temp), TAG,
                        "save temporary path");
    ESP_RETURN_ON_ERROR(RecoverSavePublish(ActiveSavePath), TAG,
                        "recover save publication");
    if (unlink(Temp) != 0 && errno != ENOENT)
    {
        return ESP_FAIL;
    }

    FILE *pSave = fopen(Temp, "wb");
    SDCard_TuneWrite(pSave);
    if (pSave == NULL)
    {
        return ESP_FAIL;
    }
    if (setvbuf(pSave, NULL, _IONBF, 0) != 0)
    {
        (void)fclose(pSave);
        (void)unlink(Temp);
        return ESP_FAIL;
    }

    esp_err_t Result = ESP_OK;
    for (uint32_t Offset = 0; Offset < ActiveInfo.RamSize;
         Offset += sizeof(TransferBuffer))
    {
        ++SaveSequence;
        if (SaveSequence == 0) ++SaveSequence;

        CartLinkResponse_t Response = {0};
        const uint8_t Block = (uint8_t)(Offset / sizeof(TransferBuffer));
        Result = VirtualCommandRaw(kVirtualCommandSaveBlock, SaveSequence,
                                   Block, &Response);
        if (Result == ESP_OK)
        {
            Result = CartBulk_ReadVirtualBlock(SaveSequence,
                                               TransferBuffer);
        }
        if (Result != ESP_OK)
        {
            break;
        }

        if (ActiveInfo.Mapper.Kind == kCartMapper_Mbc2)
        {
            for (size_t i = 0; i < sizeof(TransferBuffer); ++i)
            {
                TransferBuffer[i] |= 0xf0;
            }
        }
        const size_t Remaining = ActiveInfo.RamSize - Offset;
        const size_t Count = Remaining < sizeof(TransferBuffer)
            ? Remaining : sizeof(TransferBuffer);
        if (fwrite(TransferBuffer, 1, Count, pSave) != Count)
        {
            Result = ESP_FAIL;
            break;
        }
    }

    if (Result == ESP_OK)
    {
        Result = QueryVirtualSaveDirty(&Dirty);
        if (Result == ESP_OK && Dirty)
        {
            Result = ESP_ERR_NOT_FINISHED;
        }
    }

    if (Result == ESP_OK)
    {
        Result = FinishSaveFile(&pSave);
    }
    else
    {
        (void)fclose(pSave);
        pSave = NULL;
    }
    if (Result == ESP_OK)
    {
        Result = PublishSaveTemp(ActiveSavePath, Temp,
                                 ActiveInfo.RamSize);
    }
    if (Result != ESP_OK)
    {
        (void)unlink(Temp);
        ActiveSavePending = true;
        return Result;
    }

    ActiveSavePending = false;
    printf("VIRTUAL_CART_SAVE=PASS path=%s bytes=%lu\n", ActiveSavePath,
           (unsigned long)ActiveInfo.RamSize);
    return ESP_OK;
}

static esp_err_t QuiesceActiveGame(void)
{
    CartLinkResponse_t Response = {0};
    ESP_RETURN_ON_ERROR(VirtualCommand(kVirtualCommandQuiesce, NULL,
                                       &Response), TAG, "virtual quiesce");
    for (unsigned Poll = 0; Poll < kVirtualPreparePolls; ++Poll)
    {
        ESP_RETURN_ON_ERROR(VirtualCommand(kVirtualCommandStatus, NULL,
                                           &Response), TAG, "virtual quiesce status");
        const uint16_t Status = (uint16_t)Response.Data[0] |
                                ((uint16_t)Response.Data[1] << 8);
        if ((Status & (kVirtualStatusEnabled | kVirtualStatusQuiesced)) ==
                      (kVirtualStatusEnabled | kVirtualStatusQuiesced))
            return ESP_OK;
        vTaskDelay(1);
    }
    return ESP_ERR_TIMEOUT;
}

static void ResumeActiveGame(void)
{
    CartLinkResponse_t Response = {0};
    (void)VirtualCommand(kVirtualCommandResume, NULL, &Response);
}

static esp_err_t PersistActiveDataForTransition(void)
{
    if (!Active) return ESP_OK;
    esp_err_t Result = QuiesceActiveGame();
    if (Result != ESP_OK)
    {
        ResumeActiveGame();
        return Result;
    }
    for (unsigned Pass = 0; Pass < kForcedSavePasses; ++Pass)
    {
        Result = PersistActiveSave();
        if (Result != ESP_ERR_NOT_FINISHED)
        {
            break;
        }
        vTaskDelay(1);
    }
    if (Result == ESP_OK) Result = PersistActiveRtc();
    if (Result != ESP_OK) ResumeActiveGame();
    return Result;
}

static void ClearActiveSave(void)
{
    /* Leaving the cart's own game: its save goes back onto the cartridge's
     * chip (or, failing that, at the next power-on). */
    if (CartStore_IsOwnGamePath(ActiveRomPath) && ActiveSavePath[0] && CartStore_CanReadCart())
        (void)CartStore_OwnSaveExport(ActiveSavePath);
    memset(&ActiveInfo, 0, sizeof(ActiveInfo));
    ActiveSavePath[0] = '\0';
    ActiveRtcPath[0] = '\0';
    memset(ActiveStatePath, 0, sizeof(ActiveStatePath));
    ActiveRomPath[0] = '\0';
    StateOnSdMask = 0;
    FpgaStateOwner = 0;
    ActiveSavePending = false;
    GGCartSave = false;
    GGCartFileSize = 0;
    GGPendingBlocks = 0;
    memset(GGHistory, 0, sizeof(GGHistory));
    GGHistoryNext = 0;
    GGLastSave = xTaskGetTickCount();
    ActiveRtcPersistedState = 0;
    ActiveRtcPersistedValid = false;
    ActiveRtcSupported = false;
    ActiveRtcLastCheck = 0;
}

static esp_err_t PrepareAndWaitForReset(const VirtualCartInfo_t *pInfo,
                                        bool *pRtcSupported)
{
    CartLinkResponse_t Response = {0};
    ESP_RETURN_ON_ERROR(
        VirtualCommand(kVirtualCommandPrepare |
                       (pInfo->Mbc1m ? kVirtualStartMbc1m : 0),
                       pInfo, &Response),
        TAG, "virtual prepare");

    const uint16_t Required = kVirtualStatusDisableSeen |
                              kVirtualStatusResetAsserted;
    for (unsigned Poll = 0; Poll < kVirtualPreparePolls; ++Poll)
    {
        ESP_RETURN_ON_ERROR(VirtualCommand(kVirtualCommandStatus, NULL,
                                           &Response),
                            TAG, "virtual prepare status");
        const uint16_t Status = (uint16_t)Response.Data[0] |
                                ((uint16_t)Response.Data[1] << 8);
        if ((Status & Required) == Required &&
            (Status & kVirtualStatusEnabled) == 0 &&
            (!CoreTag(pInfo) || (Response.Data[3]==CoreTag(pInfo) && Response.Data[2]==1 && !(Status & 0x4000))))
        {
            if (pRtcSupported != NULL)
            {
                *pRtcSupported =
                    (Response.Data[1] & kVirtualCapabilityRtcState) != 0;
            }
            return ESP_OK;
        }
        vTaskDelay(1);
    }
    return ESP_ERR_TIMEOUT;
}

static esp_err_t StartAndWaitForFrame(const VirtualCartInfo_t *pInfo,
                                      uint32_t RtcState,
                                      bool *pRtcSupported)
{
    if (pInfo->GameGear || pInfo->Lynx || pInfo->Nes) {
        CartLinkResponse_t response={0};
        ESP_RETURN_ON_ERROR(VirtualCommand(kVirtualCommandStart,pInfo,&response),TAG,"GG start");
        /* "Ready" needs a frame with the display switched on. Some games keep
         * the display off for seconds while they set up (Battletoads: ~2.5 s,
         * more on a freshly loaded core), so wait by time, not by poll count. */
        const TickType_t started=xTaskGetTickCount();
        uint16_t flags=0;
        do {
            ESP_RETURN_ON_ERROR(VirtualCommand(kVirtualCommandStatus,NULL,&response),TAG,"GG status");
            flags=(uint16_t)response.Data[0] | ((uint16_t)response.Data[1]<<8);
            if (response.Data[3]!=CoreTag(pInfo) || response.Data[2]!=1) return ESP_ERR_NOT_SUPPORTED;
            /* Bit 13 means reset/fault while enabled; bit 14 is a fresh frame.
             * Reset is normal during start propagation. Never accept stale ready. */
            if ((flags & 0x603b)==0x403b) {
                printf("VIRTUAL_CART_FRAME ms=%lu\n",(unsigned long)pdTICKS_TO_MS(xTaskGetTickCount()-started));
                return ESP_OK;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        } while (xTaskGetTickCount()-started < pdMS_TO_TICKS(kVirtualFrameWaitMs));
        printf("VIRTUAL_CART_FRAME_TIMEOUT flags=0x%04x\n",flags);
        return ESP_ERR_TIMEOUT;
    }
    const uint16_t Required = kVirtualStatusEnabled |
                              kVirtualStatusInitialized |
                              kVirtualStatusDisableSeen |
                              kVirtualStatusResetAsserted |
                              kVirtualStatusResetReleased |
                              kVirtualStatusBootRomHigh |
                              kVirtualStatusBootRomExited |
                              kVirtualStatusPostExitFrame;
    for (unsigned Attempt = 0; Attempt < kVirtualBootAttempts; ++Attempt)
    {
        CartLinkResponse_t Response = {0};
        uint16_t PreviousStatus = UINT16_MAX;
        ESP_RETURN_ON_ERROR(RestoreRtcState(pInfo, RtcState,
                                            *pRtcSupported), TAG,
                            "restore RTC before start");
        ESP_RETURN_ON_ERROR(
            VirtualCommand(kVirtualCommandStart |
                           (pInfo->Mbc1m ? kVirtualStartMbc1m : 0),
                           pInfo, &Response),
            TAG, "virtual start");
        for (unsigned Poll = 0; Poll < kVirtualBootPolls; ++Poll)
        {
            ESP_RETURN_ON_ERROR(VirtualCommand(kVirtualCommandStatus, NULL,
                                               &Response),
                                TAG, "virtual status");
            const uint16_t Status = (uint16_t)Response.Data[0] |
                                    ((uint16_t)Response.Data[1] << 8);
            if (Status != PreviousStatus)
            {
                printf("VIRTUAL_CART_LIFECYCLE attempt=%u flags=0x%03x "
                       "enabled=%u initialized=%u disable=%u "
                       "reset_assert=%u reset_release=%u boot_high=%u "
                       "boot_exit=%u post_frame=%u\n",
                       Attempt + 1, Status,
                       !!(Status & kVirtualStatusEnabled),
                       !!(Status & kVirtualStatusInitialized),
                       !!(Status & kVirtualStatusDisableSeen),
                       !!(Status & kVirtualStatusResetAsserted),
                       !!(Status & kVirtualStatusResetReleased),
                       !!(Status & kVirtualStatusBootRomHigh),
                       !!(Status & kVirtualStatusBootRomExited),
                       !!(Status & kVirtualStatusPostExitFrame));
                PreviousStatus = Status;
            }
            if (Response.Count == 4 && (Status & Required) == Required)
            {
                return ESP_OK;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        printf("VIRTUAL_CART_ATTEMPT_TIMEOUT attempt=%u flags=0x%03x\n",
               Attempt + 1, PreviousStatus);
        if (Attempt + 1 < kVirtualBootAttempts)
        {
            printf("VIRTUAL_CART_RETRY attempt=%u\n", Attempt + 2);
            ESP_RETURN_ON_ERROR(PrepareAndWaitForReset(pInfo,
                                                       pRtcSupported), TAG,
                                "virtual retry prepare");
        }
    }
    return ESP_ERR_TIMEOUT;
}

static esp_err_t RunLoad(const char *pPath)
{
    esp_err_t Result = ESP_FAIL;
    sdmmc_card_t *pCard = NULL;
    FILE *pRom = NULL;
    bool Mounted = false;
    bool BulkOpen = false;
    bool VirtualDisturbed = false;
    bool SwitchRequested = false;
    VirtualCartInfo_t Info = {0};
    LoadFailDetail[0] = '\0';
    char SelectedSavePath[kPathSize] = {0};
    char SelectedRtcPath[kPathSize] = {0};
    uint32_t RtcState = 0;
    bool RtcPresent = false;
    bool RtcSupported = false;
    CheatPlan_t Cheats = {0};
    bool Replay = false, ViaGB = false, CartHeld = false;
    uint32_t ReplayCrc = 0, ReplaySize = 0;

    Result = SDCard_Mount(&pCard);
    if (Result != ESP_OK) goto Cleanup;
    Mounted = true;
    const bool FromCart = CartStore_IsCartPath(pPath);
    if (FromCart && mkdir(CART_STORE_SIDECAR_ROOT, 0775) != 0 && errno != EEXIST)
    {
        Result = ESP_FAIL;
        goto Cleanup;
    }
    /* A game running from memory keeps the cartridge out of reach (entering
     * cartridge maintenance answers INVALID_RESPONSE): stop it, keeping its
     * save, before reading the cartridge. (This also writes the cart's own
     * game's save back to its chip, ClearActiveSave.) */
    const bool OwnActive = CartStore_IsOwnGamePath(ActiveRomPath);
    if ((FromCart || OwnActive) && CartStore_CanReadCart() && Active)
    {
        Result = CartBulk_Begin();
        if (Result != ESP_OK) goto Cleanup;
        Result = PersistActiveDataForTransition();
        CartLinkResponse_t Stopped = {0};
        if (Result == ESP_OK) Result = VirtualCommand(kVirtualCommandStop, NULL, &Stopped);
        if (Result == ESP_OK) { SetActive(false); ClearActiveSave(); }
        CartBulk_End();
        printf("VIRTUAL_CART_STOP_FOR_CART result=%s\n", esp_err_to_name(Result));
        if (Result != ESP_OK) goto Cleanup;
    }
    /* The cart's own game: its save chip into the save file now, while the
     * cartridge is idle, before anything switches to playing from memory. */
    if (CartStore_IsOwnGamePath(pPath) && CartStore_CanReadCart())
    {
        char OwnSave[kPathSize];
        if (MakeSavePath(pPath, false, OwnSave) == ESP_OK) (void)CartStore_OwnSaveImport(OwnSave, 0);
    }
    /* Cartridge games: only the GB core reads the cart (cart_store.h). In
     * another core the game is either staged already (replay) or the GB core
     * must stage it first (ViaGB). */
    Replay = FromCart && !CartStore_CanReadCart() &&
        CoreSwitch_IsCore(CoreSwitch_SystemForPath(pPath)) && CartStore_ReplayReady(pPath, &ReplayCrc, &ReplaySize);
    ViaGB = FromCart && !CartStore_CanReadCart() && !Replay;
    /* A Game Gear, Lynx or NES game read here is staged for another core: hold
     * the cartridge from now on (its directory lookup and every read run inside
     * that one session; see CartStore_HoldCart). Boot keeps the start-up hold
     * for exactly these (BootResume_Run: any cart game that isn't a GB game). */
    if (FromCart && CartStore_CanReadCart() && CoreSwitch_SystemForPath(pPath) != kCoreSystem_GB)
    {
        Result = CartStore_HoldCart();
        if (Result != ESP_OK) goto Cleanup;
        CartHeld = true;
    }
    /* The menu shows cartridge games' box art from storage: copy any that
     * isn't there yet (the cartridge is being read anyway). */
    if (FromCart && CartStore_CanReadCart()) CartStore_SyncArt();
    const char *extension=strrchr(pPath,'.');
    /* SG-1000 games run in Master System mode too: the SMS VDP keeps the
     * TMS9918 modes, and a cartridge of 48 KiB or less sits in the Sega
     * mapper's three default pages. */
    const bool Sg=extension && !strcasecmp(extension,".sg");
    Info.Sms=extension && (!strcasecmp(extension,".sms") || Sg);
    Info.GameGear=extension && (!strcasecmp(extension,".gg") || Info.Sms);
    Info.Lynx=CoreSwitch_SystemForPath(pPath)==kCoreSystem_Lynx;
    Info.Nes=CoreSwitch_SystemForPath(pPath)==kCoreSystem_NES;

    if (!ViaGB) pRom = fopen(pPath, "rb");
    if (!ViaGB && pRom == NULL)
    {
        Result = ESP_ERR_NOT_FOUND;
        goto Cleanup;
    }
    if (ViaGB) {
        snprintf(Info.Title,sizeof(Info.Title),"CARTRIDGE");
        Result = ESP_OK;
    } else if (Info.Lynx) {
        Result=LynxRom_Inspect(pRom,&Info.LynxRom);
        Info.RomSize=Info.LynxRom.Size;
        Info.MappedRomSize=Info.LynxRom.Size;
        /* The state file identifies the game by title, size and CRC. */
        snprintf(Info.Title,sizeof(Info.Title),"%.16s",Info.LynxRom.Title);
    } else if (Info.Nes) {
        Result=NesRom_Inspect(pRom,&Info.NesRom);
        /* PAL timing: an NES 2.0 header decides; otherwise a PAL-only region in the name. */
        if (Result==ESP_OK && !(Info.NesRom.Flags&kNesFlagNes2) && NesRom_PalRegion(pPath)) Info.NesRom.Flags|=kNesFlagPal;
        if (Result==ESP_ERR_NOT_SUPPORTED) {
            printf("NES_ROM unsupported mapper=%u\n",(unsigned)Info.NesRom.Mapper);
            /* Name the board on the error screen instead of "ESP_ERR_NOT_SUPPORTED". */
            if (!NesRom_MapperSupported(Info.NesRom.Mapper))
                (void)snprintf(LoadFailDetail,sizeof(LoadFailDetail),"NES mapper %u isn't\nsupported yet.",
                               (unsigned)Info.NesRom.Mapper);
            else if (NesRom_ChrRamTooBig(Info.NesRom.Mapper,Info.NesRom.ChrRamBytes))
                (void)snprintf(LoadFailDetail,sizeof(LoadFailDetail),"Needs %lu KB of CHR RAM.\nThe limit is %u KB.",
                               (unsigned long)(Info.NesRom.ChrRamBytes>>10),(unsigned)(kNesChrRamLimit>>10));
        }
        if (Result==ESP_OK) Result=Cheats_Prepare(pPath,pRom,&Cheats);
        Info.RomSize=Info.NesRom.PrgBytes+Info.NesRom.ChrBytes;
        Info.MappedRomSize=Info.RomSize;
        snprintf(Info.Title,sizeof(Info.Title),"NES");
    } else if (Info.GameGear) {
        if (Replay) { Info.RomSize=ReplaySize; Result=ESP_OK; }
        else Result=GGRom_InspectSystem(pRom,&Info.RomSize,Info.Sms);
        if(Result==ESP_OK && !Info.Sms) Result=Cheats_Prepare(pPath,pRom,&Cheats);
        Info.MappedRomSize=kMaximumRomSize;
        /* Cartridge type 'S' at PREPARE puts the Game Gear core in Master
         * System mode (emu_system_top.v); 0 is a Game Gear game. */
        if (Info.Sms) Info.Configuration=(uint16_t)('S' << 3);
        snprintf(Info.Title,sizeof(Info.Title),Sg ? "SG-1000" : Info.Sms ? "MASTER SYSTEM" : "GAME GEAR");
    } else {
        Result = DecodeHeader(pRom, &Info);
        if (Result == ESP_OK) Result = Cheats_Prepare(pPath, pRom, &Cheats);
    }
    if (Result != ESP_OK) goto Cleanup;

    printf("VIRTUAL_CART_START path=%s title=\"%s\" mapper=\"%s\" rom=%lu save=%lu mbc1m=%u\n",
           pPath, Info.Title, CartMapper_TypeName(Info.Mapper.Type),
           (unsigned long)Info.RomSize, (unsigned long)Info.RamSize,
           Info.Mbc1m ? 1u : 0u);

    Result = CartBulk_Begin();
    if (Result != ESP_OK) goto Cleanup;
    BulkOpen = true;
    /* Reject mismatched images before preparing/resetting or writing memory.
     * A legacy GB FPGA has zero in the high status byte. */
    CartLinkResponse_t identity={0};
    Result=VirtualCommand(kVirtualCommandStatus,NULL,&identity);
    if (Result!=ESP_OK) goto Cleanup;
    const bool coreMatches=!ViaGB && identity.Data[3]==CoreTag(&Info) && (!CoreTag(&Info) || identity.Data[2]==1);
    if (!coreMatches) {
        if (!CoreSwitch_IsSupported() || (!ViaGB && CoreSwitch_IsCore(CoreSwitch_SystemForPath(pPath)))) {
            Result=ESP_ERR_NOT_SUPPORTED;
            goto Cleanup;
        }
        if (Active) {
            Result = PersistActiveDataForTransition();
            if (Result != ESP_OK) goto Cleanup;
        }
        CartLinkResponse_t Stopped = {0};
        Result = VirtualCommand(kVirtualCommandStop, NULL, &Stopped);
        if (Result != ESP_OK) goto Cleanup;
        VirtualDisturbed = true;
        SetActive(false);
        ClearActiveSave();
        if (FromCart && !ViaGB && (Info.Lynx || Info.GameGear || Info.Nes))
        {
            /* The target core cannot read the cartridge: stage the game in
             * PSRAM from here; it survives the FPGA reload. */
            Result = CartStore_StageBegin(pPath);
            /* No microSD card: keep just the ROM-mirror bytes a Game Gear save
             * or state import overwrites (RestoreGGRomMirror). */
            if (Result == ESP_OK && Info.GameGear && SDCard_IsVirtual())
                Result = CartStore_StageMirror(kGGStateRomAddress, kStateFileGameGearPayload);
            if (Result == ESP_OK)
                Result = Info.Lynx ? UploadLynx(pRom, &Info, pPath, kUploadCapture, 0)
                       : Info.Nes ? UploadNes(pRom, &Info, kUploadCapture, 0)
                                  : UploadGGOnce(pRom, &Info, kUploadCapture, 0);
            if (Result == ESP_OK) Result = CartStore_StageCommit(GGRomCrc);
            if (Result != ESP_OK) goto Cleanup;
        }
        SwitchRequested = true;
        goto Cleanup;
    }

    if (Active)
    {
        Result = PersistActiveDataForTransition();
        if (Result != ESP_OK) goto Cleanup;
    }

    VirtualDisturbed = true;
    Result = PrepareAndWaitForReset(&Info, &RtcSupported);
    if (Result != ESP_OK) goto Cleanup;
    SetActive(false);
    ClearActiveSave();

    if (Info.Lynx)
        Result = UploadLynx(pRom, &Info, pPath, Replay ? kUploadReplay : kUploadNormal, ReplayCrc);
    else if (Info.Nes)
        Result = UploadNes(pRom, &Info, Replay ? kUploadReplay : kUploadNormal, ReplayCrc);
    else if (Info.GameGear && FromCart)
        Result = UploadGGOnce(pRom, &Info, Replay ? kUploadReplay : kUploadNormal, ReplayCrc);
    else
        Result = UploadRomPatched(pRom, &Info, &Cheats);
    if (Replay) CartStore_ReplayDone();
    if (Info.GameGear || Info.Lynx || Info.Nes) Info.GlobalChecksum = (uint16_t)(GGRomCrc ^ (GGRomCrc >> 16));
    if (Result != ESP_OK) goto Cleanup;
    if (fclose(pRom) != 0)
    {
        pRom = NULL;
        Result = ESP_FAIL;
        goto Cleanup;
    }
    pRom = NULL;

    /* Game Genie codes go to the Game Gear or NES core's engine (cleared on every launch). */
    if (Info.GameGear || Info.Nes) {
        if (CoreSwitch_IsCore(Info.Nes ? kCoreSystem_NES : kCoreSystem_GG)) Result=GGCheats_Install(&Cheats);
        else if(Cheats.Count) Result=ESP_ERR_NOT_SUPPORTED;
        if(Result!=ESP_OK) goto Cleanup;
    } else if (!Info.Lynx) {
        /* GameShark / Action Replay codes go to the Game Boy core's engine, replaced on every launch.
         * A Game Boy core without the engine (an older install) still runs games that use none. */
        const esp_err_t Codes = CoreSwitch_IsCore(kCoreSystem_GB) ? GBCheats_Install(&Cheats) : ESP_ERR_NOT_SUPPORTED;
        if (Codes != ESP_OK) {
            printf("GB_CHEATS install=%s ram_codes=%u\n", esp_err_to_name(Codes), (unsigned)Cheats.RamCount);
            if (Cheats.RamCount) { Result = Codes; goto Cleanup; }
        }
    }
    Result = UploadSave(pPath, &Info, SelectedSavePath);
    if (Result != ESP_OK) goto Cleanup;
    bool GGArmed = false, GGEnabled = false;
    uint32_t GGFileSize = 0;
    if (ENGINE_SAVE(Info))
    {
        CartFirstBlock = Info.Nes ? 64 : 9;
        CartBytes = Info.Nes ? 8u * 1024u : 32u * 1024u;
        CartImportAddress = Info.Nes ? 0x3F8000u : kGGStateRomAddress + 9u * kCartBulkBlockSize;
        Result = PrepareGGCartSave(pPath, SelectedSavePath, &GGArmed, &GGEnabled, &GGFileSize);
        if (Result != ESP_OK) goto Cleanup;
    }

    Result = LoadRtcState(pPath, &Info, SelectedRtcPath, &RtcState,
                          &RtcPresent);
    if (Result != ESP_OK) goto Cleanup;

    if (Info.Mapper.HasRtc && !RtcSupported)
    {
        printf("VIRTUAL_CART_RTC=UNSUPPORTED reason=fpga-capability\n");
    }
    Result = StartAndWaitForFrame(&Info, RtcState, &RtcSupported);
    if (Result != ESP_OK) goto Cleanup;
    if (GGArmed)
    {
        /* Never run (and later save over) a game whose save did not load. */
        uint32_t Status = 0;
        Result = ReadNativeStatus(&Status);
        if (Result == ESP_OK && (!(Status & kGGStatusImported) || (Status & kGGStatusFault)))
        {
            printf("VIRTUAL_CART_SAVE=IMPORT_FAIL status=%08lx\n", (unsigned long)Status);
            Result = ESP_FAIL;
        }
        if (Result != ESP_OK) goto Cleanup;
    }

    ActiveInfo = Info;
    (void)snprintf(ActiveRomPath, sizeof(ActiveRomPath), "%s", pPath);
    (void)snprintf(ActiveSavePath, sizeof(ActiveSavePath), "%s",
                   SelectedSavePath);
    StateOnSdMask = 0;
    FpgaStateOwner = 0;
    for (unsigned Slot = 1; Slot <= kStateSlots; ++Slot)
    {
        char *pState = ActiveStatePath[Slot - 1];
        struct stat StateStat;
        if (MakeStatePath(pPath, Slot, pState) == ESP_OK &&
            stat(pState, &StateStat) == 0 && S_ISREG(StateStat.st_mode))
        {
            StateOnSdMask |= 1u << (Slot - 1);
        }
    }
    /* A power cut while the last auto save was replaced: finish that, or put the one before it back. */
    if (!(StateOnSdMask >> (kAutoStateSlot - 1) & 1) && RecoverAutoState()) StateOnSdMask |= 1u << (kAutoStateSlot - 1);
    (void)snprintf(ActiveRtcPath, sizeof(ActiveRtcPath), "%s",
                   SelectedRtcPath);
    ActiveSavePending = false;
    GGCartSave = GGEnabled;
    GGCartFileSize = GGFileSize;
    /* The Game Gear import overwrote ROM mirror bytes; the NES stages above its ROM. */
    if (GGArmed && Info.GameGear && RestoreGGRomMirror() != ESP_OK) printf("VIRTUAL_CART_SAVE_MIRROR=FAIL\n");
    ActiveRtcPersistedState = RtcState;
    ActiveRtcPersistedValid = RtcPresent;
    ActiveRtcSupported = RtcSupported;
    ActiveRtcLastCheck = xTaskGetTickCount();
    PlayTime_Reset();
    SetActive(true);
    /* Halcyon: count the start for the browser's played sorts while the card
     * is mounted. A failure only costs the count, never the launch. */
    if (!FromCart && !SDCard_IsVirtual())
    {
        const esp_err_t PlayResult = PlayCounts_Record(pPath);
        if (PlayResult != ESP_OK) printf("PLAY_COUNTS record_error=%s\n", esp_err_to_name(PlayResult));
    }

Cleanup:
    Cheats_Free(&Cheats);
    if (pRom != NULL) (void)fclose(pRom);
    if (BulkOpen) CartBulk_End();
    if (Mounted)
    {
        const esp_err_t UnmountResult = SDCard_Unmount(pCard);
        if (Result == ESP_OK && UnmountResult != ESP_OK)
        {
            Result = UnmountResult;
        }
    }
    /* The FPGA ignores a core reload while the cartridge is held, so let it
     * go just before the request (the reload follows within ~20 ms). */
    if (CartHeld) CartStore_ReleaseCart(true);
    if (SwitchRequested && Result == ESP_OK)
        Result = ViaGB ? CoreSwitch_RequestVia(pPath, kCoreSystem_GB) : CoreSwitch_Request(pPath);
    /* Completion clears the browser's error tracking. Publish it only after
     * cleanup succeeds, so an unmount failure is still reported to the UI. */
    if (Result == ESP_OK)
    {
        FastForwardUI_Started(SpeedMemory_Always(pPath));
        printf("VIRTUAL_CART=PASS title=\"%s\"\n", Info.Title);
#ifdef ESP_PLATFORM
        if (Info.Lynx) { DiagLog_Append("lynx load PASS %s", Info.Title); LynxDiagMaybeStart(); }
        /* Cartridge games often land on a core whose console can't be watched (a
         * core switch, or no USB on Lynx): note the outcome for diaglog. */
        if (CartStore_IsCartPath(pPath)) DiagLog_Append("cart load PASS %s %s", Info.Title, Replay ? "replay" : "direct");
#endif
        /* Cartridge games are not resumed at power-on (that needs the cart). */
        if (!CartStore_IsCartPath(pPath))
        {
            const esp_err_t RememberResult = LastGame_Remember(pPath);
            if (RememberResult != ESP_OK)
                printf("LAST_GAME remember_error=%s\n", esp_err_to_name(RememberResult));
            const esp_err_t RecentResult = RecentGames_Remember(pPath);
            if (RecentResult != ESP_OK)
                printf("RECENT_GAMES remember_error=%s\n", esp_err_to_name(RecentResult));
        }
        if (RomBrowserUI_SetComplete())
        {
            const esp_err_t CloseResult = RomBrowser_CloseMenu();
            printf("ROM_BROWSER_CLOSE=%s error=%s\n",
                   CloseResult == ESP_OK ? "PASS" : "FAIL",
                   esp_err_to_name(CloseResult));
        }
    }
    if (Result != ESP_OK)
    {
        if (VirtualDisturbed)
        {
            CartLinkResponse_t Response = {0};
            (void)VirtualCommand(kVirtualCommandStop, NULL, &Response);
            SetActive(false);
            ClearActiveSave();
        }
        if (!Active) FastForwardUI_Off();
        printf("VIRTUAL_CART=FAIL error=%s\n", esp_err_to_name(Result));
#ifdef ESP_PLATFORM
        if (Info.Lynx || CoreSwitch_IsCore(kCoreSystem_Lynx)) DiagLog_Append("lynx load FAIL %s %s", esp_err_to_name(Result), pPath);
        else if (CartStore_IsCartPath(pPath)) DiagLog_Append("cart load FAIL %s %s", esp_err_to_name(Result), pPath);
#endif
        if (LoadFailDetail[0] != '\0') RomBrowserUI_SetErrorText(LoadFailDetail);
        else RomBrowserUI_SetError(Result);
    }
    return Result;
}

static void LoadTask(void *pArg)
{
    (void)pArg;
    PwrMgr_InhibitSleep();
    while (!BeginRequestedLoad()) vTaskDelay(1);
    FastForwardUI_Hold();
    (void)RunLoad(PendingPath);
    FastForwardUI_Release();
    PwrMgr_AllowSleep();
    (void)SetRunning(false);
    (void)SetLoadRequested(false);
    vTaskDelete(NULL);
}

esp_err_t VirtualCart_Start(const char *pPath)
{
    if (PCBackup_IsEnabled() || CartBackup_IsPCModeActive())
    {
        return ESP_ERR_INVALID_STATE;
    }
    char Resolved[kPathSize];
    ESP_RETURN_ON_ERROR(ResolvePath(pPath, Resolved), TAG, "ROM path");
    if (!SetLoadRequested(true))
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (PCBackup_IsEnabled() || CartBackup_IsPCModeActive())
    {
        (void)SetLoadRequested(false);
        return ESP_ERR_INVALID_STATE;
    }
    (void)snprintf(PendingPath, sizeof(PendingPath), "%s", Resolved);
    if (xTaskCreate(LoadTask, "virtual_cart", kLoadTaskStack, NULL,
                    kLoadTaskPriority, NULL) != pdPASS)
    {
        (void)SetLoadRequested(false);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

static esp_err_t StopGame(void)
{
    /* Halcyon: a game that writes its save often keeps the background save
     * busy; wait for it (up to 5 s) instead of failing the quit. */
    bool Acquired = false;
    for (unsigned Wait = 0; Wait < 500 && !(Acquired = SetRunning(true)); ++Wait)
    {
        portENTER_CRITICAL(&StateLock);
        /* Only short work is waited for (the background save, the menu's state check),
         * never a load or a state action. It may just have ended: then try again. */
        const bool Blocked = LoadRequested || StateUncertain || NativeRequested || (Running && !AutosaveRunning);
        portEXIT_CRITICAL(&StateLock);
        if (Blocked) break;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (!Acquired) { printf("VIRTUAL_CART_STOP result=busy\n"); return ESP_ERR_INVALID_STATE; }

    esp_err_t Result = ESP_OK;
    sdmmc_card_t *pCard = NULL;
    bool Mounted = false;
    bool BulkOpen = false;
    bool Quiesced = false;
    CartLinkResponse_t Response = {0};
    const bool HasBatteryRam = Active && ActiveInfo.RamSize != 0 &&
        ActiveInfo.Mapper.HasBattery && ActiveSavePath[0] != '\0';
    const bool HasRtc = Active && ActiveInfo.Mapper.HasRtc &&
        ActiveRtcSupported &&
        ActiveRtcPath[0] != '\0';
    if (HasBatteryRam || HasRtc)
    {
        Result = SDCard_Mount(&pCard);
        if (Result != ESP_OK) goto Cleanup;
        Mounted = true;
        Result = CartBulk_Begin();
        if (Result != ESP_OK) goto Cleanup;
        BulkOpen = true;
    }
    LYNX_STEP("stop persist");
    Result = PersistActiveDataForTransition();
    LYNX_STEP("stop persisted %s", esp_err_to_name(Result));
    if (Result != ESP_OK) goto Cleanup;
    Quiesced = Active;

    Result = VirtualCommand(kVirtualCommandStop, NULL, &Response);
    LYNX_STEP("stop command %s", esp_err_to_name(Result));
    if (Result == ESP_OK)
    {
        SetActive(false);
        ClearActiveSave();
        FastForwardUI_Off();
        /* A physical cart played next must not inherit the SD game's GameShark codes. */
        if (CoreSwitch_IsCore(kCoreSystem_GB)) (void)GBCheats_Install(NULL);
    }

Cleanup:
    if (Result != ESP_OK && Quiesced && Active) ResumeActiveGame();
    if (BulkOpen) CartBulk_End();
    if (Mounted)
    {
        const esp_err_t UnmountResult = SDCard_Unmount(pCard);
        if (Result == ESP_OK && UnmountResult != ESP_OK)
        {
            Result = UnmountResult;
        }
    }
    (void)SetRunning(false);
    printf("VIRTUAL_CART_STOP result=%s\n", esp_err_to_name(Result));
    return Result;
}

/* Halcyon: at normal speed; a game that could not be stopped gets its speed back. */
esp_err_t VirtualCart_Stop(void)
{
    FastForwardUI_Hold();
    const esp_err_t Result = StopGame();
    FastForwardUI_Release();
    return Result;
}

static void SaveTask(void *pArg)
{
    (void)pArg;
    for (;;)
    {
        vTaskDelay(pdMS_TO_TICKS(kSavePollPeriod_ms));
        if (!VirtualCart_IsActive() || !BeginAutosave())
        {
            continue;
        }

        esp_err_t Result = ESP_OK;
        sdmmc_card_t *pCard = NULL;
        bool Mounted = false;
        bool BulkOpen = false;
        const bool HasBatteryRam = ((ActiveInfo.RamSize != 0 &&
            ActiveInfo.Mapper.HasBattery) || (ENGINE_SAVE(ActiveInfo) && GGCartSave)) &&
            ActiveSavePath[0] != '\0';
        const bool HasRtc = ActiveInfo.Mapper.HasRtc && ActiveRtcSupported &&
            ActiveRtcPath[0] != '\0';
        const TickType_t Now = xTaskGetTickCount();
        const bool RtcDue = HasRtc &&
            (Now - ActiveRtcLastCheck >=
             pdMS_TO_TICKS(kRtcPersistPeriod_ms));
        if (RtcDue)
        {
            ActiveRtcLastCheck = Now;
        }
        bool GGDue = false;
        if (HasBatteryRam && ENGINE_SAVE(ActiveInfo))
        {
            Result = GGCartSaveDue(false, &GGDue);
        }
        else if (HasBatteryRam)
        {
            bool Dirty = false;
            Result = QueryVirtualSaveDirty(&Dirty);
            if (Result == ESP_OK)
            {
                ActiveSavePending |= Dirty;
            }
        }
        const bool SaveWanted = ENGINE_SAVE(ActiveInfo) ? GGDue : ActiveSavePending;
        if (Result == ESP_OK && (SaveWanted || RtcDue))
        {
            Result = SDCard_Mount(&pCard);
            Mounted = Result == ESP_OK;
        }
        if (Result == ESP_OK && Mounted && SaveWanted)
        {
            Result = CartBulk_Begin();
            BulkOpen = Result == ESP_OK;
        }
        if (Result == ESP_OK && SaveWanted)
        {
            Result = ENGINE_SAVE(ActiveInfo) ? GGCartCopy() : PersistActiveSave();
        }
        if (Result == ESP_OK && Mounted && HasRtc)
        {
            Result = PersistActiveRtc();
        }

        if (BulkOpen) CartBulk_End();
        if (Mounted)
        {
            /* The card is in use for this game anyway: its play time goes along. */
            uint32_t Played;
            if (!SDCard_IsVirtual()) (void)PlayTime_Flush(ActiveRomPath, &Played);
            const esp_err_t UnmountResult = SDCard_Unmount(pCard);
            if (Result == ESP_OK && UnmountResult != ESP_OK)
            {
                Result = UnmountResult;
            }
        }
        if (Result != ESP_OK && Result != ESP_ERR_NOT_FINISHED)
        {
            printf("VIRTUAL_CART_SAVE=DEFERRED error=%s\n",
                   esp_err_to_name(Result));
        }
        (void)SetRunning(false);
    }
}


static esp_err_t ReadNativeStatus(uint32_t *status)
{
    CartLinkResponse_t response={0};
    ESP_RETURN_ON_ERROR(VirtualCommand(12,NULL,&response),TAG,"native status");
    *status=(uint32_t)response.Data[0] | (uint32_t)response.Data[1]<<8 |
            (uint32_t)response.Data[2]<<16 | (uint32_t)response.Data[3]<<24;
    return (*status>>16)==0x5353 ? ESP_OK : ESP_ERR_NOT_SUPPORTED;
}

static void PrintNativeDebug(const char *phase)
{
    CartLinkResponse_t response={0};
    const esp_err_t err=VirtualCommand(13,NULL,&response);
    const uint32_t data=(uint32_t)response.Data[0] | (uint32_t)response.Data[1]<<8 |
        (uint32_t)response.Data[2]<<16 | (uint32_t)response.Data[3]<<24;
    if(err!=ESP_OK || (data>>16)!=0x5344) {
        printf("STATE_DEBUG phase=%s unavailable error=%s\n",phase,esp_err_to_name(err));
        return;
    }
    unsigned frame=(data>>8)&15;
    frame^=frame>>1;frame^=frame>>2;
    printf("STATE_DEBUG phase=%s frame=%u maintenance=%u reset=%u sleep=%u pause=%u quiesced=%u cart_wait=%u halt=%u lcd=%u\n",
        phase,frame,(unsigned)(data>>7)&1,(unsigned)(data>>6)&1,
        (unsigned)(data>>5)&1,(unsigned)(data>>4)&1,(unsigned)(data>>3)&1,
        (unsigned)(data>>2)&1,(unsigned)(data>>1)&1,(unsigned)data&1);
}

/* Games whose mapper the native state engine captures and restores. */
static bool NativeMapperSupported(const VirtualCartInfo_t *pInfo)
{
    /* Game Gear, Lynx: the core's status reports whether its engine is present. */
    if (pInfo->GameGear || pInfo->Lynx || pInfo->Nes) return pInfo->RomSize != 0;
    switch (pInfo->Mapper.Kind)
    {
    case kCartMapper_Mbc1:
    case kCartMapper_Mbc5:
        return !pInfo->Mapper.HasRtc;
    case kCartMapper_Mbc3:
        /* MBC30 (64 KiB RAM, Japanese Crystal) is untested; the FPGA refuses it. */
        return !pInfo->Mapper.IsMbc30 && pInfo->RamSize <= 32u * 1024u;
    default:
        return false;
    }
}

static void ActiveStateGame(StateFileGame_t *pGame)
{
    memset(pGame, 0, sizeof(*pGame));
    memcpy(pGame->Title, ActiveInfo.Title, sizeof(pGame->Title));
    pGame->RomSize = ActiveInfo.RomSize;
    pGame->RamSize = ActiveInfo.RamSize;
    pGame->GlobalChecksum = ActiveInfo.GlobalChecksum;
    pGame->CartType = ActiveInfo.Mapper.Type;
    if (ActiveInfo.GameGear || ActiveInfo.Lynx || ActiveInfo.Nes)
    {
        pGame->RamSize = 0;
        pGame->CartType = 0;
        pGame->Engine = ActiveInfo.Lynx ? kStateEngine_Lynx : ActiveInfo.Nes ? kStateEngine_NES : kStateEngine_GameGear;
    }
}

/* Game Boy: the running core reports its save-state layout in native status
 * bits 11..8; the state file header records it so another layout is refused. */
static esp_err_t ActiveStateLayout(StateFileGame_t *pGame)
{
    if (pGame->Engine != kStateEngine_GameBoy) return ESP_OK;
    uint32_t Status = 0;
    ESP_RETURN_ON_ERROR(ReadNativeStatus(&Status), TAG, "state layout");
    pGame->Layout = (uint8_t)((Status >> 8) & 15u);
    return ESP_OK;
}

static esp_err_t WaitNativeIdle(uint32_t *pStatus)
{
    for (unsigned Poll = 0; Poll < 200; ++Poll)
    {
        ESP_RETURN_ON_ERROR(ReadNativeStatus(pStatus), TAG, "native status");
        if (!(*pStatus & 1)) return ESP_OK;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return ESP_ERR_TIMEOUT;
}

/* Streams the frozen state to Temp. *pFull: it failed because the card is full. */
static esp_err_t WriteStateTemp(const char *Temp, const StateFileGame_t *pGame, uint32_t Length,
                                const StateFileStamp_t *pStamp, uint32_t *pCrc, bool *pFull)
{
    *pFull = false;
    errno = 0;
    FILE *pFile = fopen(Temp, "wb");
    SDCard_TuneWrite(pFile);
    if (pFile == NULL) { *pFull = errno == ENOSPC; return ESP_FAIL; }

    uint8_t Header[kStateFileHeaderSize] = {0};
    esp_err_t Result = fwrite(Header, 1, sizeof(Header), pFile) == sizeof(Header)
        ? ESP_OK : ESP_FAIL;
    uint32_t Crc = 0;
    for (uint32_t Offset = 0; Result == ESP_OK && Offset < Length;
         Offset += kCartBulkBlockSize)
    {
        if (++SaveSequence == 0) ++SaveSequence;
        CartLinkResponse_t Response = {0};
        Result = VirtualCommandRaw(kVirtualCommandStateBlock, SaveSequence,
                                   (uint8_t)(Offset / kCartBulkBlockSize), &Response);
        if (Result == ESP_OK)
            Result = CartBulk_ReadVirtualBlock(SaveSequence, TransferBuffer);
        if (Result != ESP_OK) break;
        if (Offset == 0 &&
            !StateFile_GamePayloadSignatureOk(pGame, TransferBuffer, sizeof(TransferBuffer)))
        {
            Result = ESP_ERR_INVALID_RESPONSE;
            break;
        }
        const size_t Count = Length - Offset < kCartBulkBlockSize
            ? Length - Offset : kCartBulkBlockSize;
        Crc = StateFile_Crc32(Crc, TransferBuffer, Count);
        if (fwrite(TransferBuffer, 1, Count, pFile) != Count) Result = ESP_FAIL;
    }
    if (Result == ESP_OK)
    {
        StateFile_EncodeHeader(pGame, Length, Crc, Header);
        StateFile_SetStamp(Header, pStamp);
        if (fseek(pFile, 0, SEEK_SET) != 0 ||
            fwrite(Header, 1, sizeof(Header), pFile) != sizeof(Header))
            Result = ESP_FAIL;
    }
    if (Result == ESP_OK)
    {
        errno = 0;
        Result = FinishSaveFile(&pFile);
        *pFull = Result != ESP_OK && errno == ENOSPC;
    }
    else
    {
        *pFull = errno == ENOSPC;
        (void)fclose(pFile);
    }
    *pCrc = Crc;
    return Result;
}

/* Game paused, SD mounted, bulk session open, FPGA slot valid. Copies the slot
 * to "<rom>.state" through a temporary file and the .old publication scheme. */
static esp_err_t ExportStateToSd(unsigned Slot)
{
    const char *const pPath = ActiveStatePath[Slot - 1];
    if (!pPath[0]) return ESP_ERR_INVALID_STATE;
    StateFileGame_t Game;
    ActiveStateGame(&Game);
    ESP_RETURN_ON_ERROR(ActiveStateLayout(&Game), TAG, "state layout");
    const uint32_t Length = StateFile_GamePayloadLength(&Game);
    char Temp[kPathSize];
    ESP_RETURN_ON_ERROR(MakeSidecarPath(pPath, ".tmp", Temp), TAG,
                        "state temporary path");
    if (unlink(Temp) != 0 && errno != ENOENT) return ESP_FAIL;
    /* Neither the play time nor the older auto saves may cost this state. */
    StateFileStamp_t Stamp = {0};
    AutoHistory_t Older = {0};
    const bool Keeps = Slot == kAutoStateSlot && !SDCard_IsVirtual();
    if (!SDCard_IsVirtual()) Stamp.Timed = PlayTime_Flush(ActiveRomPath, &Stamp.Seconds) == ESP_OK;
    if (Keeps)
    {
        /* Anything a power cut left half replaced is put right before the list is read. */
        ESP_RETURN_ON_ERROR(RecoverSavePublish(pPath), TAG, "recover state publication");
        AutoHistory_List(ActiveRomPath, pPath, &Game, &Older);
        Stamp.Order = AutoHistory_NextOrder(&Older);
    }
    uint32_t Crc = 0;
    bool Full = false;
    esp_err_t Result = WriteStateTemp(Temp, &Game, Length, &Stamp, &Crc, &Full);
    /* The new auto save matters more than the oldest one. */
    if (Full && Keeps && AutoHistory_DropOldest(ActiveRomPath, &Older))
    {
        printf("AUTO_HISTORY card full, oldest removed\n");
        (void)unlink(Temp);
        Result = WriteStateTemp(Temp, &Game, Length, &Stamp, &Crc, &Full);
    }
    if (Result == ESP_OK && Keeps)
    {
        const esp_err_t Kept = AutoHistory_Keep(ActiveRomPath, pPath, &Older);
        if (Kept != ESP_OK) printf("AUTO_HISTORY keep=%s\n", esp_err_to_name(Kept));
    }
    if (Result == ESP_OK)
        Result = PublishSaveTemp(pPath, Temp, kStateFileHeaderSize + Length);
    if (Result != ESP_OK)
    {
        struct stat Stat;
        (void)unlink(Temp);
        /* The one before it goes back where it was. */
        if (Keeps && stat(pPath, &Stat) != 0 && errno == ENOENT)
            (void)AutoHistory_Recover(ActiveRomPath, pPath, NULL, &Game);
        printf("STATE_FILE_SAVE=FAIL path=%s error=%s\n", pPath,
               esp_err_to_name(Result));
        return Result;
    }
    printf("STATE_FILE_SAVE=PASS path=%s bytes=%lu crc=%08lx\n", pPath,
           (unsigned long)Length, (unsigned long)Crc);
    return ESP_OK;
}

/* Game paused, SD mounted, bulk session open, FPGA slot not valid (after power-on
 * or a game change). Validates "<rom>.state", writes it into the FPGA slot and
 * marks the slot valid. The engine checks its own header again on load. */
static esp_err_t ImportStateFromSd(unsigned Slot)
{
    char OlderPath[kAutoHistoryPathSize];
    const char *const pPath = Slot <= kStateSlots ? ActiveStatePath[Slot - 1]
        : AutoHistory_Path(ActiveRomPath, Slot - kStateSlots, OlderPath) ? OlderPath : "";
    if (!pPath[0]) return ESP_ERR_NOT_FOUND;
    ESP_RETURN_ON_ERROR(RecoverSavePublish(pPath), TAG,
                        "recover state publication");
    FILE *pFile = fopen(pPath, "rb");
    if (pFile == NULL) return errno == ENOENT ? ESP_ERR_NOT_FOUND : ESP_FAIL;

    StateFileGame_t Game;
    ActiveStateGame(&Game);
    if (ActiveStateLayout(&Game) != ESP_OK)
    {
        (void)fclose(pFile);
        return ESP_FAIL;
    }
    uint8_t Header[kStateFileHeaderSize];
    uint32_t Length = 0, Expected = 0, Crc = 0;
    esp_err_t Result = ESP_OK;
    if (fread(Header, 1, sizeof(Header), pFile) != sizeof(Header))
    {
        Result = ESP_ERR_INVALID_SIZE;
    }
    else
    {
        const StateFileResult_t Check =
            StateFile_DecodeHeader(Header, &Game, &Length, &Expected);
        if (Check != kStateFile_Ok)
        {
            printf("STATE_FILE_REJECT=%s path=%s\n", StateFile_ResultName(Check),
                   pPath);
            LastStateOtherCore = Check == kStateFile_BadLayout;
            Result = ESP_ERR_INVALID_VERSION;
        }
    }
    for (uint32_t Offset = 0; Result == ESP_OK && Offset < Length;
         Offset += kCartBulkBlockSize)
    {
        const size_t Count = Length - Offset < kCartBulkBlockSize
            ? Length - Offset : kCartBulkBlockSize;
        if (fread(TransferBuffer, 1, Count, pFile) != Count)
        {
            Result = ESP_ERR_INVALID_SIZE;
            break;
        }
        if (Count < kCartBulkBlockSize)
            memset(TransferBuffer + Count, 0, kCartBulkBlockSize - Count);
        if (Offset == 0 &&
            !StateFile_GamePayloadSignatureOk(&Game, TransferBuffer, sizeof(TransferBuffer)))
        {
            Result = ESP_ERR_INVALID_VERSION;
            break;
        }
        Crc = StateFile_Crc32(Crc, TransferBuffer, Count);
        const uint32_t Base = Game.Engine == kStateEngine_GameGear ? kRomBase + kGGStateRomAddress :
            Game.Engine == kStateEngine_Lynx ? kRomBase + kLynxStateRomAddress :
            Game.Engine == kStateEngine_NES ? kRomBase + kNesStateRomAddress : kStateSlotBase;
        Result = CartBulk_WritePSRAMBlock(Base + Offset, TransferBuffer);
    }
    if (Result == ESP_OK && fgetc(pFile) != EOF) Result = ESP_ERR_INVALID_SIZE;
    if (fclose(pFile) != 0 && Result == ESP_OK) Result = ESP_FAIL;
    if (Result == ESP_OK && Crc != Expected)
    {
        printf("STATE_FILE_REJECT=bad_crc path=%s\n", pPath);
        Result = ESP_ERR_INVALID_CRC;
    }
    if (Result != ESP_OK) return Result;
    /* Game Gear: staged and verified; the caller asks the FPGA to load it. */
    if (Game.Engine == kStateEngine_GameGear || Game.Engine == kStateEngine_Lynx || Game.Engine == kStateEngine_NES) return ESP_OK;

    CartLinkResponse_t Response = {0};
    ESP_RETURN_ON_ERROR(VirtualCommand(kVirtualCommandStateImport, NULL, &Response),
                        TAG, "state import");
    uint32_t Status = 0;
    ESP_RETURN_ON_ERROR(WaitNativeIdle(&Status), TAG, "state import status");
    if ((Status & 6) != 2) return ESP_ERR_INVALID_RESPONSE;
    printf("STATE_FILE_LOAD=PASS path=%s bytes=%lu\n", pPath,
           (unsigned long)Length);
    return ESP_OK;
}

bool VirtualCart_LastStateSdFailed(void) { return LastStateSdFailed; }
bool VirtualCart_LastStateOtherCore(void) { return LastStateOtherCore; }

esp_err_t VirtualCart_NativeInfo(bool *Supported,bool *Valid,bool *Uncertain,uint32_t *Session)
{
    uint8_t mask=0;
    const esp_err_t result=VirtualCart_NativeSlotInfo(Supported,&mask,Uncertain,Session);
    *Valid=(mask&1)!=0;
    return result;
}
esp_err_t VirtualCart_NativeSlotInfo(bool *Supported,uint8_t *ValidMask,bool *Uncertain,uint32_t *Session)
{
    *Supported=false;*ValidMask=0;*Session=0;
    portENTER_CRITICAL(&StateLock);*Uncertain=StateUncertain;portEXIT_CRITICAL(&StateLock);
    /* Short, like the background save: asked 25 times a second while a game runs, so
     * a quit or a state action that meets it waits (it failed the quit until 1.0.0). */
    if(!BeginAutosave())return ESP_ERR_NOT_FINISHED;
    *Session=NativeSession;
    *Supported=Active && NativeMapperSupported(&ActiveInfo);
    uint32_t status=0;esp_err_t result=ESP_OK;
    if(*Supported) {
        result=ReadNativeStatus(&status);
        // A core without a state engine refuses the status command.
        if(result==ESP_ERR_INVALID_RESPONSE || result==ESP_ERR_NOT_SUPPORTED) { result=ESP_OK;status=0; }
        *Supported=result==ESP_OK && (status&8)!=0;
        /* Valid in the FPGA slot, or loadable from the SD card copy. */
        if(*Supported) {
            if((status&7)==2 && FpgaStateOwner) *ValidMask|=1u<<(FpgaStateOwner-1);
            if(!(status&5)) *ValidMask|=StateOnSdMask;
            *ValidMask&=(1u<<kStateSlots)-1;   /* the older auto saves have a list of their own */
        }
    }
    (void)SetRunning(false);return result;
}

/* The auto saves of the running game, newest first. Reads up to five small headers. */
esp_err_t VirtualCart_AutoSaves(VirtualCartAutoSave_t List[kAutoHistoryMax],unsigned *Count,uint32_t Session)
{
    *Count=0;
    if(!BeginAutosave())return ESP_ERR_NOT_FINISHED;
    esp_err_t result=ESP_ERR_INVALID_STATE;
    sdmmc_card_t *card=NULL;
    if(!Active || Session!=NativeSession || !NativeMapperSupported(&ActiveInfo)) goto done;
    result=SDCard_Mount(&card);
    if(result!=ESP_OK) goto done;
    {
        StateFileGame_t Game;ActiveStateGame(&Game);
        if(ActiveStateLayout(&Game)!=ESP_OK){(void)SDCard_Unmount(card);result=ESP_FAIL;goto done;}
        AutoHistory_t Found;
        struct stat Stat;
        AutoHistory_List(ActiveRomPath,ActiveStatePath[kAutoStateSlot-1],&Game,&Found);
        if(!Found.Count && stat(ActiveRomPath,&Stat)!=0) {   /* another card, or none */
            (void)SDCard_Unmount(card);result=ESP_ERR_NOT_FOUND;goto done;
        }
        /* With a damaged latest one the row in the menu still leads to the older ones. */
        StateOnSdMask&=(1u<<kStateSlots)-1;
        if(Found.Count)StateOnSdMask|=1u<<(kAutoStateSlot-1);
        for(unsigned i=0;i<Found.Count;i++) {
            const AutoHistoryItem_t *const item=&Found.Items[i];
            const unsigned slot=item->File ? kStateSlots+item->File : kAutoStateSlot;
            StateOnSdMask|=1u<<(slot-1);
            List[i]=(VirtualCartAutoSave_t){.Slot=(uint8_t)slot,.Timed=item->Stamp.Timed,.Seconds=item->Stamp.Seconds};
        }
        *Count=Found.Count;
    }
    result=SDCard_Unmount(card);
done:
    (void)SetRunning(false);return result;
}

// Completion of snapshot transfer does not prove the external pause released.
static esp_err_t ResumeNativeGameChecked(void)
{
    CartLinkResponse_t response={0};
    ESP_RETURN_ON_ERROR(VirtualCommand(kVirtualCommandResume,NULL,&response),TAG,"native resume");
    for(unsigned poll=0;poll<kVirtualPreparePolls;++poll) {
        ESP_RETURN_ON_ERROR(VirtualCommand(kVirtualCommandStatus,NULL,&response),TAG,"native resume status");
        const uint16_t status=(uint16_t)response.Data[0] | (uint16_t)response.Data[1]<<8;
        if(!(status & kVirtualStatusEnabled)) return ESP_ERR_INVALID_RESPONSE;
        if(!(status & kVirtualStatusQuiesced)) return ESP_OK;
        vTaskDelay(1);
    }
    return ESP_ERR_TIMEOUT;
}

// Local prototype: one volatile PSRAM slot. All control and persistence serialized.
esp_err_t VirtualCart_StateCapture(bool load)
{
    return VirtualCart_StateCaptureSlot(load,1,0);
}
esp_err_t VirtualCart_StateCaptureForSession(bool load,uint32_t Session)
{
    return VirtualCart_StateCaptureSlot(load,1,Session);
}
/* Game Gear: poll the engine status until (status & Mask) == Want. While
 * waiting for a load, the fault bit ends the wait early. */
static esp_err_t WaitGGStatus(uint32_t Want, uint32_t Mask, bool FaultEnds,
                              unsigned Timeout_ms, uint32_t *pStatus)
{
    const TickType_t Started = xTaskGetTickCount();
    for (;;)
    {
        ESP_RETURN_ON_ERROR(ReadNativeStatus(pStatus), TAG, "GG state status");
        if ((*pStatus & Mask) == Want) return ESP_OK;
        if (FaultEnds && (*pStatus & kGGStatusFault)) return ESP_FAIL;
        if ((TickType_t)(xTaskGetTickCount() - Started) >= pdMS_TO_TICKS(Timeout_ms))
            return ESP_ERR_TIMEOUT;
        vTaskDelay(pdMS_TO_TICKS(2));
    }
}

/* The payload was staged over the ROM mirror at kGGStateRomAddress; put the
 * mirror back so a game selecting those banks reads its own ROM again. */
static esp_err_t RestoreGGRomMirror(void)
{
    if (!ActiveRomPath[0] || ActiveInfo.RomSize == 0) return ESP_ERR_INVALID_STATE;
    /* A cartridge game loaded with no microSD card: the bytes kept at staging. */
    uint32_t MirrorLength = 0;
    FILE *pMirror = CartStore_IsCartPath(ActiveRomPath) ? CartStore_OpenMirror(kGGStateRomAddress, &MirrorLength) : NULL;
    if (pMirror)
    {
        esp_err_t Result = MirrorLength >= kStateFileGameGearPayload ? ESP_OK : ESP_ERR_INVALID_SIZE;
        for (uint32_t Offset = kGGStateRomAddress;
             Result == ESP_OK && Offset < kGGStateRomAddress + kStateFileGameGearPayload;
             Offset += kCartBulkBlockSize)
        {
            if (fread(TransferBuffer, 1, kCartBulkBlockSize, pMirror) != kCartBulkBlockSize) Result = ESP_FAIL;
            else Result = CartBulk_WritePSRAMBlock(kRomBase + Offset, TransferBuffer);
        }
        (void)fclose(pMirror);
        return Result;
    }
    FILE *pRom = fopen(ActiveRomPath, "rb");
    if (pRom == NULL) return ESP_FAIL;
    esp_err_t Result = ESP_OK;
    for (uint32_t Offset = kGGStateRomAddress;
         Result == ESP_OK && Offset < kGGStateRomAddress + kStateFileGameGearPayload;
         Offset += kCartBulkBlockSize)
    {
        if (fseek(pRom, (long)(Offset % ActiveInfo.RomSize), SEEK_SET) != 0 ||
            fread(TransferBuffer, 1, kCartBulkBlockSize, pRom) != kCartBulkBlockSize)
            Result = ESP_FAIL;
        else
            Result = CartBulk_WritePSRAMBlock(kRomBase + Offset, TransferBuffer);
    }
    (void)fclose(pRom);
    return Result;
}

/* Game Gear save/load. The FPGA keeps no copy: SAVE freezes the game, writes
 * the frozen state straight to "<rom>.state<n>" and releases it; LOAD freezes,
 * stages the verified file in PSRAM, lets the FPGA restore it and releases.
 * A file that fails its checks is refused before anything in the game changes. */
static esp_err_t GGStateCapture(bool load, unsigned slot)
{
    const uint8_t bit = 1u << (slot - 1);
    esp_err_t result = ESP_ERR_INVALID_STATE;
    bool mounted = false, bulk = false, frozen = false, submitted = false, battery = false;
    sdmmc_card_t *card = NULL;
    uint32_t status = 0;
    CartLinkResponse_t response = {0};
    result = ReadNativeStatus(&status);
    if (result != ESP_OK || !(status & 8))
    {
        printf("STATE_REJECT=gg_engine_missing\n");
        result = ESP_ERR_INVALID_STATE;
        goto cleanup;
    }
    if (status & (1 | kGGStatusFrozen) || (load && !(StateOnSdMask & bit)))
    {
        printf("STATE_REJECT=snapshot_status value=%08lx\n", (unsigned long)status);
#ifdef ESP_PLATFORM
        if (CoreSwitch_IsCore(kCoreSystem_Lynx)) DiagLog_Append("state reject snapshot_status %08lx", (unsigned long)status);
#endif
        result = ESP_ERR_INVALID_STATE;
        goto cleanup;
    }
    result = SDCard_Mount(&card); if (result != ESP_OK) goto cleanup; mounted = true;
    result = CartBulk_Begin(); if (result != ESP_OK) goto cleanup; bulk = true;
    result = VirtualCommand(kVirtualCommandGGFreeze, NULL, &response);
    if (result != ESP_OK) goto cleanup;
    frozen = true;
    result = WaitGGStatus(kGGStatusFrozen, kGGStatusFrozen | 1, false, 1000, &status);
    if (result != ESP_OK) { printf("STATE_REJECT=gg_freeze_timeout\n"); goto cleanup; }
    if (!load)
    {
        result = ExportStateToSd(slot);
        if (result == ESP_OK) StateOnSdMask |= bit;
        goto cleanup;
    }
    result = ImportStateFromSd(slot);
    if (result != ESP_OK) goto cleanup;
    if (GGCartSave && ActiveSavePath[0])
    {
        // As on Game Boy: write the in-game save out, keep a numbered copy
        // ("<game>.SAV.before-load-0001.sav"), and let the loaded state's save
        // RAM continue in the .SAV. Games that never saved get no files.
        struct stat saved;
        uint32_t now = 0;
        battery = stat(ActiveSavePath, &saved) == 0 || ActiveSavePending ||
            (ReadNativeStatus(&now) == ESP_OK && (now & kGGStatusCartDirty));
        if (battery)
        {
            ActiveSavePending = true;
            result = PersistActiveSave();
            if (result != ESP_OK) goto cleanup;
            char backup[kPathSize];
            if (StateSaveBranch_Create(ActiveSavePath, ActiveSavePath, GGCartFileSize,
                                       backup, sizeof(backup)))
            {
                result = ESP_FAIL;
                goto cleanup;
            }
            printf("STATE_BATTERY_BACKUP=%s\n", backup);
        }
    }
    // From here a failure may leave a partly restored game: keep it frozen.
    submitted = true; StateUncertain = true;
    result = VirtualCommand(kVirtualCommandGGLoad, NULL, &response);
    if (result == ESP_OK)
        result = WaitGGStatus(kGGStatusLoaded, kGGStatusLoaded | 1, true, 3000, &status);
    if (result != ESP_OK) { printf("STATE_REJECT=gg_load status=%08lx\n", (unsigned long)status); goto cleanup; }
    StateUncertain = false;
    if (battery) ActiveSavePending = true;
    /* Lynx and NES states are staged above the largest cartridge: no mirror to restore. */
    if (ActiveInfo.GameGear && RestoreGGRomMirror() != ESP_OK) printf("STATE_GG_MIRROR=FAIL\n");
    printf("STATE_FILE_LOAD=PASS slot=%u bytes=%u\n", slot,
           (unsigned)(ActiveInfo.Lynx ? kStateFileLynxPayload : ActiveInfo.Nes ? kStateFileNesPayload : kStateFileGameGearPayload));
cleanup:
    if (frozen && (!submitted || !StateUncertain))
    {
        esp_err_t release = VirtualCommand(kVirtualCommandGGRelease, NULL, &response);
        if (release == ESP_OK)
            release = WaitGGStatus(0, kGGStatusFrozen, false, 1000, &status);
        if (release != ESP_OK)
        {
            printf("STATE_REJECT=gg_release error=%s\n", esp_err_to_name(release));
            StateUncertain = true;
            if (result == ESP_OK) result = release;
        }
    }
    if (bulk) CartBulk_End();
    if (mounted)
    {
        const esp_err_t unmount = SDCard_Unmount(card);
        if (result == ESP_OK) result = unmount;
    }
    (void)SetRunning(false);
    return result;
}

static esp_err_t StateCapture(bool load,unsigned slot,uint32_t Session)
{
    if(slot<1 || slot>(load ? kStateLoadSlots : kStateSlots)) return ESP_ERR_INVALID_ARG;
    const uint8_t bit=1u<<(slot-1);
    const esp_err_t acquire = BeginNativeOperation();
#ifdef ESP_PLATFORM
    if (acquire != ESP_OK && CoreSwitch_IsCore(kCoreSystem_Lynx)) DiagLog_Append("state begin %s", esp_err_to_name(acquire));
#endif
    if (acquire != ESP_OK) return acquire;
    if(Session && Session!=NativeSession) {
        (void)SetRunning(false);
        return ESP_ERR_INVALID_STATE;
    }
    if(Active && (ActiveInfo.GameGear || ActiveInfo.Lynx || ActiveInfo.Nes)) {
        LastStateSdFailed=false; // no FPGA copy: a save is on the SD card or fails
        return GGStateCapture(load,slot);
    }
    esp_err_t result=ESP_ERR_INVALID_STATE;
    bool mounted=false,bulk=false,paused=false,submitted=false;
    sdmmc_card_t *card=NULL;
    uint32_t status=0;
    CartLinkResponse_t response={0};
    if(!Active || !NativeMapperSupported(&ActiveInfo)) {
        printf("STATE_REJECT=unsupported_or_inactive\n");goto cleanup;
    }
    result=ReadNativeStatus(&status);
    if(result!=ESP_OK) goto cleanup;
    // The FPGA slot is used directly only when it holds this very slot.
    const bool from_sd=load && !((status&2) && FpgaStateOwner==slot);
    if((status&13)!=8 || (from_sd && !(StateOnSdMask&bit))) {
        printf("STATE_REJECT=snapshot_status value=%08lx\n", (unsigned long)status);
#ifdef ESP_PLATFORM
        if (CoreSwitch_IsCore(kCoreSystem_Lynx)) DiagLog_Append("state reject snapshot_status %08lx", (unsigned long)status);
#endif
        result=ESP_ERR_INVALID_STATE;goto cleanup;
    }
    const bool battery=ActiveInfo.Mapper.HasBattery && ActiveInfo.RamSize;
    // SD is needed for the state file even without battery RAM.
    result=SDCard_Mount(&card);if(result!=ESP_OK) goto cleanup;mounted=true;
    result=CartBulk_Begin();if(result!=ESP_OK) goto cleanup;bulk=true;
    result=PersistActiveDataForTransition();if(result!=ESP_OK) goto cleanup;
    paused=true;
    if(from_sd) {
        // Nothing is submitted yet: a bad file just resumes the game unchanged.
        // A failed import may leave the FPGA slot half overwritten.
        FpgaStateOwner=0;
        result=ImportStateFromSd(slot);if(result!=ESP_OK) goto cleanup;
        FpgaStateOwner=slot;
    }
    if(load && battery) {
        // Write the current in-game save out completely, then keep a numbered
        // copy of it ("<game>.SAV.before-load-0001.sav") before any RAM changes.
        // The loaded state's save RAM then continues in the main .SAV, so the
        // next start of the game resumes from it; the replaced save stays in
        // the backup. (Earlier firmware wrote to a separate ".state-NNNN.sav"
        // branch instead, which the next start never read.)
        ActiveSavePending=true;
        result=PersistActiveSave();if(result!=ESP_OK) goto cleanup;
        char backup[kPathSize];
        if(StateSaveBranch_Create(ActiveSavePath,ActiveSavePath,ActiveInfo.RamSize,backup,sizeof(backup))) {
            result=ESP_FAIL;goto cleanup;
        }
        ActiveSavePending=true;
        printf("STATE_BATTERY_BACKUP=%s\n",backup);
    }
    // Any lost acknowledgement may conceal a partial restore. Keep paused/isolated.
    StateUncertain=true;submitted=true;
    if(!load) FpgaStateOwner=0; // A capture replaces the FPGA slot.
    result=VirtualCommand(load?11:10,NULL,&response);
    if(result!=ESP_OK) goto cleanup;
    for(unsigned poll=0;poll<6000;++poll) {
        result=ReadNativeStatus(&status);if(result!=ESP_OK) goto cleanup;
        if(status&4) { result=ESP_FAIL;goto cleanup; }
        if(!(status&1)) {
            if(!(status&2)) { result=ESP_ERR_INVALID_RESPONSE;goto cleanup; }
            StateUncertain=false;
            result=ESP_OK;
            if(!load) {
                // The native state is valid even if the SD copy fails.
                FpgaStateOwner=slot;
                LastStateSdFailed=ExportStateToSd(slot)!=ESP_OK;
                if(!LastStateSdFailed) StateOnSdMask|=bit;
            }
            goto cleanup;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    result=ESP_ERR_TIMEOUT;
cleanup:
    if(paused && (!submitted || !StateUncertain)) {
        PrintNativeDebug("transfer-complete");
        const esp_err_t resume=ResumeNativeGameChecked();
        PrintNativeDebug("resume-command");
        if(resume!=ESP_OK) {
            StateUncertain=true;
            result=resume;
        }
    }
    if(bulk) CartBulk_End();
    if(mounted) {
        esp_err_t unmount=SDCard_Unmount(card);
        if(result==ESP_OK) result=unmount;
    }
    (void)SetRunning(false);
    return result;
}

/* Halcyon: at normal speed, and then as it was. */
esp_err_t VirtualCart_StateCaptureSlot(bool load,unsigned slot,uint32_t Session)
{
    FastForwardUI_Hold();
    LastStateOtherCore=false;
    const esp_err_t result=StateCapture(load,slot,Session);
    FastForwardUI_Release();
#if defined(ESP_PLATFORM) && defined(CONFIG_CHROMAGIC_WIFI_FILES)
    if(load && result==ESP_OK) TradePartner_OnGameChanged();   /* the game is somewhere else now */
#endif
    return result;
}

static unsigned ConsoleSlot(int argc,char **argv)
{
    return argc>1 ? (unsigned)strtoul(argv[1],NULL,10) : 1;
}
static int NativeSaveCommand(int argc,char **argv)
{
    esp_err_t result=VirtualCart_StateCaptureSlot(false,ConsoleSlot(argc,argv),0);
    printf("STATE_SAVE=%s\n",esp_err_to_name(result));return result!=ESP_OK;
}
static int NativeLoadCommand(int argc,char **argv)
{
    esp_err_t result=VirtualCart_StateCaptureSlot(true,ConsoleSlot(argc,argv),0);
    printf("STATE_LOAD=%s\n",esp_err_to_name(result));return result!=ESP_OK;
}
static int NativeShortcutCommand(int argc,char **argv)
{
    const unsigned Event=argc>1 ? (unsigned)atoi(argv[1]) : 1;
    if(Event<1 || Event>2) { printf("NATIVE_SHORTCUT=REJECT event=%u\n",Event); return 1; }
    NativeStateControl_DebugShortcut(Event);
    printf("NATIVE_SHORTCUT=QUEUED event=%u\n",Event);
    return 0;
}

static int CorePendingCommand(int argc,char **argv)
{
    if(argc!=2) { printf("usage: corepending </sdcard/CHROMAGIC/BACKUPS/...>\n"); return 1; }
    const esp_err_t Result=CoreSwitch_SetPending(argv[1]);
    printf("COREPENDING %s\n",esp_err_to_name(Result));
    return Result!=ESP_OK;
}

static int LynxLockCommand(int argc,char **argv)
{
    if(argc==2) LynxLock60=atoi(argv[1])!=0;
    printf("LYNXLOCK %u\n",LynxLock60 ? 1u : 0u);
    return 0;
}

#ifdef ESP_PLATFORM
/* Lynx core diagnostics: print the panel framebuffer (PSRAM 0x10000, 160x144
 * BGR555, 320-byte rows) as 45 base64 blocks, read through state blocks
 * 80-124 (lynx_state_engine.sv). */
/* Read Lynx state blocks First..Last-1 (0-64 state image, 80-124 the panel
 * framebuffer). Freeze first unless Live (the core then saves itself and
 * pauses on the picture shown). Each block goes to Out (file) or, without
 * one, to the console as base64. Caller holds SetRunning. */
static esp_err_t LynxReadBlocks(unsigned First, unsigned Last, bool Live, FILE *Out)
{
    esp_err_t Result=CartBulk_Begin();
    CartLinkResponse_t Frozen={0};
    uint32_t Status=0;
    if(Result==ESP_OK && !Live) Result=VirtualCommand(kVirtualCommandGGFreeze,NULL,&Frozen);
    if(Result==ESP_OK && !Live) Result=WaitGGStatus(kGGStatusFrozen,kGGStatusFrozen|1,false,1000,&Status);
    /* Console text only while a diagnostic runs: Wi-Fi uploads need this RAM. */
    enum { kTextSize = 1400 };
    char *Text=NULL;
    if(Result==ESP_OK && !Out && !(Text=malloc(kTextSize))) Result=ESP_ERR_NO_MEM;
    for(unsigned Block=First;Result==ESP_OK && Block<Last;++Block) {
        if(++SaveSequence==0) ++SaveSequence;
        CartLinkResponse_t Response={0};
        Result=VirtualCommandRaw(kVirtualCommandStateBlock,SaveSequence,(uint8_t)Block,&Response);
        if(Result==ESP_OK) Result=CartBulk_ReadVirtualBlock(SaveSequence,TransferBuffer);
        if(Result!=ESP_OK) break;
        if(Out) { if(fwrite(TransferBuffer,1,sizeof(TransferBuffer),Out)!=sizeof(TransferBuffer)) Result=ESP_FAIL; continue; }
        size_t Length=0;
        if(mbedtls_base64_encode((unsigned char *)Text,kTextSize,&Length,TransferBuffer,sizeof(TransferBuffer))!=0)
            Result=ESP_FAIL;
        if(Result==ESP_OK) { Text[Length]=0; printf("LYNXSHOT %u %s\n",Block-First,Text); fflush(stdout); }
    }
    free(Text);
    if(!Live) {
        CartLinkResponse_t Released={0};
        (void)VirtualCommand(kVirtualCommandGGRelease,NULL,&Released);
        (void)WaitGGStatus(0,kGGStatusFrozen,false,1000,&Status);
    }
    CartBulk_End();
    return Result;
}

static bool AcquireRunning(void)
{
    for(unsigned Try=0;Try<100;++Try) { if(SetRunning(true)) return true; vTaskDelay(pdMS_TO_TICKS(50)); }
    return false;
}

/* psramtest w|r <seed> [blocks]: write or check a seeded pattern in PSRAM
 * 0x420000.. (the GB save window, 1 KiB blocks, default 128). Reading uses
 * the GB core's save-block snapshot, so "r" needs the GB/GBC core; "w" works
 * in any core with the cart engine. Diagnostics: shows whether PSRAM keeps
 * its contents across FPGA core switches (cart-as-storage for Lynx). */
static void PsramPattern(uint32_t Seed, uint32_t Block, uint8_t *pOut)
{
    uint32_t X = Seed * 2654435761u ^ (Block + 1u) * 40503u ^ 0x9e3779b9u;
    for (size_t i = 0; i < kCartBulkBlockSize; ++i)
    {
        X ^= X << 13; X ^= X >> 17; X ^= X << 5;
        pOut[i] = (uint8_t)(X >> 11);
    }
}

static int PsramTestCommand(int argc, char **argv)
{
    if (argc < 3 || (argv[1][0] != 'w' && argv[1][0] != 'r'))
    {
        printf("PSRAMTEST FAIL usage\n");
        return 1;
    }
    const bool Write = argv[1][0] == 'w';
    const uint32_t Seed = (uint32_t)strtoul(argv[2], NULL, 0);
    uint32_t Blocks = argc > 3 ? (uint32_t)strtoul(argv[3], NULL, 0) : 128u;
    if (Blocks == 0 || Blocks > 256u) Blocks = 128u;
    if (!Write && !CoreSwitch_IsCore(kCoreSystem_GB))
    {
        printf("PSRAMTEST FAIL read_needs_gb_core\n");
        return 1;
    }
    if (!AcquireRunning()) { printf("PSRAMTEST FAIL busy\n"); return 1; }
    static uint8_t Expect[kCartBulkBlockSize];
    esp_err_t Result = CartBulk_Begin();
    uint32_t BadBlocks = 0, BadBytes = 0, FfBlocks = 0, ZeroBlocks = 0;
    for (uint32_t Block = 0; Result == ESP_OK && Block < Blocks; ++Block)
    {
        PsramPattern(Seed, Block, Write ? TransferBuffer : Expect);
        if (Write)
        {
            Result = CartBulk_WritePSRAMBlock(kSaveBase + Block * kCartBulkBlockSize, TransferBuffer);
            continue;
        }
        if (++SaveSequence == 0) ++SaveSequence;
        CartLinkResponse_t Response = {0};
        Result = VirtualCommandRaw(kVirtualCommandSaveBlock, SaveSequence, (uint8_t)Block, &Response);
        if (Result == ESP_OK) Result = CartBulk_ReadVirtualBlock(SaveSequence, TransferBuffer);
        if (Result != ESP_OK) break;
        uint32_t Bad = 0, Ff = 0, Zero = 0;
        for (size_t i = 0; i < kCartBulkBlockSize; ++i)
        {
            Bad += TransferBuffer[i] != Expect[i];
            Ff += TransferBuffer[i] == 0xff;
            Zero += TransferBuffer[i] == 0;
        }
        FfBlocks += Ff == kCartBulkBlockSize;
        ZeroBlocks += Zero == kCartBulkBlockSize;
        if (Bad)
        {
            ++BadBlocks; BadBytes += Bad;
            if (BadBlocks <= 8)
                printf("PSRAMTEST_BAD block=%lu bytes=%lu got=%02x%02x%02x%02x want=%02x%02x%02x%02x\n",
                       (unsigned long)Block, (unsigned long)Bad, TransferBuffer[0], TransferBuffer[1],
                       TransferBuffer[2], TransferBuffer[3], Expect[0], Expect[1], Expect[2], Expect[3]);
        }
    }
    CartBulk_End();
    (void)SetRunning(false);
    if (Result != ESP_OK)
    {
        printf("PSRAMTEST FAIL %s\n", esp_err_to_name(Result));
        return 1;
    }
    if (Write) printf("PSRAMTEST WROTE seed=%lu blocks=%lu\n", (unsigned long)Seed, (unsigned long)Blocks);
    else printf("PSRAMTEST %s seed=%lu blocks=%lu bad_blocks=%lu bad_bytes=%lu all_ff=%lu all_zero=%lu\n",
                BadBlocks ? "MISMATCH" : "MATCH", (unsigned long)Seed, (unsigned long)Blocks,
                (unsigned long)BadBlocks, (unsigned long)BadBytes, (unsigned long)FfBlocks,
                (unsigned long)ZeroBlocks);
    return 0;
}

static int LynxShotCommand(int argc,char **argv)
{
    /* "lynxshot live" reads while the game runs (no freeze). */
    const bool Live=argc>1 && !strcmp(argv[1],"live");
    /* "lynxshot state" prints the save-state image (blocks 0-64) instead. */
    const bool State=argc>1 && !strcmp(argv[1],"state");
    if(!CoreSwitch_IsCore(kCoreSystem_Lynx)) { printf("LYNXSHOT FAIL not_lynx\n"); return 1; }
    if(!AcquireRunning()) { printf("LYNXSHOT FAIL busy\n"); return 1; }
    const esp_err_t Result=LynxReadBlocks(State ? 0 : kLynxScreenBlock,State ? 65 : kLynxScreenBlock+45,Live,NULL);
    if(Result!=ESP_OK) printf("LYNXSHOT FAIL %s\n",esp_err_to_name(Result));
    (void)SetRunning(false);
    if(Result==ESP_OK) printf("LYNXSHOT DONE\n");
    return Result!=ESP_OK;
}

/* Lynx self-test without a console (the Lynx core has no USB). With
 * CHROMAGIC/LYNXTEST.TXT on the card, after a Lynx game starts: wait, then
 * write to CHROMAGIC/LYNXDIAG/ two live framebuffer captures, a state image,
 * a save to slot 3 and a load back, more captures, and log.txt. */
static const char LynxDiagDir[]="/sdcard/CHROMAGIC/LYNXDIAG";
static char LynxDiagSwitch[320];
static FILE *LynxDiagLog;
static void LynxDiagPrint(const char *Text)
{
    DiagLog_Append("selftest %s",Text);
    if(LynxDiagLog) { fprintf(LynxDiagLog,"%s\n",Text); fflush(LynxDiagLog); }
}
static void LynxDiagDump(const char *Name, unsigned First, unsigned Last, bool Live)
{
    char Path[96], Line[160];
    snprintf(Path,sizeof(Path),"%s/%s",LynxDiagDir,Name);
    esp_err_t Result=ESP_ERR_INVALID_STATE;
    if(AcquireRunning()) {
        sdmmc_card_t *Card=NULL;
        Result=SDCard_Mount(&Card);
        if(Result==ESP_OK) {
            FILE *Out=fopen(Path,"wb");
            Result=Out ? LynxReadBlocks(First,Last,Live,Out) : ESP_FAIL;
            if(Out && fclose(Out)!=0 && Result==ESP_OK) Result=ESP_FAIL;
            (void)SDCard_Unmount(Card);
        }
        (void)SetRunning(false);
    }
    snprintf(Line,sizeof(Line),"dump %s blocks %u-%u live=%u: %s",Name,First,Last-1,Live,esp_err_to_name(Result));
    LynxDiagPrint(Line);
}
static void LynxDiagTask(void *Arg)
{
    (void)Arg;
    vTaskDelay(pdMS_TO_TICKS(6000));
    sdmmc_card_t *Card=NULL;
    bool Wanted=false;
    if(AcquireRunning()) {
        if(SDCard_Mount(&Card)==ESP_OK) {
            FILE *Trigger=fopen("/sdcard/CHROMAGIC/LYNXTEST.TXT","r");
            Wanted=Trigger!=NULL;
            LynxDiagSwitch[0]=0;
            if(Trigger) {
                /* Optional line "switch <path>": open that game afterwards. */
                char Line[320];
                while(fgets(Line,sizeof(Line),Trigger))
                    if(!strncmp(Line,"switch ",7)) {
                        Line[strcspn(Line,"\r\n")]=0;
                        snprintf(LynxDiagSwitch,sizeof(LynxDiagSwitch),"%s",Line+7);
                    }
                fclose(Trigger);
            }
            if(Wanted) mkdir(LynxDiagDir,0777);
            char Path[96]; snprintf(Path,sizeof(Path),"%s/log.txt",LynxDiagDir);
            FILE *Log=fopen(Path,"w");
            if(Wanted && Log) { fprintf(Log,"Lynx self-test %s\n",ActiveRomPath); }
            if(Log) fclose(Log);
            (void)SDCard_Unmount(Card);
        }
        (void)SetRunning(false);
    }
    if(!Wanted) { vTaskDelete(NULL); return; }
    LynxDiagPrint("start");
    char Line[160];
    LynxDiagDump("shot1.bin",kLynxScreenBlock,kLynxScreenBlock+45,true);
    vTaskDelay(pdMS_TO_TICKS(2000));
    LynxDiagDump("shot2.bin",kLynxScreenBlock,kLynxScreenBlock+45,true);
    LynxDiagDump("state1.bin",0,65,false);
    esp_err_t Result=ESP_ERR_INVALID_STATE;
    for(unsigned Try=0;Try<10 && (Result=VirtualCart_StateCaptureSlot(false,3,0))==ESP_ERR_INVALID_STATE;++Try) vTaskDelay(pdMS_TO_TICKS(200));
    snprintf(Line,sizeof(Line),"save slot 3: %s",esp_err_to_name(Result)); LynxDiagPrint(Line);
    vTaskDelay(pdMS_TO_TICKS(3000));
    LynxDiagDump("state2.bin",0,65,false);
    for(unsigned Try=0;Try<10 && (Result=VirtualCart_StateCaptureSlot(true,3,0))==ESP_ERR_INVALID_STATE;++Try) vTaskDelay(pdMS_TO_TICKS(200));
    snprintf(Line,sizeof(Line),"load slot 3: %s",esp_err_to_name(Result)); LynxDiagPrint(Line);
    vTaskDelay(pdMS_TO_TICKS(1000));
    LynxDiagDump("state3.bin",0,65,false);
    LynxDiagDump("shot3.bin",kLynxScreenBlock,kLynxScreenBlock+45,true);
    /* Append the console lines to the log file. */
    if(AcquireRunning()) {
        if(SDCard_Mount(&Card)==ESP_OK) {
            char Path[96]; snprintf(Path,sizeof(Path),"%s/log.txt",LynxDiagDir);
            FILE *Log=fopen(Path,"a");
            if(Log) { fprintf(Log,"done; see the LYNXDIAG console lines for each step\n"); fclose(Log); }
            (void)SDCard_Unmount(Card);
        }
        (void)SetRunning(false);
    }
    LynxDiagPrint("done");
    if(LynxDiagSwitch[0]) {
        DiagLog_Append("selftest switch to %s",LynxDiagSwitch);
        const esp_err_t Switch=VirtualCart_Start(LynxDiagSwitch);
        DiagLog_Append("selftest switch start=%s",esp_err_to_name(Switch));
    }
    vTaskDelete(NULL);
}
static void LynxDiagMaybeStart(void)
{
    (void)xTaskCreate(LynxDiagTask,"lynx_diag",6*1024,NULL,3,NULL);
}

/* Diagnostics: print an SD card file as base64 lines (any core). */
static int SdCatCommand(int argc,char **argv)
{
    if(argc!=2) { printf("usage: sdcat </sdcard/...>\n"); return 1; }
    sdmmc_card_t *Card=NULL;
    if(!AcquireRunning()) { printf("SDCAT FAIL busy\n"); return 1; }
    esp_err_t Result=SDCard_Mount(&Card);
    if(Result==ESP_OK) {
        FILE *In=fopen(argv[1],"rb");
        if(!In) Result=ESP_ERR_NOT_FOUND;
        else {
            enum { kChunk = 768, kText = 1100 };
            uint8_t *Chunk=malloc(kChunk); char *Text=malloc(kText); size_t Got; unsigned Index=0;
            if(!Chunk || !Text) Result=ESP_ERR_NO_MEM;
            while(Result==ESP_OK && (Got=fread(Chunk,1,kChunk,In))>0) {
                size_t Length=0;
                if(mbedtls_base64_encode((unsigned char *)Text,kText,&Length,Chunk,Got)!=0) { Result=ESP_FAIL; break; }
                Text[Length]=0; printf("SDCAT %u %s\n",Index++,Text); fflush(stdout);
            }
            free(Chunk); free(Text);
            fclose(In);
        }
        (void)SDCard_Unmount(Card);
    }
    (void)SetRunning(false);
    printf(Result==ESP_OK ? "SDCAT DONE\n" : "SDCAT FAIL %s\n",esp_err_to_name(Result));
    return Result!=ESP_OK;
}
#endif

static int NativeStatusCommand(int argc,char **argv)
{
    (void)argc;(void)argv;uint32_t status=0;
    esp_err_t result=ReadNativeStatus(&status);
    printf("STATE_STATUS=%08lx uncertain=%u error=%s\n",(unsigned long)status,StateUncertain,esp_err_to_name(result));
    PrintNativeDebug("status");
    return result!=ESP_OK;
}
static int LoadCommand(int argc, char **argv)
{
    if (argc != 2)
    {
        printf("usage: cartload <file.gb|file.gbc|file.gg|file.lnx>\n");
        return 1;
    }
    const esp_err_t Result = VirtualCart_Start(argv[1]);
    if (Result == ESP_OK) BootResume_GameStarted();
    printf("VIRTUAL_CART_LAUNCH=%s error=%s\n",
           Result == ESP_OK ? "PASS" : "FAIL", esp_err_to_name(Result));
    return Result == ESP_OK ? 0 : 1;
}

/* Diagnostics: open a game's cheat pack and toggle option N (1-based) or "off" (disable all),
 * as the menu does (settings in NVS, next launch). Prints the options. */
static int CheatCommand(int argc, char **argv)
{
    if (argc < 2 || argc > 3)
    {
        printf("usage: cheat <rom path> [option number|off]\n");
        return 1;
    }
    CheatView_t View;
    esp_err_t Result = Cheats_Menu(kCheatOpen, argv[1], 0, &View);
    if (Result == ESP_OK && argc == 3)
        Result = !strcmp(argv[2], "off") ? Cheats_Menu(kCheatDisableAll, NULL, 0, &View)
                                         : Cheats_Menu(kCheatToggle, NULL, (size_t)atoi(argv[2]), &View);
    if (Result == ESP_OK)
        for (size_t I = 1; I < View.Count; ++I) {
            CheatView_t Row;
            if (Cheats_Menu(kCheatView, NULL, I, &Row) != ESP_OK) break;
            for (unsigned R = 0; R < CHEAT_ROWS; ++R)
                if (Row.First + R == I) printf("CHEAT %u %s %s\n", (unsigned)I, Row.Rows[R].Enabled ? "ON " : "off", Row.Rows[R].Name);
        }
    Cheats_Close();
    printf("CHEAT_MENU=%s error=%s enabled=%u\n", Result == ESP_OK ? "PASS" : "FAIL", esp_err_to_name(Result), (unsigned)View.Enabled);
    return Result == ESP_OK ? 0 : 1;
}

static int StopCommand(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    const esp_err_t Result = VirtualCart_Stop();
    printf("VIRTUAL_CART_STOP=%s error=%s\n",
           Result == ESP_OK ? "PASS" : "FAIL", esp_err_to_name(Result));
    return Result == ESP_OK ? 0 : 1;
}

esp_err_t VirtualCart_RegisterConsoleCommands(void)
{
    const esp_console_cmd_t Load = {
        .command = "cartload",
        .help = "Load a supported GB/GBC backup from /sdcard/CHROMAGIC/BACKUPS",
        .hint = "<file.gb|file.gbc|file.gg|file.lnx>",
        .func = LoadCommand,
        .argtable = NULL,
    };
    const esp_console_cmd_t Stop = {
        .command = "cartstop",
        .help = "Stop the active SD-backed virtual cartridge",
        .hint = NULL,
        .func = StopCommand,
        .argtable = NULL,
    };
    const esp_console_cmd_t NativeCommands[]={
      {.command="cheat",.help="List a game's Game Genie options; toggle one (number) or all off",.hint="<rom> [n|off]",.func=CheatCommand},
      {.command="statesave",.help="Save native state to slot 1-3 (default 1)",.hint="[slot]",.func=NativeSaveCommand},
      {.command="stateload",.help="Load native state from slot 1-3 (default 1) into a separate battery-save branch",.hint="[slot]",.func=NativeLoadCommand},
      {.command="statestatus",.help="Report native snapshot capability and status",.func=NativeStatusCommand},
      {.command="stateshortcut",.help="Run the save (1) or load (2) state shortcut as if pressed (diagnostics)",.hint="1|2",.func=NativeShortcutCommand},
#ifdef ESP_PLATFORM
      {.command="corepending",.help="Launch this game at the next boot if its core runs (diagnostics)",.hint="<path>",.func=CorePendingCommand},
      {.command="sdcat",.help="Print an SD card file as base64 (diagnostics)",.hint="</sdcard/...>",.func=SdCatCommand},
      {.command="lynxlock",.help="60 Hz frame lock for the next Lynx game (diagnostics)",.hint="[0|1]",.func=LynxLockCommand},
      {.command="lynxshot",.help="Print the Lynx core's panel framebuffer (base64, diagnostics)",.hint="[live|state]",.func=LynxShotCommand},
      {.command="psramtest",.help="Write or check a PSRAM pattern at 0x420000 (diagnostics)",.hint="w|r <seed> [blocks]",.func=PsramTestCommand},
#endif
    };
    for(unsigned i=0;i<sizeof(NativeCommands)/sizeof(NativeCommands[0]);++i) {
      esp_err_t err=esp_console_cmd_register(&NativeCommands[i]);if(err!=ESP_OK) return err;
    }
    esp_err_t Result = esp_console_cmd_register(&Load);
    if (Result == ESP_OK) Result = esp_console_cmd_register(&Stop);
    if (Result != ESP_OK) return Result;
    return xTaskCreate(SaveTask, "virtual_save", kSaveTaskStack, NULL,
                       kSaveTaskPriority, NULL) == pdPASS
        ? ESP_OK : ESP_ERR_NO_MEM;
}
