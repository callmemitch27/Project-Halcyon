#include "speed_memory.h"

#include "nvs.h"
#include "rom_view.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static const char Namespace[] = "speed", Key[] = "always";

/* The list, in Hashes (room for SPEED_MEMORY_MAX). A damaged one counts as empty. */
static size_t Read(nvs_handle_t Handle, uint32_t *Hashes)
{
    size_t Size = SPEED_MEMORY_MAX * sizeof(*Hashes);
    return nvs_get_blob(Handle, Key, Hashes, &Size) == ESP_OK && Size % sizeof(*Hashes) == 0 ? Size / sizeof(*Hashes) : 0;
}
static size_t Find(const uint32_t *Hashes, size_t Count, const char *Path)
{
    const uint32_t Hash = RomView_Hash(Path, (size_t)-1);
    size_t At = 0;
    while (At < Count && Hashes[At] != Hash) ++At;
    return At;
}

bool SpeedMemory_Always(const char *Path)
{
    nvs_handle_t Handle;
    uint32_t *Hashes = Path && *Path ? malloc(SPEED_MEMORY_MAX * sizeof(*Hashes)) : NULL;
    bool Found = false;
    if (Hashes && nvs_open(Namespace, NVS_READONLY, &Handle) == ESP_OK) {
        const size_t Count = Read(Handle, Hashes);
        Found = Find(Hashes, Count, Path) < Count;
        nvs_close(Handle);
    }
    free(Hashes);
    return Found;
}

esp_err_t SpeedMemory_Keep(const char *Path, bool Always)
{
    if (!Path || !*Path) return ESP_ERR_INVALID_ARG;
    uint32_t *Hashes = malloc(SPEED_MEMORY_MAX * sizeof(*Hashes));
    if (!Hashes) return ESP_ERR_NO_MEM;
    nvs_handle_t Handle;
    esp_err_t Result = nvs_open(Namespace, NVS_READWRITE, &Handle);
    if (Result == ESP_OK) {
        size_t Count = Read(Handle, Hashes);
        const size_t At = Find(Hashes, Count, Path);
        if ((At < Count) != Always) {
            if (Always && Count == SPEED_MEMORY_MAX) Result = ESP_ERR_NO_MEM;
            else {
                if (Always) Hashes[Count++] = RomView_Hash(Path, (size_t)-1);
                else memmove(Hashes + At, Hashes + At + 1, (--Count - At) * sizeof(*Hashes));
                Result = Count ? nvs_set_blob(Handle, Key, Hashes, Count * sizeof(*Hashes)) : nvs_erase_key(Handle, Key);
                if (Result == ESP_OK) Result = nvs_commit(Handle);
            }
        }
        nvs_close(Handle);
    }
    free(Hashes);
    return Result;
}
