#include "rom_browser_worker.h"
#include "rom_browser.h"
#include "box_art.h"
#include "video_preview.h"
#include "esp_timer.h"
#include "sd_card.h"
#include "pc_backup_mode.h"
#include "pwrmgr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif
static uint8_t *AllocatePixels(void) {
#ifdef ESP_PLATFORM
    /* Reserve byte-accessible DRAM for LVGL, FATFS and SDMMC DMA allocations. */
    return heap_caps_malloc(PREVIEW_BYTES, MALLOC_CAP_EXEC | MALLOC_CAP_32BIT);
#else
    return malloc(PREVIEW_BYTES);
#endif
}
static void TraceMedia(const char *Kind, bool Valid, esp_err_t Error, const char *Path) {
#ifdef ESP_PLATFORM
    printf("ROM_MEDIA kind=%s valid=%u error=%s heap8=%u largest_dma=%u path=%s\n",
        Kind,Valid,esp_err_to_name(Error),
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_DMA),Path);
#else
    (void)Kind; (void)Valid; (void)Error; (void)Path;
#endif
}

/* One worker serializes catalog, artwork, and launch hand-off. Requests contain
 * owned strings; no worker keeps an LVGL object or a pointer into a freed catalog. */
typedef struct {
    RomBrowserAction_t Action;
    size_t Index;
    uint32_t Generation;
    char Name[256];
    RomFilter_t Filter;   /* kRomActionView; Name holds the query */
    RomSort_t Sort;
} Job_t;
static struct {
    TaskHandle_t Task;
    Job_t Job;
    uint32_t Generation, ArtToken;
    bool Pending, Done, ArtPending, ArtReady, ArtValid, Copying;
    char ArtPath[320], VideoPath[320];
    bool WantVideo, VideoPending, VideoReady, VideoValid;
    uint32_t VideoToken, DetailsToken;
    bool DetailsPending, DetailsReady, NamesPending, CountsPending, CountsReady;
    size_t NamesIndex;
    char DetailsPath[320];
    RomDetails_t Details;
    RomCounts_t Counts;
    /* Worker-task-only stream state. */
    VideoPreview_t Video;
    sdmmc_card_t *VideoCard;
    uint32_t StreamToken, StreamGeneration;
    uint64_t NextFrame;
    uint8_t *Pixels;
    RomBrowserJobResult_t Result;
} Worker;
static portMUX_TYPE Lock = portMUX_INITIALIZER_UNLOCKED;

static esp_err_t Queue(Job_t Job)
{
    portENTER_CRITICAL(&Lock);
    Job.Generation = ++Worker.Generation;
    Worker.Job = Job;
    Worker.Pending = true;
    Worker.Done = Worker.ArtPending = Worker.ArtReady = false;
    Worker.DetailsPending = Worker.DetailsReady = Worker.NamesPending = Worker.CountsPending = Worker.CountsReady = false;
    Worker.WantVideo = Worker.VideoPending = Worker.VideoReady = false;
    portEXIT_CRITICAL(&Lock);
    xTaskNotifyGive(Worker.Task);
    return ESP_OK;
}

static esp_err_t Begin(RomBrowserAction_t Action, size_t Index)
{
    Job_t Job = {.Action = Action, .Index = Index};
    if (Action == kRomActionStart)
    {
        const char *Name = RomBrowser_GetDataSource()->NameAt(Index);
        if (!Name || strlen(Name) >= sizeof(Job.Name)) return ESP_ERR_INVALID_ARG;
        strcpy(Job.Name, Name);
    }
    return Queue(Job);
}

static esp_err_t BeginView(RomFilter_t Filter, RomSort_t Sort, const char *Query, size_t Selected)
{
    Job_t Job = {.Action = kRomActionView, .Index = Selected, .Filter = Filter, .Sort = Sort};
    if (Query && strlen(Query) >= sizeof(Job.Name)) return ESP_ERR_INVALID_ARG;
    if (Query) strcpy(Job.Name, Query);
    return Queue(Job);
}

