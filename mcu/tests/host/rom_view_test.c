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
    /* Translated / Unlicensed: a folder name on the path, or a tag in () or [] of the file name. */
    assert(RomView_PathFlags("/sd/GB/Fan Translations/Game (Japan).gb") == kRomFlagTranslation);
    assert(RomView_PathFlags("/sd/GB/translated/Game.gb") == kRomFlagTranslation);
    assert(RomView_PathFlags("/sd/GB/Game (J) [T+Eng1.0_Someone].gb") == kRomFlagTranslation);
    assert(RomView_PathFlags("/sd/GB/Game (J) [t-Fre].gb") == kRomFlagTranslation);
    assert(RomView_PathFlags("/sd/GB/Game (Japan) (Fan Translation).gb") == kRomFlagTranslation);
    assert(RomView_PathFlags("/sd/GB/Lost in Translation (USA).gb") == 0);      /* title words do not count */
    assert(RomView_PathFlags("/sd/GB/Unlicensed/Game (USA).gb") == kRomFlagUnlicensed);
    assert(RomView_PathFlags("/sd/GB/UNL/Game.gb") == kRomFlagUnlicensed);
    assert(RomView_PathFlags("/sd/GB/Game (USA) (Unl).gb") == kRomFlagUnlicensed);
    assert(RomView_PathFlags("/sd/GB/Game (Asia, Unlicensed).gb") == kRomFlagUnlicensed);
    assert(RomView_PathFlags("/sd/GB/Unlimited (USA).gb") == 0 && RomView_PathFlags("/sd/GB/Game (Unlimited).gb") == 0);
    assert(RomView_PathFlags("/sd/GB/Unlicensed/Game (J) [T+Eng].gb") == (kRomFlagTranslation | kRomFlagUnlicensed));
    assert(RomView_PathFlags("/sd/GB/Game (T-Rex.gb") == 0 && RomView_PathFlags(NULL) == 0);
    assert(RomView_PathFlags("/sd/GB/Tetris (USA).gb") == 0);
    assert(!strcmp(RomView_FilterName(kRomFilterTranslations), "TRANSLATED") && !strcmp(RomView_FilterName(kRomFilterUnlicensed), "UNLICENSED"));
    assert(!strcmp(RomView_SortName(kRomSortName), "NAME") && !strcmp(RomView_SortName(kRomSortLast), "LAST PLAYED") &&
           !strcmp(RomView_SortName(kRomSortMost), "MOST PLAYED"));
    /* Play records: little endian on disk, keys per sort. */
    const RomPlay_t Play = {.Hash = 0x11223344u, .Count = 3, .Sequence = 0x0a0b0c0du};
    uint8_t Bytes[kRomPlayRecordSize];
    RomView_EncodePlay(&Play, Bytes);
    assert(Bytes[0] == 0x44 && Bytes[3] == 0x11 && Bytes[4] == 3 && Bytes[8] == 0x0d && Bytes[11] == 0x0a);
    RomPlay_t Back; RomView_DecodePlay(Bytes, &Back);
    assert(Back.Hash == Play.Hash && Back.Count == 3 && Back.Sequence == Play.Sequence);
    assert(RomView_PlayKey(&Play, kRomSortLast) == Play.Sequence && RomView_PlayKey(&Play, kRomSortMost) == 3);
    assert(RomView_PlayKey(&Play, kRomSortName) == 0 && RomView_PlayKey(NULL, kRomSortMost) == 0);
    const RomPlay_t Never = {.Hash = 1, .Count = 0, .Sequence = 9};
    assert(RomView_PlayKey(&Never, kRomSortLast) == 0);
    puts("PASS: search words, hash sets, stems, favourites file editing, path flags, play records");
    return 0;
}
