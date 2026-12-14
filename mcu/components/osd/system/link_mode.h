#pragma once

/* Settings > Wi-Fi & USB: the wireless link cable (main/wifi_link.c,
 * docs/link-cable.md). The Link mode row saves two choices under one key:
 *   players  2 (like a link cable), 4 as host or 4 joining (the four-player adapter)
 *   by       Direct (ESP-NOW, no router) or Wi-Fi (the saved network)
 * Turning the link on is never saved: it is off at every power-on. */

#include <stdbool.h>
#include <stdint.h>
#include "osd_shared.h"
#include "settings.h"

typedef enum LinkPlayers
{
    kLinkPlayers_Two,
    kLinkPlayers_FourHost,
    kLinkPlayers_FourJoin,
    kNumLinkPlayers,
} LinkPlayers_t;

typedef enum LinkBy
{
    kLinkBy_Direct,
    kLinkBy_Network,
    kNumLinkBy,
} LinkBy_t;

/* What the link is doing, for the menu. */
typedef struct LinkStatus
{
    bool On;            /* the link task runs */
    bool Ready;         /* direct: the radio is up; network: joined the saved one */
    bool Linked;        /* 2 players: a partner answers; 4: at least one other unit is in */
    uint8_t Units;      /* 4 players: units in the game, this one included */
    uint8_t Player;     /* 4 players: this unit's number, 0 while waiting for a seat */
    char Message[24];   /* why it stopped, shown while off */
} LinkStatus_t;

typedef struct LinkModeOps
{
    void (*Toggle)(bool On);
    void (*GetStatus)(LinkStatus_t *Status);
    const char *(*Blocked)(void);   /* why it cannot start now, or NULL */
} LinkModeOps_t;

void LinkMode_Register(const LinkModeOps_t *Ops);
LinkPlayers_t LinkMode_Players(void);
LinkBy_t LinkMode_By(void);
OSD_Result_t LinkMode_ApplySetting(SettingValue_t const *const pValue);

/* The two rows (settings_table.c). Step: +1 next, -1 previous. */
const char *LinkMode_CableValue(void);
void LinkMode_CableStep(int Direction);
const char *LinkMode_CableBlocked(void);
/* Link players: 2, 4 as host or 4 joining. Link through: Direct or Wi-Fi. Help: what the
 * value it has means, up to two lines of 26 characters. */
const char *LinkMode_PlayersValue(void);
void LinkMode_PlayersStep(int Direction);
const char *LinkMode_PlayersHelp(void);
const char *LinkMode_ByValue(void);
void LinkMode_ByStep(int Direction);
const char *LinkMode_ByHelp(void);
const char *LinkMode_ChoiceBlocked(void);
/* The text of the Link cable row for a status (host-tested). */
const char *LinkMode_StatusText(const LinkStatus_t *Status, LinkPlayers_t Players, char *Buf, unsigned Len);