static void Cancel(void) { (void)Begin(kRomActionClose, 0); }

static bool Poll(RomBrowserJobResult_t *Result)
{
    portENTER_CRITICAL(&Lock);
    const bool Done = Worker.Done;
    if (Done) { *Result = Worker.Result; Worker.Done = false; }
    portEXIT_CRITICAL(&Lock);
    return Done;
}

static void RequestNames(size_t Index)
{
    portENTER_CRITICAL(&Lock);
    Worker.NamesPending = true; Worker.NamesIndex = Index;
    portEXIT_CRITICAL(&Lock);
    xTaskNotifyGive(Worker.Task);
}

static void RequestDetails(const char *Path, uint32_t Token)
{
    portENTER_CRITICAL(&Lock);
    Worker.DetailsPending = Path && strlen(Path) < sizeof(Worker.DetailsPath);
    Worker.DetailsReady = false; Worker.DetailsToken = Token;
    if (Worker.DetailsPending) strcpy(Worker.DetailsPath, Path);
    portEXIT_CRITICAL(&Lock);
    xTaskNotifyGive(Worker.Task);
}
static bool CopyDetails(uint32_t Token, RomDetails_t *Out)
{
    portENTER_CRITICAL(&Lock);
    const bool Ready = Worker.DetailsReady && Worker.DetailsToken == Token;
    if (Ready) { *Out = Worker.Details; Worker.DetailsReady = false; }
    portEXIT_CRITICAL(&Lock);
    return Ready;
}

static void RequestCounts(void)
{
    portENTER_CRITICAL(&Lock);
    Worker.CountsPending = true; Worker.CountsReady = false;
    portEXIT_CRITICAL(&Lock);
    xTaskNotifyGive(Worker.Task);
}
static bool CopyCounts(RomCounts_t *Out)
{
    portENTER_CRITICAL(&Lock);
    const bool Ready = Worker.CountsReady;
    if (Ready) { *Out = Worker.Counts; Worker.CountsReady = false; }
    portEXIT_CRITICAL(&Lock);
    return Ready;
}

static void RequestArt(const char *Path, uint32_t Token)
{
    portENTER_CRITICAL(&Lock);
    Worker.ArtPending = Path && strlen(Path) < sizeof(Worker.ArtPath);
    Worker.ArtReady = false;
    Worker.WantVideo = Worker.VideoPending = Worker.VideoReady = false;
    Worker.ArtToken = Token;
    if (Worker.ArtPending) strcpy(Worker.ArtPath, Path);
    portEXIT_CRITICAL(&Lock);
    xTaskNotifyGive(Worker.Task);
}

static bool TakeArt(uint32_t Token, uint8_t *Pixels, uint16_t *Half, bool *Valid)
{
    portENTER_CRITICAL(&Lock);
    const bool Ready = Worker.ArtReady && Worker.ArtToken == Token;
    if (Ready) { Worker.Copying = true; *Valid = Worker.ArtValid; }
    portEXIT_CRITICAL(&Lock);
    if (!Ready) return false;
    if (*Valid && Half) Preview_Half(Half, Worker.Pixels);
    else if (*Valid) Preview_CopyWords(Pixels, Worker.Pixels);
    portENTER_CRITICAL(&Lock);
    Worker.Copying = Worker.ArtReady = false;
    portEXIT_CRITICAL(&Lock);
    return true;
}
static bool CopyArt(uint32_t Token, uint8_t *Pixels, bool *Valid) { return TakeArt(Token, Pixels, NULL, Valid); }
static bool CopyArtHalf(uint32_t Token, uint16_t *Pixels, bool *Valid) { return TakeArt(Token, NULL, Pixels, Valid); }

