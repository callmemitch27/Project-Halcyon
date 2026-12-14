#include "native_state_ui.h"
#include <stdatomic.h>
#include <string.h>
static NativeStateRead Read;
static NativeStateRequest Request;
static NativeStateShortcuts Shortcuts;
static void (*Ask)(void);
static atomic_bool OpenRequested;
void NativeStateUI_RequestOpen(void) { atomic_store(&OpenRequested,true); }

bool NativeStateUI_TakeOpenRequest(void) { return atomic_exchange(&OpenRequested,false); }
void NativeStateUI_Register(NativeStateRead R,NativeStateRequest Q,NativeStateShortcuts H) { Read=R;Request=Q;Shortcuts=H; }
void NativeStateUI_ReadView(NativeStateView *V) { if(!V)return; memset(V,0,sizeof(*V)); if(Read)Read(V); }
bool NativeStateUI_Request(bool Load,unsigned N) { return Request && Request(Load,N); }
void NativeStateUI_SetShortcuts(bool On) { if(Shortcuts)Shortcuts(On); }
void NativeStateUI_RegisterAutos(void (*A)(void)) { Ask=A; }
void NativeStateUI_AskAutos(void) { if(Ask)Ask(); }
