#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { kScrollUp = 1, kScrollDown = 2 };
typedef struct {
    uint64_t Started, Last;
    uint32_t Credit;
    int Direction;
    unsigned Rate;
    bool RequireRelease;
} RomBrowserScroll_t;
typedef struct { int Steps; bool Wrap; } RomBrowserScrollStep_t;

void RomBrowserScroll_Reset(RomBrowserScroll_t *Scroll, unsigned Held);
RomBrowserScrollStep_t RomBrowserScroll_Update(RomBrowserScroll_t *Scroll,
    uint64_t NowMs, unsigned Held, unsigned Pressed);

/* Halcyon: Left/Right in a game list jump to the first game of the next or
 * previous letter group (RomTitle_Group: 0-9, A-Z, #). Folders are skipped;
 * both directions wrap. Returns Selected when there is nowhere to go. */
size_t RomBrowserScroll_JumpLetter(size_t Count, size_t Selected, int Direction,
    const char *(*NameAt)(size_t Index), bool (*IsDirectory)(size_t Index));
