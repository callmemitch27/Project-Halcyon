#include "quick_sheet_ui.h"
#include "native_state_ui.h"
#include "fast_forward_ui.h"
#include "rom_browser_ui.h"
#include "menu_theme.h"
#include <stdio.h>
#include <string.h>

LV_FONT_DECLARE(chromatic_banner);

enum { kRowResume, kRowFast, kRowSave, kRowLoad, kRowGames, kRowCheats, kRowMenu, kRowQuit, kRows,
       kPanelX = 14, kPanelY = 24, kPanelW = 132, kPanelH = 118, kRowY = 16, kRowH = 10 };

static struct {
    lv_obj_t *Panel, *Title, *List, *Bar, *Status, *Footer;
    bool Open, ConfirmQuit, Acted;   /* Acted: a save or load was asked here */
    unsigned Choice, Slot, SaveSlot;   /* Slot: load 1, 2, A. SaveSlot: 1, 2. */
    char Game[64];
    QuickSheetRequest_t Request;
} Q;

static void Delete(void) { if (Q.Panel) lv_obj_del(Q.Panel); Q.Panel = NULL; }
bool QuickSheetUI_IsOpen(void) { return Q.Open; }
void QuickSheetUI_Close(void) { Delete(); Q.Open = false; Q.ConfirmQuit = false; }
bool QuickSheetUI_OpenIfPlaying(void) {
    if (!RomBrowserUI_RunningGame(Q.Game, sizeof(Q.Game))) return false;
    Delete(); Q.Open = true; Q.Choice = kRowResume; Q.ConfirmQuit = false; Q.Slot = 0; Q.SaveSlot = 0; Q.Acted = false;
    Q.Request = kQuickSheetRequestNone;
    return true;
}
QuickSheetRequest_t QuickSheetUI_TakeRequest(void) {
    const QuickSheetRequest_t R = Q.Request; Q.Request = kQuickSheetRequestNone; return R;
}

static bool Busy(const NativeStateView *S) { return S->Phase >= kStateUIWaiting && S->Phase <= kStateUILoading; }
static bool States(const NativeStateView *S) { return S->Available && S->Supported; }
static bool SlotSaved(const NativeStateView *S, unsigned N) { return N >= 1 && N <= kNativeStateSlots && ((S->ValidMask >> (N - 1)) & 1); }
static bool Enabled(const NativeStateView *S, unsigned Row) {
    if (Row == kRowSave) return States(S);
    if (Row == kRowLoad) return States(S) && SlotSaved(S, Q.Slot);
    if (Row == kRowQuit) return RomBrowserUI_CanQuit();
    if (Row == kRowFast) return FastForwardUI_Available();
    return true;
}

