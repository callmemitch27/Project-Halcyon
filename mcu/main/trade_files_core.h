#pragma once
/* The part of trade_files.c that only needs files: host-tested
 * (tests/host/trade_files_test.c). Dir is the TRADES folder. */
#include <stdbool.h>
#include <stdio.h>
#include "trade_pk2.h"
#include "trade_ui.h"

/* Adds what can be used, by number, then level. Returns false if Dir can't be read
 * although it is there. Stop is asked between files. */
typedef struct { TradeFile_t *Files; unsigned Room, Count, Skipped; bool More; } TradeFileList_t;
bool TradeFilesCore_Scan(const char *Dir, TradeFileList_t *List, bool (*Stop)(void *), void *Ctx);
bool TradeFilesCore_Load(const char *Dir, const TradeFile_t *File, TradeMon_t *Out);
/* Makes the folders. Tune is called on the file when it has been opened, or NULL. */
bool TradeFilesCore_Save(const char *Dir, const TradeMon_t *Mon, void (*Tune)(FILE *));
