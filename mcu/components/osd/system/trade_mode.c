#include "trade_mode.h"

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
        return "Back up your save first.\nYou get a test Ditto.";
    }
    if (!S.Ready) return "Looking for the link port.";
    switch (S.State)
    {
    case kTradeLink_Connected:
    case kTradeLink_Attendant: return "Let the game save,\nthen go in.";
    case kTradeLink_InRoom: return "Use the trade machine, or\nleave the room to stop.";
    case kTradeLink_LinkCheck:
    case kTradeLink_Exchanging: return "The parties are on their\nway.";
    case kTradeLink_Choosing:
    case kTradeLink_Confirming: return "You get a Ditto for the\nPokemon you choose.";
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
