#include "battery_log.h"

#include "battery.h"
#include "brightness.h"
#include "virtual_cart.h"
#include "esp_console.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <string.h>

/* Samples of 4 bytes: smoothed millivolts (u16, little end first), flags,
 * brightness level. Chunks of 60 samples (2 hours) under keys c0 to c5, so
 * each write rewrites at most 240 bytes; 12 hours in all, then it stops. */
enum {
    kPeriodMs = 120000, kPerChunk = 60, kChunks = 6, kMax = kPerChunk * kChunks, kSample = 4,
    kFlagPack = 1, kFlagCharging = 2, kFlagPlaying = 4, kFlagBoot = 8,
};
static const char *kSpace = "battlog";

static SemaphoreHandle_t Lock;
static uint8_t Chunk[kPerChunk * kSample];
static bool FirstSinceBoot = true;

static void ChunkKey(char *Key, unsigned Index) { snprintf(Key, 8, "c%u", Index); }

static bool Recording(nvs_handle_t Handle, uint16_t *Count)
{
    uint8_t On = 0;
    *Count = 0;
    (void)nvs_get_u8(Handle, "on", &On);
    (void)nvs_get_u16(Handle, "n", Count);
    return On && *Count < kMax;
}

static void Record(void)
{
    BatteryReading_t R;
    if (!Battery_GetReading(&R)) return;
    if (xSemaphoreTake(Lock, pdMS_TO_TICKS(1000)) != pdTRUE) return;
    nvs_handle_t Handle;
    if (nvs_open(kSpace, NVS_READWRITE, &Handle) == ESP_OK) {
        uint16_t Count;
        if (Recording(Handle, &Count)) {
            char Key[8];
            ChunkKey(Key, Count / kPerChunk);
            size_t Size = sizeof(Chunk);
            if (Count % kPerChunk == 0 || nvs_get_blob(Handle, Key, Chunk, &Size) != ESP_OK) memset(Chunk, 0, sizeof(Chunk));
            uint8_t Max;
            const unsigned MilliVolts = (unsigned)(R.Smoothed_V * 1000.0f + 0.5f);
            uint8_t *S = Chunk + (Count % kPerChunk) * kSample;
            S[0] = (uint8_t)MilliVolts;
            S[1] = (uint8_t)(MilliVolts >> 8);
            S[2] = (uint8_t)((R.Kind == kBatteryKind_LiPo ? kFlagPack : 0) | (R.Charging ? kFlagCharging : 0) |
                             (VirtualCart_IsActive() ? kFlagPlaying : 0) | (FirstSinceBoot ? kFlagBoot : 0));
            S[3] = Brightness_GetChosen(&Max);
            if (nvs_set_blob(Handle, Key, Chunk, (Count % kPerChunk + 1) * kSample) == ESP_OK &&
                nvs_set_u16(Handle, "n", (uint16_t)(Count + 1)) == ESP_OK && nvs_commit(Handle) == ESP_OK)
                FirstSinceBoot = false;
        }
        nvs_close(Handle);
    }
    xSemaphoreGive(Lock);
}

static void Task(void *Arg)
{
    (void)Arg;
    vTaskDelay(pdMS_TO_TICKS(15000));   /* let the voltage settle after power-on */
    for (;;) {
        Record();
        vTaskDelay(pdMS_TO_TICKS(kPeriodMs));
    }
}

void BattLog_Init(void)
{
    Lock = xSemaphoreCreateMutex();
    if (Lock) xTaskCreate(Task, "battlog", 3072, NULL, 1, NULL);
}

static void Print(nvs_handle_t Handle)
{
    uint16_t Count = 0;
    uint8_t On = 0;
    (void)nvs_get_u16(Handle, "n", &Count);
    (void)nvs_get_u8(Handle, "on", &On);
    printf("BATTLOG recording=%s samples=%u of %u, every %u s\n", On ? (Count < kMax ? "on" : "full") : "off",
           Count, kMax, kPeriodMs / 1000);
    printf("sample,minute,volts,battery,charging,playing,brightness,percent,bars_rechargeable,bars_alkaline\n");
    unsigned Minute = 0;
    for (unsigned I = 0; I < Count; ++I) {
        if (I % kPerChunk == 0) {
            char Key[8];
            ChunkKey(Key, I / kPerChunk);
            size_t Size = sizeof(Chunk);
            if (nvs_get_blob(Handle, Key, Chunk, &Size) != ESP_OK) memset(Chunk, 0, sizeof(Chunk));
        }
        const uint8_t *S = Chunk + (I % kPerChunk) * kSample;
        const float Volts = (float)(S[0] | S[1] << 8) / 1000.0f;
        if (S[2] & kFlagBoot) { if (I) printf("# power on\n"); Minute = 0; }
        const bool Pack = S[2] & kFlagPack;
        printf("%u,%u,%.3f,%s,%u,%u,%u,%d,%u,%u\n", I, Minute, Volts, Pack ? "pack" : "AA", (S[2] & kFlagCharging) != 0,
               (S[2] & kFlagPlaying) != 0, S[3], Pack ? (int)BatteryLevel_PackPercent(Volts) : -1,
               BatteryLevel_AABars(Volts, kBatteryAAType_Rechargeable), BatteryLevel_AABars(Volts, kBatteryAAType_Alkaline));
        Minute += kPeriodMs / 60000;
    }
    printf("BATTLOG END\n");
}

static int Command(int argc, char **argv)
{
    const char *Verb = argc > 1 ? argv[1] : "print";
    if (!Lock || xSemaphoreTake(Lock, pdMS_TO_TICKS(2000)) != pdTRUE) { printf("BATTLOG busy\n"); return 1; }
    nvs_handle_t Handle;
    int Result = 0;
    if (nvs_open(kSpace, NVS_READWRITE, &Handle) != ESP_OK) { printf("BATTLOG no storage\n"); Result = 1; }
    else {
        if (!strcmp(Verb, "start") || !strcmp(Verb, "clear")) {
            for (unsigned I = 0; I < kChunks; ++I) { char Key[8]; ChunkKey(Key, I); (void)nvs_erase_key(Handle, Key); }
            (void)nvs_set_u16(Handle, "n", 0);
            (void)nvs_set_u8(Handle, "on", !strcmp(Verb, "start"));
            FirstSinceBoot = true;
            printf("BATTLOG %s\n", !strcmp(Verb, "start") ? "started: unplug USB and play until it turns off" : "cleared");
        } else if (!strcmp(Verb, "stop")) {
            (void)nvs_set_u8(Handle, "on", 0);
            printf("BATTLOG stopped\n");
        } else if (!strcmp(Verb, "print")) Print(Handle);
        else { printf("BATTLOG usage: battlog start | stop | clear | print\n"); Result = 1; }
        (void)nvs_commit(Handle);
        nvs_close(Handle);
    }
    xSemaphoreGive(Lock);
    return Result;
}

void BattLog_RegisterConsoleCommand(void)
{
    const esp_console_cmd_t Cmd = {.command = "battlog", .help = "Battery run-down log: start, stop, clear or print (CSV)",
                                   .hint = "[start|stop|clear|print]", .func = Command};
    (void)esp_console_cmd_register(&Cmd);
}
