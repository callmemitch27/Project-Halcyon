// dmg07.c: the Game Boy four-player adapter over a network. See dmg07.h.
// Written for Project Halcyon from the protocol in Pan Docs, "Four Player
// Adapter". Released under the GNU General Public License v3.0.
#include "dmg07.h"
#include "cwl_bridge.h"

#include <string.h>

// ---------------------------------------------------------------- the adapter (host)

static uint8_t ClampSize(uint8_t size) { return size < 1 ? 1 : size > 4 ? 4 : size; }

uint32_t Dmg07_PeriodMs(const Dmg07Packet_t *pkt, uint8_t rate)
{
    // Ping: about 17 ms from packet to packet, plus RATE's low nibble in ms.
    const uint32_t ping = 17u + (rate & 0x0Fu);
    if (pkt->phase == kDmg07Phase_Ping || pkt->phase == kDmg07Phase_Indicator) return ping;
    // Data: each byte takes 0.128 ms plus 0.887 ms + 0.106 ms x RATE's high nibble.
    const uint32_t byte_us = 128u + 887u + 106u * (uint32_t)(rate >> 4);
    const uint32_t data = (pkt->len * byte_us + 999u) / 1000u + 1u;
    return data > ping ? data : ping;
}

uint8_t Dmg07Hub_Connected(const Dmg07Hub_t *h)
{
    uint8_t bits = 0;
    for (int i = 0; i < kDmg07_MaxPlayers; i++)
        if (h->p[i].present && h->p[i].connected) bits |= (uint8_t)(0x10u << i);
    return bits;
}

void Dmg07Hub_Init(Dmg07Hub_t *h)
{
    memset(h, 0, sizeof(*h));
    h->size = 1;
}

void Dmg07Hub_SetPresent(Dmg07Hub_t *h, uint8_t player, bool present, uint32_t now_ms)
{
    if (player < 1 || player > kDmg07_MaxPlayers) return;
    Dmg07Player_t *p = &h->p[player - 1];
    if (p->present == present) return;
    memset(p, 0, sizeof(*p));
    p->present = present;
    p->heard_ms = now_ms;
}

void Dmg07Hub_OnReply(Dmg07Hub_t *h, uint8_t player, uint16_t seq, const uint8_t *bytes, size_t n,
                      uint32_t now_ms)
{
    if (player < 1 || player > kDmg07_MaxPlayers) return;
    Dmg07Player_t *p = &h->p[player - 1];
    if (!p->present) return;
    p->heard_ms = now_ms;
    if (!h->started || seq != h->cur.seq || p->replied) return;
    if (n > kDmg07_MaxPacket) n = kDmg07_MaxPacket;
    memcpy(p->reply, bytes, n);
    p->reply_len = (uint8_t)n;
    p->replied = true;
}

static bool AllIn(const Dmg07Hub_t *h)
{
    for (int i = 0; i < kDmg07_MaxPlayers; i++)
        if (h->p[i].present && !h->p[i].replied) return false;
    return true;
}

static void Miss(Dmg07Player_t *p)
{
    if (++p->misses >= kDmg07_PingMisses) p->connected = false;
}

