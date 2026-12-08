/* Wireless link cable (docs/link-cable.md): the Game Boy link port over Wi-Fi
 * between two units on the same LAN, with Shiny Relay's CWL2 packets.
 *
 * The task follows Shiny Relay 1.1.15 (GPL-3.0, Shiny Gen),
 * mcu/components/cwl/cwl_esp.c: the FPGA event handling, the host callbacks
 * and the LAN partner rule (those are in components/cwl/cwl_bridge.c). Halcyon
 * keeps only the LAN path (no ESP-NOW, relay, send-ahead or radio power save)
 * and joins the router saved by Wi-Fi Files. Released under the GNU General
 * Public License v3.0.
 *
 * Off at boot: the FPGA bridge then passes the physical link port through
 * unchanged. Only this file turns the bridge on (CONFIG), and it turns it off
 * again before Wi-Fi stops. */
#include "wifi_link.h"
#include "cwl_bridge.h"
#include "core_switch.h"
#include "fpga_tx.h"
#include "link_cable_ui.h"
#include "pwrmgr.h"
#include "wifi_files_ui.h"
#include "wifi_network.h"
#include "driver/uart.h"
#include "esp_console.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static portMUX_TYPE Lock = portMUX_INITIALIZER_UNLOCKED;
static LinkCableStatus Status;
static bool Running, StopRequested;

/* Cwl, Peer and Sock belong to whoever holds Mutex: the link task (packets,
 * timers) or the FPGA receive task (port events). */
static StaticSemaphore_t MutexBuffer;
static SemaphoreHandle_t Mutex;
/* Allocated only while the link runs: Wi-Fi Files needs every byte of DRAM. */
static CwlState_t *Cwl;
static CwlLanPeer_t Peer;
static int Sock = -1;
static uint32_t OwnIp;
static uint32_t LastOffConfig;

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
static void Snapshot(LinkCableStatus *Out)
{
    portENTER_CRITICAL(&Lock); *Out = Status; portEXIT_CRITICAL(&Lock);
}

/* Host callbacks for cwl_proto.c, always called with Mutex held. */
static void HostSend(void *Ctx, const uint8_t Pkt[kCwlPacketLen])
{
    (void)Ctx;
    bool Unicast = false;
    if (Sock < 0 || !CwlLan_Route(&Peer, Pkt, NowMs(), &Unicast)) return;
    struct sockaddr_in To = {0};
    To.sin_family = AF_INET;
    To.sin_port = Unicast ? Peer.port : htons(kCwlPort);
    To.sin_addr.s_addr = Unicast ? Peer.ip : htonl(INADDR_BROADCAST);
    (void)sendto(Sock, Pkt, kCwlPacketLen, MSG_DONTWAIT, (struct sockaddr *)&To, sizeof(To));
}
static void HostMasterReply(void *Ctx, uint8_t Byte) { (void)Ctx; (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_MasterReply, Byte); }
static void HostSlaveOffer(void *Ctx, uint8_t Byte) { (void)Ctx; (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_SlaveXfer, Byte); }
static void HostMasterDropped(void *Ctx) { (void)Ctx; (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_MasterDrop, 0); }
static void HostSlaveWithdraw(void *Ctx) { (void)Ctx; (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_SlaveWithdraw, 0); }

static const CwlHost_t Host = {
    .send = HostSend,
    .master_reply = HostMasterReply,
    .slave_offer = HostSlaveOffer,
    .master_dropped = HostMasterDropped,
    .slave_withdraw = HostSlaveWithdraw,
};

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
    uint8_t Echo = 0;
    xSemaphoreTake(Mutex, portMAX_DELAY);
    bool IsEcho = false;
    if (Cwl) IsEcho = CwlBridge_OnFpgaEvent(Cwl, Payload[0], Payload[1], NowMs(), &Echo);
    xSemaphoreGive(Mutex);
    if (IsEcho) { portENTER_CRITICAL(&Lock); Status.Port = Echo == kCwlFpgaConfig_On; portEXIT_CRITICAL(&Lock); }
}