static void RequestVideo(const char *Path, uint32_t Token)
{
    portENTER_CRITICAL(&Lock);
    Worker.WantVideo = Path && strlen(Path) < sizeof(Worker.VideoPath);
    Worker.VideoPending = Worker.WantVideo;
    Worker.VideoReady = false;
    Worker.VideoToken = Token;
    if (Worker.WantVideo) strcpy(Worker.VideoPath, Path);
    portEXIT_CRITICAL(&Lock);
    xTaskNotifyGive(Worker.Task);
}
static bool TakeVideo(uint32_t Token, uint8_t *Pixels, uint16_t *Half, bool *Valid)
{
    portENTER_CRITICAL(&Lock);
    const bool Ready = Worker.VideoReady && Worker.VideoToken == Token;
    if (Ready) { Worker.Copying = true; *Valid = Worker.VideoValid; }
    portEXIT_CRITICAL(&Lock);
    if (!Ready) return false;
    if (*Valid && Half) Preview_Half(Half, Worker.Pixels);
    else if (*Valid) Preview_CopyWords(Pixels, Worker.Pixels);
    portENTER_CRITICAL(&Lock);
    Worker.Copying = Worker.VideoReady = false;
    portEXIT_CRITICAL(&Lock);
    return true;
}
static bool CopyVideo(uint32_t Token, uint8_t *Pixels, bool *Valid) { return TakeVideo(Token, Pixels, NULL, Valid); }
static bool CopyVideoHalf(uint32_t Token, uint16_t *Pixels, bool *Valid) { return TakeVideo(Token, NULL, Pixels, Valid); }
static void CloseVideo(void)
{
    if (Worker.Video.File) fclose(Worker.Video.File);
    Worker.Video = (VideoPreview_t){0};
    if (Worker.VideoCard) SDCard_Unmount(Worker.VideoCard);
    Worker.VideoCard = NULL;
}
/* Called with the sleep inhibitor held. A single frame is the maximum work
 * between cancellation/yield checks; no UI object is touched by this task. */
static void PumpVideo(void)
{
    char Path[320];
    portENTER_CRITICAL(&Lock);
    const bool Want = Worker.WantVideo;
    const bool Pending = Worker.VideoPending;
    const bool Busy = Worker.Copying || Worker.ArtReady || Worker.VideoReady;
    const uint32_t Token = Worker.VideoToken, Generation = Worker.Generation;
    if (Pending && !Busy) { strcpy(Path,Worker.VideoPath); Worker.VideoPending=false; }
    portEXIT_CRITICAL(&Lock);
    if (Worker.VideoCard && (!Want || Token!=Worker.StreamToken ||
        Generation!=Worker.StreamGeneration || Pending)) CloseVideo();
    if (!Want) return;
    if (Worker.VideoCard && SDCard_PreviewShouldYield()) {
        CloseVideo();
        portENTER_CRITICAL(&Lock);
        if (Worker.VideoToken==Token && Worker.Generation==Generation) {
            Worker.VideoReady=true; Worker.VideoValid=false; Worker.WantVideo=false;
        }
        portEXIT_CRITICAL(&Lock);
        return;
    }
    if (Busy) return;
    bool Failed = PCBackupMode_GetState() == kPCBackupModeState_On;
    if (Worker.VideoCard && SDCard_PreviewShouldYield()) Failed=true;
    if (Pending && !Failed) {
        if (!Worker.Pixels) Worker.Pixels=AllocatePixels();
        esp_err_t Result=Worker.Pixels ? SDCard_MountPreview(&Worker.VideoCard) : ESP_ERR_NO_MEM;
        if (Result==ESP_ERR_INVALID_STATE) {
            portENTER_CRITICAL(&Lock);
            if (Worker.VideoToken==Token && Worker.Generation==Generation && Worker.WantVideo)
                Worker.VideoPending=true;
            portEXIT_CRITICAL(&Lock);
            return;
        }
        Failed=Result!=ESP_OK;
        if (!Failed) {
            FILE *File=fopen(Path,"rb");
            Failed=!VideoPreview_Open(&Worker.Video,File);
            if (Failed && File) fclose(File);
            TraceMedia("video_open",!Failed,Failed?ESP_FAIL:ESP_OK,Path);
            Worker.StreamToken=Token; Worker.StreamGeneration=Generation; Worker.NextFrame=0;
        }
    }
    const uint64_t Now=(uint64_t)esp_timer_get_time()/1000;
    bool Frame=false;
    if (!Failed && Worker.Video.File && Now>=Worker.NextFrame) {
        Frame=VideoPreview_Read(&Worker.Video,Worker.Pixels);
        if (!Worker.NextFrame) TraceMedia("video_frame",Frame,Frame?ESP_OK:ESP_FAIL,"");
        Failed=!Frame;
        /* Never replay a backlog after slow I/O; controls retain priority. */
        Worker.NextFrame=Now+(1000u+Worker.Video.FPS-1)/Worker.Video.FPS;
    }
    if (Failed) CloseVideo();
    portENTER_CRITICAL(&Lock);
    if (Worker.VideoToken==Token && Worker.Generation==Generation && Worker.WantVideo && (Frame || Failed)) {
        Worker.VideoReady=true; Worker.VideoValid=Frame && !Failed;
        if (Failed) Worker.WantVideo=false;
    }
    portEXIT_CRITICAL(&Lock);
}

