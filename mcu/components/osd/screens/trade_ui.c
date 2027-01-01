#include "trade_ui.h"

#include "button.h"
#include "esp_timer.h"
#include "menu_theme.h"
#include "rom_browser_scroll.h"
#include "trade_choice.h"
#ifdef TRADE_HAS_DATA
#include "trade_make.h"
#endif

#include <stdio.h>
#include <string.h>

static uint32_t NowMs(void) { return (uint32_t)((uint64_t)esp_timer_get_time() / 1000u); }

/* ---- A long list: held Up and Down get faster, Left and Right move a page ---- */
typedef struct { UiList_t List; RomBrowserScroll_t Scroll; unsigned Pressed; } Long_t;
static unsigned Held(uint16_t Less, uint16_t More)
{
    const uint16_t Bits = Button_GetHeldBits();
    return (Bits & Less ? kScrollUp : 0) | (Bits & More ? kScrollDown : 0);
}
static void LongOpen(Long_t *L, unsigned Selected)
{
    UiList_Select(&L->List, Selected);
    RomBrowserScroll_Reset(&L->Scroll, Held(kButtonBits_Up, kButtonBits_Down));
    L->Pressed = 0;
}
static void LongTick(Long_t *L, unsigned Count)
{
    const RomBrowserScrollStep_t Step = RomBrowserScroll_Update(&L->Scroll, NowMs(), Held(kButtonBits_Up, kButtonBits_Down), L->Pressed);
    L->Pressed = 0;
    if (!Step.Steps || !Count) return;
    int Next = (int)L->List.Selected + Step.Steps;
    if (Next < 0) Next = Step.Wrap ? (int)Count - 1 : 0;
    if (Next >= (int)Count) Next = Step.Wrap ? 0 : (int)Count - 1;
    if (Next != (int)L->List.Selected) UiList_Select(&L->List, (unsigned)Next);
}
static bool LongButton(Long_t *L, Button_t B, unsigned Count)
{
    if (B == kButton_Up || B == kButton_Down) { L->Pressed |= B == kButton_Up ? kScrollUp : kScrollDown; return true; }
    if ((B != kButton_Left && B != kButton_Right) || !Count) return false;
    const unsigned At = L->List.Selected;
    UiList_Select(&L->List, B == kButton_Left ? (At < kUiRows ? 0 : At - kUiRows) : At + kUiRows >= Count ? Count - 1 : At + kUiRows);
    return true;
}

#ifdef TRADE_HAS_DATA
static void LongPaint(UiPaint_t *P, const Long_t *L, const char *Title, unsigned Count, UiRowFn_t Row, const char *Verb)
{
    const UiHint_t Hints[] = {{"A", Verb}, {"B", "Back"}};
    UiPaint_Title(P, Title, false);
    UiPaint_List(P, kUiListY, kUiRowH, kUiRows, Count, L->List.Selected, L->List.SinceMs, Row);
    UiPaint_Hints(P, Hints, 2);
}

/* ---- The creator ---- */
enum { kRow_Pokemon, kRow_Level, kRow_Item, kRow_Shiny, kRow_Stats, kRow_Trainer, kRow_Moves, kNumRows, kMakeRowH = 12 };
static const struct { uint8_t Id; const char *Name; } Items[] = {{0, "None"}, {0x70, "Everstone"}, {0x52, "King's Rock"}, {0x8F, "Metal Coat"}, {0x97, "Dragon Scale"}, {0xAC, "Up-Grade"}};
static struct {
    TradeRecipe_t R;            /* species 0: nothing chosen yet */
    bool AsPlayer;
    unsigned Item, Slot;
    UiList_t Rows, Slots;
    RomBrowserScroll_t Level;   /* Left and Right held on the level */
    unsigned LevelPressed;
    Long_t Species, Moves;
    TradeMove_t Choices[kTradeMake_MaxChoices];
    unsigned Count, None;       /* None: 1 if the slot may be left empty, as the first row */
} M = {.R = {.level = 25}};

