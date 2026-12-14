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

/* The six modes in the order A goes through them: players, then direct before Wi-Fi. */
enum { kNumModes = kNumLinkPlayers * kNumLinkBy };
const char *LinkMode_ModeValue(void)
{
    static const char *const Names[kNumModes] = {"2, direct", "2, Wi-Fi", "Host, direct", "Host, Wi-Fi",
                                                 "Join, direct", "Join, Wi-Fi"};
    return Names[(Players * kNumLinkBy + By) % kNumModes];
}
void LinkMode_ModeStep(int Direction)
{
    const unsigned Mode = (Players * kNumLinkBy + By + (Direction < 0 ? kNumModes - 1 : 1)) % kNumModes;
    Players = (LinkPlayers_t)(Mode / kNumLinkBy);
    By = (LinkBy_t)(Mode % kNumLinkBy);
    Save();
}
