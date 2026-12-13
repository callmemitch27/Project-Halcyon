/* 2x speed: Off, On (until the game stops) and Always (remembered per game). */
#include "fast_forward_ui.h"
#include "nvs.h"
#include "speed_memory.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static bool GbCore = true, KeepWorks = true, Kept, Fast;
static unsigned Sends, Keeps;
static bool Available(void) { return GbCore; }
static void Send(bool On) { assert(On != Fast); Fast = On; ++Sends; }
static bool Keep(bool Always) { ++Keeps; if (KeepWorks) Kept = Always; return KeepWorks; }

static uint8_t Blob[4096];
static size_t BlobSize;
static bool HasBlob, Open;
static unsigned Writes;
static esp_err_t WriteError;
esp_err_t nvs_open(const char *Name, nvs_open_mode_t Mode, nvs_handle_t *H) { assert(!Open && !strcmp(Name, "speed")); if (Mode == NVS_READONLY && !HasBlob) return ESP_ERR_NVS_NOT_FOUND; Open = true; *H = 1; return ESP_OK; }
void nvs_close(nvs_handle_t H) { assert(H == 1 && Open); Open = false; }
esp_err_t nvs_commit(nvs_handle_t H) { assert(H == 1 && Open); return ESP_OK; }
esp_err_t nvs_get_blob(nvs_handle_t H, const char *Key, void *Out, size_t *Size)
{
    assert(H == 1 && Open && !strcmp(Key, "always"));
    if (!HasBlob) return ESP_ERR_NVS_NOT_FOUND;
    if (Out) { if (*Size < BlobSize) return ESP_ERR_INVALID_SIZE; memcpy(Out, Blob, BlobSize); }
    *Size = BlobSize;
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t H, const char *Key, const void *In, size_t Size)
{
    assert(H == 1 && Open && !strcmp(Key, "always") && Size && Size <= sizeof(Blob));
    if (WriteError) return WriteError;
    memcpy(Blob, In, Size); BlobSize = Size; HasBlob = true; ++Writes;
    return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t H, const char *Key) { assert(H == 1 && Open && !strcmp(Key, "always")); HasBlob = false; ++Writes; return ESP_OK; }

static void TestModes(void)
{
    FastForwardUI_Register(Available, Send, Keep);
    FastForwardUI_Started(false); assert(FastForwardUI_Mode() == kSpeedOff && !Fast && !Sends);
    /* On is for this game only. */
    assert(FastForwardUI_SetMode(kSpeedOn) && Fast && !Keeps && FastForwardUI_Mode() == kSpeedOn);
    FastForwardUI_Off(); assert(!Fast && FastForwardUI_Mode() == kSpeedOff && !Keeps);
    /* Always is kept, and only written when it changes. */
    assert(FastForwardUI_SetMode(kSpeedOn) && FastForwardUI_SetMode(kSpeedAlways) && Fast && Kept && Keeps == 1);
    FastForwardUI_Off(); assert(!Fast && Kept && Keeps == 1);          /* quitting forgets nothing */
    FastForwardUI_Started(true); assert(Fast && FastForwardUI_Mode() == kSpeedAlways && Keeps == 1);
    assert(FastForwardUI_SetMode(kSpeedOff) && !Fast && !Kept && Keeps == 2);
    /* Not kept: off, so that A can still turn it off when there is no room. */
    KeepWorks = false;
    assert(FastForwardUI_SetMode(kSpeedOn) && !FastForwardUI_SetMode(kSpeedAlways) && !Fast && FastForwardUI_Mode() == kSpeedOff); KeepWorks = true;
    assert(FastForwardUI_SetMode(kSpeedAlways) && Kept);
    KeepWorks = false; assert(!FastForwardUI_SetMode(kSpeedOff) && FastForwardUI_Mode() == kSpeedOff && !Fast); KeepWorks = true;
    assert(FastForwardUI_SetMode(kSpeedAlways) && Fast);
    /* Normal speed while a state is saved or loaded, then back. */
    FastForwardUI_Hold(); assert(!Fast && FastForwardUI_Mode() == kSpeedAlways);
    FastForwardUI_Hold(); FastForwardUI_Release(); assert(!Fast);      /* one inside another */
    FastForwardUI_Release(); assert(Fast);
    FastForwardUI_Hold(); FastForwardUI_Off(); FastForwardUI_Release(); assert(!Fast && FastForwardUI_Mode() == kSpeedOff);
    FastForwardUI_Hold(); FastForwardUI_Release(); assert(!Fast);
    /* Other systems. */
    GbCore = false; const unsigned Before = Sends, KeptBefore = Keeps;
    FastForwardUI_Started(true); assert(FastForwardUI_Mode() == kSpeedOff);
    assert(!FastForwardUI_SetMode(kSpeedOn) && !FastForwardUI_SetMode(kSpeedAlways) && FastForwardUI_Mode() == kSpeedOff && Sends == Before && Keeps == KeptBefore);
    GbCore = true;
}

