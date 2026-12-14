// cwl_bridge_test.c: the wireless link cable glue (components/cwl/cwl_bridge.c):
// FPGA event mapping, CONFIG echo, the LAN partner rule and packet routing,
// then two units end to end: each runs the protocol core behind a model of
// the FPGA port (link.v with standing offers) and the LAN rules, and a master
// byte stream must arrive intact both ways while a third unit broadcasts.
#include "cwl_bridge.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- one core */

static uint8_t Sent[64][kCwlPacketLen];
static int SentN;
static int Replies, Offers, Drops, Withdraws;
static uint8_t LastReply;

static void Send(void *Ctx, const uint8_t P[kCwlPacketLen]) { (void)Ctx; if (SentN < 64) memcpy(Sent[SentN++], P, kCwlPacketLen); }
static void MasterReply(void *Ctx, uint8_t B) { (void)Ctx; Replies++; LastReply = B; }
static void SlaveOffer(void *Ctx, uint8_t B) { (void)Ctx; (void)B; Offers++; }
static void MasterDropped(void *Ctx) { (void)Ctx; Drops++; }
static void SlaveWithdraw(void *Ctx) { (void)Ctx; Withdraws++; }

static int CountType(uint8_t Type)
{
    int N = 0;
    for (int I = 0; I < SentN; I++) N += Sent[I][3] == Type;
    return N;
}

static void TestEvents(void)
{
    CwlState_t S;
    const CwlHost_t H = {.send = Send, .master_reply = MasterReply, .slave_offer = SlaveOffer,
                         .master_dropped = MasterDropped, .slave_withdraw = SlaveWithdraw};
    Cwl_Init(&S, &H, 1000);
    Cwl_SetSession(&S, 0x1234);
    Cwl_SetStandingOffers(&S, true);
    S.master_timeout_ms = kCwlMasterTimeout_ms;

    uint8_t Echo = 0xAA;
    assert(CwlBridge_OnFpgaEvent(&S, kCwlFpgaEv_ConfigEcho, kCwlFpgaConfig_On, 1000, &Echo));
    assert(Echo == kCwlFpgaConfig_On);
    assert(CwlBridge_OnFpgaEvent(&S, kCwlFpgaEv_ConfigEcho, 0, 1000, NULL));

    /* No partner: a master reads 0xFF at once (cable unplugged). */
    SentN = 0;
    assert(!CwlBridge_OnFpgaEvent(&S, kCwlFpgaEv_Master, 0x29, 1001, NULL));
    assert(Replies == 1 && LastReply == 0xFF && CountType(kCwlType_Req) == 0);

    /* A partner says HELLO: a master now becomes a REQ. */
    const uint8_t Hello[kCwlPacketLen] = {'C', 'W', 2, kCwlType_Hello, 0x56, 0x78};
    assert(Cwl_OnPacket(&S, Hello, sizeof(Hello), 1002));
    SentN = 0;
    CwlBridge_OnFpgaEvent(&S, kCwlFpgaEv_Master, 0x42, 1003, NULL);
    assert(CountType(kCwlType_Req) == 1 && Sent[0][5] == 0x42);
    const uint8_t Seq = Sent[0][4];
    const uint8_t Ack[kCwlPacketLen] = {'C', 'W', 2, kCwlType_Ack, Seq, 0x99};
    assert(Cwl_OnPacket(&S, Ack, sizeof(Ack), 1010));
    assert(Replies == 2 && LastReply == 0x99);

    /* A partner request is offered to the port; SLAVE_DONE answers ACK with
     * the byte the port shifted out. */
    const uint8_t Req[kCwlPacketLen] = {'C', 'W', 2, kCwlType_Req, 7, 0x31};
    Offers = 0; SentN = 0;
    CwlBridge_OnFpgaEvent(&S, kCwlFpgaEv_Armed, 0x55, 1020, NULL);
    assert(Cwl_OnPacket(&S, Req, sizeof(Req), 1021));
    assert(Offers == 1);
    CwlBridge_OnFpgaEvent(&S, kCwlFpgaEv_SlaveDone, 0x55, 1022, NULL);
    assert(CountType(kCwlType_Ack) == 1);
    for (int I = 0; I < SentN; I++)
        if (Sent[I][3] == kCwlType_Ack) assert(Sent[I][4] == 7 && Sent[I][5] == 0x55);

    /* ABANDON under a held master asks for the verdict at once (CANCEL). */
    SentN = 0;
    CwlBridge_OnFpgaEvent(&S, kCwlFpgaEv_Master, 0x10, 1030, NULL);
    CwlBridge_OnFpgaEvent(&S, kCwlFpgaEv_Abandon, 0x10, 1031, NULL);
    assert(CountType(kCwlType_Cancel) == 1);
    const uint8_t Cancelled[kCwlPacketLen] = {'C', 'W', 2, kCwlType_Cancelled, Sent[0][4], 0};
    Drops = 0;
    assert(Cwl_OnPacket(&S, Cancelled, sizeof(Cancelled), 1035));
    assert(Drops == 1);
    printf("events: ok\n");
}

