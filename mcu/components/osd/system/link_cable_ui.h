#pragma once
/* SYSTEM > LINK CABLE: switches the wireless link cable (main/wifi_link.c). */
#include "osd_shared.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool On;            /* the link task runs (Wi-Fi on) */
    bool Router;        /* joined the saved Wi-Fi network */
    bool Port;          /* the FPGA answered: this core has the link bridge */
    bool Linked;        /* a partner answers */
    char Partner[16];   /* partner address */
    char Message[32];   /* why it is off, or what it waits for */
    uint32_t Exchanges; /* bytes exchanged with the partner */
} LinkCableStatus;

typedef void (*LinkCableToggle)(bool Enable);
typedef void (*LinkCableGetStatus)(LinkCableStatus *Status);
void LinkCableUI_Register(LinkCableToggle Toggle, LinkCableGetStatus GetStatus);
OSD_Result_t LinkCableUI_Draw(void *Arg);
OSD_Result_t LinkCableUI_OnButton(Button_t Button, ButtonState_t State, void *Arg);
OSD_Result_t LinkCableUI_OnTransition(void *Arg);
/* The text the panel shows for a status (host-tested). */
void LinkCableUI_Lines(const LinkCableStatus *S, const char **Title, const char **Info,
                       const char **Footer);