static void SetLevel(int Level)
{
    const int Least = (int)TradeMake_MinLevel(M.R.species);
    const uint8_t Next = (uint8_t)(Level < Least ? Least : Level > 100 ? 100 : Level);
    if (Next == M.R.level && (M.R.moves[0] | M.R.moves[1] | M.R.moves[2] | M.R.moves[3])) return;
    M.R.level = Next;
    TradeMake_DefaultMoves(M.R.species, Next, M.R.moves);
}
static void SetSpecies(uint8_t Species)
{
    if (Species == M.R.species) return;
    M.R.species = Species;
    memset(M.R.moves, 0, sizeof(M.R.moves));
    SetLevel(M.R.level);
}

static void LevelReset(void) { RomBrowserScroll_Reset(&M.Level, Held(kButtonBits_Left, kButtonBits_Right)); M.LevelPressed = 0; }
static void MakeOpen(void) { UiList_Select(&M.Rows, 0); LevelReset(); }
/* Left in any way: this is the choice now, also if it was given before. */
static void MakeClose(void)
{
    TradeMon_t Mon;
    char Name[kTradeMake_NameSize];
    if (!M.R.species) return;
    M.R.item = Items[M.Item].Id;
    const uint32_t Random = (NowMs() + 1u) * 2654435761u;
    if (!TradeMake_Build(&M.R, Random >> 8, &Mon)) return;
    TradeMake_Name(M.R.species, Name);
    TradeChoice_Set(kTradeGet_Created, &Mon, M.AsPlayer, Name);
}
static void MakeTick(void)
{
    if (M.Rows.Selected != kRow_Level || !M.R.species) return;
    const RomBrowserScrollStep_t Step = RomBrowserScroll_Update(&M.Level, NowMs(), Held(kButtonBits_Left, kButtonBits_Right), M.LevelPressed);
    M.LevelPressed = 0;
    if (Step.Steps) SetLevel(M.R.level + Step.Steps);
}

