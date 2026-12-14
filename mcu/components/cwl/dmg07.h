// dmg07.h: the Game Boy four-player adapter (DMG-07) over a network, for
// Project Halcyon. Portable C, host-tested (tests/host/dmg07_test.c).
// Released under the GNU General Public License v3.0.
//
// One unit hosts: it is player 1 and runs the adapter (Dmg07Hub_t). Up to three
// more units join as players 2 to 4. Every unit, the host included, drives its
// own game's link port the way the adapter's clock would (Dmg07Port_t): the
// FPGA bridge's standing "slave transfer" clocks a byte into the game as soon
// as the game arms its serial port, and returns the byte the game shifted out.
//
// The adapter's protocol follows Pan Docs, "Four Player Adapter"
// (https://gbdev.io/pandocs/Four_Player_Adapter.html):
//   ping phase   FE s s s to every port, s = connected players (bits 7..4) |
//                that port's player number (bits 2..0). A game answers 88 88
//                RATE SIZE; a game that answers AA AA AA AA starts the
//                transmission phase.
//   indicator    CC CC CC CC to every port, then
//   data phase   SIZE x 4 bytes per packet: each player's first SIZE reply
//                bytes from the previous packet, players 1 to 4 in order
//                (zeros for a player who is not connected).
//   restart      a game sending FF three times in a row: after the current
//                packet the adapter sends one packet of FF, then pings again.
//
// The network packets (Dmg07Msg_*) are Halcyon's own. They go between the host
// and each player (UDP port kDmg07_UdpPort on a Wi-Fi network, or ESP-NOW
// frames), and are lockstep: the host sends packet n+1 only when every player
// answered packet n (or a player is given up), so a slow network makes the
// game slower, never out of step. A lost packet or answer is sent again.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    kDmg07_MaxPlayers = 4,
    kDmg07_MaxPacket = 16,          // SIZE 4 x 4 players

    kDmg07Phase_Ping = 0,
    kDmg07Phase_Indicator = 1,
    kDmg07Phase_Data = 2,
    kDmg07Phase_Restart = 3,

    kDmg07_Header = 0xFE,
    kDmg07_Ack = 0x88,
    kDmg07_Enter = 0xAA,
    kDmg07_Indicator = 0xCC,

    kDmg07_UdpPort = 47821,         // CWL2 uses 47820
    kDmg07_ResendMs = 25,           // a packet not answered is sent again (JOIN: every 5x)
    kDmg07_PingWaitMs = 250,        // ping phase: go on without a silent player
    kDmg07_PlayerLostMs = 3000,     // a player silent this long leaves
    kDmg07_HostLostMs = 3000,       // a player who hears no host this long joins again
    kDmg07_ByteWaitMs = 50,         // a game not arming its port this long misses the byte (reads FF)
    kDmg07_PingMisses = 2,          // pings unanswered before a player shows as not connected
};

// ---------------------------------------------------------------- packets

// One adapter packet, as the host sends it to every port.
typedef struct {
    uint16_t seq;
    uint8_t phase;                  // kDmg07Phase_*
    uint8_t status;                 // ping: connected bits 7..4 (each port adds its number)
    uint8_t len;                    // bytes to clock in, 4 to 16
    uint8_t bytes[kDmg07_MaxPacket];
} Dmg07Packet_t;

// ---------------------------------------------------------------- the adapter (host)

typedef struct {
    bool present;                   // a unit plays this number
    bool connected;                 // its game answers the pings (status bit)
    uint8_t misses;
    uint32_t heard_ms;
    bool replied;                   // answered the current packet
    uint8_t reply_len;
    uint8_t reply[kDmg07_MaxPacket];
    uint8_t ff_run;                 // FF bytes in a row from its game
} Dmg07Player_t;