static lv_obj_t *Label(int Y, bool Large) {
    lv_obj_t *L = lv_label_create(Q.Panel);
    lv_obj_add_style(L, Large ? OSD_GetStyleTextWhite_L() : OSD_GetStyleTextWhite(), 0);
    lv_obj_set_pos(L, 0, Y); lv_obj_set_width(L, kPanelW);
    lv_label_set_long_mode(L, LV_LABEL_LONG_CLIP);
    return L;
}
static void Create(lv_obj_t *Screen) {
    Q.Panel = lv_obj_create(Screen); lv_obj_remove_style_all(Q.Panel);
    lv_obj_clear_flag(Q.Panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(Q.Panel, kPanelX, kPanelY); lv_obj_set_size(Q.Panel, kPanelW, kPanelH);
    lv_obj_set_style_bg_color(Q.Panel, MenuTheme_Panel(), 0); lv_obj_set_style_bg_opa(Q.Panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(Q.Panel, 1, 0); lv_obj_set_style_border_color(Q.Panel, MenuTheme_AccentHex(kMenuAccent_Games), 0);
    Q.Title = Label(0, false);
    lv_obj_set_height(Q.Title, 13);
    lv_obj_set_style_bg_color(Q.Title, MenuTheme_AccentHex(kMenuAccent_Games), 0); lv_obj_set_style_bg_opa(Q.Title, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(Q.Title, lv_color_black(), 0);
    lv_obj_set_style_text_font(Q.Title, &chromatic_banner, 0);
    lv_obj_set_style_text_letter_space(Q.Title, -1, 0);
    lv_obj_set_style_pad_left(Q.Title, 4, 0); lv_obj_set_style_pad_right(Q.Title, 4, 0); lv_obj_set_style_pad_top(Q.Title, 3, 0);
    lv_obj_set_style_anim_speed(Q.Title, 24, 0);
    lv_label_set_long_mode(Q.Title, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_label_set_text(Q.Title, Q.Game);
    /* Two labels draw the rows: one multi-line label for the rows not chosen
     * and a bar for the chosen one. A label per row ran LVGL's 32 KB heap out
     * once the full menu is up underneath. */
    Q.List = Label(kRowY + 1, false);
    lv_obj_set_x(Q.List, 8); lv_obj_set_width(Q.List, kPanelW - 14);
    lv_obj_set_style_text_font(Q.List, &chromatic_banner, 0);
    lv_obj_set_style_text_letter_space(Q.List, -1, 0);
    lv_obj_set_style_text_line_space(Q.List, kRowH - 8, 0);   /* 8 px font, one row per kRowH */
    lv_label_set_recolor(Q.List, true);
    /* The games list's bold font, on a bar like its selection. */
    Q.Bar = Label(kRowY, false);
    lv_obj_set_pos(Q.Bar, 3, kRowY); lv_obj_set_size(Q.Bar, kPanelW - 6, kRowH);
    lv_obj_set_style_text_font(Q.Bar, &chromatic_banner, 0);
    lv_obj_set_style_text_letter_space(Q.Bar, -1, 0);
    lv_obj_set_style_pad_left(Q.Bar, 5, 0); lv_obj_set_style_pad_top(Q.Bar, 1, 0);
    lv_obj_set_style_bg_color(Q.Bar, MenuTheme_Selected(MenuTheme_AccentHex(kMenuAccent_Games)), 0); lv_obj_set_style_bg_opa(Q.Bar, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(Q.Bar, lv_color_black(), 0);
    Q.Status = Label(kRowY + kRows * kRowH + 3, false);
    lv_obj_set_style_pad_left(Q.Status, 4, 0);
    Q.Footer = Label(kPanelH - 9, false);
    lv_obj_set_style_text_align(Q.Footer, LV_TEXT_ALIGN_CENTER, 0);
}

static void SetText(lv_obj_t *L, const char *Text) { if (strcmp(lv_label_get_text(L), Text)) lv_label_set_text(L, Text); }

void QuickSheetUI_Draw(lv_obj_t *Screen) {
    if (!Q.Open || !Screen) return;
    NativeStateView S; NativeStateUI_ReadView(&S);
    if (!Q.SaveSlot) Q.SaveSlot = S.Slot >= 1 && S.Slot < kNativeStateAutoSlot ? S.Slot : 1;
    /* Load starts on slot A when it holds a state (where you last left off). */
    if (!Q.Slot) Q.Slot = SlotSaved(&S, kNativeStateAutoSlot) ? kNativeStateAutoSlot : Q.SaveSlot;
    if (!Q.Panel) {
        Create(Screen);
        /* LVGL's pool is shared with the library screen underneath: log what is left. */
        lv_mem_monitor_t Mem; lv_mem_monitor(&Mem);
        printf("QUICK_SHEET open lvgl_free=%u biggest=%u\n", (unsigned)Mem.free_size, (unsigned)Mem.free_biggest_size);
    }
    lv_obj_move_foreground(Q.Panel);
    char Text[48], List[kRows * 48];
    size_t Used = 0; List[0] = 0;
    for (unsigned I = 0; I < kRows; ++I) {
        const bool Selected = I == Q.Choice, On = Enabled(&S, I);
        /* The chosen row is black on the accent bar; elsewhere the slot number is
         * gold and a row that can't be used is grey (recolour doesn't nest). */
        const char *Slot = Selected ? "" : "#ffcd48 ";
        const char *End = Selected ? "" : "#";
        switch (I) {
            case kRowResume: snprintf(Text, sizeof(Text), "RESUME"); break;
            case kRowFast: snprintf(Text, sizeof(Text), "2X SPEED  %s%s%s", On ? Slot : "", FastForwardUI_IsOn() ? "ON" : "OFF", On ? End : ""); break;
            case kRowSave: snprintf(Text, sizeof(Text), "SAVE STATE  %s%u%s", On ? Slot : "", Q.SaveSlot, On ? End : ""); break;
            case kRowLoad: snprintf(Text, sizeof(Text), "LOAD STATE  %s%c%s", On ? Slot : "", NativeStateSlotName(Q.Slot), On ? End : ""); break;
            case kRowGames: snprintf(Text, sizeof(Text), "ALL GAMES"); break;
            case kRowCheats: snprintf(Text, sizeof(Text), "CHEATS"); break;
            case kRowMenu: snprintf(Text, sizeof(Text), "FULL MENU"); break;
            default: snprintf(Text, sizeof(Text), "%s", Q.ConfirmQuit ? "QUIT? A: YES" : "QUIT GAME"); break;
        }
        if (Selected) {
            SetText(Q.Bar, Text);
            lv_obj_set_y(Q.Bar, kRowY + I * kRowH);
        }
        Used += snprintf(List + Used, sizeof(List) - Used, "%s%s%s%s", I ? "\n" : "",
                         Selected ? "" : On ? "" : "#777777 ", Selected ? "" : Text, Selected || On ? "" : "#");
    }
    SetText(Q.List, List);
    const char *Status = NULL;
    /* Results from before this sheet opened (or from a shortcut) are not shown. */
    if (!Q.Acted && !Busy(&S)) S.Phase = kStateUIIdle;
    if (S.Phase == kStateUIWaiting) Status = "WAITING FOR GAME SAVE";
    else if (S.Phase == kStateUISaving) { snprintf(Text, sizeof(Text), "SAVING SLOT %c...", NativeStateSlotName(S.OpSlot)); Status = Text; }
    else if (S.Phase == kStateUILoading) { snprintf(Text, sizeof(Text), "LOADING SLOT %c...", NativeStateSlotName(S.OpSlot)); Status = Text; }
    else if (S.Phase == kStateUISaved) { snprintf(Text, sizeof(Text), "SAVED TO SLOT %c", NativeStateSlotName(S.OpSlot)); Status = Text; }
    else if (S.Phase == kStateUILoaded) { snprintf(Text, sizeof(Text), "LOADED SLOT %c", NativeStateSlotName(S.OpSlot)); Status = Text; }
    else if (S.Phase == kStateUIError) Status = S.Message;
    else if (Q.Choice == kRowSave || Q.Choice == kRowLoad)
        Status = !States(&S) ? (S.Supported ? "STATES UNAVAILABLE" : "NO STATES FOR THIS GAME")
               : Q.Choice == kRowLoad && !SlotSaved(&S, Q.Slot) ? "SLOT IS EMPTY  <>: SLOT" : "<>: CHANGE SLOT";
    else if (Q.Choice == kRowFast) Status = FastForwardUI_Available() ? "2X CLOCK SPEED" : "GAME BOY GAMES ONLY";
    else if (Q.Choice == kRowGames) Status = "THIS GAME SAVES IF YOU SWITCH";
    else if (Q.Choice == kRowCheats) Status = "CHANGES APPLY NEXT START";
    else if (Q.Choice == kRowMenu) Status = "SETTINGS AND ALL TABS";
    else if (Q.Choice == kRowQuit) Status = RomBrowserUI_CanQuit() ? "SAVES THE GAME FIRST" : "SWITCH GAME IN ALL GAMES";
    else Status = "";
    /* Error text can hold a line break: keep it on one line here. */
    char Line[64]; snprintf(Line, sizeof(Line), "%s", Status);
    for (char *P = Line; *P; ++P) if (*P == '\n') *P = ' ';
    SetText(Q.Status, Line);
    SetText(Q.Footer, Busy(&S) ? "PLEASE WAIT" : "A: OK   B: BACK TO GAME");
}

OSD_Result_t QuickSheetUI_OnButton(Button_t Button, ButtonState_t State) {
    if (!Q.Open || State != kButtonState_Pressed) return kOSD_Result_Ok;
    NativeStateView S; NativeStateUI_ReadView(&S);
    if (Busy(&S)) return kOSD_Result_Ok;
    const unsigned Was = Q.Choice;
    switch (Button) {
        /* Back to the game. The sheet stays up until the menu has closed (once
         * the button is released), so the full menu never shows in between. */
        case kButton_B: RomBrowserUI_Resume(); break;
        case kButton_Up: Q.Choice = (Q.Choice + kRows - 1) % kRows; break;
        case kButton_Down: Q.Choice = (Q.Choice + 1) % kRows; break;
        case kButton_Left:
        case kButton_Right:
            if (Q.Choice == kRowFast) FastForwardUI_Set(!FastForwardUI_IsOn());
            else if (Q.Choice == kRowSave) Q.SaveSlot = 3 - Q.SaveSlot;   /* 1 <-> 2 */
            else if (Q.Choice == kRowLoad)
                Q.Slot = Button == kButton_Right ? Q.Slot % kNativeStateSlots + 1 : (Q.Slot + kNativeStateSlots - 2) % kNativeStateSlots + 1;
            break;
        case kButton_A:
            /* Fast forward stays on only for Resume: anything else in the menu ends it. */
            if (Q.Choice != kRowResume && Q.Choice != kRowFast) FastForwardUI_Off();
            switch (Q.Choice) {
                case kRowFast: FastForwardUI_Set(!FastForwardUI_IsOn()); break;
                case kRowResume: RomBrowserUI_Resume(); break;
                case kRowSave: if (Enabled(&S, kRowSave)) Q.Acted = NativeStateUI_Request(false, Q.SaveSlot); break;
                /* A successful load closes the menu by itself (save-state controller). */
                case kRowLoad: if (Enabled(&S, kRowLoad)) Q.Acted = NativeStateUI_Request(true, Q.Slot); break;
                case kRowGames: QuickSheetUI_Close(); Q.Request = kQuickSheetRequestGames; break;
                case kRowCheats: QuickSheetUI_Close(); Q.Request = kQuickSheetRequestCheats; break;
                case kRowMenu: QuickSheetUI_Close(); break;
                default:
                    if (!RomBrowserUI_CanQuit()) break;
                    if (!Q.ConfirmQuit) Q.ConfirmQuit = true;
                    else { QuickSheetUI_Close(); Q.Request = kQuickSheetRequestQuit; }
                    break;
            }
            break;
        default: break;
    }
    if (Q.Choice != Was) Q.ConfirmQuit = false;
    return kOSD_Result_Ok;
}