static void CloseSocket(void)
{
    xSemaphoreTake(Mutex, portMAX_DELAY);
    if (Sock >= 0) close(Sock);
    Sock = -1;
    if (Stopping()) { free(Cwl); Cwl = NULL; }
    memset(&Peer, 0, sizeof(Peer));
    xSemaphoreGive(Mutex);
}
static bool OpenSocket(const char *Address)
{
    int S = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (S < 0) return false;
    int One = 1;
    struct timeval Wait = {.tv_sec = 0, .tv_usec = 10000};
    struct sockaddr_in Bind = {0};
    Bind.sin_family = AF_INET;
    Bind.sin_port = htons(kCwlPort);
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
    memset(&Peer, 0, sizeof(Peer));
    xSemaphoreGive(Mutex);
    return true;
}

static void UpdateStatus(bool Router)
{
    uint32_t Now = NowMs();
    xSemaphoreTake(Mutex, portMAX_DELAY);
    bool Linked = Sock >= 0 && CwlLan_Fresh(&Peer, Now) && Cwl && Cwl_PeerAlive(Cwl, Now);
    uint32_t PeerIp = Peer.ip;
    uint32_t Exchanges = Cwl ? Cwl->stats.master_done + Cwl->stats.slave_done : 0;
    xSemaphoreGive(Mutex);
    char Partner[sizeof(Status.Partner)] = "";
    if (Linked)
    {
        struct in_addr A = {.s_addr = PeerIp};
        snprintf(Partner, sizeof(Partner), "%s", inet_ntoa(A));
    }
    portENTER_CRITICAL(&Lock);
    Status.Router = Router;
    Status.Linked = Linked;
    Status.Exchanges = Exchanges;
    memcpy(Status.Partner, Partner, sizeof(Partner));
    portEXIT_CRITICAL(&Lock);
}

static void LinkTask(void *Arg)
{
    (void)Arg;
    const char *Failure = "LINK OFF";
    bool Wifi = false;
    PwrMgr_InhibitSleep();
    esp_err_t Result = WifiNetwork_Start(false);
    if (Result != ESP_OK) { Failure = Result == ESP_ERR_NO_MEM ? "NOT ENOUGH MEMORY" : "WI-FI FAILED"; goto Cleanup; }
    Wifi = true;
    WifiNetworkStatus Net;
    WifiNetwork_GetStatus(&Net);
    if (!Net.Configured) { Failure = "SET UP WI-FI FIRST"; goto Cleanup; }

    CwlState_t *State = heap_caps_calloc(1, sizeof(*State), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!State) { Failure = "NOT ENOUGH MEMORY"; goto Cleanup; }
    uint32_t Now = NowMs();
    uint16_t Session = 0;
    while (!Session) Session = (uint16_t)esp_random();
    xSemaphoreTake(Mutex, portMAX_DELAY);
    Cwl_Init(State, &Host, Now);
    Cwl_SetSession(State, Session);
    Cwl_SetStandingOffers(State, true);
    State->master_timeout_ms = kCwlMasterTimeout_ms;
    Cwl = State;
    xSemaphoreGive(Mutex);
    Message("");
    printf("WIFI_LINK on session=%04x heap8=%u\n", Session, (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));

    uint32_t LastPoll = 0, LastConfig = 0;
    bool Router = false;
    uint8_t Pkt[16];
    while (!Stopping())
    {
        Now = NowMs();
        if (Now - LastPoll >= 200)
        {
            LastPoll = Now;
            if (WifiNetwork_Poll() != ESP_OK) { Failure = "WI-FI FAILED"; break; }
            WifiNetwork_GetStatus(&Net);
            if (Net.Connected && !Router)
            {
                Router = OpenSocket(Net.Address);
                if (Router) printf("WIFI_LINK joined %s\n", Net.Address);
            }
            else if (!Net.Connected && Router) { CloseSocket(); Router = false; }
            UpdateStatus(Router);
        }
        /* Keep the bridge on; the FPGA echoes it, which shows the core has one. */
        if (Now - LastConfig >= 1000) { LastConfig = Now; (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_Config, kCwlFpgaConfig_On); }
        if (!Router) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }

        struct sockaddr_in From;
        socklen_t FromLen = sizeof(From);
        int N = recvfrom(Sock, Pkt, sizeof(Pkt), 0, (struct sockaddr *)&From, &FromLen);
        Now = NowMs();
        xSemaphoreTake(Mutex, portMAX_DELAY);
        if (N > 0 && FromLen >= sizeof(From) &&
            CwlLan_OnDatagram(&Peer, From.sin_addr.s_addr, From.sin_port, OwnIp, Pkt, (size_t)N, Now))
            (void)Cwl_OnPacket(Cwl, Pkt, (size_t)N, Now);
        Cwl_Poll(Cwl, Now);
        xSemaphoreGive(Mutex);
        if (N <= 0) vTaskDelay(1); /* recvfrom timed out (10 ms) or failed: let others run */
    }
