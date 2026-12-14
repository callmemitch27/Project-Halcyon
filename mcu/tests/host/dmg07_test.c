/* Four-player adapter over a network (components/cwl/dmg07.c): four simulated
 * units, each with a model game written from Pan Docs ("Four Player Adapter"),
 * linked by a simulated network that delays and drops messages. */
#include "dmg07.h"
#include "cwl_bridge.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int Failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); Failures++; } } while (0)

/* ------------------------------------------------------------ a model game */

typedef struct {
    bool armed_always;          /* false: never arms its port (not a link game) */
    uint8_t rate, size;
    uint8_t player;             /* learned from the pings */
    uint8_t status;             /* last connected bits seen */
    int idx;                    /* ping: next byte's position */
    int enter_req;              /* start the game at the next ping header */
    int want_enter;             /* AA bytes still to send */
    int phase;                  /* 0 ping, 1 waiting for CC, 2 data */
    int cc, pos;                /* CC bytes seen; position in a data packet */
    uint8_t sb;                 /* the byte shifted out next */
    uint8_t counter;            /* data this game sends */
    int send_ff;                /* data packets left to fill with FF */
    uint8_t got[64][16];        /* data packets received */
    uint8_t sent[64];           /* what it sent in each data packet */
    int packets;
    int ff_seen;                /* FF bytes in a row received (restart packet) */
    int restarts;
} Game_t;

static void GameInit(Game_t *g, uint8_t rate, uint8_t size)
{
    memset(g, 0, sizeof(*g));
    g->armed_always = true;
    g->rate = rate;
    g->size = size;
    g->sb = kDmg07_Ack;
}

static uint8_t GamePingByte(Game_t *g)
{
    if (g->enter_req && g->idx == 0) { g->enter_req = 0; g->want_enter = 4; }
    if (g->want_enter > 0) { g->want_enter--; return kDmg07_Enter; }
    static const uint8_t ack[4] = {kDmg07_Ack, kDmg07_Ack, 0, 0};
    if (g->idx == 2) return g->rate;
    if (g->idx == 3) return g->size;
    return ack[g->idx & 3];
}

/* One byte clocked in by the adapter: returns the byte the game shifted out. */
static uint8_t GameClock(Game_t *g, uint8_t in)
{
    const uint8_t out = g->sb;
    if (g->phase == 0)
    {
        if (in == kDmg07_Header) g->idx = 1;
        else if (in == kDmg07_Indicator) { g->phase = 1; g->cc = 1; }
        else { if (g->idx >= 1 && g->idx <= 3) { g->player = in & 7; g->status = in & 0xF0; } g->idx = (g->idx + 1) & 3; }
        if (g->phase == 0) g->sb = GamePingByte(g);
        else g->sb = 0;
    }
    else if (g->phase == 1)
    {
        if (in == kDmg07_Indicator) g->cc++;
        if (g->cc == 4) { g->phase = 2; g->pos = 0; g->packets = 0; }
        g->sb = g->counter;   /* first data byte */
    }
    else
    {
        const int len = g->size * 4;
        if (g->packets < 64) g->got[g->packets][g->pos] = in;
        g->ff_seen = in == 0xFF ? g->ff_seen + 1 : 0;
        if (++g->pos == len)
        {
            if (g->ff_seen >= len)
            {
                /* A whole packet of FF: the adapter is back in the ping phase. */
                g->phase = 0; g->idx = 0; g->restarts++; g->ff_seen = 0;
                g->sb = GamePingByte(g);
                return out;
            }
            g->pos = 0;
            g->packets++;
            g->counter++;
            if (g->send_ff > 0) g->send_ff--;
        }
        if (g->pos < g->size)
        {
            const uint8_t v = (uint8_t)((g->player << 5) | (g->counter & 0x1F));
            if (g->pos == 0 && g->packets < 64) g->sent[g->packets] = v;
            g->sb = g->send_ff > 0 ? 0xFF : v;
        }
        else g->sb = g->send_ff > 0 ? 0xFF : 0x00;
    }
    return out;
}

/* ------------------------------------------------------------ units and network */

