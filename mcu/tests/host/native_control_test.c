#define portTICK_PERIOD_MS 1
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../../main/native_state_control.c"
static unsigned Clock, Saves, Loads, Pulses, Opens;
static bool Supported=true, PC, Uncertain, Wait, SdFailed, OtherCore;
static uint8_t Mask;
static unsigned LastSlot;
static uint32_t Game=1;
static esp_err_t Result=ESP_OK, SettingResult=ESP_OK;
static bool HasStoredSetting, HasStoredSlot, PendingIsSlot;
static uint8_t StoredSetting, PendingSetting, StoredSlot;
static void (*WaitCallback)(void);
TickType_t xTaskGetTickCount(void){return Clock;}
void vTaskDelay(TickType_t T){Clock+=T;}
int xTaskCreate(void (*F)(void*),const char*N,unsigned S,void*A,unsigned P,TaskHandle_t*H){return pdPASS;}
esp_err_t nvs_open(const char*N,nvs_open_mode_t M,nvs_handle_t*H){assert(!strcmp(N,"native_states"));*H=1;return ESP_OK;}
esp_err_t nvs_get_blob(nvs_handle_t H,const char*K,void*V,size_t*S){
 const bool Slot=!strcmp(K,"slot");assert(Slot || !strcmp(K,"shortcuts"));
 if(!(Slot?HasStoredSlot:HasStoredSetting))return ESP_ERR_NOT_FOUND;
 assert(*S>=1);*(uint8_t*)V=Slot?StoredSlot:StoredSetting;*S=1;return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t H,const char*K,const void*V,size_t S){
 PendingIsSlot=!strcmp(K,"slot");assert((PendingIsSlot || !strcmp(K,"shortcuts")) && S==1);PendingSetting=*(const uint8_t*)V;return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t H){
 if(SettingResult==ESP_OK){if(PendingIsSlot){StoredSlot=PendingSetting;HasStoredSlot=true;}else{StoredSetting=PendingSetting;HasStoredSetting=true;}}
 return SettingResult;
}
void nvs_close(nvs_handle_t H){}
bool PCBackup_IsEnabled(void){return PC;}
esp_err_t FPGA_Tx_RequestButtons(void){return ESP_OK;}
esp_err_t FPGA_Tx_PulseButtons(uint16_t B){assert(B==0x100);++Pulses;return ESP_OK;}
void NativeStateUI_Register(NativeStateRead R,NativeStateRequest Q,NativeStateShortcuts H){}
void NativeStateUI_RegisterAutos(void(*A)(void)){}
void NativeStateUI_RequestOpen(void){++Opens;}
static unsigned AutoReads, AutoBusy;static esp_err_t AutoResult=ESP_OK;
esp_err_t VirtualCart_AutoSaves(VirtualCartAutoSave_t List[kAutoHistoryMax],unsigned*Count,uint32_t G){
 ++AutoReads;*Count=0;if(AutoBusy){--AutoBusy;return ESP_ERR_NOT_FINISHED;}
 if(G!=Game)return ESP_ERR_INVALID_STATE;if(AutoResult!=ESP_OK)return AutoResult;
 List[0]=(VirtualCartAutoSave_t){3,true,3600};List[1]=(VirtualCartAutoSave_t){6,false,0};*Count=2;return ESP_OK;
}
void VirtualCart_RegisterStateWait(void(*F)(void)){WaitCallback=F;}
bool VirtualCart_LastStateSdFailed(void){return SdFailed;}
bool VirtualCart_LastStateOtherCore(void){return OtherCore;}
esp_err_t VirtualCart_NativeSlotInfo(bool*S,uint8_t*M,bool*U,uint32_t*G){*S=Supported;*M=Mask;*U=Uncertain;*G=Game;return ESP_OK;}
esp_err_t VirtualCart_StateCaptureSlot(bool L,unsigned Slot,uint32_t G){
 assert(InFlight);assert(!Request(false,1));assert(Slot>=1 && Slot<=(L?7:3));LastSlot=Slot;
 if(G!=Game)return ESP_ERR_INVALID_STATE;
 if(Wait){WaitCallback();assert(View.Phase==kStateUIWaiting);}
 if(L)++Loads;else ++Saves;
 if(Result==ESP_OK && Slot<=3)Mask|=1u<<(Slot-1);
 return Result;
}
/* Slot A resume: the pending load in NVS, the core switch, the running game. */
static char PendingAuto[256], SwitchPath[256], ActiveGame[256];
bool AutoState_GetPendingLoad(char*P,size_t S){snprintf(P,S,"%s",PendingAuto);return PendingAuto[0];}
void AutoState_ClearPendingLoad(void){PendingAuto[0]=0;NativeStateControl_ArmAutoLoad(NULL);}
bool CoreSwitch_PeekPending(char*P,size_t S){snprintf(P,S,"%s",SwitchPath);return SwitchPath[0];}
bool VirtualCart_ActiveRomPath(char*P,size_t S){snprintf(P,S,"%s",ActiveGame);return ActiveGame[0];}
static void Refresh(void){NativeStateView V;Read(&V);Step();}
int main(void){
 assert(NativeStateControl_Init()==ESP_OK);assert(View.Shortcuts); /* default ON with nothing stored */
 SetShortcuts(false);Step();assert(!View.Shortcuts && StoredSetting==0);
 Refresh();assert(View.Supported && !View.Valid);assert(!Request(true,1));
 assert(Request(false,1));assert(!Request(false,1));Step();assert(Saves==1 && View.Phase==kStateUISaved);
 Wait=true;assert(Request(true,1));Step();assert(Loads==1 && View.Phase==kStateUILoaded);
 /* A save that could not reach the SD card is reported, but the state is usable. */
 Wait=false;SdFailed=true;assert(Request(false,1));Step();
 assert(Saves==2 && View.Phase==kStateUIError && View.Valid && strstr(View.Message,"not to"));
 SdFailed=false;
 /* A damaged SD file is named as such. */
 Result=ESP_ERR_INVALID_CRC;assert(Request(true,1));Step();assert(Loads==2 && strstr(View.Message,"damaged"));
 /* A Game Boy state from the other core (gb-gbc-next or the standard one) is not called damaged. */
 Result=ESP_ERR_INVALID_VERSION;OtherCore=true;{const unsigned L0=Loads;assert(Request(true,1));Step();
  assert(Loads==L0+1 && View.Phase==kStateUIError && !strcmp(View.Message,"Saved with the\nother Game Boy core."));}
 OtherCore=false;{const unsigned L0=Loads;assert(Request(true,1));Step();assert(Loads==L0+1 && strstr(View.Message,"damaged"));}
 Loads-=2;
 Result=ESP_ERR_NOT_FOUND;assert(Request(true,1));Step();assert(Loads==3 && !strcmp(View.Message,"No save state here."));
 Result=ESP_OK;Saves=1;Loads=1;Wait=true;
 Result=ESP_ERR_TIMEOUT;assert(Request(true,1));Step();assert(View.Phase==kStateUIError && View.Valid);
 Result=ESP_OK;assert(Request(true,1));++Game;Step();assert(Loads==2); /* Previous timeout counted, stale session not executed. */
 Refresh();assert(View.Phase==kStateUIIdle);
 PC=true;Refresh();assert(!Request(false,1));PC=false;
 Uncertain=true;Refresh();assert(!Request(true,1));Uncertain=false;Refresh();
 SetShortcuts(true);Step();assert(View.Shortcuts);
 assert(NativeStateControl_Buttons(0x302)==0x300);Clock+=40;
 assert(NativeStateControl_Buttons(0x202)==0x200);Clock+=40;
 assert(NativeStateControl_Buttons(0x200)==0x200);Step();assert(Opens==1 && Pulses==1 && Saves==2);
 NativeStateControl_Buttons(0);Clock+=1200;Step();assert(Pulses==2);
 NativeStateControl_Buttons(0x302);Clock+=40;NativeStateControl_Buttons(0x200);Step();
 NativeStateControl_Buttons(0x08);Clock+=1200;Step();assert(Pulses==3); /* A cancels auto-close. */
 NativeStateControl_Buttons(0x200);Clock+=40;
 NativeStateControl_Buttons(0x302);Clock+=40;NativeStateControl_Buttons(0x200);
 unsigned Before=Saves;++Game;Step();assert(Saves==Before && View.Phase==kStateUIError);
 SettingResult=ESP_FAIL;SetShortcuts(false);Step();assert(View.Shortcuts && View.Phase==kStateUIError && StoredSetting==1);
 SettingResult=ESP_OK;SetShortcuts(false);Step();assert(!View.Shortcuts && StoredSetting==0);
 /* Re-read persisted preferences as startup does; failed commits above must
  * not replace the stored value, only a stored 0 disables shortcuts (missing or unknown -> default ON). */
 SetShortcuts(true);Step();assert(StoredSetting==1);
 View.Shortcuts=false;assert(NativeStateControl_Init()==ESP_OK && View.Shortcuts);
 StoredSetting=0;assert(NativeStateControl_Init()==ESP_OK && !View.Shortcuts);
 StoredSetting=7;assert(NativeStateControl_Init()==ESP_OK && View.Shortcuts);
 HasStoredSetting=false;assert(NativeStateControl_Init()==ESP_OK && View.Shortcuts);
 /* Three slots: an action names its slot, which becomes the shortcuts' slot and survives power-off. */
 HasStoredSetting=true;StoredSetting=1;HasStoredSlot=false;
 assert(NativeStateControl_Init()==ESP_OK && View.Shortcuts && View.Slot==1);
 Mask=1;Refresh();assert(View.Valid && View.ValidMask==1);
 assert(!Request(true,2) && !Request(false,0) && !Request(false,4) && !Request(true,4));
 unsigned S0=Saves;assert(Request(false,2));assert(View.Slot==2 && !View.Valid);Step();
 assert(Saves==S0+1 && LastSlot==2 && HasStoredSlot && StoredSlot==2 && View.Valid && View.ValidMask==3);
 NativeStateControl_Buttons(0x302);Clock+=40;NativeStateControl_Buttons(0x200);Step();
 assert(Saves==S0+2 && LastSlot==2); /* MENU+SELECT uses the current slot. */
 unsigned L0=Loads;assert(Request(true,1));Step();assert(Loads==L0+1 && LastSlot==1 && StoredSlot==1);
 assert(Request(true,2));Step();assert(LastSlot==2 && StoredSlot==2);
 Mask=1;Refresh();assert(!View.Valid && View.ValidMask==1); /* slot 2's file went missing */
 portENTER_CRITICAL(&Lock);ShortcutEvent=2;ShortcutSession=Session;portEXIT_CRITICAL(&Lock);
 L0=Loads;Step();assert(Loads==L0 && View.Phase==kStateUIError && !strcmp(View.Message,"Slot 2 is empty."));
 assert(NativeStateControl_Init()==ESP_OK && View.Slot==2);
 StoredSlot=9;assert(NativeStateControl_Init()==ESP_OK && View.Slot==1);
 HasStoredSlot=false;assert(NativeStateControl_Init()==ESP_OK && View.Slot==1);
 /* Menu Load closes the menu. The A press that chose Load may still be held:
  * wait for its release. A new press keeps the menu open; a menu the player
  * already closed is not pulsed (that would reopen it). */
 Mask=3;Refresh();
 /* The result shows large (Closing) for 0.8 s, then the menu closes. */
 NativeStateControl_Buttons(0x08);unsigned P0=Pulses;
 assert(Request(true,1));Step();assert(View.Phase==kStateUILoaded && View.Closing);
 Clock+=500;Step();assert(Pulses==P0 && View.Closing);
 Clock+=300;Step();assert(Pulses==P0 && View.Closing);   /* A still held: wait */
 NativeStateControl_Buttons(0);Clock+=40;Step();assert(Pulses==P0+1 && !View.Closing);
 Clock+=1000;Step();assert(Pulses==P0+1);
 assert(Request(true,1));Step();NativeStateControl_Buttons(0x04);assert(!View.Closing);
 NativeStateControl_Buttons(0);Clock+=800;Step();assert(Pulses==P0+1);
 assert(Request(true,1));Step();NativeStateControl_Buttons(0x200);Clock+=800;Step();assert(Pulses==P0+1 && !View.Closing);
 /* A menu Save leaves the menu open and shows the result in the slot list. */
 NativeStateControl_Buttons(0);assert(Request(false,1));Step();assert(!View.Closing);Clock+=1500;Step();assert(Pulses==P0+1);
 /* A shortcut shows its result large for 1.2 s, then closes the menu. */
 NativeStateControl_Buttons(0x302);Clock+=40;NativeStateControl_Buttons(0x200);Step();
 assert(View.Phase==kStateUISaved && View.Closing);
 NativeStateControl_Buttons(0);Clock+=1100;Step();assert(Pulses==P0+2 && View.Closing);
 Clock+=200;Step();assert(Pulses==P0+3 && !View.Closing);
 /* Slot A (3) is never saved from the menu and never becomes the shortcuts' slot. */
 NativeStateControl_Buttons(0);Clock+=2000;Step();
 assert(!Request(false,3));Mask=7;Refresh();
 unsigned Shortcut=View.Slot;L0=Loads;assert(Request(true,3));Step();
 assert(Loads==L0+1 && LastSlot==3 && View.Slot==Shortcut && View.OpSlot==3);
 NativeStateControl_Buttons(0);Clock+=2000;Step();
 HasStoredSlot=true;StoredSlot=3;assert(NativeStateControl_Init()==ESP_OK && View.Slot==1);
 /* Resume after a core switch's restart: armed only when the switch is for that game. */
 strcpy(PendingAuto,"/sd/A.gb");SwitchPath[0]=0;assert(NativeStateControl_Init()==ESP_OK && !AutoArmed && !PendingAuto[0]);
 strcpy(PendingAuto,"/sd/A.gb");strcpy(SwitchPath,"/sd/A.gb");assert(NativeStateControl_Init()==ESP_OK && AutoArmed);
 /* No game yet: waits. The game runs: slot 3 loads once, quietly (the menu stays shut). */
 ActiveGame[0]=0;L0=Loads;P0=Pulses;Step();assert(AutoArmed && Loads==L0);
 strcpy(ActiveGame,"/sd/A.gb");Step();Step();
 assert(!AutoArmed && !PendingAuto[0] && Loads==L0+1 && LastSlot==3 && View.Phase==kStateUIIdle && !View.Closing);
 Clock+=2000;Step();assert(Pulses==P0 && View.Slot==1);
 /* Another game starts instead: dropped. Slot 3 empty: dropped after 15 s. */
 strcpy(PendingAuto,"/sd/A.gb");NativeStateControl_ArmAutoLoad(PendingAuto);strcpy(ActiveGame,"/sd/B.gb");
 L0=Loads;Step();assert(!AutoArmed && !PendingAuto[0] && Loads==L0);
 Mask=3;strcpy(ActiveGame,"/sd/A.gb");strcpy(PendingAuto,"/sd/A.gb");NativeStateControl_ArmAutoLoad(PendingAuto);
 Step();assert(AutoArmed);Clock+=16000;Step();assert(!AutoArmed && Loads==L0);
 /* No game for 90 s: dropped. */
 ActiveGame[0]=0;strcpy(PendingAuto,"/sd/A.gb");NativeStateControl_ArmAutoLoad(PendingAuto);
 Clock+=60000;Step();assert(AutoArmed);Clock+=31000;Step();assert(!AutoArmed);
 /* Resume or B: no pulse while the press is still held (the FPGA drops it), one
  * once it is released, none once the menu is closed (that would reopen it). */
 NativeStateControl_Buttons(0x200);Clock+=2000;Step();P0=Pulses;
 NativeStateControl_Buttons(0);NativeStateControl_Buttons(0x08);NativeStateControl_CloseMenu();
 for(unsigned I=0;I<20;++I){Clock+=40;Step();}assert(Pulses==P0 && CloseAsked);
 NativeStateControl_Buttons(0);Clock+=40;Step();assert(Pulses==P0+1);
 NativeStateControl_Buttons(0x100);Clock+=40;Step();NativeStateControl_Buttons(0x200);Clock+=40;Step();
 assert(Pulses==P0+1 && !CloseAsked);Clock+=2000;Step();assert(Pulses==P0+1);
 /* A quick tap, released before the worker looks, closes as well. A lost pulse
  * is sent again after 300 ms, three in all. */
 NativeStateControl_Buttons(0);NativeStateControl_CloseMenu();Step();assert(Pulses==P0+2);
 Clock+=200;Step();assert(Pulses==P0+2);Clock+=100;Step();assert(Pulses==P0+3);
 Clock+=300;Step();assert(Pulses==P0+4);Clock+=300;Step();Clock+=300;Step();assert(Pulses==P0+4 && !CloseAsked);
 /* Closed with the Menu button before the release: nothing to send. */
 NativeStateControl_Buttons(0x08);NativeStateControl_CloseMenu();NativeStateControl_Buttons(0x200);
 Clock+=40;Step();assert(Pulses==P0+4 && !CloseAsked);
 /* The older auto saves: loaded only when listed, read again for each opening. */
 DismissAt=0;Wait=false;Result=ESP_OK;Clock+=5000;Refresh();NativeStateView V;
 assert(!Request(true,6) && !Request(true,4) && !Request(false,3) && View.AutosState==kNativeAutosNone);
 AutoBusy=2;AskAutos();Read(&V);assert(V.AutosState==kNativeAutosReading && !V.AutoCount);AutoReads=0;
 Step();Step();assert(AutoReads==2 && View.AutosState==kNativeAutosReading);Step();Step();assert(AutoReads==3);
 Read(&V);assert(V.AutosState==kNativeAutosReady && V.AutoCount==2 && V.Autos[0].Timed && V.Autos[0].Seconds==3600 && V.Autos[1].Slot==6 && !V.Autos[1].Timed);
 const unsigned ShortcutSlot=View.Slot;const uint8_t MaskBefore=View.ValidMask;
 assert(!Request(true,5) && !Request(false,6) && Request(true,6));L0=Loads;Step();
 assert(Loads==L0+1 && LastSlot==6 && View.Phase==kStateUILoaded && View.Slot==ShortcutSlot && View.ValidMask==MaskBefore && View.OpSlot==6);
 DismissAt=0;View.Closing=false;
 /* Another game: its list is another one. */
 ++Game;Refresh();assert(!View.AutoCount && View.AutosState==kNativeAutosNone && !Request(true,6));
 /* The card is gone. */
 AutoResult=ESP_FAIL;AskAutos();Step();assert(View.AutosState==kNativeAutosFailed && !View.AutoCount);AutoReads=0;Step();assert(!AutoReads);
 puts("PASS async native controller: empty slot, duplicate requests, autosave wait, errors, stale game, PC/recovery lockout, persisted shortcuts and feedback, three slots, menu close after Load, large result before closing");
}
