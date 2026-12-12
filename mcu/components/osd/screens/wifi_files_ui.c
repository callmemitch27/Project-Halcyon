#include "wifi_files_ui.h"

#include "menu_theme.h"

#include <stdio.h>
#include <string.h>

enum { kHomeListY = 72, kNetworks = 7, kNetworkNoteY = 118, kKeysNoteY = 112, kPerRow = 10, kNameMax = 32, kPasswordMax = 64 };

static WifiFilesToggle Toggle;
static WifiFilesGetStatus GetStatus;
static bool (*RequestScan)(void), (*Join)(const char *, const char *);
static void (*GetScan)(WifiScanStatus *);

/* Every printable ASCII character, the space included. */
static const char *const kBanks[] = {"0123456789abcdefghijklmnopqrstuvwxyz", "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ", " !\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~"};
enum { kBankSymbols = 2, kBankCount = 3, kFirstLetter = 10 };
static struct {
    enum { kHome, kList, kTyping } Page;
    UiList_t List;
    WifiFilesStatus Status;
    WifiScanStatus Scan;
    bool WantScan, TypingName, Secure;   /* Secure: from the list, so it needs a password */
    unsigned Bank, Key;
    char Name[kNameMax + 1], Typed[kPasswordMax + 1];
    const char *Error;
} W;

void WifiFilesUI_Register(WifiFilesToggle T, WifiFilesGetStatus G) { Toggle = T; GetStatus = G; }
void WifiFilesUI_RegisterNetwork(bool (*S)(void), void (*G)(WifiScanStatus *), bool (*J)(const char *, const char *)) { RequestScan = S; GetScan = G; Join = J; }
static WifiFilesStatus Now(void) { WifiFilesStatus S = {0}; if (GetStatus) GetStatus(&S); return S; }
bool WifiFilesUI_IsBusy(void) { return Now().Busy; }
bool WifiFilesUI_IsConnected(void) { const WifiFilesStatus S = Now(); return S.Ready && S.Network.Connected; }

static void Wipe(void) { memset(W.Typed, 0, sizeof(W.Typed)); memset(W.Name, 0, sizeof(W.Name)); }
static void GoHome(void) { Wipe(); W.Page = kHome; W.WantScan = false; W.Error = NULL; UiList_Select(&W.List, 0); }
static void GoList(void) { Wipe(); W.Page = kList; W.Error = NULL; UiList_Select(&W.List, 0); }
static void ScanNow(void)
{
    GoList();
    W.WantScan = true;
    memset(&W.Scan, 0, sizeof(W.Scan));
    if (!W.Status.Busy && Toggle) Toggle(true);
}
static void Type(bool Name) { memset(W.Typed, 0, sizeof(W.Typed)); W.Page = kTyping; W.TypingName = Name; W.Bank = 0; W.Key = kFirstLetter; W.Error = NULL; }

static void WifiOpen(void)
{
    W.Status = Now();
    /* A name or password typed halfway is still there after the menu was closed. */
    if (W.Page == kTyping && W.Status.Busy && (W.Typed[0] || !W.TypingName)) return;
    GoHome();
}
static void WifiTick(void)
{
    W.Status = Now();
    if (W.Page == kTyping && !W.Status.Busy) GoHome();
    if (W.Page != kList || !W.Status.Ready) return;
    if (W.WantScan && RequestScan) { W.WantScan = false; if (!RequestScan()) W.Error = "Could not scan.\nTry again in a moment."; }
    if (GetScan) GetScan(&W.Scan);
    if (W.List.Selected > W.Scan.Count) UiList_Select(&W.List, 0);
}