enum { kUnits = 4, kQueue = 4096 };
typedef struct {
    Dmg07Node_t node;
    Dmg07NodeHost_t host;
    Game_t game;
    bool offered; uint8_t offer;
    bool up;
    uint8_t addr[kDmg07_AddrLen];
} Unit_t;
static Unit_t U[kUnits];

typedef struct { int to; uint8_t from[kDmg07_AddrLen]; uint32_t at; uint8_t len; uint8_t buf[kDmg07Msg_MaxLen]; } Msg_t;
static Msg_t Q[kQueue];
static int Qn;
static uint32_t Now;
static int LossPct;
static unsigned Rng = 12345;
static unsigned Rand(void) { Rng = Rng * 1103515245u + 12345u; return (Rng >> 16) & 0x7FFF; }

static void Enqueue(int to, const uint8_t *from, const uint8_t *msg, size_t len)
{
    if (!U[to].up || (LossPct && (int)(Rand() % 100) < LossPct) || Qn >= kQueue) return;
    Msg_t *m = &Q[Qn++];
    m->to = to;
    memcpy(m->from, from, kDmg07_AddrLen);
    m->at = Now + 2 + Rand() % 6;
    m->len = (uint8_t)len;
    memcpy(m->buf, msg, len);
}

static void Send(void *ctx, const uint8_t *addr, const uint8_t *msg, size_t len)
{
    Unit_t *u = ctx;
    if (!u->up) return;
    for (int i = 0; i < kUnits; i++)
        if (&U[i] != u && (!addr || !memcmp(addr, U[i].addr, kDmg07_AddrLen))) Enqueue(i, u->addr, msg, len);
}
/* The FPGA bridge: a standing offer completes when the game is armed. */
static void Offer(void *ctx, uint8_t byte) { Unit_t *u = ctx; u->offered = true; u->offer = byte; }
static void Withdraw(void *ctx)
{
    Unit_t *u = ctx;
    if (!u->offered) return;
    u->offered = false;
    Dmg07Node_OnFpgaEvent(&u->node, kCwlFpgaEv_SlaveNak, 0xFF, Now);
}
static void MasterReply(void *ctx, uint8_t byte) { (void)ctx; (void)byte; }

static void UnitInit(int i, bool host, uint8_t rate, uint8_t size)
{
    Unit_t *u = &U[i];
    memset(u, 0, sizeof(*u));
    u->up = true;
    u->addr[0] = 10; u->addr[3] = (uint8_t)(i + 1);
    u->host = (Dmg07NodeHost_t){.ctx = u, .send = Send, .offer = Offer, .withdraw = Withdraw, .master_reply = MasterReply};
    GameInit(&u->game, rate, size);
    Dmg07Node_Init(&u->node, &u->host, host, (uint16_t)(0x100 + i), Now);
}

static void Step(void)
{
    Now++;
    for (int k = 0; k < Qn;)
        if (Q[k].at <= Now)
        {
            Msg_t m = Q[k];
            Q[k] = Q[--Qn];
            if (U[m.to].up) Dmg07Node_OnMessage(&U[m.to].node, m.from, m.buf, m.len, Now);
        }
        else k++;
    for (int i = 0; i < kUnits; i++)
    {
        Unit_t *u = &U[i];
        if (!u->up) continue;
        /* The game takes waiting bytes one by one (several per ms, as when it re-arms quickly). */
        for (int n = 0; n < 4 && u->offered && u->game.armed_always; n++)
        {
            u->offered = false;
            const uint8_t out = GameClock(&u->game, u->offer);
            Dmg07Node_OnFpgaEvent(&u->node, kCwlFpgaEv_SlaveDone, out, Now);
        }
        Dmg07Node_Poll(&u->node, Now);
    }
}
static void Run(uint32_t ms) { for (uint32_t t = 0; t < ms; t++) Step(); }

