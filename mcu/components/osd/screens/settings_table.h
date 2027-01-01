#pragma once

#include "ui_nav.h"

#include <stdbool.h>
#include <stdint.h>

/* Every setting in the menu: what it is called, what it shows and how it changes.
 * The files behind them keep their own storage. */
typedef struct SettingItem {
    const char *Name, *Help;                 /* Help: up to two lines, under the list */
    const char *(*Value)(void);
    void (*Step)(int Direction);             /* +1 next, -1 previous; saves it */
    unsigned (*Level)(unsigned *Max);        /* shown as a bar instead of Value */
    const char *(*Blocked)(void);            /* why it cannot change now, or NULL */
    const UiScreen_t *Opens;                 /* a screen instead of Step */
    const char *(*HelpNow)(void);            /* instead of Help: for the value it has now */
} SettingItem_t;

typedef struct SettingPage {
    const char *Name;
    uint32_t StockAccent;
    const SettingItem_t *Items;
    unsigned Count;
    const char *(*Value)(void);
    const UiScreen_t *Opens;                 /* a screen instead of Items */
    bool Glass;                              /* the running game shows through */
    const char *Title;                       /* when Name is too long for the title bar */
} SettingPage_t;

extern const SettingPage_t SettingPages[];
extern const SettingPage_t LinkCablePage;   /* opened from Wi-Fi & USB > Link cable */
extern const SettingPage_t TradePartnerPage; /* and > Trade partner */
extern const unsigned SettingPageCount;
