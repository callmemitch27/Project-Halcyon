/* main.c: the trade harness on the command line.
 *   trade_harness ROM SAVE [scenario ...]
 *   trade_harness --stand-in ROM [scenario ...]      (test_game/, no real game)
 * The ROM and the save are opened for reading only; nothing is written.
 * Released under the GNU General Public License v3.0. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pilot.h"
#include "run.h"
#include "stand_in.h"

static void Say(const char *line) { printf("%s%s", line, line[0] && line[strlen(line) - 1] == '\n' ? "" : "\n"); fflush(stdout); }

static uint8_t *Load(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "Can not open %s\n", path); exit(2); }
    uint8_t *d = calloc(1, 8u << 20);
    *len = d ? fread(d, 1, 8u << 20, f) : 0;
    fclose(f);
    return d;
}

int main(int argc, char **argv)
{
    const bool stand_in = argc > 1 && strcmp(argv[1], "--stand-in") == 0;
    if (argc < 3) { fprintf(stderr, "usage: trade_harness ROM SAVE [scenario ...]\n"); return 2; }
    static uint8_t save[kEmu_SaveLen];
    size_t rom_len, save_len;
    uint8_t *rom = Load(argv[stand_in ? 2 : 1], &rom_len);
    if (stand_in)
    {
        const char *fault = getenv("STAND_IN_FAULT");
        StandIn_Save(save, fault ? (uint8_t)atoi(fault) : 0);
    }
    else
    {
        const char *game = Run_KnownRom(rom, rom_len);
        if (!game) { fprintf(stderr, "This ROM is not an unchanged English Pokemon Crystal 1.0 or 1.1.\n"); return 2; }
        uint8_t *file = Load(argv[2], &save_len);
        if (save_len < kEmu_SaveLen) { fprintf(stderr, "The save is too small.\n"); return 2; }
        memcpy(save, file, kEmu_SaveLen);
        free(file);
        Say(game);
    }
    const char *problem = Save_Problem(save);
    if (problem) { fprintf(stderr, "%s\n", problem); return 2; }
    int failed = 0;
    for (int s = 0; s < Run_Count(); s++)
    {
        bool wanted = argc == 3;
        for (int i = 3; i < argc; i++) if (atoi(argv[i]) == s + 1) wanted = true;
        if (!wanted) continue;
        const bool ok = Run_Scenario(s, rom, rom_len, save, Say);
        printf("%s  %d. %s\n", ok ? "PASS" : "FAIL", s + 1, Run_Name(s));
        fflush(stdout);
        if (!ok) failed++;
    }
    free(rom);
    return failed ? 1 : 0;
}
