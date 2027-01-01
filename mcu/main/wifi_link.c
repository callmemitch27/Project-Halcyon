/* Wireless link cable (docs/link-cable.md): the Game Boy link port between
 * Chromatics, over the saved Wi-Fi network or direct (ESP-NOW, no router).
 *
 * Two players: Shiny Relay's CWL2 (components/cwl/cwl_proto.c), on UDP 47820
 * over a network, or in cwl_lx frames over ESP-NOW, so a Halcyon unit links
 * with a Shiny Relay unit either way. Four players: the four-player adapter
 * (components/cwl/dmg07.c), Halcyon's own packets on UDP 47821 or ESP-NOW.
 *
 * The two-player task follows Shiny Relay 1.1.15 (GPL-3.0, Shiny Gen),
 * mcu/components/cwl/cwl_esp.c: the FPGA event handling, the host callbacks
 * and the LAN partner rule (those are in components/cwl/cwl_bridge.c), and its
 * ESP-NOW path (cwl_lx framing and peer lock, Shiny Relay commit f38b41d).
 * Halcyon leaves out its internet relay, send-ahead and radio power save.
 * Released under the GNU General Public License v3.0.
 *
 * Off at boot: the FPGA bridge then passes the physical link port through
 * unchanged. This file turns the bridge on (CONFIG) only while it has the port
 * (link_port.c), and turns it off again before Wi-Fi stops. */
#include "wifi_link.h"
#include "core_switch.h"
#include "cwl_bridge.h"
#include "cwl_lx.h"
#include "dmg07.h"
#include "fpga_tx.h"
#include "link_espnow.h"
#include "link_mode.h"
#include "link_port.h"
#include "pwrmgr.h"
#include "wifi_files_ui.h"
#include "wifi_network.h"
#include "driver/uart.h"
#include "esp_console.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static portMUX_TYPE Lock = portMUX_INITIALIZER_UNLOCKED;
static LinkStatus_t Status;
static bool Running, StopRequested;
static uint32_t Exchanges;

/* What this run does, fixed at start. */
static LinkPlayers_t Players;
static LinkBy_t By;

/* Everything below belongs to whoever holds Mutex: the link task (packets,
 * timers) or the FPGA receive task (port events). Allocated only while the
 * link runs: Wi-Fi Files needs every byte of DRAM. */
static StaticSemaphore_t MutexBuffer;
static SemaphoreHandle_t Mutex;
static CwlState_t *Cwl;             /* two players */
static Dmg07Node_t *Node;           /* four players */
static CwlLanPeer_t LanPeer;        /* two players, network */
static CwlLxPeer_t LxPeer;          /* two players, direct */
static int Sock = -1;               /* network */
static uint32_t OwnIp;
static QueueHandle_t EspRx;         /* direct */
static uint32_t LastOffConfig;

