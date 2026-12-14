// cwl_bridge.h: Project Halcyon glue between the FPGA link-port bridge, the
// CWL2 protocol core (cwl_proto.c, from Shiny Relay) and the LAN. Portable C,
// host-tested (tests/host/cwl_bridge_test.c). See docs/link-cable.md.
//
// Event mapping and the LAN partner rule follow Shiny Relay 1.1.15 (GPL-3.0),
// mcu/components/cwl/cwl_esp.c (HandleFpgaEvent, HostSend, the LAN receive
// path). Released under the GNU General Public License v3.0.
#pragma once

#include "cwl_proto.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// UART link to the GB/GBC core's link_net_cdc.v. Commands go to address
// kCwlFpga_CmdAddress as [cmd, byte]; events arrive on channel
// kCwlFpga_EventChannel as [event, byte].
enum {
    kCwlFpga_CmdAddress = 0x13,
    kCwlFpga_EventChannel = 0x0E,

    kCwlFpgaCmd_MasterReply = 1,
    kCwlFpgaCmd_SlaveXfer = 2,
    kCwlFpgaCmd_Config = 3,
    kCwlFpgaCmd_MasterDrop = 4,
    kCwlFpgaCmd_SlaveWithdraw = 6,

    kCwlFpgaConfig_NetEn = 1 << 0,
    kCwlFpgaConfig_Barrier = 1 << 2,
    kCwlFpgaConfig_Standing = 1 << 3,
    // What Halcyon's ESP32 handles: write barrier, MASTER_DROP, event 7 and
    // standing offers (Shiny Relay FPGA 18.20 behaviour).
    kCwlFpgaConfig_On = kCwlFpgaConfig_NetEn | kCwlFpgaConfig_Barrier | kCwlFpgaConfig_Standing,

    kCwlFpgaEv_ConfigEcho = 0,
    kCwlFpgaEv_Armed = 1,
    kCwlFpgaEv_Disarm = 2,
    kCwlFpgaEv_Master = 3,
    kCwlFpgaEv_SlaveDone = 4,
    kCwlFpgaEv_SlaveNak = 5,
    kCwlFpgaEv_Abandon = 6,
    kCwlFpgaEv_SlaveNakStalled = 7,

    // A master the partner never answers is cancelled after this long (Shiny
    // Relay's Chromatic value: a partner in Wi-Fi power save needs ~300 ms).
    kCwlMasterTimeout_ms = 1500,
    // A LAN partner silent this long can be replaced by another one.
    kCwlLanFresh_ms = 3000,
};

// One FPGA link event. Returns true for a CONFIG echo and stores its byte in
// *config_echo (when not NULL); port events go to the protocol core.
bool CwlBridge_OnFpgaEvent(CwlState_t *s, uint8_t type, uint8_t byte, uint32_t now_ms,
                           uint8_t *config_echo);

// The LAN partner: the first side heard (any CWL2 packet from another
// address) is kept while it stays fresh; only then may another take its place.
typedef struct {
    bool known;
    uint32_t ip;        // network byte order, as in sockaddr_in
    uint16_t port;      // network byte order
    uint32_t last_ms;
    uint32_t changes;   // partners taken (first one included)
} CwlLanPeer_t;

// A UDP datagram arrived from ip:port (own_ip is this unit's address). Returns
// true if it is a CWL2 packet from the partner (now possibly a new one) that
// the protocol core should see.
bool CwlLan_OnDatagram(CwlLanPeer_t *p, uint32_t ip, uint16_t port, uint32_t own_ip,
                       const uint8_t *buf, size_t len, uint32_t now_ms);
bool CwlLan_Fresh(const CwlLanPeer_t *p, uint32_t now_ms);
// Where an outgoing packet goes: false = drop it (an exchange packet with no
// fresh partner: Shiny Relay sends only discovery then, so a request can
// never reach two partners); else *unicast tells partner or broadcast.
bool CwlLan_Route(const CwlLanPeer_t *p, const uint8_t pkt[kCwlPacketLen], uint32_t now_ms,
                  bool *unicast);

#ifdef __cplusplus
}
#endif