static bool Current(uint32_t Generation)
{
    portENTER_CRITICAL(&Lock);
    const bool Match = Worker.Generation == Generation;
    portEXIT_CRITICAL(&Lock);
    return Match;
}

static void RunJob(const Job_t *Job)
{
    const RomBrowserDataSource_t *S = RomBrowser_GetDataSource();
    RomBrowserJobResult_t Result = {.Action = Job->Action, .Error = ESP_OK};
    if (!Current(Job->Generation)) return;
    if (Job->Action != kRomActionClose && PCBackupMode_GetState() == kPCBackupModeState_On)
        Result.Error = ESP_ERR_INVALID_STATE;
    else switch (Job->Action)
    {
        case kRomActionOpen:
            Result.Error = S->Open(&Result.Count);
            Result.Selected = S->Restore();
            break;
        case kRomActionOpenTop:
            Result.Error = S->OpenTop ? S->OpenTop(&Result.Count) : S->Open(&Result.Count);
            Result.Selected = S->Restore();
            break;
        case kRomActionOpenFavorites:
            Result.Error = S->OpenFavorites ? S->OpenFavorites(&Result.Count) : ESP_ERR_NOT_SUPPORTED;
            Result.Selected = S->Restore();
            break;
        case kRomActionEnter:
            Result.Error = S->Enter(Job->Index, &Result.Count);
            Result.Selected = S->Restore();
            break;
        case kRomActionParent:
            Result.Error = S->Parent(&Result.Count, &Result.Selected);
            break;
        case kRomActionView:
            Result.Error = S->SetView ? S->SetView(Job->Filter, Job->Sort, Job->Name, Job->Index, &Result.Count, &Result.Selected)
                                      : ESP_ERR_NOT_SUPPORTED;
            if (Result.Error != ESP_OK) TraceMedia("view", false, Result.Error, Job->Name);
            break;
        case kRomActionFavorite:
            Result.Error = S->ToggleFavorite ? S->ToggleFavorite(Job->Index) : ESP_ERR_NOT_SUPPORTED;
            Result.Selected = Job->Index;
            break;
        case kRomActionStart:
            /* The prior artwork read and unmount have completed on this task. */
            free(Worker.Pixels); Worker.Pixels = NULL;
            Result.Error = S->StartIndex ? S->StartIndex(Job->Index) : S->Start(Job->Name);
            break;
        case kRomActionCheatsOpen:
        case kRomActionCheatsView:
        case kRomActionCheatsToggle:
        case kRomActionCheatsDisableAll:
            free(Worker.Pixels); Worker.Pixels = NULL;
            Result.Error = S->Cheats ? S->Cheats(
                (CheatAction_t)(Job->Action-kRomActionCheatsOpen), Job->Index, &Result.Cheats) : ESP_ERR_NOT_SUPPORTED;
            break;
        case kRomActionContinue:
            free(Worker.Pixels); Worker.Pixels = NULL;
            Result.Error = S->Continue ? S->Continue() : ESP_ERR_NOT_SUPPORTED;
            break;
        case kRomActionContinueAuto:
            free(Worker.Pixels); Worker.Pixels = NULL;
            Result.Error = S->ContinueAuto ? S->ContinueAuto() : ESP_ERR_NOT_SUPPORTED;
            break;
        case kRomActionStop:
            free(Worker.Pixels); Worker.Pixels = NULL;
            Result.Error = S->StopGame ? S->StopGame() : ESP_ERR_NOT_SUPPORTED;
            break;
        case kRomActionActiveCheats:
            free(Worker.Pixels); Worker.Pixels = NULL;
            Result.Error = S->ActiveCheats ? S->ActiveCheats(&Result.Cheats) : ESP_ERR_NOT_SUPPORTED;
            break;
        case kRomActionClose:
            if (S->CloseCheats) S->CloseCheats();
            S->Close();
            free(Worker.Pixels); Worker.Pixels = NULL;
            break;
    }
    portENTER_CRITICAL(&Lock);
    const bool Kept = Worker.Generation == Job->Generation;
    portEXIT_CRITICAL(&Lock);
    if (Job->Action == kRomActionStop || !Kept)
        printf("ROM_BROWSER_JOB action=%d error=%s kept=%u\n", (int)Job->Action, esp_err_to_name(Result.Error), Kept ? 1u : 0u);
    portENTER_CRITICAL(&Lock);
    if (Worker.Generation == Job->Generation)
    {
        Worker.Result = Result;
        Worker.Done = Job->Action != kRomActionClose;
    }
    portEXIT_CRITICAL(&Lock);
}