static const uint8_t BroadcastMac[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

static uint32_t NowMs(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void Message(const char *Text)
{
    portENTER_CRITICAL(&Lock);
    snprintf(Status.Message, sizeof(Status.Message), "%s", Text);
    portEXIT_CRITICAL(&Lock);
}
static bool Stopping(void)
{
    portENTER_CRITICAL(&Lock); bool Stop = StopRequested; portEXIT_CRITICAL(&Lock);
    return Stop;
}
static void Snapshot(LinkStatus_t *Out)
{
    portENTER_CRITICAL(&Lock); *Out = Status; portEXIT_CRITICAL(&Lock);
}

/* ---------------------------------------------------------------- sending */

static void SendUdp(uint32_t Ip, uint16_t Port, const uint8_t *Buf, size_t Len)
{
    if (Sock < 0) return;
    struct sockaddr_in To = {0};
    To.sin_family = AF_INET;
    To.sin_port = Port;
    To.sin_addr.s_addr = Ip;
    (void)sendto(Sock, Buf, Len, MSG_DONTWAIT, (struct sockaddr *)&To, sizeof(To));
}

/* CWL2 host callbacks (cwl_proto.c), always called with Mutex held. */
static void CwlSend(void *Ctx, const uint8_t Pkt[kCwlPacketLen])
{
    (void)Ctx;
    if (By == kLinkBy_Network)
    {
        bool Unicast = false;
        if (!CwlLan_Route(&LanPeer, Pkt, NowMs(), &Unicast)) return;
        SendUdp(Unicast ? LanPeer.ip : htonl(INADDR_BROADCAST), Unicast ? LanPeer.port : htons(kCwlPort), Pkt,
                kCwlPacketLen);
        return;
    }
    CwlLxBatch_t B;
    CwlLx_BatchInit(&B, kCwlLx_MaxFrame);
    if (!CwlLx_BatchAddCwl(&B, Pkt)) return;
    uint8_t Dest[6];
    CwlLx_PeerDest(&LxPeer, Dest);
    (void)LinkEspNow_Send(Dest, B.buf, B.len);
}
static void HostMasterReply(void *Ctx, uint8_t Byte) { (void)Ctx; (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_MasterReply, Byte); }
static void HostSlaveOffer(void *Ctx, uint8_t Byte) { (void)Ctx; (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_SlaveXfer, Byte); }
static void HostMasterDropped(void *Ctx) { (void)Ctx; (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_MasterDrop, 0); }
static void HostSlaveWithdraw(void *Ctx) { (void)Ctx; (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_SlaveWithdraw, 0); }

static const CwlHost_t CwlHost = {
    .send = CwlSend,
    .master_reply = HostMasterReply,
    .slave_offer = HostSlaveOffer,
    .master_dropped = HostMasterDropped,
    .slave_withdraw = HostSlaveWithdraw,
};

/* Four players: an address is IPv4 + UDP port (network byte order), or a MAC. */
static void Dmg07Send(void *Ctx, const uint8_t *Addr, const uint8_t *Msg, size_t Len)
{
    (void)Ctx;
    if (By == kLinkBy_Network)
    {
        if (!Addr) { SendUdp(htonl(INADDR_BROADCAST), htons(kDmg07_UdpPort), Msg, Len); return; }
        uint32_t Ip; uint16_t Port;
        memcpy(&Ip, Addr, 4); memcpy(&Port, Addr + 4, 2);
        SendUdp(Ip, Port, Msg, Len);
        return;
    }
    (void)LinkEspNow_Send(Addr ? Addr : BroadcastMac, Msg, Len);
}
static void Dmg07Offer(void *Ctx, uint8_t Byte) { HostSlaveOffer(Ctx, Byte); }
static void Dmg07Withdraw(void *Ctx) { HostSlaveWithdraw(Ctx); }

static const Dmg07NodeHost_t NodeHost = {
    .send = Dmg07Send,
    .offer = Dmg07Offer,
    .withdraw = Dmg07Withdraw,
    .master_reply = HostMasterReply,
};

/* ---------------------------------------------------------------- receiving */

void WifiLink_OnFpgaEvent(const uint8_t *Payload, size_t Len)
{
    if (!Payload || Len < 2) return;
    portENTER_CRITICAL(&Lock); bool On = Running && !StopRequested; portEXIT_CRITICAL(&Lock);
    if (!On || !Mutex)
    {
        /* The bridge talks while we do not listen (a CONFIG lost at boot, or
         * one still in flight at stop): switch it back off, at most 4x a second. */
        uint32_t Now = NowMs();
        if (Payload[0] != kCwlFpgaEv_ConfigEcho || Payload[1])
            if (Now - LastOffConfig >= 250) { LastOffConfig = Now; (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_Config, 0); }
        return;
    }
    if (Payload[0] == kCwlFpgaEv_ConfigEcho) return;
    const uint32_t Now = NowMs();
    xSemaphoreTake(Mutex, portMAX_DELAY);
    if (Cwl) (void)CwlBridge_OnFpgaEvent(Cwl, Payload[0], Payload[1], Now, NULL);
    if (Node) Dmg07Node_OnFpgaEvent(Node, Payload[0], Payload[1], Now);
    xSemaphoreGive(Mutex);
}

/* Two players, direct: CWL2 packets in a cwl_lx frame, from the locked peer only. */
typedef struct { uint8_t n; uint8_t pkt[8][kCwlLx_CwlLen]; } Split_t;
static void Collect(void *Ctx, const uint8_t Pkt[kCwlLx_CwlLen])
{
    Split_t *S = Ctx;
    if (S->n < 8) memcpy(S->pkt[S->n++], Pkt, kCwlLx_CwlLen);
}
static void OnEspFrame(const LinkEspNowRx_t *R, uint32_t Now)
{
    if (Node)
    {
        uint8_t Addr[kDmg07_AddrLen] = {0};
        memcpy(Addr, R->src, 6);
        Dmg07Node_OnMessage(Node, Addr, R->f, R->len, Now);
        return;
    }
    if (!Cwl) return;
    Split_t S = {0};
    const CwlLxSink_t Sink = {.ctx = &S, .cwl = Collect};
    if (CwlLx_Split(R->f, R->len, &Sink) <= 0) return;   /* not CWL2 (a four-player frame), or malformed */
    if (!CwlLx_PeerAccept(&LxPeer, R->src, R->unicast, Now)) return;
    for (unsigned I = 0; I < S.n; I++) (void)Cwl_OnPacket(Cwl, S.pkt[I], kCwlLx_CwlLen, Now);
}
static void OnDatagram(const uint8_t *Buf, int N, const struct sockaddr_in *From, uint32_t Now)
{
    if (Node)
    {
        uint8_t Addr[kDmg07_AddrLen] = {0};
        memcpy(Addr, &From->sin_addr.s_addr, 4);
        memcpy(Addr + 4, &From->sin_port, 2);
        if (From->sin_addr.s_addr != OwnIp) Dmg07Node_OnMessage(Node, Addr, Buf, (size_t)N, Now);
        return;
    }
    if (Cwl && CwlLan_OnDatagram(&LanPeer, From->sin_addr.s_addr, From->sin_port, OwnIp, Buf, (size_t)N, Now))
        (void)Cwl_OnPacket(Cwl, Buf, (size_t)N, Now);
}

/* ---------------------------------------------------------------- network socket */

static void CloseSocket(void)
{
    xSemaphoreTake(Mutex, portMAX_DELAY);
    if (Sock >= 0) close(Sock);
    Sock = -1;
    memset(&LanPeer, 0, sizeof(LanPeer));
    xSemaphoreGive(Mutex);
}
static bool OpenSocket(const char *Address, uint16_t Port)
{
    int S = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (S < 0) return false;
    int One = 1;
    struct timeval Wait = {.tv_sec = 0, .tv_usec = 10000};
    struct sockaddr_in Bind = {0};
    Bind.sin_family = AF_INET;
    Bind.sin_port = htons(Port);
    Bind.sin_addr.s_addr = htonl(INADDR_ANY);
    if (setsockopt(S, SOL_SOCKET, SO_BROADCAST, &One, sizeof(One)) ||
        setsockopt(S, SOL_SOCKET, SO_RCVTIMEO, &Wait, sizeof(Wait)) ||
        bind(S, (struct sockaddr *)&Bind, sizeof(Bind)))
    {
        close(S);
        return false;
    }
    xSemaphoreTake(Mutex, portMAX_DELAY);
    Sock = S;
    OwnIp = inet_addr(Address);
    memset(&LanPeer, 0, sizeof(LanPeer));
    xSemaphoreGive(Mutex);
    return true;
}

/* ---------------------------------------------------------------- the task */

static void UpdateStatus(bool Ready)
{
    const uint32_t Now = NowMs();
    xSemaphoreTake(Mutex, portMAX_DELAY);
    bool Linked = false;
    uint8_t Units = 0, Player = 0;
    if (Cwl)
    {
        const bool Fresh = By == kLinkBy_Network ? Sock >= 0 && CwlLan_Fresh(&LanPeer, Now) : LxPeer.locked;
        Linked = Ready && Fresh && Cwl_PeerAlive(Cwl, Now);
        Exchanges = Cwl->stats.master_done + Cwl->stats.slave_done;
    }
    if (Node)
    {
        Units = (uint8_t)Dmg07Node_Units(Node);
        Player = Node->player;
        Linked = Node->is_host ? Units >= 2 : Player != 0;
        Exchanges = Node->port.bytes;
    }
    xSemaphoreGive(Mutex);
    portENTER_CRITICAL(&Lock);
    Status.Ready = Ready;
    Status.Linked = Linked;
    Status.Units = Units;
    Status.Player = Player;
    portEXIT_CRITICAL(&Lock);
}

static bool Setup(uint32_t Now)
{
    uint16_t Nonce = 0;
    while (!Nonce) Nonce = (uint16_t)esp_random();
    if (Players == kLinkPlayers_Two)
    {
        CwlState_t *State = heap_caps_calloc(1, sizeof(*State), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!State) return false;
        xSemaphoreTake(Mutex, portMAX_DELAY);
        Cwl_Init(State, &CwlHost, Now);
        Cwl_SetSession(State, Nonce);
        Cwl_SetStandingOffers(State, true);
        State->master_timeout_ms = kCwlMasterTimeout_ms;
        CwlLx_PeerInit(&LxPeer, NULL);
        Cwl = State;
        xSemaphoreGive(Mutex);
    }
    else
    {
        Dmg07Node_t *N = heap_caps_calloc(1, sizeof(*N), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!N) return false;
        xSemaphoreTake(Mutex, portMAX_DELAY);
        Dmg07Node_Init(N, &NodeHost, Players == kLinkPlayers_FourHost, Nonce, Now);
        Node = N;
        xSemaphoreGive(Mutex);
    }
    printf("WIFI_LINK on players=%d by=%d nonce=%04x heap8=%u\n", (int)Players, (int)By, Nonce,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
    return true;
}

static void Teardown(void)
{
    xSemaphoreTake(Mutex, portMAX_DELAY);
    if (Node) Dmg07Node_Stop(Node);   /* BYE, while the radio still sends */
    xSemaphoreGive(Mutex);
    /* Bridge off first: the port is the physical one again before Wi-Fi goes. */
    (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_Config, 0);
    (void)uart_wait_tx_done(UART_NUM_1, pdMS_TO_TICKS(50));
    vTaskDelay(pdMS_TO_TICKS(20));
    CloseSocket();
    LinkEspNow_Stop();
    xSemaphoreTake(Mutex, portMAX_DELAY);
    free(Cwl); Cwl = NULL;
    free(Node); Node = NULL;
    xSemaphoreGive(Mutex);
    if (EspRx) { vQueueDelete(EspRx); EspRx = NULL; }
}

static void LinkTask(void *Arg)
{
    (void)Arg;
    const char *Failure = "";
    bool Wifi = false, Ready = false;
    PwrMgr_InhibitSleep();
    uint32_t Now = NowMs();
    if (By == kLinkBy_Network)
    {
        esp_err_t R = WifiNetwork_Start(false);
        if (R != ESP_OK) { Failure = R == ESP_ERR_NO_MEM ? "No memory" : "Wi-Fi failed"; goto Cleanup; }
        Wifi = true;
        WifiNetworkStatus Net;
        WifiNetwork_GetStatus(&Net);
        if (!Net.Configured) { Failure = "No network"; goto Cleanup; }
    }
    else
    {
        EspRx = xQueueCreate(8, sizeof(LinkEspNowRx_t));
        if (!EspRx) { Failure = "No memory"; goto Cleanup; }
        esp_err_t R = WifiNetwork_StartRadio();
        if (R != ESP_OK) { Failure = R == ESP_ERR_NO_MEM ? "No memory" : "Wi-Fi failed"; goto Cleanup; }
        Wifi = true;
        if (LinkEspNow_Start(EspRx, xTaskGetCurrentTaskHandle(), kLinkEspNow_Channel) != ESP_OK) { Failure = "Radio failed"; goto Cleanup; }
        Ready = true;
    }
    if (!Setup(Now)) { Failure = "No memory"; goto Cleanup; }
    Message("");

    const uint16_t UdpPort = Players == kLinkPlayers_Two ? kCwlPort : kDmg07_UdpPort;
    uint32_t LastPoll = 0, LastConfig = 0;
    uint8_t Buf[64];
    while (!Stopping())
    {
        Now = NowMs();
        if (Now - LastPoll >= 200)
        {
            LastPoll = Now;
            if (By == kLinkBy_Network)
            {
                if (WifiNetwork_Poll() != ESP_OK) { Failure = "Wi-Fi failed"; break; }
                WifiNetworkStatus Net;
                WifiNetwork_GetStatus(&Net);
                if (Net.Connected && !Ready)
                {
                    Ready = OpenSocket(Net.Address, UdpPort);
                    if (Ready) printf("WIFI_LINK joined %s\n", Net.Address);
                }
                else if (!Net.Connected && Ready) { CloseSocket(); Ready = false; }
            }
            UpdateStatus(Ready);
        }
        /* Keep the bridge on; the FPGA echoes it, which shows the core has one. */
        if (Now - LastConfig >= 1000) { LastConfig = Now; (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_Config, kCwlFpgaConfig_On); }
        if (!Ready) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }

        if (By == kLinkBy_Network)
        {
            struct sockaddr_in From;
            socklen_t FromLen = sizeof(From);
            const int N = recvfrom(Sock, Buf, sizeof(Buf), 0, (struct sockaddr *)&From, &FromLen);
            Now = NowMs();
            xSemaphoreTake(Mutex, portMAX_DELAY);
            if (N > 0 && FromLen >= sizeof(From)) OnDatagram(Buf, N, &From, Now);
        }
        else
        {
            LinkEspNowRx_t R;
            const bool Got = xQueueReceive(EspRx, &R, 1) == pdTRUE;
            Now = NowMs();
            xSemaphoreTake(Mutex, portMAX_DELAY);
            if (Got) OnEspFrame(&R, Now);
            if (Cwl) (void)CwlLx_PeerPoll(&LxPeer, Now);
        }
        if (Cwl) Cwl_Poll(Cwl, Now);
        if (Node) Dmg07Node_Poll(Node, Now);
        xSemaphoreGive(Mutex);
    }
Cleanup:
    portENTER_CRITICAL(&Lock); StopRequested = true; portEXIT_CRITICAL(&Lock);
    Teardown();
    if (Wifi) WifiNetwork_Stop();
    PwrMgr_AllowSleep();
    printf("WIFI_LINK off (%s)\n", Failure[0] ? Failure : "turned off");
    portENTER_CRITICAL(&Lock);
    memset(&Status, 0, sizeof(Status));
    snprintf(Status.Message, sizeof(Status.Message), "%s", Failure);
    Running = false;
    portEXIT_CRITICAL(&Lock);
    LinkPort_Release(kLinkPort_Wireless);
    vTaskDelete(NULL);
}

/* ---------------------------------------------------------------- on and off */

static const char *Blocked(void)
{
    if (CoreSwitch_HasCartStub() || CoreSwitch_IsCore(kCoreSystem_GG)) return "Only on the Game Boy\ncore. Play a GB game first.";
    if (WifiFilesUI_IsBusy()) return "Wi-Fi is on.\nTurn it off first.";
    if (LinkPort_User() == kLinkPort_Partner) return "Trade partner is on.\nTurn it off first.";
    return NULL;
}

static void Start(void)
{
    if (Blocked() || !LinkPort_Claim(kLinkPort_Wireless)) return;
    portENTER_CRITICAL(&Lock);
    Running = true; StopRequested = false;
    Players = LinkMode_Players();
    By = LinkMode_By();
    memset(&Status, 0, sizeof(Status));
    Status.On = true;
    portEXIT_CRITICAL(&Lock);
    if (xTaskCreate(LinkTask, "wifi_link", 4096, NULL, 4, NULL) != pdPASS)
    {
        portENTER_CRITICAL(&Lock); Running = false; Status.On = false; portEXIT_CRITICAL(&Lock);
        Message("No memory");
        LinkPort_Release(kLinkPort_Wireless);
    }
}
static void Toggle(bool Enable)
{
    if (Enable) Start();
    else { portENTER_CRITICAL(&Lock); StopRequested = true; Status.On = false; portEXIT_CRITICAL(&Lock); }
}

bool WifiLink_IsActive(void)
{
    portENTER_CRITICAL(&Lock); bool On = Running; portEXIT_CRITICAL(&Lock);
    return On;
}

/* Diagnostics: start or stop the link as Settings does, and show its counters. */
static int WifiLinkCommand(int argc, char **argv)
{
    if (argc == 2 && (!strcmp(argv[1], "on") || !strcmp(argv[1], "off"))) Toggle(!strcmp(argv[1], "on"));
    LinkStatus_t S; Snapshot(&S);
    printf("WIFILINK on=%u ready=%u linked=%u units=%u player=%u players=%d by=%d exchanges=%lu message=%s\n", S.On,
           S.Ready, S.Linked, S.Units, S.Player, (int)LinkMode_Players(), (int)LinkMode_By(),
           (unsigned long)Exchanges, S.Message);
    if (!Mutex) return 0;
    xSemaphoreTake(Mutex, portMAX_DELAY);
    if (Cwl)
    {
        const CwlStats_t T = Cwl->stats;
        printf("WIFILINK master=%lu timeouts=%lu slave=%lu refused=%lu cancels=%lu rx=%lu bad=%lu partners=%lu locks=%lu\n",
               (unsigned long)T.master_done, (unsigned long)T.master_timeouts, (unsigned long)T.slave_done,
               (unsigned long)T.slave_offers_refused, (unsigned long)T.cancels, (unsigned long)T.rx_packets,
               (unsigned long)T.rx_bad, (unsigned long)LanPeer.changes, (unsigned long)LxPeer.locks);
    }
    if (Node)
        printf("WIFILINK dmg07 host=%u player=%u units=%u phase=%u seq=%u rate=%02x size=%u packets=%lu resends=%lu "
               "lost=%lu bytes=%lu missed=%lu\n",
               Node->is_host, Node->player, Dmg07Node_Units(Node), Node->is_host ? Node->hub.cur.phase : Node->port.pkt.phase,
               Node->is_host ? Node->hub.cur.seq : Node->port.pkt.seq, Node->hub.rate, Node->hub.size,
               (unsigned long)Node->hub.packets, (unsigned long)Node->hub.resends, (unsigned long)Node->hub.lost,
               (unsigned long)Node->port.bytes, (unsigned long)Node->port.missed);
    xSemaphoreGive(Mutex);
    return 0;
}
void WifiLink_RegisterConsoleCommands(void)
{
    const esp_console_cmd_t Cmd = {
        .command = "wifilink", .help = "Start or stop the wireless link cable (diagnostics)", .hint = "[on|off]",
        .func = WifiLinkCommand,
    };
    (void)esp_console_cmd_register(&Cmd);
}

static const LinkModeOps_t Ops = {.Toggle = Toggle, .GetStatus = Snapshot, .Blocked = Blocked};

void WifiLink_Init(void)
{
    Mutex = xSemaphoreCreateMutexStatic(&MutexBuffer);
    /* The bridge powers up off; say so anyway in case the ESP32 restarted alone. */
    (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_Config, 0);
    LinkMode_Register(&Ops);
}
