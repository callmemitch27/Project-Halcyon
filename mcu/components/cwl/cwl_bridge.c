// cwl_bridge.c: see cwl_bridge.h. GPL-3.0; follows Shiny Relay 1.1.15
// mcu/components/cwl/cwl_esp.c (HandleFpgaEvent, HostSend, LAN receive).
#include "cwl_bridge.h"

bool CwlBridge_OnFpgaEvent(CwlState_t *s, uint8_t type, uint8_t byte, uint32_t now_ms,
                           uint8_t *config_echo)
{
    switch (type) {
    case kCwlFpgaEv_ConfigEcho:
        if (config_echo) *config_echo = byte;
        return true;
    case kCwlFpgaEv_Armed:     Cwl_OnLocalArmed(s, now_ms); break;
    case kCwlFpgaEv_Disarm:    Cwl_OnLocalDisarm(s, now_ms); break;
    case kCwlFpgaEv_Master:    Cwl_OnLocalMaster(s, byte, now_ms); break;
    case kCwlFpgaEv_SlaveDone: Cwl_OnLocalSlaveResult(s, true, byte, now_ms); break;
    case kCwlFpgaEv_SlaveNak:  Cwl_OnLocalSlaveResult(s, false, 0, now_ms); break;
    case kCwlFpgaEv_Abandon:   Cwl_OnLocalMasterAbandonB(s, byte, now_ms); break;
    case kCwlFpgaEv_SlaveNakStalled:
        // With standing offers event 7 only reports the collision: the offer
        // keeps standing until it is withdrawn.
        if (!s->standing) Cwl_OnLocalSlaveResult(s, false, 0, now_ms);
        Cwl_OnLocalMasterCollision(s, now_ms);
        break;
    default:
        break;
    }
    return false;
}

static bool IsCwl2(const uint8_t *buf, size_t len)
{
    return len == kCwlPacketLen && buf[0] == 'C' && buf[1] == 'W' && buf[2] == kCwlVersion;
}

bool CwlLan_Fresh(const CwlLanPeer_t *p, uint32_t now_ms)
{
    return p->known && (now_ms - p->last_ms) < kCwlLanFresh_ms;
}

bool CwlLan_OnDatagram(CwlLanPeer_t *p, uint32_t ip, uint16_t port, uint32_t own_ip,
                       const uint8_t *buf, size_t len, uint32_t now_ms)
{
    if (ip == own_ip || !IsCwl2(buf, len)) return false;   // our own broadcast, or not ours
    const bool same = p->known && p->ip == ip && p->port == port;
    if (!same) {
        if (CwlLan_Fresh(p, now_ms)) return false;          // another side while linked: ignored
        p->known = true;
        p->ip = ip;
        p->port = port;
        p->changes++;
    }
    p->last_ms = now_ms;
    return true;
}

bool CwlLan_Route(const CwlLanPeer_t *p, const uint8_t pkt[kCwlPacketLen], uint32_t now_ms,
                  bool *unicast)
{
    const bool fresh = CwlLan_Fresh(p, now_ms);
    const bool discovery = pkt[3] == kCwlType_Hello || pkt[3] == kCwlType_HelloProbe;
    if (!fresh && !discovery) return false;
    *unicast = fresh;
    return true;
}