/* Kept off ProcessOne's stack frame. */
static void __attribute__((noinline)) ReadCounts(uint32_t Generation)
{
    const RomBrowserDataSource_t *S = RomBrowser_GetDataSource();
    if (!S->Counts || PCBackupMode_GetState() == kPCBackupModeState_On) return;
    RomCounts_t Counts;
    PwrMgr_InhibitSleep();
    CloseVideo();
    const esp_err_t Result = S->Counts(&Counts);
    PwrMgr_AllowSleep();
    portENTER_CRITICAL(&Lock);
    if (Worker.Generation == Generation) {
        if (Result == ESP_ERR_INVALID_STATE) Worker.CountsPending = true;   /* the card is busy: again later */
        else { Worker.Counts = Counts; Worker.CountsReady = true; }
    }
    portEXIT_CRITICAL(&Lock);
}

static void ProcessOne(void)
{
    Job_t Job;
    char Path[320];
    uint32_t Generation, Token;
    portENTER_CRITICAL(&Lock);
    const bool HaveNames = !Worker.Pending && Worker.NamesPending;
    const size_t NamesIndex = Worker.NamesIndex;
    if (HaveNames) Worker.NamesPending = false;
    portEXIT_CRITICAL(&Lock);
    if (HaveNames) {
        /* The list waits for these, so they go before any artwork. */
        const RomBrowserDataSource_t *S = RomBrowser_GetDataSource();
        PwrMgr_InhibitSleep();
        CloseVideo();
        if (S->LoadNames && PCBackupMode_GetState() != kPCBackupModeState_On) S->LoadNames(NamesIndex);
        PwrMgr_AllowSleep();
    }
    portENTER_CRITICAL(&Lock);
    const bool HaveJob = Worker.Pending && !Worker.Copying;
    const bool HaveArt = !Worker.Pending && Worker.ArtPending && !Worker.Copying;
    const bool HaveDetails = !Worker.Pending && Worker.DetailsPending;
    const bool HaveCounts = !Worker.Pending && !Worker.ArtPending && !HaveDetails && !Worker.WantVideo && Worker.CountsPending;
    Job = Worker.Job;
    Generation = Worker.Generation; Token = Worker.ArtToken;
    if (HaveCounts) Worker.CountsPending = false;
    if (HaveJob) Worker.Pending = false;
    if (HaveArt) { strcpy(Path, Worker.ArtPath); Worker.ArtPending = false; }
    portEXIT_CRITICAL(&Lock);
    if (HaveJob)
    {
        PwrMgr_InhibitSleep();
        CloseVideo();
        RunJob(&Job);
        PwrMgr_AllowSleep();
        return;
    }
    if (HaveCounts) { ReadCounts(Generation); return; }
    if (!HaveArt && !HaveDetails) {
        PwrMgr_InhibitSleep(); PumpVideo(); PwrMgr_AllowSleep();
        return;
    }

    PwrMgr_InhibitSleep();
    CloseVideo();
    esp_err_t Result = ESP_FAIL;
    sdmmc_card_t *Card = NULL;
    if (PCBackupMode_GetState() != kPCBackupModeState_On && Current(Generation)) {
        if (HaveArt && !Worker.Pixels) Worker.Pixels = AllocatePixels();
        if (Worker.Pixels || HaveDetails) Result = HaveArt ? SDCard_MountArt(&Card) : SDCard_MountPreview(&Card);
    }
    if (HaveArt) {
        bool Valid = false;
        FILE *File = Result == ESP_OK && Worker.Pixels ? fopen(Path, "rb") : NULL;
        if (File) { Valid = PanelArt_Read(File, Worker.Pixels); if (fclose(File)) Valid = false; }
        TraceMedia("cover",Valid,Result,Path);
        portENTER_CRITICAL(&Lock);
        if (Worker.Generation == Generation && Worker.ArtToken == Token)
        {
            /* A busy foreground SD owner wins; retry without blocking the UI. */
            Worker.ArtPending = Result == ESP_ERR_INVALID_STATE;
            Worker.ArtValid = Valid;
            Worker.ArtReady = !Worker.ArtPending;
        }
        portEXIT_CRITICAL(&Lock);
    }
    if (HaveDetails && Result != ESP_ERR_INVALID_STATE) {   /* else it stays asked for */
        /* The newest request, which may have come while the cover was read. */
        RomDetails_t Details = {0};
        portENTER_CRITICAL(&Lock);
        const bool Wanted = Worker.Generation == Generation && Worker.DetailsPending;
        Token = Worker.DetailsToken;
        if (Wanted) { strcpy(Path, Worker.DetailsPath); Worker.DetailsPending = false; }
        portEXIT_CRITICAL(&Lock);
        const RomBrowserDataSource_t *S = RomBrowser_GetDataSource();
        if (Wanted && Result == ESP_OK && S->Details) S->Details(Path, &Details);
        portENTER_CRITICAL(&Lock);
        if (Wanted && Worker.Generation == Generation && Worker.DetailsToken == Token) { Worker.Details = Details; Worker.DetailsReady = true; }
        portEXIT_CRITICAL(&Lock);
    }
    if (Result == ESP_OK) (void)SDCard_Unmount(Card);
    PwrMgr_AllowSleep();
}

static void Task(void *Arg)
{
    (void)Arg;
    for (;;)
    {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(30));
        ProcessOne();
    }
}

esp_err_t RomBrowserWorker_Init(void)
{
    if (xTaskCreate(Task, "rom_browser", 6144, NULL, 1, &Worker.Task) != pdPASS)
        return ESP_ERR_NO_MEM;
    static const RomBrowserAsync_t Backend = {
        .Begin = Begin, .Poll = Poll, .Cancel = Cancel,
        .RequestArt = RequestArt, .CopyArt = CopyArt, .CopyArtHalf = CopyArtHalf,
        .RequestVideo = RequestVideo, .CopyVideo = CopyVideo, .CopyVideoHalf = CopyVideoHalf,
        .RequestDetails = RequestDetails, .CopyDetails = CopyDetails, .RequestCounts = RequestCounts, .CopyCounts = CopyCounts,
        .BeginView = BeginView, .RequestNames = RequestNames,
    };
    RomBrowserUI_RegisterAsync(&Backend);
    return ESP_OK;
}