// The answers to the current packet decide the next one.
static void Advance(Dmg07Hub_t *h, uint32_t now_ms)
{
    uint8_t next = kDmg07Phase_Ping;
    switch (h->cur.phase)
    {
    case kDmg07Phase_Ping: {
        bool enter = false, rate_taken = false;
        for (int i = 0; i < kDmg07_MaxPlayers; i++)
        {
            Dmg07Player_t *p = &h->p[i];
            if (!p->present) continue;
            if (!p->replied) { Miss(p); continue; }
            const uint8_t *r = p->reply;
            const bool ack = p->reply_len >= 4 && r[0] == kDmg07_Ack && r[1] == kDmg07_Ack;
            const bool aa = p->reply_len >= 4 && r[0] == kDmg07_Enter && r[1] == kDmg07_Enter &&
                            r[2] == kDmg07_Enter && r[3] == kDmg07_Enter;
            if (ack || aa) { p->connected = true; p->misses = 0; }
            else Miss(p);
            // RATE and SIZE: the lowest-numbered player that answers the ping.
            if (ack && !rate_taken) { h->rate = r[2]; h->size = ClampSize(r[3]); rate_taken = true; }
            if (aa) enter = true;
        }
        next = enter ? kDmg07Phase_Indicator : kDmg07Phase_Ping;
        break;
    }
    case kDmg07Phase_Indicator:
        // The buffer starts empty (on the adapter it holds leftovers; games skip the first packet).
        memset(h->combined, 0, sizeof(h->combined));
        next = kDmg07Phase_Data;
        break;
    case kDmg07Phase_Data:
        memset(h->combined, 0, sizeof(h->combined));
        for (int i = 0; i < kDmg07_MaxPlayers; i++)
        {
            Dmg07Player_t *p = &h->p[i];
            if (!p->present || !p->replied) continue;
            if (p->connected)
                memcpy(h->combined + i * h->size, p->reply, p->reply_len < h->size ? p->reply_len : h->size);
            // Three FF in a row from a game: back to the ping phase.
            for (unsigned b = 0; b < p->reply_len; b++)
            {
                p->ff_run = p->reply[b] == 0xFF ? (uint8_t)(p->ff_run < 255 ? p->ff_run + 1 : 255) : 0;
                if (p->ff_run >= 3) h->restart = true;
            }
        }
        next = h->restart ? kDmg07Phase_Restart : kDmg07Phase_Data;
        break;
    case kDmg07Phase_Restart:
    default:
        h->restart = false;
        for (int i = 0; i < kDmg07_MaxPlayers; i++) h->p[i].ff_run = 0;
        next = kDmg07Phase_Ping;
        break;
    }

    for (int i = 0; i < kDmg07_MaxPlayers; i++) h->p[i].replied = false;
    Dmg07Packet_t *c = &h->cur;
    c->seq = (uint16_t)(c->seq + 1 ? c->seq + 1 : 1);
    c->phase = next;
    c->status = Dmg07Hub_Connected(h);
    switch (next)
    {
    case kDmg07Phase_Ping:
        c->len = 4;
        c->bytes[0] = kDmg07_Header;
        c->bytes[1] = c->bytes[2] = c->bytes[3] = c->status;
        break;
    case kDmg07Phase_Indicator:
        c->len = 4;
        memset(c->bytes, kDmg07_Indicator, 4);
        break;
    case kDmg07Phase_Data:
        c->len = (uint8_t)(h->size * 4);
        memcpy(c->bytes, h->combined, c->len);
        break;
    default:
        c->len = (uint8_t)(h->size * 4);
        memset(c->bytes, 0xFF, c->len);
        break;
    }
    h->sent_ms = h->tx_ms = now_ms;
    h->packets++;
}

