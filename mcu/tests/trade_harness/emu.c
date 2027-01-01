/* emu.c: see emu.h. Released under the GNU General Public License v3.0. */
#define GB_INTERNAL
#include <Core/gb.h>
#include <Core/random.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "emu.h"

enum { kQueue = 64, kCyclesPerSec = 8388608 };

typedef struct { uint64_t due; uint8_t kind, byte; } Msg_t;
typedef struct { Msg_t m[kQueue]; unsigned head, tail; } Queue_t;
enum { kCmd_Offer, kCmd_Withdraw };
enum { kEv_Taken, kEv_Withdrawn, kEv_Master };

struct Emu {
    GB_gameboy_t gb;
    uint64_t cycles;
    uint32_t polled_ms, frames;
    uint32_t pixels[kEmu_W * kEmu_H];
    /* The bridge. */
    bool standing, bridge_on;
    uint8_t standing_byte;
    unsigned latency;
    Queue_t cmds, events;
    uint8_t master_out;
    int master_bits;
    TradeLink_t link;
    TradeLinkHost_t host;
    TradeDealHost_t deal_host;
    Partner_t partner;
};

void (*Emu_OnFrame)(Emu_t *e);

uint32_t Emu_Ms(const Emu_t *e) { return (uint32_t)(e->cycles * 1000 / kCyclesPerSec); }

/* ------------------------------------------------------------ the bridge */

static void Push(Emu_t *e, Queue_t *q, uint8_t kind, uint8_t byte)
{
    if (q->tail - q->head == kQueue) abort();
    q->m[q->tail++ % kQueue] = (Msg_t){e->cycles + (uint64_t)e->latency * kCyclesPerSec / 1000, kind, byte};
}
static bool Pop(Emu_t *e, Queue_t *q, Msg_t *m)
{
    if (q->head == q->tail || q->m[q->head % kQueue].due > e->cycles) return false;
    *m = q->m[q->head++ % kQueue];
    return true;
}

/* As link.v: an offer stands until the game listens, then all eight bits change
 * hands at once. */
static void Exchange(Emu_t *e)
{
    uint8_t *io = e->gb.io_registers;
    if (!e->standing || (io[GB_IO_SC] & 0x81) != 0x80) return;
    const uint8_t out = io[GB_IO_SB];
    for (int i = 7; i >= 0; i--) GB_serial_set_data_bit(&e->gb, (e->standing_byte >> i) & 1);
    e->standing = false;
    Push(e, &e->events, kEv_Taken, out);
}

/* A transfer the game starts itself. The FPGA would hold it until the ESP32
 * answers; SameBoy can not, so the answer (always 00) comes at normal speed. */
static void MasterBit(GB_gameboy_t *gb, bool bit)
{
    Emu_t *e = GB_get_user_data(gb);
    e->master_out = (uint8_t)(e->master_out << 1 | bit);
}
static bool MasterBitEnd(GB_gameboy_t *gb)
{
    Emu_t *e = GB_get_user_data(gb);
    if (gb->serial_count == 0 && e->bridge_on) Push(e, &e->events, kEv_Master, e->master_out);
    return !e->bridge_on;
}

static void Bridge(Emu_t *e)
{
    Msg_t m;
    while (Pop(e, &e->cmds, &m))
    {
        if (m.kind == kCmd_Offer) { e->standing = true; e->standing_byte = m.byte; }
        else if (e->standing) { e->standing = false; Push(e, &e->events, kEv_Withdrawn, 0); }
    }
    Exchange(e);
    const uint32_t now = Emu_Ms(e);
    if (now == e->polled_ms) return;
    e->polled_ms = now;
    while (Pop(e, &e->events, &m))
    {
        if (m.kind == kEv_Taken) TradeLink_OnTaken(&e->link, m.byte, now);
        else if (m.kind == kEv_Withdrawn) TradeLink_OnWithdrawn(&e->link, now);
        else TradeLink_OnMaster(&e->link, m.byte, now);
    }
    TradeLink_Poll(&e->link, now);
    if (TradeLink_State(&e->link) == kTradeLink_Off) e->bridge_on = false;
}

/* ------------------------------------------------------------ the partner */