static void MakeRow(unsigned I, UiRow_t *Row)
{
    static const char *const Names[] = {"Pokemon", "Level", "Item", "Shiny", "Stats", "Trainer", "Moves"}, *const Stats[] = {"Average", "Random", "Best"};
    static char Text[kNumRows][kTradeMake_NameSize];
    unsigned Moves = 0;
    *Row = (UiRow_t){.Name = Names[I], .Value = Text[I], .Disabled = I != kRow_Pokemon && !M.R.species, .Arrow = I == kRow_Pokemon || I == kRow_Moves};
    switch (I)
    {
    case kRow_Pokemon: if (M.R.species) TradeMake_Name(M.R.species, Text[I]); else Row->Value = "Choose"; break;
    case kRow_Level: snprintf(Text[I], sizeof(Text[I]), "%u", M.R.level); break;
    case kRow_Item: Row->Value = Items[M.Item].Name; break;
    case kRow_Shiny: Row->Value = M.R.shiny ? "Yes" : "No"; break;
    case kRow_Stats: Row->Value = Stats[M.R.stats]; break;
    case kRow_Trainer:
        Row->Value = M.AsPlayer ? "You" : "Halcyon";
        Row->Disabled |= !TradeChoice_TrainerKnown();
        break;
    default:
        for (int K = 0; K < 4; K++) Moves += M.R.moves[K] != 0;
        snprintf(Text[I], sizeof(Text[I]), "%u", Moves);
        break;
    }
}
static const char *MakeNote(void)
{
    static char Text[48];
    if (!M.R.species) return "Choose a Pokemon first.";
    if ((M.Rows.Selected == kRow_Pokemon || M.Rows.Selected == kRow_Item) && TradeMake_BecomesOnTrade(M.R.species, Items[M.Item].Id))
        return "Evolves when received. Give\nit an Everstone to stop that.";
    switch (M.Rows.Selected)
    {
    case kRow_Pokemon: return "You get this one.";
    case kRow_Level: snprintf(Text, sizeof(Text), "From %u to 100 for this one.", TradeMake_MinLevel(M.R.species)); return Text;
    case kRow_Item: return "It holds this when you get it.";
    case kRow_Shiny: return "Other colours, and stats\nthat go with them.";
    case kRow_Stats: return M.R.shiny ? "A shiny one can't have the\nbest stats." : "What it was born with.";
    case kRow_Trainer:
        if (!TradeChoice_TrainerKnown()) return "Use the trade console once\nfirst.";
        return M.AsPlayer ? "It always obeys you." : "It may not obey you without\nenough badges.";
    default: return "Only moves it can really\nhave together.";
    }
}
static void MakePaint(UiPaint_t *P)
{
    const bool Opens = M.Rows.Selected == kRow_Pokemon || M.Rows.Selected == kRow_Moves;
    const UiHint_t Hints[] = {{M.Rows.Selected == kRow_Level ? "<>" : "A", Opens ? "Open" : "Change"}, {"B", "Done"}};
    UiPaint_Title(P, "Create", false);
    UiPaint_List(P, kUiListY, kMakeRowH, kNumRows, kNumRows, M.Rows.Selected, M.Rows.SinceMs, MakeRow);
    UiPaint_Note(P, kUiListY + kNumRows * kMakeRowH + 4, MakeNote());
    UiPaint_Hints(P, Hints, 2);
}
static bool MakeButton(Button_t B)
{
    const int Way = B == kButton_Left ? -1 : 1;
    if (UiList_Move(&M.Rows, B, kNumRows)) { LevelReset(); return true; }
    if (B != kButton_A && B != kButton_Left && B != kButton_Right) return false;
    if (M.Rows.Selected == kRow_Pokemon) { if (B == kButton_A) UiNav_Push(&TradeUI_Species); return true; }
    if (!M.R.species) return true;
    switch (M.Rows.Selected)
    {
    case kRow_Level: if (B != kButton_A) M.LevelPressed |= Way < 0 ? kScrollUp : kScrollDown; break;
    case kRow_Item: M.Item = (M.Item + (unsigned)((int)(sizeof(Items) / sizeof(Items[0])) + Way)) % (sizeof(Items) / sizeof(Items[0])); break;
    case kRow_Shiny:
        M.R.shiny = !M.R.shiny;
        if (M.R.shiny && M.R.stats == kTradeStats_Best) M.R.stats = kTradeStats_Average;
        break;
    case kRow_Stats:
        do M.R.stats = (TradeStats_t)(((int)M.R.stats + kNumTradeStats + Way) % kNumTradeStats); while (M.R.shiny && M.R.stats == kTradeStats_Best);
        break;
    case kRow_Trainer: if (TradeChoice_TrainerKnown()) M.AsPlayer = !M.AsPlayer; break;
    default: if (B == kButton_A) UiNav_Push(&TradeUI_Moves); break;
    }
    return true;
}

/* ---- Which Pokemon ---- */
static void SpeciesRow(unsigned I, UiRow_t *Row)
{
    static char Text[6 + kTradeMake_NameSize];
    char Name[kTradeMake_NameSize];
    TradeMake_Name((uint8_t)(I + 1), Name);
    snprintf(Text, sizeof(Text), "#%03u %s", (I + 1) % 1000u, Name);
    *Row = (UiRow_t){.Name = Text};
}
static void SpeciesOpen(void) { LongOpen(&M.Species, M.R.species ? M.R.species - 1u : 0); }
static void SpeciesTick(void) { LongTick(&M.Species, kTrade_Species); }
static void SpeciesPaint(UiPaint_t *P) { LongPaint(P, &M.Species, "Pokemon", kTrade_Species, SpeciesRow, "Choose"); }
static bool SpeciesButton(Button_t B)
{
    if (LongButton(&M.Species, B, kTrade_Species)) return true;
    if (B != kButton_A) return false;
    SetSpecies((uint8_t)(M.Species.List.Selected + 1));
    UiNav_Back();
    return true;
}
const UiScreen_t TradeUI_Species = {.StockAccent = kMenuAccent_System, .Open = SpeciesOpen, .Tick = SpeciesTick, .Paint = SpeciesPaint, .Button = SpeciesButton, .OwnRepeat = true};

