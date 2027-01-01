/* Trade partner files: see trade_files.h. The list is read by a task of its own
 * while the menu shows it, and another reads the chosen one.
 * Released under the GNU General Public License v3.0. */
#include "trade_files.h"
#include "sd_card.h"
#include "trade_choice.h"
#include "trade_files_core.h"
#include "trade_ui.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

enum { kStack = 4608, kPriority = 3, kFirst = 64, kCopyTries = 8 };
static const char Top[] = SDCARD_MOUNT_POINT "/CHROMAGIC", Dir[] = SDCARD_MOUNT_POINT "/CHROMAGIC/TRADES";

typedef struct {
    TradeFilesView_t View;
    TradeFile_t *Files;
    unsigned Pick;
    bool Closed;                    /* the menu left: whoever works last frees it */
} Job_t;
static portMUX_TYPE Lock = portMUX_INITIALIZER_UNLOCKED;
static Job_t *Job;                  /* the menu's */
static const char *const NoMemory = "Not enough memory.\nClose the game and try again.";

static void Free(Job_t *J) { free(J->Files); free(J); }
static bool Left(void *Ctx)
{
    portENTER_CRITICAL(&Lock); const bool Closed = ((Job_t *)Ctx)->Closed; portEXIT_CRITICAL(&Lock);
    return Closed;
}
static void Done(Job_t *J, const TradeFilesView_t *V)
{
    portENTER_CRITICAL(&Lock);
    J->View = *V;
    const bool Closed = J->Closed;
    portEXIT_CRITICAL(&Lock);
    if (Closed) Free(J);
    vTaskDelete(NULL);
}

static void ScanTask(void *Arg)
{
    Job_t *J = Arg;
    TradeFilesView_t V = {0};
    TradeFileList_t L = {.Files = J->Files, .Room = kFirst};
    sdmmc_card_t *Card;
    if (SDCard_Mount(&Card) != ESP_OK) V.Error = "Can't use the SD card.";
    else
    {
        /* Most have few files. Only a long list takes the memory of a long list. */
        bool Ok = TradeFilesCore_Scan(Dir, &L, Left, J);
        if (Ok && L.More)
        {
            free(J->Files);
            J->Files = heap_caps_malloc(kTradeFiles_Max * sizeof(TradeFile_t), MALLOC_CAP_8BIT);
            L = (TradeFileList_t){.Files = J->Files, .Room = kTradeFiles_Max};
            if (!J->Files) V.Error = NoMemory;
            else Ok = TradeFilesCore_Scan(Dir, &L, Left, J);
        }
        if (!Ok) V.Error = "Can't read the files.";
        (void)SDCard_Unmount(Card);
    }
    V.Files = J->Files; V.Count = L.Count; V.Skipped = L.Skipped; V.More = L.More;
    Done(J, &V);
}

static void LoadTask(void *Arg)
{
    Job_t *J = Arg;
    TradeMon_t Mon;
    char Name[kTradePk2_TextSize];
    sdmmc_card_t *Card;
    TradeFilesView_t V = J->View;
    bool Ok = false;
    if (SDCard_Mount(&Card) == ESP_OK)
    {
        Ok = TradeFilesCore_Load(Dir, &J->Files[J->Pick], &Mon);
        (void)SDCard_Unmount(Card);
    }
    V.Busy = false;
    if (!Ok) V.Error = "Can't read that file.\nGo back and try again.";
    else if (!Left(J))
    {
        if (Mon.listed == kTrade_Egg) strcpy(Name, "Egg"); else TradePk2_Text(Mon.nick, Name);
        TradeChoice_Set(kTradeGet_File, &Mon, false, Name);
        V.Picks++;
    }
    Done(J, &V);
}

static void Begin(Job_t *J, TaskFunction_t Task, const char *Name)
{
    J->View.Busy = true;
    if (xTaskCreate(Task, Name, kStack, J, kPriority, NULL) == pdPASS) return;
    J->View.Busy = false;
    J->View.Error = NoMemory;
}
static void Open(void)
{
    Job = heap_caps_calloc(1, sizeof(*Job), MALLOC_CAP_8BIT);
    if (Job) Job->Files = heap_caps_malloc(kFirst * sizeof(TradeFile_t), MALLOC_CAP_8BIT);
    if (Job && Job->Files) { Begin(Job, ScanTask, "trade_list"); return; }
    free(Job);
    Job = NULL;
}
static void Close(void)
{
    Job_t *J = Job;
    Job = NULL;
    if (!J) return;
    portENTER_CRITICAL(&Lock);
    const bool Busy = J->View.Busy;
    J->Closed = true;
    portEXIT_CRITICAL(&Lock);
    if (!Busy) Free(J);
}
static void View(TradeFilesView_t *Out)
{
    if (!Job) { *Out = (TradeFilesView_t){.Error = NoMemory}; return; }
    portENTER_CRITICAL(&Lock); *Out = Job->View; portEXIT_CRITICAL(&Lock);
}
static void Pick(unsigned Index)
{
    if (!Job || Job->View.Busy || Index >= Job->View.Count) return;
    Job->Pick = Index;
    Begin(Job, LoadTask, "trade_load");
}

bool TradeFiles_SaveCopy(const TradeMon_t *Mon)
{
    sdmmc_card_t *Card;
    /* The card may be in use, for example by the list. The game waits here without a limit. */
    esp_err_t Result = ESP_ERR_TIMEOUT;
    for (int Try = 0; Try < kCopyTries && Result != ESP_OK; Try++)
    {
        if (Try) vTaskDelay(pdMS_TO_TICKS(300));
        Result = SDCard_Mount(&Card);
    }
    if (Result != ESP_OK) return false;
    (void)mkdir(Top, 0775);
    const bool Ok = TradeFilesCore_Save(Dir, Mon, SDCard_TuneWrite);
    return SDCard_Unmount(Card) == ESP_OK && Ok;
}

void TradeFiles_Init(void)
{
    static const TradeFilesOps_t Ops = {.Open = Open, .Close = Close, .View = View, .Pick = Pick};
    TradeUI_RegisterFiles(&Ops);
}
