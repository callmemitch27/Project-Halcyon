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
#include "trade_choice.h"
#include "trade_files.h"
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
#include "nvs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { kEvents = 32, kStack = 5120, kPriority = 5 };
typedef struct { uint8_t Type, Byte; } Event_t;
typedef struct { TradeSession_t Session; TradeDeal_t Deal; } Partner_t;

static TradeTrainer_t Trainer;      /* the last one a game has shown; written by the task */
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

/* ---- the player's trainer, kept over power-off on this device only ---- */
static void LoadTrainer(void)
{
    nvs_handle_t H;
    uint8_t Data[kTrade_NameLen + 2];
    size_t Size = sizeof(Data);
    if (nvs_open("cm_trade", NVS_READONLY, &H) != ESP_OK) return;
    if (nvs_get_blob(H, "trainer", Data, &Size) == ESP_OK && Size == sizeof(Data))
    {
        memcpy(Trainer.name, Data, kTrade_NameLen);
        memcpy(Trainer.id, &Data[kTrade_NameLen], 2);
        Trainer.known = true;
    }
    nvs_close(H);
}
static void Met(void *Ctx, const TradeTrainer_t *T)
{
    (void)Ctx;
    nvs_handle_t H;
    uint8_t Data[kTrade_NameLen + 2];
    Trainer = *T;
    TradeChoice_SetTrainer(T);
    memcpy(Data, T->name, kTrade_NameLen);
    memcpy(&Data[kTrade_NameLen], T->id, 2);
    if (nvs_open("cm_trade", NVS_READWRITE, &H) != ESP_OK) return;
    if (nvs_set_blob(H, "trainer", Data, sizeof(Data)) == ESP_OK) (void)nvs_commit(H);
    nvs_close(H);
}
static void Choice(void *Ctx, TradeChoice_t *Out) { (void)Ctx; TradeChoice_Get(Out); }
static bool Safety(void *Ctx) { (void)Ctx; return TradeChoice_Safety(); }
static void Given(void *Ctx) { (void)Ctx; TradeChoice_Given(); }
static bool SaveCopy(void *Ctx, const TradeMon_t *M)
{
    (void)Ctx;
    const uint32_t Start = NowMs();
    const bool Ok = TradeFiles_SaveCopy(M);
    printf("TRADE copy=%d ms=%lu stack_left=%u\n", Ok, (unsigned long)(NowMs() - Start), (unsigned)uxTaskGetStackHighWaterMark(NULL));
    return Ok;
}
static const TradeDealHost_t Host = {.choice = Choice, .safety = Safety, .save_copy = SaveCopy, .given = Given, .trainer = Met};

static void Publish(const Partner_t *P)
{
    const TradeSession_t *S = &P->Session;
    const TradeLinkState_t State = TradeSession_State(S);
    portENTER_CRITICAL(&Lock);
    const bool Changed = Status.State != State || Status.Note != P->Deal.note;
    Status.Note = P->Deal.note;
    Status.Own = P->Deal.now.own;
    Status.Ready = TradeSession_Ready(S);
    Status.State = State;
    Trades = P->Deal.trades;
    Exchange_ms = S->exchange_ms;
    portEXIT_CRITICAL(&Lock);
    if (Changed) printf("TRADE state=%d note=%d trades=%lu exchange_ms=%lu\n", (int)State, (int)P->Deal.note, (unsigned long)P->Deal.trades, (unsigned long)S->exchange_ms);
}

static void Run(Partner_t *P)
{
    TradeSession_t *S = &P->Session;
    TradeDeal_Init(&P->Deal, &Host, &Trainer);
    TradeSession_Start(S, &P->Deal, Send, NULL, NowMs());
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
        Publish(P);
    }
}

static void PartnerTask(void *Arg)
{
    Partner_t *P = Arg;
    PwrMgr_InhibitSleep();
    printf("TRADE on heap8=%u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
    Run(P);
    /* The port is the physical one again before anyone else may have it. */
    (void)uart_wait_tx_done(UART_NUM_1, pdMS_TO_TICKS(50));
    vTaskDelay(pdMS_TO_TICKS(20));
    const bool NoBridge = TradeSession_NoBridge(&P->Session);
    free(P);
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
    Partner_t *P = heap_caps_calloc(1, sizeof(*P), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    (void)xQueueReset(Queue);
    portENTER_CRITICAL(&Lock);
    memset(&Status, 0, sizeof(Status));
    Status.On = true;
    StopRequested = GameChanged = false;
    Lost = 0;
    portEXIT_CRITICAL(&Lock);
    if (P && xTaskCreate(PartnerTask, "trade_partner", kStack, P, kPriority, NULL) == pdPASS) return;
    free(P);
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
    printf("TRADEPARTNER on=%u ready=%u stopping=%u state=%d note=%d trades=%lu exchange_ms=%lu lost=%lu message=%s\n", S.On, S.Ready,
           S.Stopping, (int)S.State, (int)S.Note, (unsigned long)Trades, (unsigned long)Exchange_ms, (unsigned long)Lost, S.Message);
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
    LoadTrainer();
    TradeChoice_SetTrainer(&Trainer);
    TradeFiles_Init();
}