/* ---- Its four moves ---- */
static void SlotRow(unsigned I, UiRow_t *Row)
{
    static char Text[3 + kTradeMake_NameSize];
    char Name[kTradeMake_NameSize] = "None";
    if (M.R.moves[I]) TradeMake_MoveName(M.R.moves[I], Name);
    snprintf(Text, sizeof(Text), "%u  %s", (I + 1) % 10u, Name);
    *Row = (UiRow_t){.Name = Text, .Value = "", .Arrow = true};
}
static void SlotsOpen(void) { UiList_Select(&M.Slots, 0); }
static void SlotsPaint(UiPaint_t *P)
{
    static const UiHint_t Hints[] = {{"A", "Change"}, {"B", "Back"}};
    UiPaint_Title(P, "Moves", false);
    UiPaint_List(P, kUiListY, kUiRowH, kUiRows, 4, M.Slots.Selected, M.Slots.SinceMs, SlotRow);
    UiPaint_Note(P, kUiListY + 4 * kUiRowH + 6, "Each list shows what fits\nwith the other three.");
    UiPaint_Hints(P, Hints, 2);
}
static bool SlotsButton(Button_t B)
{
    if (UiList_Move(&M.Slots, B, 4)) return true;
    if (B != kButton_A) return false;
    M.Slot = M.Slots.Selected;
    UiNav_Push(&TradeUI_Move);
    return true;
}
const UiScreen_t TradeUI_Moves = {.StockAccent = kMenuAccent_System, .Open = SlotsOpen, .Paint = SlotsPaint, .Button = SlotsButton};

/* ---- One move ---- */
static void MoveRow(unsigned I, UiRow_t *Row)
{
    static char Name[kTradeMake_NameSize], From[8];
    if (I < M.None) { *Row = (UiRow_t){.Name = "None"}; return; }
    const TradeMove_t *Move = &M.Choices[I - M.None];
    TradeMake_MoveName(Move->move, Name);
    snprintf(From, sizeof(From), "Lv %u", Move->from);
    *Row = (UiRow_t){.Name = Name, .Value = Move->from == kTradeFrom_Tm ? "TM" : Move->from == kTradeFrom_Hm ? "HM" : Move->from == kTradeFrom_Tutor ? "Tutor"
                                          : Move->from == kTradeFrom_Start ? "Start" : From};
}
static void MoveOpen(void)
{
    unsigned At = 0;
    M.Count = TradeMake_Choices(M.R.species, M.R.level, M.R.moves, M.Slot, M.Choices);
    M.None = 0;
    for (unsigned I = 0; I < 4; I++) if (I != M.Slot && M.R.moves[I]) M.None = 1;
    for (unsigned I = 0; I < M.Count; I++) if (M.Choices[I].move == M.R.moves[M.Slot]) At = I + M.None;
    LongOpen(&M.Moves, At);
}
static void MoveTick(void) { LongTick(&M.Moves, M.Count + M.None); }
static void MovePaint(UiPaint_t *P)
{
    char Title[10];
    snprintf(Title, sizeof(Title), "Move %u", (M.Slot + 1) % 10u);
    LongPaint(P, &M.Moves, Title, M.Count + M.None, MoveRow, "Choose");
}
static bool MoveButton(Button_t B)
{
    if (LongButton(&M.Moves, B, M.Count + M.None)) return true;
    if (B != kButton_A || M.Count + M.None == 0) return false;
    const unsigned At = M.Moves.List.Selected;
    M.R.moves[M.Slot] = At < M.None ? 0 : M.Choices[At - M.None].move;
    UiNav_Back();
    return true;
}
const UiScreen_t TradeUI_Move = {.StockAccent = kMenuAccent_System, .Open = MoveOpen, .Tick = MoveTick, .Paint = MovePaint, .Button = MoveButton, .OwnRepeat = true};
#endif

/* ---- The .pk2 files ---- */
static const TradeFilesOps_t *Ops;
static struct { Long_t L; TradeFilesView_t V; } F;
void TradeUI_RegisterFiles(const TradeFilesOps_t *O) { Ops = O; }

