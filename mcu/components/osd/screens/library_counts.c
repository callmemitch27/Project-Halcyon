#include "library_counts.h"

#include "lvgl.h"

#include <stdio.h>

enum { kAgainMs = 3000 };   /* a job drops the request */

static RomCounts_t Counts;
static bool Wanted, Asked;
static uint32_t AskedMs;

const RomCounts_t *LibraryCounts(void) { return &Counts; }
void LibraryCounts_Want(void) { Wanted = true; Asked = false; }
void LibraryCounts_Tick(void)
{
    const RomBrowserAsync_t *A = RomBrowserUI_GetAsync();
    if (!Wanted || !A->RequestCounts || !A->CopyCounts || RomBrowserUI_Blocked()) return;
    if (Asked && A->CopyCounts(&Counts)) { Wanted = false; return; }
    if (Asked && lv_tick_elaps(AskedMs) < kAgainMs) return;
    Asked = true;
    AskedMs = lv_tick_get();
    A->RequestCounts();
}
const char *LibraryCounts_Text(uint32_t Number, char Text[16])
{
    if (Number < 1000) snprintf(Text, 16, "%lu", (unsigned long)Number);
    else snprintf(Text, 16, "%lu,%03lu", (unsigned long)(Number / 1000 % 1000000), (unsigned long)(Number % 1000));
    return Text;
}
void LibraryCounts_Total(char Text[16])
{
    uint32_t Total = 0;
    bool Any = false;
    Text[0] = '\0';
    for (unsigned I = 0; I <= kRomPlatformCart; ++I) {
        if (!Counts.Listed[I]) continue;
        if (!Counts.Known[I]) return;
        Total += Counts.Games[I];
        Any = true;
    }
    if (Any) (void)LibraryCounts_Text(Total, Text);
}