static void TestMemory(void)
{
    char Path[64];
    assert(!SpeedMemory_Always("/sdcard/a.gb") && SpeedMemory_Keep("/sdcard/a.gb", false) == ESP_OK && !Writes);
    assert(SpeedMemory_Keep("/sdcard/a.gb", true) == ESP_OK && Writes == 1 && SpeedMemory_Always("/sdcard/a.gb") && !SpeedMemory_Always("/sdcard/b.gb"));
    assert(SpeedMemory_Keep("/sdcard/a.gb", true) == ESP_OK && Writes == 1);
    assert(SpeedMemory_Keep("/sdcard/b.gb", true) == ESP_OK && SpeedMemory_Keep("/sdcard/c.gbc", true) == ESP_OK);
    assert(SpeedMemory_Keep("/sdcard/b.gb", false) == ESP_OK && SpeedMemory_Always("/sdcard/a.gb") && !SpeedMemory_Always("/sdcard/b.gb") && SpeedMemory_Always("/sdcard/c.gbc"));
    assert(SpeedMemory_Keep("/sdcard/a.gb", false) == ESP_OK && SpeedMemory_Keep("/sdcard/c.gbc", false) == ESP_OK && !HasBlob);
    assert(SpeedMemory_Keep(NULL, true) != ESP_OK && SpeedMemory_Keep("", true) != ESP_OK && !SpeedMemory_Always(NULL));
    WriteError = ESP_FAIL; assert(SpeedMemory_Keep("/sdcard/a.gb", true) == ESP_FAIL && !SpeedMemory_Always("/sdcard/a.gb")); WriteError = ESP_OK;
    /* Full: says so, and what is there stays. */
    for (unsigned I = 0; I < SPEED_MEMORY_MAX; ++I) { snprintf(Path, sizeof(Path), "/sdcard/%u.gb", I); assert(SpeedMemory_Keep(Path, true) == ESP_OK); }
    assert(SpeedMemory_Keep("/sdcard/more.gb", true) == ESP_ERR_NO_MEM && SpeedMemory_Always("/sdcard/0.gb") && SpeedMemory_Always(Path));
    assert(SpeedMemory_Keep("/sdcard/0.gb", false) == ESP_OK && SpeedMemory_Keep("/sdcard/more.gb", true) == ESP_OK);
    /* Damaged: as if empty, and usable again. */
    BlobSize = 7; assert(!SpeedMemory_Always("/sdcard/more.gb") && SpeedMemory_Keep("/sdcard/a.gb", true) == ESP_OK && SpeedMemory_Always("/sdcard/a.gb") && BlobSize == 4);
    BlobSize = sizeof(Blob); assert(!SpeedMemory_Always("/sdcard/a.gb"));
    assert(!Open);
}

int main(void) { TestModes(); TestMemory(); puts("2x speed: ok"); return 0; }