static void FilesRead(void)
{
    if (Ops) Ops->View(&F.V);
    else F.V = (TradeFilesView_t){.Error = "Not in this build."};
}
static void FilesOpen(void) { LongOpen(&F.L, 0); if (Ops) Ops->Open(); FilesRead(); }
static void FilesClose(void) { F.V = (TradeFilesView_t){0}; if (Ops) Ops->Close(); }
static void FilesTick(void)
{
    FilesRead();
    if (F.V.Picks) { UiNav_Back(); return; }
    if (!F.V.Busy && !F.V.Error) LongTick(&F.L, F.V.Count);
}
static void FilesRow(unsigned I, UiRow_t *Row)
{
    static char Name[6 + kTradePk2_TextSize], Level[8];
    const TradeFile_t *T = &F.V.Files[I];
    uint8_t Nick[kTrade_NameLen];
    memcpy(Nick, T->Nick, sizeof(T->Nick));
    Nick[sizeof(T->Nick)] = kTrade_NameEnd;
    const int At = snprintf(Name, sizeof(Name), "#%03u ", T->Species);
    if (T->Egg) snprintf(Name + At, sizeof(Name) - (size_t)At, "Egg"); else TradePk2_Text(Nick, Name + At);
    snprintf(Level, sizeof(Level), "Lv %u", T->Level);
    *Row = (UiRow_t){.Name = Name, .Value = Level};
}
static void FilesPaint(UiPaint_t *P)
{
    static const UiHint_t Wait = {NULL, "Please wait"}, Back = {"B", "Back"}, Hints[] = {{"A", "Choose"}, {"B", "Back"}};
    char Text[64];
    UiPaint_Title(P, "Files", false);
    if (F.V.Busy) { UiPaint_Note(P, 30, "Reading the files..."); UiPaint_Hints(P, &Wait, 1); return; }
    if (F.V.Error) { UiPaint_Note(P, 30, F.V.Error); UiPaint_Hints(P, &Back, 1); return; }
    if (!F.V.Count) UiPaint_Note(P, 30, "Put .pk2 files in the folder\nCHROMAGIC/TRADES.");
    else UiPaint_List(P, kUiListY, kUiRowH, 7, F.V.Count, F.L.List.Selected, F.L.List.SinceMs, FilesRow);
    if (F.V.More) snprintf(Text, sizeof(Text), "Only the first %u are shown.", F.V.Count);
    else if (F.V.Skipped) snprintf(Text, sizeof(Text), "%u can't be used.", F.V.Skipped);
    else if (F.V.Count) snprintf(Text, sizeof(Text), "%u of %u", F.L.List.Selected + 1, F.V.Count);
    else Text[0] = '\0';
    if (Text[0]) UiPaint_Note(P, kUiListY + 7 * kUiRowH + 3, Text);
    UiPaint_Hints(P, F.V.Count ? Hints : &Back, F.V.Count ? 2 : 1);
}
static bool FilesButton(Button_t B)
{
    if (B == kButton_B) return false;
    if (F.V.Busy || F.V.Error || !F.V.Count) return true;
    if (!LongButton(&F.L, B, F.V.Count) && B == kButton_A && Ops) Ops->Pick(F.L.List.Selected);
    return true;
}

/* ---- One row opens either ---- */
#ifdef TRADE_HAS_DATA
static const UiScreen_t Make = {.Open = MakeOpen, .Close = MakeClose, .Tick = MakeTick, .Paint = MakePaint, .Button = MakeButton};
#endif
static const UiScreen_t Files = {.Open = FilesOpen, .Close = FilesClose, .Tick = FilesTick, .Paint = FilesPaint, .Button = FilesButton};
static const UiScreen_t *Which = &Files;
static void PokemonOpen(void)
{
#ifdef TRADE_HAS_DATA
    Which = TradeChoice_How() == kTradeGet_Created ? &Make : &Files;
#endif
    Which->Open();
}
static void PokemonClose(void) { Which->Close(); }
static void PokemonTick(void) { Which->Tick(); }
static void PokemonPaint(UiPaint_t *P) { Which->Paint(P); }
static bool PokemonButton(Button_t B) { return Which->Button(B); }
const UiScreen_t TradeUI_Pokemon = {.StockAccent = kMenuAccent_System, .Open = PokemonOpen, .Close = PokemonClose, .Tick = PokemonTick, .Paint = PokemonPaint, .Button = PokemonButton, .OwnRepeat = true};
