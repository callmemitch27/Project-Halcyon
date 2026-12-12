#pragma once
#include <stdbool.h>
#include "ui_nav.h"
#include "wifi_network_types.h"

/* Message, in plain words: why Wi-Fi went off, or what it is doing before it is ready. */
typedef struct {
    bool Busy, Ready;
    char AccessCode[13], Message[48];
    WifiNetworkStatus Network;
} WifiFilesStatus;
typedef void (*WifiFilesToggle)(bool Enable);
typedef void (*WifiFilesGetStatus)(WifiFilesStatus *Status);
void WifiFilesUI_Register(WifiFilesToggle Toggle, WifiFilesGetStatus GetStatus);
void WifiFilesUI_RegisterNetwork(bool (*Scan)(void), void (*GetScan)(WifiScanStatus *),
                                 bool (*Join)(const char *, const char *));
bool WifiFilesUI_IsBusy(void);
bool WifiFilesUI_IsConnected(void);

/* On and off, the address and code, choosing a network. Wi-Fi goes on when it closes. */
extern const UiScreen_t WifiUI;
