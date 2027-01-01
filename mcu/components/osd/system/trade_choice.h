#pragma once

/* What the trade partner gives (Settings > Wi-Fi & USB > Trade partner). The menu
 * writes it, the partner's task reads it (main/trade_partner.c). Only the way to
 * receive and the safety copy are saved as a setting. */

#include "osd_shared.h"
#include "settings.h"
#include "trade_deal.h"

typedef enum { kTradeGet_Own, kTradeGet_Created, kTradeGet_File, kNumTradeGet } TradeGet_t;

TradeGet_t TradeChoice_How(void);
OSD_Result_t TradeChoice_ApplySetting(SettingValue_t const *const pValue);

/* Rows of the page (settings_table.c). */
const char *TradeChoice_HowValue(void);
const char *TradeChoice_HowHelp(void);
void TradeChoice_HowStep(int Direction);
const char *TradeChoice_MonValue(void);
const char *TradeChoice_MonHelp(void);
const char *TradeChoice_MonBlocked(void);
const char *TradeChoice_SafetyValue(void);
void TradeChoice_SafetyStep(int Direction);
const char *TradeChoice_SafetyBlocked(void);

/* A Pokemon for Created or From file, with its name for the row. It is given once. */
void TradeChoice_Set(TradeGet_t How, const TradeMon_t *Mon, bool AsPlayer, const char *Name);

/* For the partner's task. Safety: also if the menu says My own by now, while the
 * game still shows something else. Given: the one from the last Get is gone. One chosen since stays. */
void TradeChoice_Get(TradeChoice_t *Out);
bool TradeChoice_Safety(void);
void TradeChoice_Given(void);

/* The player's trainer, once a game has shown it. main/trade_partner.c keeps it. */
void TradeChoice_SetTrainer(const TradeTrainer_t *Trainer);
bool TradeChoice_TrainerKnown(void);
