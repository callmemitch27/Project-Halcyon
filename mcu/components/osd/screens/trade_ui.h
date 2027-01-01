#pragma once

#include "trade_pk2.h"
#include "ui_nav.h"

/* Trade partner > Pokemon: the creator, or the list of .pk2 files. */
extern const UiScreen_t TradeUI_Pokemon;
/* Below the creator. */
extern const UiScreen_t TradeUI_Species, TradeUI_Moves, TradeUI_Move;

/* The files, read in the background (main/trade_files.c). */
typedef struct {
    uint32_t Hash : 31, Egg : 1;    /* of the file's name */
    uint8_t Species, Level : 7, Given : 1;
    uint8_t Nick[10];               /* as the game writes it, without an end mark when full */
} TradeFile_t;
enum { kTradeFiles_Max = 300 };
typedef struct {
    bool Busy;
    const char *Error;              /* up to two lines */
    const TradeFile_t *Files;
    unsigned Count, Skipped, Picks; /* Picks: how many were read and chosen since Open */
    bool More;                      /* than kTradeFiles_Max */
} TradeFilesView_t;
typedef struct {
    void (*Open)(void), (*Close)(void);
    void (*View)(TradeFilesView_t *Out);    /* Files stays valid until Close */
    void (*Pick)(unsigned Index);           /* ends in TradeChoice_Set */
} TradeFilesOps_t;
void TradeUI_RegisterFiles(const TradeFilesOps_t *Ops);