bool Dmg07Hub_Poll(Dmg07Hub_t *h, uint32_t now_ms, Dmg07Packet_t *out, bool *resend, uint8_t *left)
{
    *resend = false;
    *left = 0;
    if (!h->started)
    {
        h->started = true;
        h->cur.phase = kDmg07Phase_Restart;   // Advance turns it into the first ping
        h->cur.seq = 0;
        Advance(h, now_ms);
        *out = h->cur;
        return true;
    }
    // Players gone quiet leave (the host's own game, player 1, always answers).
    for (int i = 1; i < kDmg07_MaxPlayers; i++)
    {
        Dmg07Player_t *p = &h->p[i];
        if (p->present && !p->replied && now_ms - p->heard_ms >= kDmg07_PlayerLostMs)
        {
            memset(p, 0, sizeof(*p));
            *left |= (uint8_t)(1u << i);
            h->lost++;
        }
    }
    const uint32_t waited = now_ms - h->sent_ms;
    const bool period = waited >= Dmg07_PeriodMs(&h->cur, h->rate);
    // Pings do not wait long for a silent game; everything else stays in step.
    const bool go_on = h->cur.phase == kDmg07Phase_Ping && waited >= kDmg07_PingWaitMs;
    if (period && (AllIn(h) || go_on))
    {
        Advance(h, now_ms);
        *out = h->cur;
        return true;
    }
    if (!AllIn(h) && now_ms - h->tx_ms >= kDmg07_ResendMs)
    {
        h->tx_ms = now_ms;
        h->resends++;
        *resend = true;
        *out = h->cur;
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- a port

uint8_t Dmg07Port_ByteFor(uint8_t player, const Dmg07Packet_t *pkt, unsigned i)
{
    if (pkt->phase == kDmg07Phase_Ping && i >= 1 && i <= 3)
        return (uint8_t)((pkt->status & 0xF0u) | (player & 0x07u));
    return pkt->bytes[i];
}

void Dmg07Port_Init(Dmg07Port_t *p, const Dmg07PortHost_t *host, uint8_t player)
{
    memset(p, 0, sizeof(*p));
    p->host = host;
    p->player = player;
}

static void Offer(Dmg07Port_t *p, uint32_t now_ms)
{
    p->offering = true;
    p->withdrawing = false;
    p->offer_ms = now_ms;
    p->host->offer(p->host->ctx, Dmg07Port_ByteFor(p->player, &p->pkt, p->pos));
}

static void Start(Dmg07Port_t *p, const Dmg07Packet_t *pkt, uint32_t now_ms)
{
    p->pkt = *pkt;
    if (p->pkt.len > kDmg07_MaxPacket) p->pkt.len = kDmg07_MaxPacket;
    p->have = true;
    p->done = false;
    p->pos = 0;
    if (p->pkt.len == 0) { p->done = true; p->host->reply(p->host->ctx, p->pkt.seq, p->reply, 0); return; }
    Offer(p, now_ms);
}

void Dmg07Port_OnPacket(Dmg07Port_t *p, const Dmg07Packet_t *pkt, uint32_t now_ms)
{
    if (p->have && pkt->seq == p->pkt.seq)
    {
        if (p->done) p->host->reply(p->host->ctx, p->pkt.seq, p->reply, p->pkt.len);   // our answer was lost
        return;
    }
    if (p->have_next && pkt->seq == p->next.seq) return;
    if (p->offering)
    {
        // The host moved on: finish with the byte waiting in the FPGA first.
        p->next = *pkt;
        p->have_next = true;
        if (!p->withdrawing) { p->withdrawing = true; p->host->withdraw(p->host->ctx); }
        return;
    }
    Start(p, pkt, now_ms);
}

static void Took(Dmg07Port_t *p, uint8_t byte, uint32_t now_ms)
{
    p->offering = p->withdrawing = false;
    if (p->have_next)
    {
        p->have_next = false;
        Start(p, &p->next, now_ms);
        return;
    }
    if (!p->have || p->done) return;
    p->reply[p->pos++] = byte;
    if (p->pos < p->pkt.len) { Offer(p, now_ms); return; }
    p->done = true;
    p->host->reply(p->host->ctx, p->pkt.seq, p->reply, p->pkt.len);
}

void Dmg07Port_OnFpgaEvent(Dmg07Port_t *p, uint8_t type, uint8_t byte, uint32_t now_ms)
{
    switch (type)
    {
    case kCwlFpgaEv_SlaveDone:
        if (!p->offering) return;
        p->bytes++;
        Took(p, byte, now_ms);
        break;
    case kCwlFpgaEv_SlaveNak:
    case kCwlFpgaEv_SlaveNakStalled:
        // Withdrawn, or the game was not listening: its port reads FF, as on the adapter.
        if (!p->offering) return;
        p->missed++;
        Took(p, 0xFF, now_ms);
        break;
    case kCwlFpgaEv_Master:
        // The adapter drives the clock; a game clocking itself gets nothing back.
        p->masters++;
        p->host->master_reply(p->host->ctx, 0xFF);
        break;
    default:
        break;
    }
}

void Dmg07Port_Poll(Dmg07Port_t *p, uint32_t now_ms)
{
    if (!p->offering) return;
    const uint32_t waited = now_ms - p->offer_ms;
    if (!p->withdrawing && waited >= kDmg07_ByteWaitMs)
    {
        p->withdrawing = true;
        p->host->withdraw(p->host->ctx);
    }
    else if (p->withdrawing && waited >= 4u * kDmg07_ByteWaitMs)
    {
        // The FPGA never confirmed (a lost UART message): count the byte as missed.
        p->missed++;
        Took(p, 0xFF, now_ms);
    }
}

void Dmg07Port_Stop(Dmg07Port_t *p)
{
    if (p->offering && !p->withdrawing) p->host->withdraw(p->host->ctx);
    p->offering = p->withdrawing = p->have = p->have_next = p->done = false;
}

// ---------------------------------------------------------------- seats

uint8_t Dmg07Seats_Join(Dmg07Seats_t *t, uint16_t nonce, const uint8_t addr[kDmg07_AddrLen])
{
    for (int n = 2; n <= kDmg07_MaxPlayers; n++)
        if (t->s[n].used && t->s[n].nonce == nonce)
        {
            memcpy(t->s[n].addr, addr, kDmg07_AddrLen);
            return (uint8_t)n;
        }
    for (int n = 2; n <= kDmg07_MaxPlayers; n++)
        if (!t->s[n].used)
        {
            t->s[n].used = true;
            t->s[n].nonce = nonce;
            memcpy(t->s[n].addr, addr, kDmg07_AddrLen);
            return (uint8_t)n;
        }
    return 0;
}

void Dmg07Seats_Leave(Dmg07Seats_t *t, uint8_t player)
{
    if (player >= 2 && player <= kDmg07_MaxPlayers) memset(&t->s[player], 0, sizeof(t->s[player]));
}

bool Dmg07Seats_Check(const Dmg07Seats_t *t, uint8_t player, const uint8_t addr[kDmg07_AddrLen])
{
    return player >= 2 && player <= kDmg07_MaxPlayers && t->s[player].used &&
           memcmp(t->s[player].addr, addr, kDmg07_AddrLen) == 0;
}

// ---------------------------------------------------------------- messages

static void Put16(uint8_t *b, uint16_t v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); }
static uint16_t Get16(const uint8_t *b) { return (uint16_t)(b[0] | (b[1] << 8)); }

size_t Dmg07Msg_Encode(const Dmg07Msg_t *m, uint8_t *out)
{
    out[0] = 'H';
    out[1] = 'L';
    out[2] = 1;
    out[3] = m->type;
    switch (m->type)
    {
    case kDmg07Msg_Join:
    case kDmg07Msg_Bye:
        Put16(out + 4, m->nonce);
        return 6;
    case kDmg07Msg_Welcome:
        Put16(out + 4, m->nonce);
        out[6] = m->player;
        Put16(out + 7, m->host);
        return 9;
    case kDmg07Msg_Packet: {
        const uint8_t len = m->pkt.len > kDmg07_MaxPacket ? kDmg07_MaxPacket : m->pkt.len;
        Put16(out + 4, m->nonce);
        Put16(out + 6, m->pkt.seq);
        out[8] = m->pkt.phase;
        out[9] = m->pkt.status;
        out[10] = len;
        memcpy(out + 11, m->pkt.bytes, len);
        return 11u + len;
    }
    case kDmg07Msg_Reply: {
        const uint8_t len = m->pkt.len > kDmg07_MaxPacket ? kDmg07_MaxPacket : m->pkt.len;
        Put16(out + 4, m->nonce);
        out[6] = m->player;
        Put16(out + 7, m->pkt.seq);
        out[9] = len;
        memcpy(out + 10, m->pkt.bytes, len);
        return 10u + len;
    }
    default:
        return 0;
    }
}

bool Dmg07Msg_Decode(const uint8_t *b, size_t len, Dmg07Msg_t *m)
{
    if (len < 6 || b[0] != 'H' || b[1] != 'L' || b[2] != 1) return false;
    memset(m, 0, sizeof(*m));
    m->type = b[3];
    m->nonce = Get16(b + 4);
    switch (m->type)
    {
    case kDmg07Msg_Join:
    case kDmg07Msg_Bye:
        return len == 6;
    case kDmg07Msg_Welcome:
        if (len != 9) return false;
        m->player = b[6];
        m->host = Get16(b + 7);
        return m->player <= kDmg07_MaxPlayers;
    case kDmg07Msg_Packet:
        if (len < 11 || b[10] == 0 || b[10] > kDmg07_MaxPacket || len != 11u + b[10] || b[8] > kDmg07Phase_Restart)
            return false;
        m->pkt.seq = Get16(b + 6);
        m->pkt.phase = b[8];
        m->pkt.status = b[9];
        m->pkt.len = b[10];
        memcpy(m->pkt.bytes, b + 11, b[10]);
        return true;
    case kDmg07Msg_Reply:
        if (len < 10 || b[9] > kDmg07_MaxPacket || len != 10u + b[9] || b[6] < 1 || b[6] > kDmg07_MaxPlayers)
            return false;
        m->player = b[6];
        m->pkt.seq = Get16(b + 7);
        m->pkt.len = b[9];
        memcpy(m->pkt.bytes, b + 10, b[9]);
        return true;
    default:
        return false;
    }
}

// ---------------------------------------------------------------- a unit

static void Send(Dmg07Node_t *n, const uint8_t *addr, const Dmg07Msg_t *m)
{
    uint8_t buf[kDmg07Msg_MaxLen];
    const size_t len = Dmg07Msg_Encode(m, buf);
    if (len) n->host->send(n->host->ctx, addr, buf, len);
}

static void NodeOffer(void *ctx, uint8_t byte) { Dmg07Node_t *n = ctx; n->host->offer(n->host->ctx, byte); }
static void NodeWithdraw(void *ctx) { Dmg07Node_t *n = ctx; n->host->withdraw(n->host->ctx); }
static void NodeMasterReply(void *ctx, uint8_t byte) { Dmg07Node_t *n = ctx; n->host->master_reply(n->host->ctx, byte); }
static void NodeReply(void *ctx, uint16_t seq, const uint8_t *bytes, size_t len)
{
    Dmg07Node_t *n = ctx;
    if (n->is_host) { Dmg07Hub_OnReply(&n->hub, 1, seq, bytes, len, n->host_ms); return; }
    if (!n->player) return;
    Dmg07Msg_t m = {.type = kDmg07Msg_Reply, .nonce = n->host_nonce, .player = n->player};
    m.pkt.seq = seq;
    m.pkt.len = (uint8_t)len;
    memcpy(m.pkt.bytes, bytes, len);
    Send(n, n->host_addr, &m);
}

void Dmg07Node_Init(Dmg07Node_t *n, const Dmg07NodeHost_t *host, bool is_host, uint16_t nonce, uint32_t now_ms)
{
    memset(n, 0, sizeof(*n));
    n->host = host;
    n->is_host = is_host;
    n->nonce = nonce ? nonce : 1;
    n->port_host = (Dmg07PortHost_t){.ctx = n, .offer = NodeOffer, .withdraw = NodeWithdraw,
                                     .master_reply = NodeMasterReply, .reply = NodeReply};
    Dmg07Port_Init(&n->port, &n->port_host, 1);
    n->host_ms = now_ms;
    if (is_host)
    {
        n->player = 1;
        Dmg07Hub_Init(&n->hub);
        Dmg07Hub_SetPresent(&n->hub, 1, true, now_ms);
    }
    else n->join_ms = now_ms - 1000u;   // say JOIN at the first poll
}

static void Unseat(Dmg07Node_t *n)
{
    Dmg07Port_Stop(&n->port);
    n->player = 0;
    n->host_nonce = 0;
}

void Dmg07Node_OnMessage(Dmg07Node_t *n, const uint8_t *addr, const uint8_t *buf, size_t len, uint32_t now_ms)
{
    Dmg07Msg_t m;
    if (!Dmg07Msg_Decode(buf, len, &m)) return;   // our own broadcast echoed back is a JOIN, ignored below
    if (n->is_host)
    {
        n->host_ms = now_ms;
        if (m.type == kDmg07Msg_Join)
        {
            const uint8_t player = Dmg07Seats_Join(&n->seats, m.nonce, addr);
            Dmg07Msg_t w = {.type = kDmg07Msg_Welcome, .nonce = m.nonce, .player = player, .host = n->nonce};
            Send(n, addr, &w);
            if (player) Dmg07Hub_SetPresent(&n->hub, player, true, now_ms);
        }
        else if (m.type == kDmg07Msg_Reply && m.nonce == n->nonce)
        {
            if (Dmg07Seats_Check(&n->seats, m.player, addr))
                Dmg07Hub_OnReply(&n->hub, m.player, m.pkt.seq, m.pkt.bytes, m.pkt.len, now_ms);
        }
        else if (m.type == kDmg07Msg_Bye)
        {
            for (uint8_t p = 2; p <= kDmg07_MaxPlayers; p++)
                if (n->seats.s[p].used && n->seats.s[p].nonce == m.nonce)
                {
                    Dmg07Seats_Leave(&n->seats, p);
                    Dmg07Hub_SetPresent(&n->hub, p, false, now_ms);
                }
        }
        return;
    }
    switch (m.type)
    {
    case kDmg07Msg_Welcome:
        if (m.nonce != n->nonce || n->player) return;
        n->full = m.player == 0;
        if (n->full) return;
        n->player = m.player;
        n->port.player = m.player;
        n->host_nonce = m.host;
        memcpy(n->host_addr, addr, kDmg07_AddrLen);
        n->host_ms = now_ms;
        break;
    case kDmg07Msg_Packet:
        if (!n->player || m.nonce != n->host_nonce || memcmp(addr, n->host_addr, kDmg07_AddrLen)) return;
        n->host_ms = now_ms;
        Dmg07Port_OnPacket(&n->port, &m.pkt, now_ms);
        break;
    case kDmg07Msg_Bye:
        if (n->player && m.nonce == n->host_nonce) Unseat(n);
        break;
    default:
        break;
    }
}

void Dmg07Node_OnFpgaEvent(Dmg07Node_t *n, uint8_t type, uint8_t byte, uint32_t now_ms)
{
    if (n->is_host) n->host_ms = now_ms;
    if (n->player || type == kCwlFpgaEv_Master) Dmg07Port_OnFpgaEvent(&n->port, type, byte, now_ms);
}

void Dmg07Node_Poll(Dmg07Node_t *n, uint32_t now_ms)
{
    if (n->is_host)
    {
        n->host_ms = now_ms;
        Dmg07Packet_t pkt;
        bool resend;
        uint8_t left;
        const bool out = Dmg07Hub_Poll(&n->hub, now_ms, &pkt, &resend, &left);
        for (uint8_t p = 2; p <= kDmg07_MaxPlayers; p++)
            if (left & (1u << (p - 1))) Dmg07Seats_Leave(&n->seats, p);
        if (out)
        {
            Dmg07Msg_t m = {.type = kDmg07Msg_Packet, .nonce = n->nonce, .pkt = pkt};
            for (uint8_t p = 2; p <= kDmg07_MaxPlayers; p++)
                if (n->seats.s[p].used && (!resend || !n->hub.p[p - 1].replied)) Send(n, n->seats.s[p].addr, &m);
            Dmg07Port_OnPacket(&n->port, &pkt, now_ms);
        }
        Dmg07Port_Poll(&n->port, now_ms);
        return;
    }
    if (n->player && now_ms - n->host_ms >= kDmg07_HostLostMs) Unseat(n);
    if (!n->player && now_ms - n->join_ms >= 5u * kDmg07_ResendMs)
    {
        n->join_ms = now_ms;
        Dmg07Msg_t m = {.type = kDmg07Msg_Join, .nonce = n->nonce};
        Send(n, NULL, &m);
    }
    Dmg07Port_Poll(&n->port, now_ms);
}

void Dmg07Node_Stop(Dmg07Node_t *n)
{
    Dmg07Port_Stop(&n->port);
    Dmg07Msg_t m = {.type = kDmg07Msg_Bye, .nonce = n->nonce};
    if (n->is_host)
    {
        for (uint8_t p = 2; p <= kDmg07_MaxPlayers; p++)
            if (n->seats.s[p].used) Send(n, n->seats.s[p].addr, &m);
    }
    else if (n->player) Send(n, n->host_addr, &m);
    n->player = 0;
}

unsigned Dmg07Node_Units(const Dmg07Node_t *n)
{
    if (!n->is_host) return n->player ? 1u : 0u;
    unsigned units = 0;
    for (int i = 0; i < kDmg07_MaxPlayers; i++) units += n->hub.p[i].present;
    return units;
}