typedef struct {
    Dmg07Player_t p[kDmg07_MaxPlayers];
    uint8_t rate, size;             // from the last ping answers
    bool restart;                   // a game asked to go back to pings
    bool started;
    Dmg07Packet_t cur;
    uint32_t sent_ms;               // cur first sent
    uint32_t tx_ms;                 // cur last sent
    uint8_t combined[kDmg07_MaxPacket];
    uint32_t packets, resends, lost;
} Dmg07Hub_t;

void Dmg07Hub_Init(Dmg07Hub_t *h);
// Player n (1..4) joins or leaves. Player 1 is the host's own game.
void Dmg07Hub_SetPresent(Dmg07Hub_t *h, uint8_t player, bool present, uint32_t now_ms);
// Player n's game answered packet seq with n bytes.
void Dmg07Hub_OnReply(Dmg07Hub_t *h, uint8_t player, uint16_t seq, const uint8_t *bytes, size_t n,
                      uint32_t now_ms);
// Call often. True: send *out to every present player now (a new packet, or
// the current one again when *resend). Players silent kDmg07_PlayerLostMs
// leave; *left gets a bit per player who left (1 << (n-1)).
bool Dmg07Hub_Poll(Dmg07Hub_t *h, uint32_t now_ms, Dmg07Packet_t *out, bool *resend, uint8_t *left);
// The status byte of the ping phase: connected players, bits 7..4.
uint8_t Dmg07Hub_Connected(const Dmg07Hub_t *h);
// Minimum time from one packet to the next, as the adapter keeps it (Pan Docs).
uint32_t Dmg07_PeriodMs(const Dmg07Packet_t *pkt, uint8_t rate);

// ---------------------------------------------------------------- a port (every unit)

typedef struct {
    void *ctx;
    void (*offer)(void *ctx, uint8_t byte);     // FPGA: standing slave transfer
    void (*withdraw)(void *ctx);                // FPGA: withdraw the offer
    void (*master_reply)(void *ctx, uint8_t byte); // FPGA: answer a held master transfer
    void (*reply)(void *ctx, uint16_t seq, const uint8_t *bytes, size_t n); // to the host
} Dmg07PortHost_t;

typedef struct {
    const Dmg07PortHost_t *host;
    uint8_t player;                 // 1..4
    bool have;                      // a packet is being clocked in
    bool done;                      // ... and answered
    Dmg07Packet_t pkt;
    uint8_t pos;
    uint8_t reply[kDmg07_MaxPacket];
    bool offering, withdrawing;
    bool have_next;                 // a newer packet waits for the offer to resolve
    Dmg07Packet_t next;
    uint32_t offer_ms;
    uint32_t bytes, missed, masters;
} Dmg07Port_t;

void Dmg07Port_Init(Dmg07Port_t *p, const Dmg07PortHost_t *host, uint8_t player);
// A packet from the host. A packet already answered is answered again.
void Dmg07Port_OnPacket(Dmg07Port_t *p, const Dmg07Packet_t *pkt, uint32_t now_ms);
// FPGA link events (cwl_bridge.h kCwlFpgaEv_*): type and byte.
void Dmg07Port_OnFpgaEvent(Dmg07Port_t *p, uint8_t type, uint8_t byte, uint32_t now_ms);
// Call often: gives up on a byte the game does not take.
void Dmg07Port_Poll(Dmg07Port_t *p, uint32_t now_ms);
// Stop clocking (link off): withdraws a waiting offer.
void Dmg07Port_Stop(Dmg07Port_t *p);
// The byte port p clocks in at position i of pkt (ping status bytes carry the player number).
uint8_t Dmg07Port_ByteFor(uint8_t player, const Dmg07Packet_t *pkt, unsigned i);

// ---------------------------------------------------------------- who plays which number (host)

enum { kDmg07_AddrLen = 8 };        // UDP: IPv4 + port; ESP-NOW: MAC
typedef struct {
    bool used;
    uint16_t nonce;                 // the joining unit's random number
    uint8_t addr[kDmg07_AddrLen];
} Dmg07Seat_t;
typedef struct { Dmg07Seat_t s[kDmg07_MaxPlayers + 1]; } Dmg07Seats_t;   // index 2..4

