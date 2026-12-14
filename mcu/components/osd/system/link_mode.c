#include "link_mode.h"

#include <stdio.h>
#include <string.h>

static const LinkModeOps_t *Ops;
static LinkPlayers_t Players;
static LinkBy_t By;

void LinkMode_Register(const LinkModeOps_t *O) { Ops = O; }
LinkPlayers_t LinkMode_Players(void) { return Players; }
LinkBy_t LinkMode_By(void) { return By; }

static void Save(void) { (void)Settings_Update(kSettingKey_LinkMode, (uint8_t)(Players | (By << 2))); }

OSD_Result_t LinkMode_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL) return kOSD_Result_Err_NullDataPtr;
    if (pValue->eType != kSettingDataType_U8) return kOSD_Result_Err_UnexpectedSettingDataType;
    Players = (pValue->U8 & 3u) < kNumLinkPlayers ? (LinkPlayers_t)(pValue->U8 & 3u) : kLinkPlayers_Two;
    By = (pValue->U8 >> 2) & 1u ? kLinkBy_Network : kLinkBy_Direct;
    return kOSD_Result_Ok;
}

static LinkStatus_t Now(void)
{
    LinkStatus_t S = {0};
    if (Ops && Ops->GetStatus) Ops->GetStatus(&S);
    return S;
}

const char *LinkMode_StatusText(const LinkStatus_t *S, LinkPlayers_t P, char *Buf, unsigned Len)
{
    if (!S->On) return S->Message[0] ? S->Message : "Off";
    if (!S->Ready) return "Starting";
    if (P == kLinkPlayers_Two) return S->Linked ? "Linked" : "Looking";
    if (P == kLinkPlayers_FourJoin)
    {
        if (!S->Player) return "Looking";
        snprintf(Buf, Len, "Player %u", (unsigned)S->Player);
        return Buf;
    }
    if (S->Units < 2) return "Waiting";
    snprintf(Buf, Len, "%u players", (unsigned)S->Units);
    return Buf;
}

const char *LinkMode_CableValue(void)
{
    static char Buf[16];
    const LinkStatus_t S = Now();
    return LinkMode_StatusText(&S, Players, Buf, sizeof(Buf));
}

const char *LinkMode_CableBlocked(void)
{
    if (Now().On) return NULL;      /* it can always be turned off */
    return Ops && Ops->Blocked ? Ops->Blocked() : "Not in this build.";
}

void LinkMode_CableStep(int Direction)
{
    (void)Direction;
    if (Ops && Ops->Toggle) Ops->Toggle(!Now().On);
}

const char *LinkMode_ChoiceBlocked(void) { return Now().On ? "Turn the link cable\noff first." : NULL; }

const char *LinkMode_PlayersValue(void)
{
    static const char *const Names[kNumLinkPlayers] = {"2", "4: host", "4: join"};
    return Names[Players % kNumLinkPlayers];
}
const char *LinkMode_PlayersHelp(void)
{
    static const char *const Help[kNumLinkPlayers] = {
        "Two Chromatics, like a\nlink cable. Both pick 2.",
        "4-player games. Only one\nChromatic hosts.",
        "4-player games. The others\njoin the one hosting.",
    };
    return Help[Players % kNumLinkPlayers];
}
void LinkMode_PlayersStep(int Direction)
{
    Players = (LinkPlayers_t)((Players + (Direction < 0 ? kNumLinkPlayers - 1 : 1)) % kNumLinkPlayers);
    Save();
}
const char *LinkMode_ByValue(void) { return By == kLinkBy_Network ? "Wi-Fi" : "Direct"; }
const char *LinkMode_ByHelp(void)
{
    return By == kLinkBy_Network ? "Over your Wi-Fi network.\nAll on the same one." : "Straight to each other, no\nrouter. All pick Direct.";
}
void LinkMode_ByStep(int Direction)
{
    (void)Direction;
    By = By == kLinkBy_Network ? kLinkBy_Direct : kLinkBy_Network;
    Save();
}
