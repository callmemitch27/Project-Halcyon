#include "native_state_control.h"
#include "native_state_shortcuts.h"
#include "native_state_ui.h"
#include "virtual_cart.h"
#include "fpga_tx.h"
#include "osd.h"
#include "pc_backup.h"
#include "auto_state.h"
#include "core_switch.h"
#include "last_game.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include <stdio.h>
#include <string.h>
static portMUX_TYPE Lock=portMUX_INITIALIZER_UNLOCKED;
static NativeStateView View;
static NativeShortcutState Keys;
static unsigned Pending, PendingSlot, ShortcutEvent;
static uint32_t Session, PendingSession, ShortcutSession;
static bool AutosWanted;
static bool Wanted, InFlight, FromShortcut, CancelDismiss;
static uint16_t RawButtons=0x200;
static uint32_t DismissAt;
enum { kCloseRetryMs = 300, kCloseTries = 3 };
static bool CloseAsked;
static unsigned CloseTries;
static uint32_t ClosePulse;
static int Setting=-1, SlotSetting=-1;
/* Slot A resume: load slot 3 once this game is running (also after a core
 * switch's restart). AutoOp marks that load, so it does not reopen the menu. */
static char AutoPath[LAST_GAME_PATH_SIZE];
static bool AutoArmed, AutoOp;
static uint32_t AutoSince, AutoActiveSince;
static uint32_t Millis(void) { return (uint32_t)(xTaskGetTickCount()*portTICK_PERIOD_MS); }
static void Read(NativeStateView *Out) { portENTER_CRITICAL(&Lock);*Out=View;Wanted=true;portEXIT_CRITICAL(&Lock); }
static bool SlotValid(unsigned Slot) {
    if(Slot>=1 && Slot<=kNativeStateSlots)return View.ValidMask>>(Slot-1)&1;
    for(unsigned I=0;I<View.AutoCount;++I)if(View.Autos[I].Slot==Slot)return true;
    return false;
}
static void AskAutos(void) { portENTER_CRITICAL(&Lock);AutosWanted=true;View.AutosState=kNativeAutosReading;View.AutoCount=0;portEXIT_CRITICAL(&Lock); }
/* The list of automatic states: a short read of the SD card, tried again while something else holds it. */
static void AutosStep(void) {
    portENTER_CRITICAL(&Lock);const bool Go=AutosWanted && !Pending && !InFlight && Session;const uint32_t For=Session;portEXIT_CRITICAL(&Lock);
    if(!Go)return;
    VirtualCartAutoSave_t List[kAutoHistoryMax];unsigned Count=0;
    const esp_err_t R=VirtualCart_AutoSaves(List,&Count,For);
    if(R==ESP_ERR_NOT_FINISHED)return;
    portENTER_CRITICAL(&Lock);
    if(For==Session){
        AutosWanted=false;View.AutosState=R==ESP_OK?kNativeAutosReady:kNativeAutosFailed;View.AutoCount=R==ESP_OK?(uint8_t)Count:0;
        for(unsigned I=0;I<View.AutoCount;++I)View.Autos[I]=(NativeStateAuto){.Slot=List[I].Slot,.Timed=List[I].Timed,.Seconds=List[I].Seconds};
    }
    portEXIT_CRITICAL(&Lock);
    if(R!=ESP_OK)printf("AUTO_HISTORY list=%s\n",esp_err_to_name(R));
}
static bool Request(bool Load,unsigned Slot) {
    bool Accepted=false;portENTER_CRITICAL(&Lock);
    if(Slot>=1 && (Load || Slot<kAutoStateSlot) && !Pending && !InFlight && Session && View.Available && View.Supported && (!Load || SlotValid(Slot))) {
        DismissAt=0;View.Closing=false;CancelDismiss=false;PendingSession=Session;PendingSlot=Slot;View.OpSlot=(uint8_t)Slot;Pending=Load?2:1;View.Phase=Load?kStateUILoading:kStateUISaving;Accepted=true;
        // The slot used last becomes the shortcuts' slot.
        if(Slot<kAutoStateSlot && View.Slot!=Slot){View.Slot=(uint8_t)Slot;View.Valid=SlotValid(Slot);SlotSetting=(int)Slot;}
    }
    portEXIT_CRITICAL(&Lock);return Accepted;
}
void NativeStateControl_ArmAutoLoad(const char *Path) {
    portENTER_CRITICAL(&Lock);
    AutoArmed=Path && Path[0];AutoActiveSince=0;AutoSince=Millis();
    if(AutoArmed)snprintf(AutoPath,sizeof(AutoPath),"%s",Path);else AutoPath[0]=0;
    portEXIT_CRITICAL(&Lock);
}
static void AutoDone(const char *Why) {
    printf("AUTO_STATE resume %s path=\"%s\"\n",Why,AutoPath);
    AutoState_ClearPendingLoad();
}
static void AutoStep(void) {
    portENTER_CRITICAL(&Lock);bool Armed=AutoArmed;portEXIT_CRITICAL(&Lock);
    if(!Armed)return;
    char Active[LAST_GAME_PATH_SIZE];const uint32_t Now=Millis();
    if(!VirtualCart_ActiveRomPath(Active,sizeof(Active))){if((int32_t)(Now-AutoSince)>90000)AutoDone("timeout");return;}
    if(strcmp(Active,AutoPath)){AutoDone("other-game");return;}
    if(!AutoActiveSince)AutoActiveSince=Now|1;
    portENTER_CRITICAL(&Lock);bool Ready=Session && View.Supported && View.Available && SlotValid(kAutoStateSlot);portEXIT_CRITICAL(&Lock);
    if(Ready){
        portENTER_CRITICAL(&Lock);AutoOp=true;portEXIT_CRITICAL(&Lock);
        if(Request(true,kAutoStateSlot)){AutoDone("loading");return;}
        portENTER_CRITICAL(&Lock);AutoOp=false;portEXIT_CRITICAL(&Lock);
    }
    if((int32_t)(Now-AutoActiveSince)>15000)AutoDone("not-ready");
}
void NativeStateControl_CloseMenu(void) { portENTER_CRITICAL(&Lock);CloseAsked=true;CloseTries=0;portEXIT_CRITICAL(&Lock); }
static void CloseStep(void) {
    const uint32_t Now=Millis();
    portENTER_CRITICAL(&Lock);
    const uint16_t Raw=RawButtons;const bool Asked=CloseAsked;bool Pulse=false;
    if(Asked && (Raw&0x200))CloseAsked=false;   // closed: another pulse would reopen it
    else if(Asked && !(Raw&0x1ff) && (!CloseTries || Now-ClosePulse>=kCloseRetryMs)){
        if(CloseTries>=kCloseTries)CloseAsked=false;
        else {Pulse=true;++CloseTries;ClosePulse=Now;}
    }
    const bool Ask=CloseAsked && CloseTries && !Pulse;const unsigned Try=CloseTries;
    portEXIT_CRITICAL(&Lock);
    if(Pulse){const esp_err_t R=FPGA_Tx_PulseButtons(0x100);printf("MENU_CLOSE pulse=%u result=%s\n",Try,esp_err_to_name(R));}
    else if(Ask)FPGA_Tx_RequestButtons();   // the closed state, before any retry
    else if(Asked && Try>=kCloseTries && !(Raw&0x200))printf("MENU_CLOSE gave_up raw=%03x\n",Raw);
}
static void SetShortcuts(bool Enable) { portENTER_CRITICAL(&Lock);Setting=Enable?1:0;portEXIT_CRITICAL(&Lock); }
static void Waiting(void) { portENTER_CRITICAL(&Lock);if(InFlight)View.Phase=kStateUIWaiting;portEXIT_CRITICAL(&Lock); }
uint16_t NativeStateControl_Buttons(uint16_t Raw) {
    uint32_t Now=Millis();bool Consume=false;portENTER_CRITICAL(&Lock);
    // Only a new press keeps the menu open: the A press that chose Load (or
    // the shortcut's keys) may still be held while the action runs.
    const uint16_t Pressed=Raw&~RawButtons&0xff;RawButtons=Raw;
    unsigned Event=NativeShortcut_Update(&Keys,Raw,Now,View.Shortcuts,&Consume);
    if(Event && !ShortcutEvent && !Pending && !InFlight){ShortcutEvent=Event;ShortcutSession=Session;}
    if(Pressed && (InFlight || DismissAt)){CancelDismiss=true;View.Closing=false;}
    portEXIT_CRITICAL(&Lock);
    return Consume?(Raw&0x300):Raw;
}
void NativeStateControl_DebugShortcut(unsigned Event) {
    portENTER_CRITICAL(&Lock);
    if(Event>=1 && Event<=2 && !ShortcutEvent && !Pending && !InFlight){ShortcutEvent=Event;ShortcutSession=Session;}
    portEXIT_CRITICAL(&Lock);
}
static void Error(const char *Text) { portENTER_CRITICAL(&Lock);View.Phase=kStateUIError;snprintf(View.Message,sizeof(View.Message),"%s",Text);portEXIT_CRITICAL(&Lock); }
static void Step(void) {
        portENTER_CRITICAL(&Lock);
        bool Poll=Wanted || View.Shortcuts || AutoArmed;Wanted=false;
        unsigned Event=ShortcutEvent;uint32_t EventSession=ShortcutSession;ShortcutEvent=0;
        int Option=Setting;Setting=-1;
        int SlotOption=SlotSetting;SlotSetting=-1;
        portEXIT_CRITICAL(&Lock);
        if(SlotOption>0) {
            uint8_t Value=(uint8_t)SlotOption;nvs_handle_t N;
            if(nvs_open("native_states",NVS_READWRITE,&N)==ESP_OK){if(nvs_set_blob(N,"slot",&Value,sizeof(Value))==ESP_OK)(void)nvs_commit(N);nvs_close(N);}
        }
        if(Option>=0) {
            uint8_t Value=(uint8_t)Option;nvs_handle_t N;
            esp_err_t R=nvs_open("native_states",NVS_READWRITE,&N);
            if(R==ESP_OK){R=nvs_set_blob(N,"shortcuts",&Value,sizeof(Value));if(R==ESP_OK)R=nvs_commit(N);nvs_close(N);}
            if(R==ESP_OK){portENTER_CRITICAL(&Lock);View.Shortcuts=Value!=0;memset(&Keys,0,sizeof(Keys));portEXIT_CRITICAL(&Lock);}
            else Error("Couldn't save this setting.");
        }
        if(Poll) {
            bool Supported=false,Uncertain=false;uint8_t Mask=0;uint32_t NewSession=0;
            esp_err_t R=VirtualCart_NativeSlotInfo(&Supported,&Mask,&Uncertain,&NewSession);
            bool Available=!PCBackup_IsEnabled();
            portENTER_CRITICAL(&Lock);
            if(R==ESP_OK){
                if(!Pending && !InFlight && (Session!=NewSession || View.Supported!=Supported || View.ValidMask!=Mask))View.Phase=kStateUIIdle;
                if(Session!=NewSession){memset(&Keys,0,sizeof(Keys));View.AutoCount=0;View.AutosState=AutosWanted?kNativeAutosReading:kNativeAutosNone;}
                Session=NewSession;View.Supported=Supported;View.ValidMask=Mask;View.Valid=SlotValid(View.Slot);View.Available=Available;
            }
            else if(R!=ESP_ERR_NOT_FINISHED){View.Available=false;View.Valid=false;View.ValidMask=0;}
            if(!Available)View.Available=false;
            if(Uncertain){View.Available=false;View.Phase=kStateUIError;snprintf(View.Message,sizeof(View.Message),"Turn the Chromatic\noff and on.");}
            bool Enabled=View.Shortcuts;portEXIT_CRITICAL(&Lock);
            if(Enabled)FPGA_Tx_RequestButtons();
        }
        AutoStep();
        AutosStep();
        if(Event) {
            NativeStateUI_RequestOpen();
            portENTER_CRITICAL(&Lock);
            bool Closed=(RawButtons&0x200)!=0;
            bool SameGame=EventSession!=0 && EventSession==Session;
            FromShortcut=true;CancelDismiss=false;
            portEXIT_CRITICAL(&Lock);
            if(Closed)FPGA_Tx_PulseButtons(0x100);
            portENTER_CRITICAL(&Lock);unsigned Slot=View.Slot;portEXIT_CRITICAL(&Lock);
            printf("NATIVE_SHORTCUT event=%u slot=%u menu_closed=%u t=%lu\n",Event,Slot,Closed?1u:0u,(unsigned long)Millis());
            if(!SameGame || !Request(Event==2,Slot)) {
                portENTER_CRITICAL(&Lock);FromShortcut=false;portEXIT_CRITICAL(&Lock);
                char Text[32];snprintf(Text,sizeof(Text),"Slot %u is empty.",Slot);
                Error(Event==2?Text:"Save states aren't\navailable right now.");
            }
        }
        portENTER_CRITICAL(&Lock);unsigned Operation=Pending,OperationSlot=PendingSlot;uint32_t OperationSession=PendingSession;Pending=0;InFlight=Operation!=0;portEXIT_CRITICAL(&Lock);
        if(Operation) {
            esp_err_t R=VirtualCart_StateCaptureSlot(Operation==2,OperationSlot,OperationSession);
            portENTER_CRITICAL(&Lock);InFlight=false;
            if(R==ESP_OK){if(OperationSlot<=kNativeStateSlots)View.ValidMask|=1u<<(OperationSlot-1);View.Valid=SlotValid(View.Slot);}
            if(R==ESP_OK && Operation==1 && VirtualCart_LastStateSdFailed()){
                View.Phase=kStateUIError;
                snprintf(View.Message,sizeof(View.Message),"Saved, but not to\nthe SD card.");
            }
            else if(R==ESP_OK){View.Phase=Operation==2?kStateUILoaded:kStateUISaved;}
            else {View.Phase=kStateUIError;snprintf(View.Message,sizeof(View.Message),"%s",
                R==ESP_ERR_TIMEOUT?"Still saving.\nTry again.":
                (R==ESP_ERR_INVALID_VERSION && VirtualCart_LastStateOtherCore())?"Saved with the\nother Game Boy core.":
                (R==ESP_ERR_INVALID_CRC || R==ESP_ERR_INVALID_VERSION || R==ESP_ERR_INVALID_SIZE)?"The save state\nis damaged.":
                R==ESP_ERR_NOT_FOUND?"No save state here.":"That didn't work.\nTry again.");}
            // A successful load closes the menu so play resumes; a shortcut
            // action closes it too. The result is shown large until then.
            if(AutoOp){if(R==ESP_OK)View.Phase=kStateUIIdle;AutoOp=false;}
            else if(R==ESP_OK && (FromShortcut || Operation==2)){DismissAt=Millis()+(FromShortcut ? 1200 : 800);View.Closing=true;}
            const unsigned Phase=View.Phase;const uint32_t Dismiss=DismissAt;const uint16_t Raw=RawButtons;
            FromShortcut=false;portEXIT_CRITICAL(&Lock);
            printf("NATIVE_UI done op=%u result=%s phase=%u dismiss_at=%lu raw=%03x t=%lu\n",Operation,esp_err_to_name(R),
                   Phase,(unsigned long)Dismiss,Raw,(unsigned long)Millis());
        }
        portENTER_CRITICAL(&Lock);
        // Bit 9 set: the menu is already closed (pulsing would reopen it).
        // Buttons still held: wait for their release, then close.
        bool Close=DismissAt && (int32_t)(Millis()-DismissAt)>=0;
        bool Decided=false;const uint16_t Raw=RawButtons;const bool Cancel=CancelDismiss;
        if(Close && !CancelDismiss && !(RawButtons&0x200) && (RawButtons&0x1ff))Close=false;
        else if(Close){Close=!CancelDismiss && !(RawButtons&0x3ff);DismissAt=0;View.Closing=false;Decided=true;}
        portEXIT_CRITICAL(&Lock);
        if(Decided)printf("NATIVE_UI dismiss close=%u raw=%03x cancel=%u t=%lu\n",Close?1u:0u,Raw,Cancel?1u:0u,(unsigned long)Millis());
        if(Close)FPGA_Tx_PulseButtons(0x100);
        CloseStep();
}
static void Worker(void *Arg) {
    (void)Arg;
    for(;;) { vTaskDelay(pdMS_TO_TICKS(40)); Step(); }
}
esp_err_t NativeStateControl_Init(void) {
    /* Shortcuts default ON; only an explicit stored 0 (user chose OFF) disables them. */
    uint8_t Value=1;size_t Size=sizeof(Value);nvs_handle_t N;
    if(nvs_open("native_states",NVS_READONLY,&N)==ESP_OK){if(nvs_get_blob(N,"shortcuts",&Value,&Size)!=ESP_OK || Size!=1)Value=1;nvs_close(N);}
    View.Shortcuts=Value!=0;View.Available=true;
    /* The shortcuts' slot survives power-off; slot 1 unless another was used. */
    uint8_t Slot=1;Size=sizeof(Slot);
    if(nvs_open("native_states",NVS_READONLY,&N)==ESP_OK){if(nvs_get_blob(N,"slot",&Slot,&Size)!=ESP_OK || Size!=1 || Slot<1 || Slot>kNativeStateSlots)Slot=1;nvs_close(N);}
    if(Slot==kAutoStateSlot)Slot=1;   /* slot A is not a shortcut slot */
    View.OpSlot=Slot;
    /* A slot A resume survives only the restart of the core switch it asked for. */
    char Path[LAST_GAME_PATH_SIZE],Switch[LAST_GAME_PATH_SIZE];
    if(AutoState_GetPendingLoad(Path,sizeof(Path))){
        if(CoreSwitch_PeekPending(Switch,sizeof(Switch)) && !strcmp(Switch,Path))NativeStateControl_ArmAutoLoad(Path);
        else AutoState_ClearPendingLoad();
    }
    View.Slot=Slot;
    NativeStateUI_Register(Read,Request,SetShortcuts);NativeStateUI_RegisterAutos(AskAutos);VirtualCart_RegisterStateWait(Waiting);
    return xTaskCreate(Worker,"native_states",6144,NULL,2,NULL)==pdPASS?ESP_OK:ESP_ERR_NO_MEM;
}
_Static_assert((int)kNativeStateAutos==(int)kAutoHistoryMax,"the menu lists every auto save");