/* ---- Pages ---- */
static void Line(UiPaint_t *P, int Y, const char *Name, const char *Value)
{
    UiPaint_Text(P, kUiListX + 4, Y, 60, Name, false, P->Muted);
    UiPaint_Text(P, kUiListX + 60, Y, kUiListW - 64, Value, true, P->Text);
}
static void GetHome(unsigned Index, UiRow_t *Row)
{
    *Row = (UiRow_t){.Name = !Index ? (W.Status.Busy ? "Turn Wi-Fi off" : "Turn Wi-Fi on") : W.Status.Network.Configured && W.Status.Busy ? "Change network" : "Choose a network"};
}
static void PaintHome(UiPaint_t *P)
{
    static const UiHint_t Hints[] = {{"A", "Select"}, {"B", "Back"}};
    const WifiFilesStatus *S = &W.Status;
    char Text[96];
    UiPaint_Title(P, "Wi-Fi", false);
    if (S->Ready && S->Network.Connected) {
        Line(P, 20, "Connected to", "");
        UiPaint_Scroll(P, kUiListX + 4, 31, kUiListW - 8, S->Network.SSID, true, P->Text, P->OpenedMs);
        Line(P, 44, "Address", S->Network.Address);
        Line(P, 56, "Code", S->AccessCode);
        UiPaint_Note(P, 106, "Open the address in a browser\non the same network.");
    } else {
        if (!S->Busy) snprintf(Text, sizeof(Text), "Wi-Fi is off.%s%s", S->Message[0] ? "\n" : "", S->Message);
        else if (!S->Ready) snprintf(Text, sizeof(Text), "%s", S->Message[0] ? S->Message : "Starting...");
        else if (S->Network.Configured) snprintf(Text, sizeof(Text), "Connecting to\n%s", S->Network.SSID);
        else snprintf(Text, sizeof(Text), "No network chosen yet.");
        UiPaint_Note(P, 30, Text);
    }
    UiPaint_Rect(P, kUiListX, kHomeListY - 4, kUiListW, 1, P->Muted);
    UiPaint_List(P, kHomeListY, kUiRowH, 2, 2, W.List.Selected, W.List.SinceMs, GetHome);
    UiPaint_Hints(P, Hints, 2);
}

static void GetNetwork(unsigned Index, UiRow_t *Row)
{
    if (Index == W.Scan.Count) *Row = (UiRow_t){.Name = "Other network..."};
    else *Row = (UiRow_t){.Name = W.Scan.Entries[Index].SSID, .Disabled = !W.Scan.Entries[Index].Supported};
}
static bool Listed(void) { return W.Status.Ready && !W.WantScan && !W.Scan.Busy; }
static const char *ScanFailure(void) { return W.Error ? W.Error : W.Scan.Error[0] ? W.Scan.Error : NULL; }
static bool Usable(void) { return Listed() && !ScanFailure() && (W.List.Selected == W.Scan.Count || W.Scan.Entries[W.List.Selected].Supported); }
static void PaintList(UiPaint_t *P)
{
    UiHint_t H[3];
    unsigned N = 0;
    UiPaint_Title(P, "Networks", false);
    if (!W.Status.Busy || (!W.Status.Ready && W.Status.Message[0])) {
        UiPaint_Note(P, 30, W.Status.Busy ? W.Status.Message : "Wi-Fi is off.");
        if (!W.Status.Busy && W.Status.Message[0]) UiPaint_Note(P, 41, W.Status.Message);
    } else if (!Listed()) UiPaint_Note(P, 30, "Looking for networks...");
    else if (ScanFailure()) {
        char First[64];
        const char *Rest = strchr(ScanFailure(), '\n') ? NULL : UiPaint_Break(ScanFailure(), kUiListW - 8, false, First, sizeof(First));
        UiPaint_Note(P, 30, Rest ? First : ScanFailure());
        if (Rest) UiPaint_Note(P, 41, Rest);
    } else {
        UiPaint_List(P, kUiListY, kUiRowH, kNetworks, W.Scan.Count + 1, W.List.Selected, W.List.SinceMs, GetNetwork);
        if (!Usable()) UiPaint_Note(P, kNetworkNoteY, "Its security is not supported.");
    }
    if (Usable()) H[N++] = (UiHint_t){"A", "Choose"};
    H[N++] = (UiHint_t){"B", "Back"};
    if (!W.Status.Busy || Listed()) H[N++] = (UiHint_t){"Se", "Scan"};
    UiPaint_Hints(P, H, N);
}

