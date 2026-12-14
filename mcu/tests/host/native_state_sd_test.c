// SD persistence of native save states: the production virtual_cart.c flow with
// a modelled FPGA state slot (commands 10/11/14/15) and a temporary directory
// standing in for the SD card. No hardware is opened.
#include <stdbool.h>
#include <stdint.h>
#include <dirent.h>
#include "../../main/cart_link.h"
#define NATIVE_TEST_SLOT_HOOKS
#define NATIVE_TEST_RAM_SIZE 32768
static bool NativeCommandHook(uint8_t cmd, uint16_t conf, uint8_t high, CartLinkResponse_t *r);
static bool NativeReadBlockHook(uint8_t *data);
static void NativeWritePsramHook(uint32_t address, const uint8_t *data);
/* The card: full after so many writes, and like FatFs no rename over a file. */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
static unsigned WritesLeft = ~0u, FullHits;
static bool RefusePublish;
static bool Counting;   /* only the auto save being written */
static char Oldest[64];  /* with this file gone there is room again */
static FILE *CardOpen(const char *path, const char *mode)
{
    struct stat st;
    if (*mode == 'w') Counting = strstr(path, ".state3.tmp") != NULL;
    if (FullHits && stat(Oldest, &st)) WritesLeft = ~0u;
    return fopen(path, mode);
}
static size_t CardWrite(const void *data, size_t size, size_t count, FILE *f)
{
    if (!Counting) return fwrite(data, size, count, f);
    if (!WritesLeft) { ++FullHits; errno = ENOSPC; return 0; }
    --WritesLeft; return fwrite(data, size, count, f);
}
static int CardRename(const char *from, const char *to)
{
    struct stat st;
    if (RefusePublish && strstr(from, ".state3.tmp")) { errno = EIO; return -1; }
    if (!stat(to, &st)) { errno = EEXIST; return -1; }
    return rename(from, to);
}
#define fwrite CardWrite
#define fopen CardOpen
#define rename CardRename
#define main native_fixture_main
#include "native_state_test.c"
#undef main
#undef fwrite
#undef fopen
#undef rename

static uint8_t Slot[256 * 1024];
static bool SlotSource, NoStateCommands;
static unsigned Imports, StateBlockReads;
static unsigned CoreLayout;   /* the GB core's state layout, native status bits 11..8 */

static void SlotStatus(CartLinkResponse_t *r)
{
    const uint32_t status = 0x53530008 | (Valid ? 2 : 0) | (CoreLayout & 15u) << 8;
    for (int i = 0; i < 4; i++) r->Data[i] = status >> (8 * i);
}
static bool NativeCommandHook(uint8_t cmd, uint16_t conf, uint8_t high, CartLinkResponse_t *r)
{
    switch (cmd)
    {
    case 4: SlotSource = false; return false;
    case 10: /* Engine capture: signature, core bytes, then cartridge RAM. */
        assert(Paused);
        memset(Slot, 0xa5, sizeof(Slot));
        memset(Slot, 0, 8); Slot[4] = 0xce; Slot[5] = 0xb0;
        for (unsigned i = 8; i < kStateFileCoreBytes; i++) Slot[i] = (uint8_t)(i * 7 + Ram[0]);
        memcpy(Slot + kStateFileCoreBytes, Ram, sizeof(Ram));
        Valid = true; SlotStatus(r); return true;
    case 11: /* Engine load refuses a slot without its signature. */
        assert(Paused && Valid);
        ++LoadCommands;
        assert(Slot[4] == 0xce && Slot[5] == 0xb0);
        memcpy(Ram, Slot + kStateFileCoreBytes, sizeof(Ram)); Dirty = true;
        SlotStatus(r); return true;
    case 12: /* status: the fixture's, with the core's state layout when one is set */
        if (!CoreLayout) return false;
        SlotStatus(r); return true;
    case 14:
        if (NoStateCommands) { r->Status = 1; return true; }
        assert(Paused);
        Block = high; Sequence = conf; SlotSource = true; ++StateBlockReads;
        SlotStatus(r); return true;
    case 15:
        if (NoStateCommands) { r->Status = 1; return true; }
        assert(Paused); /* Also accepted over a valid slot (another save-state slot). */
        Valid = true; ++Imports; SlotStatus(r); return true;
    default:
        return false;
    }
}
static bool NativeReadBlockHook(uint8_t *data)
{
    if (!SlotSource) return false;
    memcpy(data, Slot + Block * 1024, 1024);
    return true;
}
static void NativeWritePsramHook(uint32_t address, const uint8_t *data)
{
    assert(Paused);
    if (address >= 0x440000 && address < 0x480000) memcpy(Slot + (address - 0x440000), data, 1024);
}

