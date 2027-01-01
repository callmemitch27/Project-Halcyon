#include "trade_mode.h"
#include "trade_choice.h"

#include <stddef.h>
#include <string.h>

static const TradeModeOps_t *Ops;

void TradeMode_Register(const TradeModeOps_t *O) { Ops = O; }

static TradeStatus_t Now(void)
{
    TradeStatus_t S = {0};
    if (Ops && Ops->GetStatus) Ops->GetStatus(&S);
    return S;
}

/* Shown while the player is at the trade machine or in the room. */
static const struct { const char *Value, *Help; } Notes[] = {
    [kTradeNote_Copied] = {"Copied. Go again.", "Choose Cancel, then use the\ntrade machine again."},
    [kTradeNote_Changed] = {"Go again", "That one has changed. Cancel,\nthen use the machine again."},
    [kTradeNote_CantCopy] = {"Can't read party", "Choose Cancel, then use the\ntrade machine again."},
    [kTradeNote_Choose] = {"Choose first", "Choose a Pokemon below. Then\nCancel and go again."},
    [kTradeNote_Trainer] = {"Go again", "It knows your trainer now.\nCancel and go again."},
    [kTradeNote_Mail] = {"Mail on it", "Take the mail off first. The\nsafety copy can't hold it."},
    [kTradeNote_NoCopy] = {"Not traded", "Couldn't save a copy. Check\nthe SD card."},
};
static bool HasNote(const TradeStatus_t *S)
{
    return S->On && !S->Stopping && S->Ready && S->Note != kTradeNote_None &&
           (S->State == kTradeLink_InRoom || S->State == kTradeLink_Choosing || S->State == kTradeLink_Confirming);
}

const char *TradeMode_Value(void)
{
    static char Message[sizeof(((TradeStatus_t *)0)->Message)];
    const TradeStatus_t S = Now();
    if (!S.On)
    {
        if (!S.Message[0]) return "Off";
        for (size_t I = 0; I < sizeof(Message); ++I) Message[I] = S.Message[I];
        return Message;
    }
    if (S.State == kTradeLink_Finishing) return "Finishing";
    if (S.Stopping) return "Turning off";
    if (!S.Ready) return "Starting";
    if (HasNote(&S)) return Notes[S.Note].Value;
    switch (S.State)
    {
    case kTradeLink_Connected:
    case kTradeLink_Attendant: return "Connected";
    case kTradeLink_InRoom: return "In the room";
    case kTradeLink_LinkCheck:
    case kTradeLink_Exchanging: return "Exchanging";
    case kTradeLink_Choosing:
    case kTradeLink_Confirming: return "Choosing";
    case kTradeLink_Lost: return "Restart game";
    default: return "Waiting";
    }
}

static const char *const Saving = "Don't switch off.\nThe game is going to save.";

const char *TradeMode_Help(void)
{
    const TradeStatus_t S = Now();
    if (!S.On)
    {
        if (!strcmp(S.Message, "No link in core")) return "Update the Game Boy core\nwith Halcyon Installer.";
        if (S.Message[0]) return "Switch the Chromatic off\nand on, then try again.";
        return "Back up your save first.\nThen choose what you receive.";
    }
    if (!S.Ready) return "Looking for the link port.";
    if (HasNote(&S)) return Notes[S.Note].Help;
    switch (S.State)
    {
    case kTradeLink_Connected:
    case kTradeLink_Attendant: return "Let the game save,\nthen go in.";
    case kTradeLink_InRoom: return "Use the trade machine, or\nleave the room to stop.";
    case kTradeLink_LinkCheck:
    case kTradeLink_Exchanging: return "The parties are on their\nway.";
    case kTradeLink_Choosing:
    case kTradeLink_Confirming: return TradeChoice_How() == kTradeGet_Own ? "Pick any Pokemon. The same\none comes back." : "Pick the Pokemon to give\naway.";
    case kTradeLink_Finishing: return Saving;
    case kTradeLink_Lost: return "The link was lost. Your\nsave is safe.";
    default: return "In Pokemon Crystal, trade\nupstairs in a Pokemon Center.";
    }
}

const char *TradeMode_Blocked(void)
{
    const TradeStatus_t S = Now();
    if (S.On)
    {
        if (!S.Stopping) return NULL;       /* it can always be turned off */
        return S.State == kTradeLink_Finishing ? Saving : "The game waits for it.\nChoose Cancel there.";
    }
    return Ops && Ops->Blocked ? Ops->Blocked() : "Not in this build.";
}

void TradeMode_Step(int Direction)
{
    (void)Direction;
    if (Ops && Ops->Toggle) Ops->Toggle(!Now().On);
}
