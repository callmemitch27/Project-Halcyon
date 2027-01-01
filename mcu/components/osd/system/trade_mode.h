#pragma once

/* Settings > Wi-Fi & USB > Trade partner: the ESP32 as the other player in
 * Pokemon Crystal's Trade Center (main/trade_partner.c, docs/trade-partner.md).
 * It is never saved: it is off at every power-on. */

#include <stdbool.h>
#include "trade_deal.h"

typedef struct TradeStatus
{
    bool On;                    /* the partner runs, also while it is being turned off */
    bool Ready;                 /* the core's link bridge has answered */
    bool Stopping;              /* turned off, but the game can't be left yet */
    TradeLinkState_t State;
    bool Own;                   /* the game shows the player's own party, or is about to copy it */
    TradeNote_t Note;           /* why the partner has nothing to give, or said no */
    char Message[24];           /* why it stopped, shown while off */
} TradeStatus_t;

typedef struct TradeModeOps
{
    void (*Toggle)(bool On);
    void (*GetStatus)(TradeStatus_t *Status);
    const char *(*Blocked)(void);   /* why it cannot start now, or NULL */
} TradeModeOps_t;

void TradeMode_Register(const TradeModeOps_t *Ops);

/* The row (settings_table.c). Help: what to do now, up to two lines. */
const char *TradeMode_Value(void);
const char *TradeMode_Help(void);
void TradeMode_Step(int Direction);
const char *TradeMode_Blocked(void);
