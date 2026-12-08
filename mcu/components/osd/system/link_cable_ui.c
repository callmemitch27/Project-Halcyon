#include "link_cable_ui.h"
#include "lvgl.h"
#include <stdio.h>
#include <string.h>

/* SYSTEM > LINK CABLE. One small panel beside the list, like WI-FI: what the
 * link is doing, and A to switch it. Off means the physical link port. */
static LinkCableToggle Toggle;
static LinkCableGetStatus GetStatus;
static lv_obj_t *Panel, *Title, *Info, *Detail, *Footer;

void LinkCableUI_Register(LinkCableToggle T, LinkCableGetStatus G) { Toggle = T; GetStatus = G; }

void LinkCableUI_Lines(const LinkCableStatus *S, const char **T, const char **I, const char **F)
{
    *T = S->On ? "LINK ON" : "LINK OFF";
    *F = S->On ? "A: TURN OFF" : "A: TURN ON";
    if (!S->On) *I = "CABLE PORT";
    else if (!S->Router) *I = "JOINING WI-FI";
    else if (!S->Port) *I = "PLAY GB GAME";
    else if (!S->Linked) *I = "LOOKING...";
    else *I = "LINKED";
}

static lv_obj_t *Label(int Y)
{
    lv_obj_t *L = lv_label_create(Panel);
    lv_obj_add_style(L, OSD_GetStyleTextWhite(), 0);
    lv_obj_set_pos(L, 3, Y);
    lv_obj_set_width(L, 66);
    lv_label_set_long_mode(L, LV_LABEL_LONG_DOT);
    return L;
}

OSD_Result_t LinkCableUI_Draw(void *Arg)
{
    if (!Arg) return kOSD_Result_Err_NullDataPtr;
    LinkCableStatus S = {0};
    if (GetStatus) GetStatus(&S);
    if (!Panel)
    {
        Panel = lv_obj_create(Arg);
        lv_obj_remove_style_all(Panel);
        lv_obj_clear_flag(Panel, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(Panel, 77, 43);
        lv_obj_set_size(Panel, 70, 78);
        lv_obj_set_style_bg_color(Panel, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(Panel, LV_OPA_COVER, 0);
        Title = Label(2);
        Info = Label(18);
        Detail = Label(31);
        /* Messages such as SET UP WI-FI FIRST take two lines. */
        lv_label_set_long_mode(Detail, LV_LABEL_LONG_WRAP);
        lv_obj_set_height(Detail, 36);
        Footer = Label(70);
    }
    /* The enclosing SYSTEM list raises its own labels each frame. */
    lv_obj_move_foreground(Panel);
    const char *T, *I, *F;
    LinkCableUI_Lines(&S, &T, &I, &F);
    lv_label_set_text(Title, T);
    lv_label_set_text(Info, I);
    if (S.On && S.Linked) lv_label_set_text(Detail, S.Partner);
    else lv_label_set_text(Detail, S.Message);
    lv_label_set_text(Footer, F);
    return kOSD_Result_Ok;
}

OSD_Result_t LinkCableUI_OnButton(Button_t B, ButtonState_t State, void *Arg)
{
    (void)Arg;
    if (State != kButtonState_Pressed || B != kButton_A || !Toggle || !GetStatus) return kOSD_Result_Ok;
    LinkCableStatus S = {0};
    GetStatus(&S);
    Toggle(!S.On);
    return kOSD_Result_Ok;
}

OSD_Result_t LinkCableUI_OnTransition(void *Arg)
{
    (void)Arg;
    if (Panel) lv_obj_del(Panel);
    Panel = Title = Info = Detail = Footer = NULL;
    return kOSD_Result_Ok;
}