static void Offer(void *ctx, uint8_t byte) { Emu_t *e = ctx; Push(e, &e->cmds, kCmd_Offer, byte); }
static void Withdraw(void *ctx) { Emu_t *e = ctx; Push(e, &e->cmds, kCmd_Withdraw, 0); }
static void MasterReply(void *ctx, uint8_t byte) { (void)ctx; if (byte != 0) abort(); }
static bool NextParty(void *ctx, TradeParty_t *out)
{
    Partner_t *p = &((Emu_t *)ctx)->partner;
    if (p->use_deal) return TradeDeal_NextParty(&p->deal, out);
    *out = p->offer;
    return true;
}
static void Received(void *ctx, const TradeParty_t *game)
{
    Partner_t *p = &((Emu_t *)ctx)->partner;
    p->game_party_ok = game != NULL && TradeParty_Check(game) == kTradeCheck_Ok;
    if (game) p->game_party = *game;
    if (p->use_deal) TradeDeal_Received(&p->deal, game);
}
static uint8_t Choose(void *ctx, uint8_t game_slot)
{
    Partner_t *p = &((Emu_t *)ctx)->partner;
    return p->use_deal ? TradeDeal_Choose(&p->deal, game_slot) : p->slot;
}
static TradeAnswer_t Approve(void *ctx, uint8_t game_slot, uint8_t my_slot)
{
    Partner_t *p = &((Emu_t *)ctx)->partner;
    p->asked++;
    if (p->use_deal) return TradeDeal_Approve(&p->deal, game_slot, my_slot);
    return p->yes ? kTradeAnswer_Yes : kTradeAnswer_No;
}
static void Traded(void *ctx, uint8_t game_slot, uint8_t my_slot)
{
    Partner_t *p = &((Emu_t *)ctx)->partner;
    p->traded++;
    if (p->use_deal) TradeDeal_Traded(&p->deal, game_slot, my_slot);
}

static void Want(void *ctx, TradeChoice_t *out) { *out = ((Emu_t *)ctx)->partner.want; }
static bool Safety(void *ctx) { return ((Emu_t *)ctx)->partner.safety; }
static bool SaveCopy(void *ctx, const TradeMon_t *m) { Partner_t *p = &((Emu_t *)ctx)->partner; p->copy = *m; p->copies++; return true; }
static void Given(void *ctx) { Partner_t *p = &((Emu_t *)ctx)->partner; p->want = p->then; p->then.ready = false; }
static void Trainer(void *ctx, const TradeTrainer_t *t) { (void)ctx; (void)t; }

Partner_t *Emu_Partner(Emu_t *e) { return &e->partner; }
TradeLinkState_t Emu_PartnerState(const Emu_t *e) { return TradeLink_State(&e->link); }
void Emu_Latency(Emu_t *e, unsigned ms) { e->latency = ms; }
void Emu_PartnerOn(Emu_t *e, bool on)
{
    if (on) { e->bridge_on = true; TradeLink_Start(&e->link, Emu_Ms(e)); }
    else TradeLink_Stop(&e->link, Emu_Ms(e));
}

/* ------------------------------------------------------------ the console */

/* Our own start-up code in place of the console's: it chooses colour mode and
 * leaves the registers as a game expects them. */
static void Boot(GB_gameboy_t *gb)
{
    static const uint8_t start[] = {
        0x31, 0xFE, 0xFF,               /* ld sp, FFFE */
        0x3E, 0x80, 0xE0, 0x4C,         /* colour mode */
        0x3E, 0xFC, 0xE0, 0x47,         /* a palette */
        0x3E, 0x91, 0xE0, 0x40,         /* screen on */
        0x01, 0x00, 0x00, 0x11, 0x56, 0xFF, 0x21, 0x0D, 0x00,
        0xC3, 0xFC, 0x00,
    };
    uint8_t rom[0x900] = {0};
    memcpy(rom, start, sizeof(start));
    rom[0xFC] = 0x3E; rom[0xFD] = 0x11; /* ld a, 11 (a Game Boy Color) */
    rom[0xFE] = 0xE0; rom[0xFF] = 0x50; /* start-up code off: the game follows at 0100 */
    GB_load_boot_rom_from_buffer(gb, rom, sizeof(rom));
}
static void BootWanted(GB_gameboy_t *gb, GB_boot_rom_t type) { (void)type; Boot(gb); }