static void TestLan(void)
{
    CwlLanPeer_t P = {0};
    const uint8_t Hello[kCwlPacketLen] = {'C', 'W', 2, kCwlType_Hello, 1, 2};
    const uint8_t Old[kCwlPacketLen] = {'C', 'W', 1, kCwlType_Hello, 1, 2};
    const uint32_t Own = 0x0A00000A, A = 0x0B00000A, B = 0x0C00000A;
    const uint16_t Port = 0xCCBA;   /* 47820 in network order on a little-endian host */

    assert(!CwlLan_OnDatagram(&P, Own, Port, Own, Hello, sizeof(Hello), 0));     /* own broadcast */
    assert(!CwlLan_OnDatagram(&P, A, Port, Own, Old, sizeof(Old), 0));          /* CWL1 */
    assert(!CwlLan_OnDatagram(&P, A, Port, Own, Hello, 5, 0));                   /* short */
    assert(!P.known);
    assert(CwlLan_OnDatagram(&P, A, Port, Own, Hello, sizeof(Hello), 100));
    assert(P.known && P.ip == A && P.changes == 1);
    assert(!CwlLan_OnDatagram(&P, B, Port, Own, Hello, sizeof(Hello), 200));    /* B while A is fresh */
    assert(CwlLan_OnDatagram(&P, A, Port, Own, Hello, sizeof(Hello), 3000));
    assert(!CwlLan_OnDatagram(&P, B, Port, Own, Hello, sizeof(Hello), 5999));
    assert(CwlLan_OnDatagram(&P, B, Port, Own, Hello, sizeof(Hello), 6000));     /* A silent 3 s */
    assert(P.ip == B && P.changes == 2);
    assert(!CwlLan_OnDatagram(&P, A, (uint16_t)(Port + 1), Own, Hello, sizeof(Hello), 6001));

    bool Uni = true;
    CwlLanPeer_t None = {0};
    const uint8_t Req[kCwlPacketLen] = {'C', 'W', 2, kCwlType_Req, 1, 2};
    const uint8_t Probe[kCwlPacketLen] = {'C', 'W', 2, kCwlType_HelloProbe, 1, 2};
    assert(CwlLan_Route(&None, Hello, 0, &Uni) && !Uni);
    assert(CwlLan_Route(&None, Probe, 0, &Uni) && !Uni);
    assert(!CwlLan_Route(&None, Req, 0, &Uni));
    assert(CwlLan_Route(&P, Req, 6100, &Uni) && Uni);
    assert(CwlLan_Route(&P, Hello, 6100, &Uni) && Uni);
    assert(!CwlLan_Route(&P, Req, 9000, &Uni));
    printf("lan: ok\n");
}

/* ------------------------------------------------- two units over a LAN */

enum { kUnits = 3, kQueue = 4096, kBytes = 3000 };

typedef struct {
    int Id;
    uint32_t Ip;
    CwlState_t Cwl;
    CwlLanPeer_t Peer;
    /* FPGA port model (link.v with standing offers) */
    bool Armed, MasterHeld, OfferPend;
    uint8_t Sb, OfferByte;
    /* game */
    bool IsMaster;
    int Next;           /* next byte index to send / expect */
    int Got;
    int Bad;
    uint32_t ArmAt;
    int Timeouts;
} Unit;

static Unit Units[kUnits];
typedef struct { uint32_t Due; int From, To; bool Broadcast; uint8_t P[kCwlPacketLen]; } Packet;
static Packet Net[kQueue];
static int NetN;
static uint32_t Now;

typedef struct { uint32_t Due; int Unit; uint8_t Type, Byte; } Event;
static Event Events[kQueue];
static int EventN;

static void PostEvent(int U, uint8_t Type, uint8_t Byte)
{
    assert(EventN < kQueue);
    Events[EventN++] = (Event){Now + 1, U, Type, Byte};   /* ~1 ms of UART */
}

/* The slave's byte for exchange n: never 0xFF, which the master reads as
 * "no partner" and retries. */
static uint8_t SlaveByte(int N) { return (uint8_t)(0x80 + N % 127); }