// A JOIN from addr with nonce: its player number (the same one again for a
// unit already seated), or 0 when all four are taken.
uint8_t Dmg07Seats_Join(Dmg07Seats_t *t, uint16_t nonce, const uint8_t addr[kDmg07_AddrLen]);
void Dmg07Seats_Leave(Dmg07Seats_t *t, uint8_t player);
// True if player n is seated and sends from addr.
bool Dmg07Seats_Check(const Dmg07Seats_t *t, uint8_t player, const uint8_t addr[kDmg07_AddrLen]);

// ---------------------------------------------------------------- network messages

enum {
    kDmg07Msg_Join = 1,             // player -> any:  nonce
    kDmg07Msg_Welcome = 2,          // host -> player: nonce, player (0 = full), host nonce
    kDmg07Msg_Packet = 3,           // host -> player: host nonce, packet
    kDmg07Msg_Reply = 4,            // player -> host: host nonce, player, seq, bytes
    kDmg07Msg_Bye = 5,              // either way:     nonce of the side leaving
    kDmg07Msg_MaxLen = 12 + kDmg07_MaxPacket,
};
typedef struct {
    uint8_t type;
    uint16_t nonce;                 // Join, Welcome, Bye: the unit's; Packet, Reply: the host's
    uint16_t host;                  // Welcome: the host's nonce
    uint8_t player;                 // Welcome, Reply
    Dmg07Packet_t pkt;              // Packet; Reply uses seq, len, bytes
} Dmg07Msg_t;

// Encodes into out (kDmg07Msg_MaxLen bytes); returns the length.
size_t Dmg07Msg_Encode(const Dmg07Msg_t *m, uint8_t *out);
// Decodes a datagram or frame. False if it is not a well-formed Halcyon DMG-07 message.
bool Dmg07Msg_Decode(const uint8_t *buf, size_t len, Dmg07Msg_t *m);

// ---------------------------------------------------------------- a unit (host or player)

typedef struct {
    void *ctx;
    // A network message to addr, or to everyone (broadcast) when addr is NULL.
    void (*send)(void *ctx, const uint8_t *addr, const uint8_t *msg, size_t len);
    void (*offer)(void *ctx, uint8_t byte);
    void (*withdraw)(void *ctx);
    void (*master_reply)(void *ctx, uint8_t byte);
} Dmg07NodeHost_t;

typedef struct {
    const Dmg07NodeHost_t *host;
    bool is_host;
    uint16_t nonce;                 // this unit, random, never 0
    uint8_t player;                 // 0 while not seated
    bool full;                      // the host said all four seats are taken
    // host
    Dmg07Hub_t hub;
    Dmg07Seats_t seats;
    // player
    uint8_t host_addr[kDmg07_AddrLen];
    uint16_t host_nonce;
    uint32_t host_ms, join_ms;
    // both: this unit's game
    Dmg07Port_t port;
    Dmg07PortHost_t port_host;
} Dmg07Node_t;

void Dmg07Node_Init(Dmg07Node_t *n, const Dmg07NodeHost_t *host, bool is_host, uint16_t nonce, uint32_t now_ms);
// A message from addr (kDmg07_AddrLen bytes, zero-padded).
void Dmg07Node_OnMessage(Dmg07Node_t *n, const uint8_t *addr, const uint8_t *buf, size_t len, uint32_t now_ms);
void Dmg07Node_OnFpgaEvent(Dmg07Node_t *n, uint8_t type, uint8_t byte, uint32_t now_ms);
void Dmg07Node_Poll(Dmg07Node_t *n, uint32_t now_ms);
// Leaving: withdraws the game's waiting byte and says BYE.
void Dmg07Node_Stop(Dmg07Node_t *n);
// Units in the game, this one included (0 while a player is not seated).
unsigned Dmg07Node_Units(const Dmg07Node_t *n);

#ifdef __cplusplus
}
#endif
