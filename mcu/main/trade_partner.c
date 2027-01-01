/* Trade partner: see trade_partner.h.
 *
 * Off at boot, and then nothing here touches the link port. While it is on, one
 * task owns everything: the FPGA's events reach it through a queue, and the
 * menu and the game loader only leave it a note. It turns the FPGA's bridge off
 * before it gives the port back.
 * Released under the GNU General Public License v3.0. */
#include "trade_partner.h"
#include "core_switch.h"
#include "fpga_tx.h"
#include "link_port.h"
#include "pwrmgr.h"
#include "trade_mode.h"
#include "trade_session.h"
#include "wifi_files_ui.h"
#include "driver/uart.h"
#include "esp_console.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { kEvents = 32, kStack = 3072, kPriority = 5 };
typedef struct { uint8_t Type, Byte; } Event_t;

static portMUX_TYPE Lock = portMUX_INITIALIZER_UNLOCKED;
static TradeStatus_t Status;
static bool StopRequested, GameChanged;
static uint32_t Trades, Exchange_ms, Lost;

static StaticQueue_t QueueBuffer;
static uint8_t QueueStorage[kEvents * sizeof(Event_t)];
static QueueHandle_t Queue;

static uint32_t NowMs(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
static void Send(void *Ctx, uint8_t Cmd, uint8_t Byte) { (void)Ctx; (void)FPGA_Tx_LinkCmd(Cmd, Byte); }

void TradePartner_OnFpgaEvent(const uint8_t *Payload, size_t Len)
{
    if (!Payload || Len < 2 || !Queue) return;
    const Event_t E = {Payload[0], Payload[1]};
    if (xQueueSend(Queue, &E, 0) != pdTRUE) ++Lost;
}
void TradePartner_OnGameChanged(void)
{
    portENTER_CRITICAL(&Lock); GameChanged = Status.On; portEXIT_CRITICAL(&Lock);
}

static void Publish(const TradeSession_t *S)
{
    const TradeLinkState_t State = TradeSession_State(S);
    portENTER_CRITICAL(&Lock);
    const bool Changed = Status.State != State;
    Status.Ready = TradeSession_Ready(S);
    Status.State = State;
    Trades = S->trades;
    Exchange_ms = S->exchange_ms;
    portEXIT_CRITICAL(&Lock);
    if (Changed) printf("TRADE state=%d trades=%lu exchange_ms=%lu\n", (int)State, (unsigned long)S->trades, (unsigned long)S->exchange_ms);
}

static void Run(TradeSession_t *S)
{
    TradeSession_Start(S, Send, NULL, NowMs());
    while (!TradeSession_Done(S))
    {
        Event_t E;
        bool Got = xQueueReceive(Queue, &E, 1) == pdTRUE;
        portENTER_CRITICAL(&Lock);
        const bool Changed = GameChanged, Stop = StopRequested;
        GameChanged = false;
        portEXIT_CRITICAL(&Lock);
        /* All that has arrived, before time limits are judged. */
        for (; Got; Got = xQueueReceive(Queue, &E, 0) == pdTRUE) TradeSession_OnFpgaEvent(S, E.Type, E.Byte, NowMs());
        if (Changed) TradeSession_GameGone(S, NowMs());
        if (Stop) TradeSession_Stop(S, NowMs());
        TradeSession_Poll(S, NowMs());
        Publish(S);
    }
}

static void PartnerTask(void *Arg)
{
    TradeSession_t *S = Arg;
    PwrMgr_InhibitSleep();
    printf("TRADE on heap8=%u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
    Run(S);
    /* The port is the physical one again before anyone else may have it. */
    (void)uart_wait_tx_done(UART_NUM_1, pdMS_TO_TICKS(50));
    vTaskDelay(pdMS_TO_TICKS(20));
    const bool NoBridge = TradeSession_NoBridge(S);
    free(S);
    PwrMgr_AllowSleep();
    printf("TRADE off%s stack_left=%u lost=%lu\n", NoBridge ? " (no bridge in this core)" : "",
           (unsigned)uxTaskGetStackHighWaterMark(NULL), (unsigned long)Lost);
    portENTER_CRITICAL(&Lock);
    memset(&Status, 0, sizeof(Status));
    if (NoBridge) strcpy(Status.Message, "No link in core");
    portEXIT_CRITICAL(&Lock);
    LinkPort_Release(kLinkPort_Partner);        /* last: now another may start */
    vTaskDelete(NULL);
}

static const char *Blocked(void)
{
    if (CoreSwitch_HasCartStub() || CoreSwitch_IsCore(kCoreSystem_GG)) return "Only on the Game Boy\ncore. Play a GB game first.";
    if (WifiFilesUI_IsBusy()) return "Wi-Fi is on.\nTurn it off first.";
    if (LinkPort_User() == kLinkPort_Wireless) return "The link cable is on.\nTurn it off first.";
    return NULL;
}

static void Start(void)
{
    if (Blocked() || !LinkPort_Claim(kLinkPort_Partner)) return;
    if (WifiFilesUI_IsBusy()) { LinkPort_Release(kLinkPort_Partner); return; }  /* it came first */
    TradeSession_t *S = heap_caps_calloc(1, sizeof(*S), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    (void)xQueueReset(Queue);
    portENTER_CRITICAL(&Lock);
    memset(&Status, 0, sizeof(Status));
    Status.On = true;
    StopRequested = GameChanged = false;
    Lost = 0;
    portEXIT_CRITICAL(&Lock);
    if (S && xTaskCreate(PartnerTask, "trade_partner", kStack, S, kPriority, NULL) == pdPASS) return;
    free(S);
    portENTER_CRITICAL(&Lock);
    Status.On = false;
    strcpy(Status.Message, "No memory");
    portEXIT_CRITICAL(&Lock);
    LinkPort_Release(kLinkPort_Partner);
}
static void Toggle(bool Enable)
{
    if (Enable) { Start(); return; }
    portENTER_CRITICAL(&Lock);
    if (Status.On) StopRequested = Status.Stopping = true;
    portEXIT_CRITICAL(&Lock);
}
static void Snapshot(TradeStatus_t *Out)
{
    portENTER_CRITICAL(&Lock); *Out = Status; portEXIT_CRITICAL(&Lock);
}

/* Diagnostics: turn the partner on or off as Settings does, and show where it is. */
static int TradePartnerCommand(int argc, char **argv)
{
    if (argc == 2 && (!strcmp(argv[1], "on") || !strcmp(argv[1], "off"))) Toggle(!strcmp(argv[1], "on"));
    TradeStatus_t S; Snapshot(&S);
    printf("TRADEPARTNER on=%u ready=%u stopping=%u state=%d trades=%lu exchange_ms=%lu lost=%lu message=%s\n", S.On, S.Ready,
           S.Stopping, (int)S.State, (unsigned long)Trades, (unsigned long)Exchange_ms, (unsigned long)Lost, S.Message);
    return 0;
}
void TradePartner_RegisterConsoleCommands(void)
{
    const esp_console_cmd_t Cmd = {
        .command = "tradepartner", .help = "Turn the trade partner on or off (diagnostics)", .hint = "[on|off]",
        .func = TradePartnerCommand,
    };
    (void)esp_console_cmd_register(&Cmd);
}

static const TradeModeOps_t Ops = {.Toggle = Toggle, .GetStatus = Snapshot, .Blocked = Blocked};

void TradePartner_Init(void)
{
    Queue = xQueueCreateStatic(kEvents, sizeof(Event_t), QueueStorage, &QueueBuffer);
    TradeMode_Register(&Ops);
}