static void UnitSend(void *Ctx, const uint8_t P[kCwlPacketLen])
{
    Unit *U = Ctx;
    bool Uni;
    if (!CwlLan_Route(&U->Peer, P, Now, &Uni)) return;
    for (int I = 0; I < kUnits; I++)
    {
        if (I == U->Id) continue;
        if (Uni && Units[I].Ip != U->Peer.ip) continue;
        assert(NetN < kQueue);
        Packet *N = &Net[NetN++];
        N->Due = Now + 3 + (uint32_t)((Now * 7 + (uint32_t)I) % 5);
        N->From = U->Id; N->To = I; N->Broadcast = !Uni;
        memcpy(N->P, P, kCwlPacketLen);
    }
}
static void UnitMasterReply(void *Ctx, uint8_t B)
{
    Unit *U = Ctx;
    if (!U->MasterHeld) return;
    U->MasterHeld = false;
    if (B == 0xFF) { U->Timeouts++; return; }   /* retried by the game */
    if (B != SlaveByte(U->Next)) U->Bad++;
    U->Next++;
}
static void UnitSlaveOffer(void *Ctx, uint8_t B)
{
    Unit *U = Ctx;
    if (U->Armed)
    {
        U->Armed = false;
        if (B != (uint8_t)U->Got) U->Bad++;
        U->Got++;
        PostEvent(U->Id, kCwlFpgaEv_SlaveDone, U->Sb);
        U->ArmAt = Now + 2;
    }
    else { U->OfferPend = true; U->OfferByte = B; }   /* standing */
}
static void UnitMasterDropped(void *Ctx) { ((Unit *)Ctx)->MasterHeld = false; }
static void UnitSlaveWithdraw(void *Ctx)
{
    Unit *U = Ctx;
    if (U->OfferPend) { U->OfferPend = false; PostEvent(U->Id, kCwlFpgaEv_SlaveNak, U->Sb); }
}

static void TestEndToEnd(void)
{
    memset(Units, 0, sizeof(Units));
    for (int I = 0; I < kUnits; I++)
    {
        Unit *U = &Units[I];
        U->Id = I; U->Ip = 0x0A000000u + (uint32_t)I + 1u;
        const CwlHost_t H = {.ctx = U, .send = UnitSend, .master_reply = UnitMasterReply,
                             .slave_offer = UnitSlaveOffer, .master_dropped = UnitMasterDropped,
                             .slave_withdraw = UnitSlaveWithdraw};
        Cwl_Init(&U->Cwl, &H, 0);
        Cwl_SetSession(&U->Cwl, (uint16_t)(0x1111 * (I + 1)));
        Cwl_SetStandingOffers(&U->Cwl, true);
        U->Cwl.master_timeout_ms = kCwlMasterTimeout_ms;
        U->IsMaster = I == 0;
        U->ArmAt = 10;
    }
    /* Unit 2 only says HELLO (another link on the same network): it must
     * never capture unit 0 or 1 once they found each other. It starts late. */
    for (Now = 0; Now < 120000 && (Units[0].Next < kBytes || Units[1].Got < kBytes); Now++)
    {
        for (int I = 0; I < NetN;)
        {
            if (Net[I].Due > Now) { I++; continue; }
            Packet P = Net[I];
            Net[I] = Net[--NetN];
            Unit *To = &Units[P.To];
            if (P.To == 2) continue;                      /* the bystander only talks */
            if (CwlLan_OnDatagram(&To->Peer, Units[P.From].Ip, 0xCCBA, To->Ip, P.P, kCwlPacketLen, Now))
                (void)Cwl_OnPacket(&To->Cwl, P.P, kCwlPacketLen, Now);
        }
        for (int I = 0; I < EventN;)
        {
            if (Events[I].Due > Now) { I++; continue; }
            Event E = Events[I];
            Events[I] = Events[--EventN];
            (void)CwlBridge_OnFpgaEvent(&Units[E.Unit].Cwl, E.Type, E.Byte, Now, NULL);
        }
        for (int I = 0; I < 2; I++)
        {
            Unit *U = &Units[I];
            if (U->IsMaster && !U->MasterHeld && U->Next < kBytes && Now % 4 == 0)
            {
                U->MasterHeld = true;
                PostEvent(I, kCwlFpgaEv_Master, (uint8_t)U->Next);
            }
            if (!U->IsMaster && !U->Armed && Now >= U->ArmAt)
            {
                U->Sb = SlaveByte(U->Got);
                if (U->OfferPend)
                {   /* standing offer: exchanged the moment the game arms */
                    U->OfferPend = false;
                    if (U->OfferByte != (uint8_t)U->Got) U->Bad++;
                    U->Got++;
                    PostEvent(I, kCwlFpgaEv_SlaveDone, U->Sb);
                    U->ArmAt = Now + 2;
                }
                else { U->Armed = true; PostEvent(I, kCwlFpgaEv_Armed, U->Sb); }
            }
        }
        for (int I = 0; I < kUnits; I++)
            if (I < 2 || Now > 2000) Cwl_Poll(&Units[I].Cwl, Now);
    }
    printf("end to end: %d bytes in %u ms, slave got %d, bad %d/%d, master 0xFF %d, partner changes %u/%u\n",
           Units[0].Next, (unsigned)Now, Units[1].Got, Units[0].Bad, Units[1].Bad, Units[0].Timeouts,
           (unsigned)Units[0].Peer.changes, (unsigned)Units[1].Peer.changes);
    assert(Units[0].Next == kBytes && Units[1].Got >= kBytes);
    assert(Units[0].Bad == 0 && Units[1].Bad == 0);
    assert(Units[0].Peer.ip == Units[1].Ip && Units[1].Peer.ip == Units[0].Ip);
    assert(Units[0].Peer.changes == 1 && Units[1].Peer.changes == 1);
}

int main(void)
{
    TestEvents();
    TestLan();
    TestEndToEnd();
    printf("ALL PASSED\n");
    return 0;
}