static long FileSize(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? (long)st.st_size : -1;
}
static unsigned CountFiles(const char *dir)
{
    unsigned n = 0; DIR *d = opendir(dir); assert(d);
    for (struct dirent *e; (e = readdir(d));) n += e->d_name[0] != '.';
    closedir(d); return n;
}
static void PowerCycle(uint8_t current)
{
    /* PSRAM and the FPGA's valid flag do not survive power-off. */
    Valid = false; memset(Slot, 0, sizeof(Slot));
    memset(Ram, current, sizeof(Ram)); Dirty = true;
}
static void Idle(void) { assert(!Paused && !Mounted && !Bulk && !Running && !StateUncertain); }

int main(void)
{
    char path[kPathSize];
    assert(MakeStatePath("/sdcard/CHROMAGIC/BACKUPS/GBC/P/Pokemon - Crystal (USA).gbc", 1, path) == ESP_OK);
    assert(!strcmp(path, "/sdcard/CHROMAGIC/BACKUPS/GBC/P/Pokemon - Crystal (USA).state"));
    assert(MakeStatePath("/sdcard/CHROMAGIC/BACKUPS/GBC/P/Pokemon - Crystal (USA).gbc", 3, path) == ESP_OK);
    assert(!strcmp(path, "/sdcard/CHROMAGIC/BACKUPS/GBC/P/Pokemon - Crystal (USA).state3"));
    assert(MakeStatePath("/sdcard/a.gbc", 0, path) != ESP_OK && !path[0]);
    assert(MakeStatePath("/sdcard/a.gbc", 4, path) != ESP_OK && !path[0]);
    assert(MakeStatePath("/sdcard/no-extension", 1, path) != ESP_OK && !path[0]);

    char dir[] = "/tmp/native-state-sd-XXXXXX"; assert(mkdtemp(dir));
    Active = true;
    ActiveInfo.RamSize = sizeof(Ram); ActiveInfo.RomSize = 2u << 20; ActiveInfo.GlobalChecksum = 0x1234;
    ActiveInfo.Mapper.Kind = kCartMapper_Mbc3; ActiveInfo.Mapper.Type = 0x10;
    ActiveInfo.Mapper.HasBattery = ActiveInfo.Mapper.HasRam = ActiveInfo.Mapper.HasRtc = true;
    memcpy(ActiveInfo.Title, "POKEMON_CRYSTAL", 15);
    snprintf(ActiveSavePath, sizeof(ActiveSavePath), "%s/game.sav", dir);
    for (unsigned i = 0; i < 3; i++)
        snprintf(ActiveStatePath[i], sizeof(ActiveStatePath[i]), "%s/game.state%s", dir, i ? (i == 1 ? "2" : "3") : "");
    char *const StatePath1 = ActiveStatePath[0];
    char canonical[kPathSize]; strcpy(canonical, ActiveSavePath);
    const uint32_t length = StateFile_PayloadLength(sizeof(Ram));

    /* MBC3 with a clock is supported; MBC30 and oversized RAM are not. */
    bool supported = false, valid = true, uncertain = true; uint32_t session = 0;
    assert(VirtualCart_NativeInfo(&supported, &valid, &uncertain, &session) == ESP_OK);
    assert(supported && !valid && !uncertain);
    ActiveInfo.Mapper.IsMbc30 = true;
    assert(VirtualCart_NativeInfo(&supported, &valid, &uncertain, &session) == ESP_OK && !supported);
    assert(VirtualCart_StateCapture(false) == ESP_ERR_INVALID_STATE);
    ActiveInfo.Mapper.IsMbc30 = false;

    /* Nothing saved yet: no load, nothing imported. */
    assert(VirtualCart_StateCapture(true) == ESP_ERR_INVALID_STATE && Imports == 0); Idle();

    /* 1. Save writes "<rom>.state": header + exact slot payload. */
    memset(Ram, 0x11, sizeof(Ram)); Dirty = true;
    assert(VirtualCart_StateCapture(false) == ESP_OK); Idle();
    assert(!VirtualCart_LastStateSdFailed() && StateOnSdMask == 1 && FpgaStateOwner == 1);
    assert(StateBlockReads == (length + 1023) / 1024);
    assert(FileSize(StatePath1) == kStateFileHeaderSize + (long)length);
    {
        FILE *f = fopen(StatePath1, "rb"); assert(f);
        uint8_t header[kStateFileHeaderSize]; assert(fread(header, 1, sizeof(header), f) == sizeof(header));
        static uint8_t payload[256 * 1024]; assert(fread(payload, 1, length, f) == length); fclose(f);
        StateFileGame_t game; ActiveStateGame(&game);
        uint32_t len = 0, crc = 0;
        assert(StateFile_DecodeHeader(header, &game, &len, &crc) == kStateFile_Ok && len == length);
        assert(crc == StateFile_Crc32(0, payload, length) && !memcmp(payload, Slot, length));
    }
    char tmp[kPathSize]; snprintf(tmp, sizeof(tmp), "%s.tmp", StatePath1);
    assert(FileSize(tmp) < 0);

    /* 2. Power cycle: the slot is gone, the SD copy makes Load available. */
    PowerCycle(0x77);
    assert(VirtualCart_NativeInfo(&supported, &valid, &uncertain, &session) == ESP_OK && supported && valid);
    unsigned loads = LoadCommands;
    assert(VirtualCart_StateCapture(true) == ESP_OK); Idle();
    assert(Imports == 1 && LoadCommands == loads + 1);
    for (unsigned i = 0; i < sizeof(Ram); i++) assert(Ram[i] == 0x11);
    verify(canonical, 0x77);                       /* newer battery save written out... */
    assert(!strcmp(ActiveSavePath, canonical));     /* ...and play continues in the main file */
    {
        char backup[kPathSize]; snprintf(backup, sizeof(backup), "%s.before-load-0001.sav", canonical);
        verify(backup, 0x77);                       /* ...with the newer save kept as a backup */
    }

    /* 3. A damaged payload is refused before anything changes; the game resumes. */
    PowerCycle(0x22);
    {
        FILE *f = fopen(StatePath1, "r+b"); assert(f);
        assert(!fseek(f, kStateFileHeaderSize + 40000, SEEK_SET));
        int c = fgetc(f); assert(c != EOF); assert(!fseek(f, -1, SEEK_CUR)); fputc(c ^ 0x01, f); fclose(f);
    }
    unsigned files = CountFiles(dir); loads = LoadCommands;
    assert(VirtualCart_StateCapture(true) == ESP_ERR_INVALID_CRC); Idle();
    assert(LoadCommands == loads && Imports == 1 && !Valid && CountFiles(dir) == files);
    assert(!strcmp(ActiveSavePath, canonical));
    for (unsigned i = 0; i < sizeof(Ram); i++) assert(Ram[i] == 0x22);

    /* 4. Save again (replaces the damaged file), then the wrong game is refused. */
    memset(Ram, 0x33, sizeof(Ram)); Dirty = true;
    assert(VirtualCart_StateCapture(false) == ESP_OK && !VirtualCart_LastStateSdFailed()); Idle();
    PowerCycle(0x44);
    /* The same state on a core with another layout (gb-gbc-next): refused, nothing
     * changed, and reported as the other core's, not as damaged. */
    CoreLayout = 2;
    files = CountFiles(dir); loads = LoadCommands;
    assert(VirtualCart_StateCapture(true) == ESP_ERR_INVALID_VERSION); Idle();
    assert(VirtualCart_LastStateOtherCore() && LoadCommands == loads && CountFiles(dir) == files);
    for (unsigned i = 0; i < sizeof(Ram); i++) assert(Ram[i] == 0x44);
    CoreLayout = 0;
    ActiveInfo.GlobalChecksum ^= 1;
    assert(VirtualCart_StateCapture(true) == ESP_ERR_INVALID_VERSION); Idle();
    assert(!VirtualCart_LastStateOtherCore());       /* another game: not the other core */
    ActiveInfo.GlobalChecksum ^= 1;

    /* 5. Interrupted publication (only ".old" left) is recovered and loads. */
    char old[kPathSize]; snprintf(old, sizeof(old), "%s.old", StatePath1);
    assert(!rename(StatePath1, old));
    loads = LoadCommands;
    assert(VirtualCart_StateCapture(true) == ESP_OK); Idle();
    assert(LoadCommands == loads + 1 && FileSize(old) < 0 && FileSize(StatePath1) > 0);
    for (unsigned i = 0; i < sizeof(Ram); i++) assert(Ram[i] == 0x33);

    /* 6. Truncated file. */
    PowerCycle(0x55);
    assert(!truncate(StatePath1, kStateFileHeaderSize + length - 1));
    assert(VirtualCart_StateCapture(true) == ESP_ERR_INVALID_SIZE); Idle();

    /* 7. An FPGA without commands 14/15: the native save still succeeds, the SD
     * copy is reported missing and the previous file is left untouched. */
    long before = FileSize(StatePath1);
    NoStateCommands = true;
    memset(Ram, 0x66, sizeof(Ram)); Dirty = true;
    assert(VirtualCart_StateCapture(false) == ESP_OK); Idle();
    assert(VirtualCart_LastStateSdFailed() && Valid);
    assert(FileSize(StatePath1) == before && FileSize(tmp) < 0);
    /* With the slot still valid, Load uses it without touching the SD copy. */
    memset(Ram, 0x67, sizeof(Ram)); Dirty = true; loads = LoadCommands;
    assert(VirtualCart_StateCapture(true) == ESP_OK); Idle();
    assert(LoadCommands == loads + 1 && Imports == 2);
    for (unsigned i = 0; i < sizeof(Ram); i++) assert(Ram[i] == 0x66);
    NoStateCommands = false;

    /* 8. Three slots. Save 0x81 to slot 2 and 0x82 to slot 3, then power off. */
    uint8_t mask = 0;
    memset(Ram, 0x81, sizeof(Ram)); Dirty = true;
    assert(VirtualCart_StateCaptureSlot(false, 2, 0) == ESP_OK); Idle();
    memset(Ram, 0x82, sizeof(Ram)); Dirty = true;
    assert(VirtualCart_StateCaptureSlot(false, 3, 0) == ESP_OK); Idle();
    assert(FileSize(ActiveStatePath[1]) == kStateFileHeaderSize + (long)length);
    assert(FileSize(ActiveStatePath[2]) == kStateFileHeaderSize + (long)length);
    assert(StateOnSdMask == 7 && FpgaStateOwner == 3);
    assert(VirtualCart_NativeSlotInfo(&supported, &mask, &uncertain, &session) == ESP_OK && mask == 7);
    assert(VirtualCart_StateCaptureSlot(true, 0, 0) == ESP_ERR_INVALID_ARG);
    assert(VirtualCart_StateCaptureSlot(true, 4, 0) == ESP_ERR_INVALID_STATE);   /* no older auto save listed */
    assert(VirtualCart_StateCaptureSlot(true, 8, 0) == ESP_ERR_INVALID_ARG && VirtualCart_StateCaptureSlot(false, 4, 0) == ESP_ERR_INVALID_ARG);
    /* The FPGA slot holds slot 3: loading it needs no SD read. */
    unsigned imports = Imports;
    memset(Ram, 0x90, sizeof(Ram)); Dirty = true;
    assert(VirtualCart_StateCaptureSlot(true, 3, 0) == ESP_OK); Idle();
    assert(Imports == imports);
    for (unsigned i = 0; i < sizeof(Ram); i++) assert(Ram[i] == 0x82);
    /* Slot 2 is read from the SD card although the FPGA slot is valid. */
    assert(VirtualCart_StateCaptureSlot(true, 2, 0) == ESP_OK); Idle();
    assert(Imports == imports + 1 && FpgaStateOwner == 2);
    for (unsigned i = 0; i < sizeof(Ram); i++) assert(Ram[i] == 0x81);
    /* After power-off every slot comes back from its own file. */
    PowerCycle(0x91);
    assert(VirtualCart_NativeSlotInfo(&supported, &mask, &uncertain, &session) == ESP_OK && mask == 7);
    assert(VirtualCart_StateCaptureSlot(true, 3, 0) == ESP_OK); Idle();
    for (unsigned i = 0; i < sizeof(Ram); i++) assert(Ram[i] == 0x82);
    /* A damaged slot 2 fails after overwriting the FPGA slot (still flagged valid).
     * Slot 3 must then come from its file again, not from the damaged FPGA slot. */
    {
        FILE *f = fopen(ActiveStatePath[1], "r+b"); assert(f);
        assert(!fseek(f, kStateFileHeaderSize + 60000, SEEK_SET));
        int c = fgetc(f); assert(c != EOF); assert(!fseek(f, -1, SEEK_CUR)); fputc(c ^ 0x10, f); fclose(f);
    }
    imports = Imports;
    assert(VirtualCart_StateCaptureSlot(true, 2, 0) == ESP_ERR_INVALID_CRC); Idle();
    assert(Valid && FpgaStateOwner == 0);
    assert(VirtualCart_NativeSlotInfo(&supported, &mask, &uncertain, &session) == ESP_OK && mask == 7);
    memset(Ram, 0x92, sizeof(Ram)); Dirty = true;
    assert(VirtualCart_StateCaptureSlot(true, 3, 0) == ESP_OK); Idle();
    assert(Imports == imports + 1);
    for (unsigned i = 0; i < sizeof(Ram); i++) assert(Ram[i] == 0x82);
    /* Slot 1's file is still the one truncated in step 6: refused, game unchanged. */
    assert(VirtualCart_StateCaptureSlot(true, 1, 0) == ESP_ERR_INVALID_SIZE); Idle();
    for (unsigned i = 0; i < sizeof(Ram); i++) assert(Ram[i] == 0x82);
    /* Saving slot 1 again repairs it without touching slots 2 and 3. */
    memset(Ram, 0x83, sizeof(Ram)); Dirty = true;
    assert(VirtualCart_StateCaptureSlot(false, 1, 0) == ESP_OK); Idle();
    PowerCycle(0x93);
    assert(VirtualCart_StateCaptureSlot(true, 1, 0) == ESP_OK); Idle();
    for (unsigned i = 0; i < sizeof(Ram); i++) assert(Ram[i] == 0x83);
    assert(VirtualCart_StateCaptureSlot(true, 3, 0) == ESP_OK); Idle();
    for (unsigned i = 0; i < sizeof(Ram); i++) assert(Ram[i] == 0x82);

    /* 9. Auto saves: each new one moves the one before it to the history. */
    snprintf(ActiveRomPath, sizeof(ActiveRomPath), "%s/game.gbc", dir);
    VirtualCartAutoSave_t list[kAutoHistoryMax]; unsigned count = 9;
    uint32_t clock = 0;
    PlayTime_Tick(clock, true); PlayTime_Reset();
    for (unsigned n = 1; n <= 7; ++n) {
        for (unsigned i = 0; i < 120; ++i) PlayTime_Tick(clock += 500, true);      /* a minute each */
        memset(Ram, 0xa0 + n, sizeof(Ram)); Dirty = true;
        assert(VirtualCart_StateCaptureSlot(false, 3, 0) == ESP_OK && !VirtualCart_LastStateSdFailed()); Idle();
    }
    assert(VirtualCart_AutoSaves(list, &count, NativeSession + 1) == ESP_ERR_INVALID_STATE && count == 0); Idle();
    assert(VirtualCart_AutoSaves(list, &count, NativeSession) == ESP_OK && count == 5 && list[0].Slot == 3); Idle();
    for (unsigned i = 0; i < 5; ++i) assert(list[i].Timed && list[i].Seconds == (7 - i) * 60);
    assert(VirtualCart_NativeSlotInfo(&supported, &mask, &uncertain, &session) == ESP_OK && mask == 7);
    for (unsigned i = 5; i-- > 1;) {
        assert(list[i].Slot > 3 && list[i].Slot <= 7);
        PowerCycle(0x10);
        assert(VirtualCart_StateCaptureSlot(true, list[i].Slot, 0) == ESP_OK); Idle();
        for (unsigned b = 0; b < sizeof(Ram); b++) assert(Ram[b] == 0xa7 - i);
        assert(VirtualCart_NativeSlotInfo(&supported, &mask, &uncertain, &session) == ESP_OK && mask == 7);
    }
    /* Loading an older one changed none of them. */
    assert(VirtualCart_AutoSaves(list, &count, NativeSession) == ESP_OK && count == 5 && list[0].Seconds == 420 && list[4].Seconds == 180);
    /* Card full: the oldest makes room, once. Without older ones the save fails and the latest stays. */
    memset(Ram, 0xa8, sizeof(Ram)); Dirty = true;
    assert(AutoHistory_Path(ActiveRomPath, list[4].Slot - 3u, Oldest)); WritesLeft = 10;
    assert(VirtualCart_StateCaptureSlot(false, 3, 0) == ESP_OK && !VirtualCart_LastStateSdFailed() && FullHits); Idle();
    assert(VirtualCart_AutoSaves(list, &count, NativeSession) == ESP_OK && count == 5 && list[0].Slot == 3 && list[4].Seconds == 240); Idle();
    /* An error as the new one is put in place: the one before it is the latest again. */
    memset(Ram, 0xa9, sizeof(Ram)); Dirty = true; RefusePublish = true;
    (void)VirtualCart_StateCaptureSlot(false, 3, 0); assert(VirtualCart_LastStateSdFailed()); Idle(); RefusePublish = false;
    assert(FileSize(ActiveStatePath[2]) > 0);
    PowerCycle(0x10); assert(VirtualCart_StateCaptureSlot(true, 3, 0) == ESP_OK); Idle(); assert(Ram[0] == 0xa8);
    /* 1.0.0 was cut off between its two renames: its save is the latest, not one from the history. */
    {
        char old[400]; snprintf(old, sizeof(old), "%s.old", ActiveStatePath[2]);
        assert(!rename(ActiveStatePath[2], old) && RecoverAutoState() && FileSize(old) < 0);
        PowerCycle(0x10); assert(VirtualCart_StateCaptureSlot(true, 3, 0) == ESP_OK); Idle(); assert(Ram[0] == 0xa8);
        /* The same found while saving. */
        assert(!rename(ActiveStatePath[2], old)); memset(Ram, 0xaa, sizeof(Ram)); Dirty = true;
        assert(VirtualCart_StateCaptureSlot(false, 3, 0) == ESP_OK && !VirtualCart_LastStateSdFailed() && FileSize(old) < 0); Idle();
        assert(VirtualCart_AutoSaves(list, &count, NativeSession) == ESP_OK && count >= 3); Idle();
        PowerCycle(0x10); assert(VirtualCart_StateCaptureSlot(true, list[1].Slot, 0) == ESP_OK); Idle(); assert(Ram[0] == 0xa8);
        /* Cut between moving the old one and placing the new one: the new one is finished. */
        char temp[400]; snprintf(temp, sizeof(temp), "%s.tmp", ActiveStatePath[2]);
        assert(!rename(ActiveStatePath[2], temp) && RecoverAutoState() && FileSize(temp) < 0);
        PowerCycle(0x10); assert(VirtualCart_StateCaptureSlot(true, 3, 0) == ESP_OK); Idle(); assert(Ram[0] == 0xaa);
    }
    /* The latest is damaged: the older ones stay within reach, again and again. */
    {
        FILE *f = fopen(ActiveStatePath[2], "r+b"); assert(f && !fseek(f, 20, SEEK_SET)); const int c = fgetc(f); fseek(f, 20, SEEK_SET); fputc(c ^ 1, f); fclose(f);
        for (unsigned i = 0; i < 2; ++i) {
            assert(VirtualCart_AutoSaves(list, &count, NativeSession) == ESP_OK && count && list[0].Slot > 3); Idle();
            assert(VirtualCart_NativeSlotInfo(&supported, &mask, &uncertain, &session) == ESP_OK && mask == 7);
        }
        PowerCycle(0x10); assert(VirtualCart_StateCaptureSlot(true, list[0].Slot, 0) == ESP_OK); Idle(); assert(Ram[0] == 0xa8);
        f = fopen(ActiveStatePath[2], "r+b"); fseek(f, 20, SEEK_SET); fputc(c, f); fclose(f);
    }
    /* Another card is in: an error, and the rows stay as they were. */
    {
        char path[sizeof(ActiveRomPath)], latest[sizeof(ActiveStatePath[2])];
        memcpy(path, ActiveRomPath, sizeof(path)); memcpy(latest, ActiveStatePath[2], sizeof(latest));
        strcpy(ActiveRomPath, "/nowhere/game.gbc"); strcpy(ActiveStatePath[2], "/nowhere/game.gbc.state3");
        assert(VirtualCart_AutoSaves(list, &count, NativeSession) == ESP_ERR_NOT_FOUND && !count && !Mounted); Idle();
        assert(VirtualCart_NativeSlotInfo(&supported, &mask, &uncertain, &session) == ESP_OK && mask == 7);
        memcpy(ActiveRomPath, path, sizeof(path)); memcpy(ActiveStatePath[2], latest, sizeof(latest));
    }
    /* On the opt-in core (state layout 2) its own auto saves are listed, load and recover. */
    {
        CoreLayout = 2;
        for (unsigned n = 0; n < 2; ++n) {
            memset(Ram, 0xc0 + n, sizeof(Ram)); Dirty = true;
            assert(VirtualCart_StateCaptureSlot(false, 3, 0) == ESP_OK && !VirtualCart_LastStateSdFailed()); Idle();
        }
        assert(VirtualCart_AutoSaves(list, &count, NativeSession) == ESP_OK && count == 2 && list[0].Slot == 3); Idle();
        PowerCycle(0x12); assert(VirtualCart_StateCaptureSlot(true, list[1].Slot, 0) == ESP_OK); Idle(); assert(Ram[0] == 0xc0);
        char temp[400]; snprintf(temp, sizeof(temp), "%s.tmp", ActiveStatePath[2]);
        assert(!rename(ActiveStatePath[2], temp) && RecoverAutoState() && FileSize(temp) < 0);
        PowerCycle(0x12); assert(VirtualCart_StateCaptureSlot(true, 3, 0) == ESP_OK); Idle(); assert(Ram[0] == 0xc1);
        CoreLayout = 0;   /* the standard core: only its own older ones, not the other core's */
        assert(VirtualCart_AutoSaves(list, &count, NativeSession) == ESP_OK && count); Idle();
        for (unsigned i = 0; i < count; ++i) assert(list[i].Slot > 3);
    }
    /* The history can't be written: the new auto save is still made. */
    {
        char folder[kAutoHistoryPathSize];
        assert(AutoHistory_Path(ActiveRomPath, 1, folder)); *strrchr(folder, '/') = 0; assert(!chmod(folder, 0555));
        memset(Ram, 0xb0, sizeof(Ram)); Dirty = true;
        assert(VirtualCart_StateCaptureSlot(false, 3, 0) == ESP_OK && !VirtualCart_LastStateSdFailed()); Idle();
        PowerCycle(0x11); assert(VirtualCart_StateCaptureSlot(true, 3, 0) == ESP_OK); Idle(); assert(Ram[0] == 0xb0);
        assert(!chmod(folder, 0755));
        for (unsigned n = 1; n <= 4; ++n) { char p[kAutoHistoryPathSize]; assert(AutoHistory_Path(ActiveRomPath, n, p)); (void)unlink(p); }
        assert(!rmdir(folder) && !rmdir(AUTO_HISTORY_ROOT)); (void)unlink(PLAY_TIME_FILE);
    }

    /* Clean up everything the test created. */
    DIR *d = opendir(dir); assert(d);
    for (struct dirent *e; (e = readdir(d));)
        if (e->d_name[0] != '.') { char p[kPathSize * 2]; snprintf(p, sizeof(p), "%s/%s", dir, e->d_name); unlink(p); }
    closedir(d); assert(!rmdir(dir));
    puts("PASS SD save states: export, power-cycle import, MBC3+RTC, three slots, damage/identity/truncation refusal, publish recovery, old FPGA");
    return 0;
}