Cleanup:
    /* Bridge off first: the port is the physical one again before Wi-Fi goes. */
    portENTER_CRITICAL(&Lock); StopRequested = true; portEXIT_CRITICAL(&Lock);
    (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_Config, 0);
    (void)uart_wait_tx_done(UART_NUM_1, pdMS_TO_TICKS(50));
    CloseSocket();
    if (Wifi) WifiNetwork_Stop();
    PwrMgr_AllowSleep();
    printf("WIFI_LINK off (%s)\n", Failure);
    portENTER_CRITICAL(&Lock);
    memset(&Status, 0, sizeof(Status));
    snprintf(Status.Message, sizeof(Status.Message), "%s", Failure);
    Running = false;
    portEXIT_CRITICAL(&Lock);
    vTaskDelete(NULL);
}

static void Start(void)
{
    if (CoreSwitch_HasCartStub()) { Message("PLAY GB GAME FIRST"); return; }
    if (WifiFilesUI_IsBusy()) { Message("TURN WI-FI FILES OFF"); return; }
    portENTER_CRITICAL(&Lock);
    if (Running) { portEXIT_CRITICAL(&Lock); return; }
    Running = true; StopRequested = false;
    Status.On = true; Status.Router = Status.Port = Status.Linked = false;
    snprintf(Status.Message, sizeof(Status.Message), "STARTING...");
    portEXIT_CRITICAL(&Lock);
    if (xTaskCreate(LinkTask, "wifi_link", 4096, NULL, 4, NULL) != pdPASS)
    {
        portENTER_CRITICAL(&Lock); Running = false; Status.On = false; portEXIT_CRITICAL(&Lock);
        Message("NOT ENOUGH MEMORY");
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

/* Diagnostics: start or stop the link as SYSTEM > LINK CABLE does, and show
 * the protocol counters. */
static int WifiLinkCommand(int argc, char **argv)
{
    if (argc == 2 && (!strcmp(argv[1], "on") || !strcmp(argv[1], "off"))) Toggle(!strcmp(argv[1], "on"));
    LinkCableStatus S; Snapshot(&S);
    printf("WIFILINK on=%u router=%u port=%u linked=%u partner=%s exchanges=%lu message=%s\n", S.On, S.Router,
           S.Port, S.Linked, S.Partner, (unsigned long)S.Exchanges, S.Message);
    if (Mutex)
    {
        xSemaphoreTake(Mutex, portMAX_DELAY);
        bool Have = Cwl != NULL;
        CwlStats_t T = {0};
        if (Have) T = Cwl->stats;
        uint32_t Changes = Peer.changes;
        xSemaphoreGive(Mutex);
        if (Have)
            printf("WIFILINK master=%lu timeouts=%lu slave=%lu refused=%lu cancels=%lu rx=%lu bad=%lu partners=%lu heap8=%u\n",
                   (unsigned long)T.master_done, (unsigned long)T.master_timeouts, (unsigned long)T.slave_done,
                   (unsigned long)T.slave_offers_refused, (unsigned long)T.cancels, (unsigned long)T.rx_packets,
                   (unsigned long)T.rx_bad, (unsigned long)Changes, (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
    }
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
void WifiLink_Init(void)
{
    Mutex = xSemaphoreCreateMutexStatic(&MutexBuffer);
    snprintf(Status.Message, sizeof(Status.Message), "LINK OFF");
    /* The bridge powers up off; say so anyway in case the ESP32 restarted alone. */
    (void)FPGA_Tx_LinkCmd(kCwlFpgaCmd_Config, 0);
    LinkCableUI_Register(Toggle, Snapshot);
}