static uint32_t Rgb(GB_gameboy_t *gb, uint8_t r, uint8_t g, uint8_t b)
{
    (void)gb;
    return (uint32_t)r | (uint32_t)g << 8 | (uint32_t)b << 16 | 0xFF000000u;
}
static void Vblank(GB_gameboy_t *gb, GB_vblank_type_t type)
{
    Emu_t *e = GB_get_user_data(gb);
    (void)type;
    if (++e->frames % 4 == 0 && Emu_OnFrame) Emu_OnFrame(e);
}

/* The game's clock, stopped at the start of day 0 and valid, so that no run
 * begins with the question about the time. */
static void PutClock(uint8_t *at)
{
    memset(at, 0, 48);
    const uint64_t now = (uint64_t)time(NULL);
    for (int i = 0; i < 8; i++) at[40 + i] = (uint8_t)(now >> (8 * i));
}

Emu_t *Emu_New(const uint8_t *rom, size_t rom_len, const uint8_t *save, size_t save_len)
{
    static uint8_t with_clock[kEmu_SaveLen + 48];
    Emu_t *e = calloc(1, sizeof(*e));
    if (!e) return NULL;
    e->latency = 2;
    GB_random_seed(1);
    GB_init(&e->gb, GB_MODEL_CGB_E);
    GB_set_user_data(&e->gb, e);
    GB_set_boot_rom_load_callback(&e->gb, BootWanted);
    Boot(&e->gb);
    GB_set_rgb_encode_callback(&e->gb, Rgb);
    GB_set_pixels_output(&e->gb, e->pixels);
    GB_set_vblank_callback(&e->gb, Vblank);
    GB_set_serial_transfer_bit_start_callback(&e->gb, MasterBit);
    GB_set_serial_transfer_bit_end_callback(&e->gb, MasterBitEnd);
    GB_set_rtc_mode(&e->gb, GB_RTC_MODE_ACCURATE);
    GB_set_turbo_mode(&e->gb, true, true);    /* as fast as it can */
    GB_set_emulate_joypad_bouncing(&e->gb, false);
    GB_load_rom_from_buffer(&e->gb, rom, rom_len);
    memset(with_clock, 0, sizeof(with_clock));
    memcpy(with_clock, save, save_len < kEmu_SaveLen ? save_len : kEmu_SaveLen);
    PutClock(&with_clock[kEmu_SaveLen]);
    GB_load_battery_from_buffer(&e->gb, with_clock, sizeof(with_clock));
    e->host = (TradeLinkHost_t){e, Offer, Withdraw, MasterReply, NextParty, Received, Choose, Approve, Traded};
    TradeLink_Init(&e->link, &e->host);
    e->deal_host = (TradeDealHost_t){e, Want, Safety, SaveCopy, Given, Trainer};
    TradeDeal_Init(&e->partner.deal, &e->deal_host, NULL);
    return e;
}

void Emu_Free(Emu_t *e)
{
    if (!e) return;
    GB_free(&e->gb);
    free(e);
}

void Emu_Run(Emu_t *e, unsigned ms)
{
    const uint64_t end = e->cycles + (uint64_t)ms * kCyclesPerSec / 1000;
    while (e->cycles < end)
    {
        e->cycles += GB_run(&e->gb);
        Bridge(e);
    }
}

void Emu_Key(Emu_t *e, int key, bool down) { GB_set_key_state(&e->gb, (GB_key_t)key, down); }

uint8_t Emu_Peek(const Emu_t *e, uint16_t at)
{
    if (at >= 0xFF80 && at < 0xFFFF) return e->gb.hram[at - 0xFF80];
    if (at >= 0xC000 && at < 0xE000) return e->gb.ram[at - 0xC000];
    return 0;
}

void Emu_Poke(Emu_t *e, uint16_t at, uint8_t v) { if (at >= 0xC000 && at < 0xE000) e->gb.ram[at - 0xC000] = v; }

void Emu_Save(Emu_t *e, uint8_t out[kEmu_SaveLen])
{
    memset(out, 0, kEmu_SaveLen);
    memcpy(out, e->gb.mbc_ram, e->gb.mbc_ram_size < kEmu_SaveLen ? e->gb.mbc_ram_size : kEmu_SaveLen);
}

const uint32_t *Emu_Screen(Emu_t *e) { return e->pixels; }
