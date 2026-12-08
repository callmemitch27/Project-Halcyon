#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "rom_view.h"

static unsigned Visits;
static void Visit(const char *Path, size_t Length, void *Arg) { (void)Arg; assert(Length && Path[0] == '/'); ++Visits; }

int main(void) {
    /* Search: every word, any case, anywhere in the title. */
    assert(RomView_Matches("Legend of Zelda, The - Link's Awakening", "zelda link"));
    assert(RomView_Matches("Legend of Zelda", "  ZEL  "));
    assert(!RomView_Matches("Legend of Zelda", "zelda mario"));
    assert(RomView_Matches("Tetris", "") && RomView_Matches("Tetris", NULL) && !RomView_Matches(NULL, "x"));
    /* Hashes ignore case and stop at the length or the NUL. */
    assert(RomView_Hash("Game.SAV", 4) == RomView_Hash("game", (size_t)-1));
    assert(RomView_Hash("abc", 3) != RomView_Hash("abd", 3));
    uint32_t H[3] = {RomView_Hash("c", 1), RomView_Hash("a", 1), RomView_Hash("b", 1)};
    RomView_SortHashes(H, 3);
    assert(RomView_HasHash(H, 3, RomView_Hash("A", 1)) && !RomView_HasHash(H, 3, RomView_Hash("d", 1)));
    assert(!RomView_HasHash(NULL, 0, 1));
    assert(RomView_StemLength("Game (USA).gb") == 10 && RomView_StemLength("noext") == 5 && RomView_StemLength(".hidden") == 7);
    /* Favourites file: add, CRLF lines, duplicates removed together, full buffer refused. */
    char Text[96] = "/sd/GB/A.gb\r\n\n/sd/GB/B.gb\n/sd/GB/A.gb";
    size_t Length = strlen(Text);
    uint32_t Fav[8];
    assert(RomView_FavoriteHashes(Text, Length, Fav, 8) == 3);
    assert(RomView_ToggleFavorite(Text, &Length, sizeof(Text), "/SD/gb/a.GB") == 0);   /* removes both copies */
    assert(Length == strlen("/sd/GB/B.gb\n") && !memcmp(Text, "/sd/GB/B.gb\n", Length));
    assert(RomView_ToggleFavorite(Text, &Length, sizeof(Text), "/sd/GBC/C.gbc") == 1);
    assert(Length == strlen("/sd/GB/B.gb\n/sd/GBC/C.gbc\n"));
    Visits = 0; assert(RomView_EachFavorite(Text, Length, "/SD/GB/", Visit, NULL) == 1 && Visits == 1);
    assert(RomView_EachFavorite(Text, Length, "/sd/", NULL, NULL) == 2);
    char Small[16] = "/a.gb\n"; size_t SmallLength = 6;
    assert(RomView_ToggleFavorite(Small, &SmallLength, sizeof(Small), "/a-much-longer-path.gb") == -1 && SmallLength == 6);
    assert(RomView_ToggleFavorite(Small, &SmallLength, sizeof(Small), "bad\npath") == -1);
    assert(!strcmp(RomView_FilterName(kRomFilterSaves), "HAS SAVES") && !strcmp(RomView_FilterName((RomFilter_t)99), "ALL"));
    puts("PASS: search words, hash sets, stems, favourites file editing");
    return 0;
}
