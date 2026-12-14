#pragma once
/* Direct link between Chromatics with no Wi-Fi network: ESP-NOW frames on a
 * fixed channel (link_espnow.c). Wi-Fi must be started in station mode and not
 * joined to a network (WifiNetwork_StartRadio). */
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { kLinkEspNow_Channel = 1, kLinkEspNow_MaxFrame = 56 };

typedef struct {
    uint8_t len;
    uint8_t unicast;                /* addressed to us, not broadcast */
    uint8_t src[6];
    uint8_t f[kLinkEspNow_MaxFrame];
} LinkEspNowRx_t;

/* Received frames go to Rx (LinkEspNowRx_t items); Notify is woken for each. */
esp_err_t LinkEspNow_Start(QueueHandle_t Rx, TaskHandle_t Notify, uint8_t Channel);
void LinkEspNow_Stop(void);
/* Dest all-FF = broadcast (no MAC ACK); unicast peers are added on demand. */
bool LinkEspNow_Send(const uint8_t Dest[6], const uint8_t *Frame, size_t Len);
void LinkEspNow_OwnMac(uint8_t Mac[6]);
