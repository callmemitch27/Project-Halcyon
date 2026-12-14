#pragma once
#include "wifi_network_types.h"
#include "wifi_credentials.h"
esp_err_t WifiNetwork_Start(bool ForceHotspot);
/* The radio only, joined to no network (direct link over ESP-NOW). Stop with WifiNetwork_Stop. */
esp_err_t WifiNetwork_StartRadio(void);
void WifiNetwork_Stop(void);
esp_err_t WifiNetwork_Poll(void);
void WifiNetwork_GetStatus(WifiNetworkStatus *Status);
esp_err_t WifiNetwork_Configure(const WifiCredentials *Credentials);
esp_err_t WifiNetwork_Forget(void);

esp_err_t WifiNetwork_RequestScan(void);
void WifiNetwork_GetScan(WifiScanStatus *Status);
/* Diagnostics: station disconnects so far and the last 802.11 reason code. */
uint32_t WifiNetwork_Disconnects(uint8_t *Reason);