static void PaintTyping(UiPaint_t *P)
{
    static const char *const kNext[kBankCount] = {"ABC", "#+=", "abc"};
    const UiHint_t Hints[] = {{"A", "Type"}, {"B", "Del"}, {"Se", kNext[W.Bank]}, {"St", W.TypingName ? "Next" : "Join"}};
    char Text[kPasswordMax + 1];
    const size_t Length = strlen(W.Typed);
    UiPaint_Title(P, W.TypingName ? "Network name" : "Password", false);
    memcpy(Text, W.Typed, sizeof(Text));
    if (!W.TypingName && Length) memset(Text, '*', Length - 1);
    UiPaint_Typed(P, Text);
    for (unsigned I = 0; kBanks[W.Bank][I]; ++I) {
        const char Key[2] = {kBanks[W.Bank][I], '\0'};
        UiPaint_Key(P, kUiKeysX + (int)(I % kPerRow) * kUiKeyW, kUiKeysY + (int)(I / kPerRow) * kUiKeyH, kUiKeyW, Key[0] == ' ' ? "SP" : Key, I == W.Key, P->Text);
    }
    snprintf(Text, sizeof(Text), "For %s", W.Name);
    UiPaint_Note(P, kKeysNoteY, W.Error ? W.Error : W.TypingName ? "The name, as the router has it" : Text);
    UiPaint_Hints(P, Hints, 4);
}
static void WifiPaint(UiPaint_t *P)
{
    if (W.Page == kHome) PaintHome(P);
    else if (W.Page == kList) PaintList(P);
    else PaintTyping(P);
}

/* ---- Buttons ---- */
static bool HomeButtons(Button_t B)
{
    if (B == kButton_Select) ScanNow();
    else if (B == kButton_A && W.List.Selected) ScanNow();
    else if (B == kButton_A) { if (Toggle) Toggle(!W.Status.Busy); }
    else return UiList_Move(&W.List, B, 2);
    return true;
}
static void ListButtons(Button_t B)
{
    if (B == kButton_B) GoHome();
    else if (B == kButton_Select && (!W.Status.Busy || Listed())) ScanNow();
    else if (!Listed() || ScanFailure() || UiList_Move(&W.List, B, W.Scan.Count + 1) || B != kButton_A) return;
    else if (W.List.Selected == W.Scan.Count) Type(true);
    else if (Usable()) {
        const WifiScanEntry *E = &W.Scan.Entries[W.List.Selected];
        snprintf(W.Name, sizeof(W.Name), "%s", E->SSID);
        W.Secure = E->Secure;
        if (E->Secure) Type(false);
        else if (Join && Join(W.Name, "")) GoHome();
        else W.Error = "Could not join.\nTry again.";
    }
}
static void Done(void)
{
    if (W.TypingName) {
        if (!W.Typed[0]) { W.Error = "Type the network's name first."; return; }
        snprintf(W.Name, sizeof(W.Name), "%.*s", kNameMax, W.Typed);
        W.Secure = false;   /* unknown: no password may be right */
        Type(false);
    } else if ((W.Typed[0] || !W.Secure) && Join && Join(W.Name, W.Typed)) GoHome();
    else W.Error = "8 or more characters, please.";
}
static void TypingButtons(Button_t B)
{
    const unsigned Count = (unsigned)strlen(kBanks[W.Bank]), LastRow = (Count - 1) / kPerRow * kPerRow;
    const size_t Length = strlen(W.Typed);
    W.Error = NULL;
    switch (B) {
        case kButton_Select: W.Bank = (W.Bank + 1) % kBankCount; W.Key = W.Bank == kBankSymbols ? 0 : kFirstLetter; break;
        case kButton_Left: W.Key = (W.Key + Count - 1) % Count; break;
        case kButton_Right: W.Key = (W.Key + 1) % Count; break;
        case kButton_Up: W.Key = W.Key >= kPerRow ? W.Key - kPerRow : W.Key + LastRow < Count ? W.Key + LastRow : W.Key + LastRow - kPerRow; break;
        case kButton_Down: W.Key = W.Key + kPerRow < Count ? W.Key + kPerRow : W.Key % kPerRow; break;
        case kButton_B: if (Length) W.Typed[Length - 1] = '\0'; else GoList(); break;
        case kButton_Start: Done(); break;
        case kButton_A:
            if (Length < (W.TypingName ? kNameMax : kPasswordMax)) W.Typed[Length] = kBanks[W.Bank][W.Key];
            else W.Error = "That is the longest it can be.";
            break;
        default: break;
    }
}
static bool WifiButton(Button_t B)
{
    W.Status = Now();
    if (W.Page == kHome) return HomeButtons(B);
    if (W.Page == kList) ListButtons(B);
    else TypingButtons(B);
    return true;
}
const UiScreen_t WifiUI = {.StockAccent = kMenuAccent_System, .Open = WifiOpen, .Tick = WifiTick, .Paint = WifiPaint, .Button = WifiButton};
