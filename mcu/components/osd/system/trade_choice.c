#include "trade_choice.h"

#include "freertos/FreeRTOS.h"

#include <stdio.h>
#include <string.h>

enum { kNoSafety = 4 };
typedef struct { TradeMon_t Mon; bool Ready, Given, AsPlayer; char Name[16]; uint32_t Version; } Chosen_t;

static portMUX_TYPE Lock = portMUX_INITIALIZER_UNLOCKED;
static uint8_t Setting;                         /* TradeGet_t, and kNoSafety */
static Chosen_t Chosen[kNumTradeGet];           /* [kTradeGet_Own] is not used */
static uint32_t Taken;                          /* the Version the partner has */
static TradeGet_t TakenHow;
static bool Known;

TradeGet_t TradeChoice_How(void) { return (TradeGet_t)(Setting & 3u); }
static void Save(uint8_t Next)
{
    portENTER_CRITICAL(&Lock); Setting = Next; portEXIT_CRITICAL(&Lock);
    (void)Settings_Update(kSettingKey_TradeGet, Next);
}
OSD_Result_t TradeChoice_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL) return kOSD_Result_Err_NullDataPtr;
    if (pValue->eType != kSettingDataType_U8) return kOSD_Result_Err_UnexpectedSettingDataType;
    uint8_t How = pValue->U8 & 3u;
#ifndef TRADE_HAS_DATA
    if (How == kTradeGet_Created) How = kTradeGet_Own;
#endif
    Setting = (uint8_t)((How < kNumTradeGet ? How : kTradeGet_Own) | (pValue->U8 & kNoSafety));
    return kOSD_Result_Ok;
}

/* ---- You receive ---- */
const char *TradeChoice_HowValue(void)
{
    static const char *const Names[] = {"My own", "Created", "From file"};
    return Names[TradeChoice_How()];
}
const char *TradeChoice_HowHelp(void)
{
    static const char *const Help[] = {"The same one comes back,\nevolved if trading does that.", "Make any Pokemon here and\nget it for one of yours.",
                                       "From .pk2 files on the SD\ncard, in CHROMAGIC/TRADES."};
    return Help[TradeChoice_How()];
}
void TradeChoice_HowStep(int Direction)
{
    unsigned How = TradeChoice_How();
    do How = (How + (Direction < 0 ? kNumTradeGet - 1 : 1)) % kNumTradeGet;
#ifdef TRADE_HAS_DATA
    while (0);
#else
    while (How == kTradeGet_Created);
#endif
    Save((uint8_t)(How | (Setting & kNoSafety)));
}

/* ---- Pokemon ---- */
const char *TradeChoice_MonValue(void)
{
    static char Name[sizeof(Chosen[0].Name)];
    const TradeGet_t How = TradeChoice_How();
    if (How == kTradeGet_Own) return "In the game";
    portENTER_CRITICAL(&Lock);
    const bool Ready = Chosen[How].Ready, Given = Chosen[How].Given;
    memcpy(Name, Chosen[How].Name, sizeof(Name));
    portEXIT_CRITICAL(&Lock);
    return Ready ? Name : Given ? "Given" : "Choose";
}
const char *TradeChoice_MonHelp(void)
{
    const Chosen_t *C = &Chosen[TradeChoice_How()];
    if (C->Ready) return "You get it at the next trade,\nonce.";
    if (C->Given) return "You have it. Open this to\nchoose the next one.";
    return "Choose what you get.";
}
const char *TradeChoice_MonBlocked(void) { return TradeChoice_How() == kTradeGet_Own ? "You pick it in the game." : NULL; }

/* ---- Safety copy ---- */
const char *TradeChoice_SafetyValue(void)
{
    return TradeChoice_How() == kTradeGet_Own ? "Not needed" : Setting & kNoSafety ? "Off" : "On";
}
void TradeChoice_SafetyStep(int Direction) { (void)Direction; Save(Setting ^ kNoSafety); }
const char *TradeChoice_SafetyBlocked(void) { return TradeChoice_How() == kTradeGet_Own ? "You get the same one back." : NULL; }

/* ---- The choice ---- */
void TradeChoice_Set(TradeGet_t How, const TradeMon_t *Mon, bool AsPlayer, const char *Name)
{
    portENTER_CRITICAL(&Lock);
    Chosen_t *C = &Chosen[How];
    C->Mon = *Mon;
    C->AsPlayer = AsPlayer;
    C->Ready = true;
    C->Given = false;
    snprintf(C->Name, sizeof(C->Name), "%s", Name);
    C->Version++;
    portEXIT_CRITICAL(&Lock);
}
void TradeChoice_Get(TradeChoice_t *Out)
{
    portENTER_CRITICAL(&Lock);
    const TradeGet_t How = TradeChoice_How();
    const Chosen_t *C = &Chosen[How];
    *Out = (TradeChoice_t){.own = How == kTradeGet_Own, .ready = C->Ready, .as_player = C->AsPlayer, .mon = C->Mon};
    Taken = C->Version;
    TakenHow = How;
    portEXIT_CRITICAL(&Lock);
}
bool TradeChoice_Safety(void)
{
    const uint8_t Now = Setting;
    return !(Now & kNoSafety) || (Now & 3u) == kTradeGet_Own;
}
void TradeChoice_Given(void)
{
    portENTER_CRITICAL(&Lock);
    if (Taken == Chosen[TakenHow].Version) { Chosen[TakenHow].Ready = false; Chosen[TakenHow].Given = true; }
    portEXIT_CRITICAL(&Lock);
}

void TradeChoice_SetTrainer(const TradeTrainer_t *Trainer) { Known = Trainer->known; }
bool TradeChoice_TrainerKnown(void) { return Known; }