/* Checks every data packet game g received against what the others sent one packet earlier. */
static int CheckData(int units, uint8_t size)
{
    int checked = 0;
    for (int g = 0; g < units; g++)
    {
        Game_t *G = &U[g].game;
        const int last = G->packets < 64 ? G->packets : 64;
        for (int k = 2; k < last; k++)
            for (int q = 0; q < units; q++)
            {
                Game_t *Q2 = &U[q].game;
                const int p = Q2->player;
                if (p < 1 || p > 4 || k - 1 >= Q2->packets || k - 1 >= 64) continue;
                CHECK(G->got[k][(p - 1) * size] == Q2->sent[k - 1]);
                checked++;
            }
    }
    return checked;
}

/* ------------------------------------------------------------ tests */

static void FourPlayers(uint8_t size, int loss)
{
    Qn = 0; Now = 1000; LossPct = loss;
    for (int i = 0; i < kUnits; i++) UnitInit(i, i == 0, 0x10, size);
    Run(3000);
    for (int i = 0; i < kUnits; i++)
    {
        CHECK(U[i].node.player >= 1);
        CHECK(U[i].game.player == U[i].node.player);
        CHECK(U[i].game.status == 0xF0);
    }
    CHECK(Dmg07Node_Units(&U[0].node) == 4);
    CHECK(U[0].node.hub.size == size);
    CHECK(U[0].node.hub.rate == 0x10);
    /* Player 1 starts the game: AA x4 aligned with a ping. */
    U[0].game.enter_req = 1;
    Run(6000);
    for (int i = 0; i < kUnits; i++) CHECK(U[i].game.phase == 2 && U[i].game.packets > 40);
    const int checked = CheckData(4, size);
    CHECK(checked > 400);
    printf("four players, SIZE %u, loss %d%%: %d checks, %u packets, %u resends, %d data packets at P1\n",
           size, loss, checked, (unsigned)U[0].node.hub.packets, (unsigned)U[0].node.hub.resends, U[0].game.packets);

    /* A game asks to go back to pings: FF from player 2. */
    for (int i = 0; i < kUnits; i++) if (U[i].node.player == 2) U[i].game.send_ff = 3;
    Run(1500);
    for (int i = 0; i < kUnits; i++) { CHECK(U[i].game.restarts == 1); CHECK(U[i].game.phase == 0); }
    CHECK(U[0].node.hub.cur.phase == kDmg07Phase_Ping);
}

static void PlayerLeaves(void)
{
    Qn = 0; Now = 50000; LossPct = 0;
    for (int i = 0; i < 3; i++) UnitInit(i, i == 0, 0x00, 1);
    U[3].up = false;
    Run(2000);
    CHECK(Dmg07Node_Units(&U[0].node) == 3);
    CHECK(U[1].game.status == 0x70);
    /* Player 3's unit switches off without a word. */
    int gone = -1;
    for (int i = 1; i < 3; i++) if (U[i].node.player == 3) gone = i;
    CHECK(gone > 0);
    if (gone < 0) return;
    U[gone].up = false;
    Run(kDmg07_PlayerLostMs + 1000);
    CHECK(Dmg07Node_Units(&U[0].node) == 2);
    CHECK(U[0].game.status == 0x30);
    /* It comes back and gets its seat again (same nonce). */
    U[gone].up = true;
    Run(kDmg07_HostLostMs + 2000);
    CHECK(Dmg07Node_Units(&U[0].node) == 3);
    CHECK(U[0].game.status == 0x70);
}

static void NotALinkGame(void)
{
    /* Player 2 runs a game that never arms its port: it reads FF and stays unconnected. */
    Qn = 0; Now = 90000; LossPct = 0;
    for (int i = 0; i < 2; i++) UnitInit(i, i == 0, 0x00, 1);
    U[2].up = U[3].up = false;
    U[1].game.armed_always = false;
    Run(3000);
    CHECK(Dmg07Node_Units(&U[0].node) == 2);
    CHECK(U[0].game.status == 0x10);
    CHECK(U[1].node.port.missed > 8);
    CHECK(U[0].node.hub.packets > 5);   /* the others are not held up for long */
}

static void FullTable(void)
{
    Dmg07Seats_t t;
    memset(&t, 0, sizeof(t));
    uint8_t a[kDmg07_AddrLen] = {1}, b[kDmg07_AddrLen] = {2}, c[kDmg07_AddrLen] = {3}, d[kDmg07_AddrLen] = {4};
    CHECK(Dmg07Seats_Join(&t, 11, a) == 2);
    CHECK(Dmg07Seats_Join(&t, 12, b) == 3);
    CHECK(Dmg07Seats_Join(&t, 13, c) == 4);
    CHECK(Dmg07Seats_Join(&t, 14, d) == 0);
    CHECK(Dmg07Seats_Join(&t, 12, d) == 3);   /* the same unit from a new address */
    CHECK(Dmg07Seats_Check(&t, 3, d) && !Dmg07Seats_Check(&t, 3, b));
    Dmg07Seats_Leave(&t, 2);
    CHECK(Dmg07Seats_Join(&t, 14, a) == 2);
}

static void Messages(void)
{
    uint8_t buf[kDmg07Msg_MaxLen];
    Dmg07Msg_t m = {.type = kDmg07Msg_Packet, .nonce = 0xBEEF}, r;
    m.pkt = (Dmg07Packet_t){.seq = 0x1234, .phase = kDmg07Phase_Data, .status = 0xF0, .len = 16};
    for (int i = 0; i < 16; i++) m.pkt.bytes[i] = (uint8_t)(i * 7);
    size_t n = Dmg07Msg_Encode(&m, buf);
    CHECK(n == 27 && n <= kDmg07Msg_MaxLen);
    CHECK(Dmg07Msg_Decode(buf, n, &r) && r.nonce == 0xBEEF && r.pkt.seq == 0x1234 && r.pkt.len == 16 &&
          !memcmp(r.pkt.bytes, m.pkt.bytes, 16));
    CHECK(!Dmg07Msg_Decode(buf, n - 1, &r));
    buf[2] = 2; CHECK(!Dmg07Msg_Decode(buf, n, &r));
    Dmg07Msg_t w = {.type = kDmg07Msg_Welcome, .nonce = 7, .player = 3, .host = 9};
    n = Dmg07Msg_Encode(&w, buf);
    CHECK(Dmg07Msg_Decode(buf, n, &r) && r.player == 3 && r.host == 9 && r.nonce == 7);
    buf[6] = 5; CHECK(!Dmg07Msg_Decode(buf, n, &r));
    Dmg07Msg_t y = {.type = kDmg07Msg_Reply, .nonce = 1, .player = 4};
    y.pkt.seq = 2; y.pkt.len = 4;
    n = Dmg07Msg_Encode(&y, buf);
    CHECK(Dmg07Msg_Decode(buf, n, &r) && r.player == 4 && r.pkt.len == 4);
    buf[6] = 0; CHECK(!Dmg07Msg_Decode(buf, n, &r));
    /* A CWL2 packet or a cwl_lx frame is not one of ours. */
    const uint8_t cwl[6] = {'C', 'W', 2, 1, 0, 0};
    CHECK(!Dmg07Msg_Decode(cwl, sizeof(cwl), &r));
}

static void Timing(void)
{
    Dmg07Packet_t p = {.phase = kDmg07Phase_Ping, .len = 4};
    CHECK(Dmg07_PeriodMs(&p, 0) == 17 && Dmg07_PeriodMs(&p, 0x0F) == 32);
    p.phase = kDmg07Phase_Data; p.len = 16;
    CHECK(Dmg07_PeriodMs(&p, 0x00) == 18);   /* 16 x 1.015 ms, + 1 */
    CHECK(Dmg07_PeriodMs(&p, 0xF0) == 43);   /* 16 x (0.128 + 0.887 + 1.59) ms */
}

int main(void)
{
    Messages();
    FullTable();
    Timing();
    FourPlayers(1, 0);
    FourPlayers(2, 0);
    FourPlayers(4, 0);
    FourPlayers(1, 20);
    FourPlayers(3, 30);
    PlayerLeaves();
    NotALinkGame();
    if (Failures) { printf("dmg07: %d failures\n", Failures); return 1; }
    printf("dmg07: all passed\n");
    return 0;
}
