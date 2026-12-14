/* Direct link over ESP-NOW (see link_espnow.h). Follows Shiny Relay (GPL-3.0,
 * Shiny Gen, https://github.com/twodayslate/shinyrelay, commit f38b41d),
 * mcu/components/cwl/cwl_espnow.c: the receive queue, on-demand unicast peers
 * with eviction, broadcast peer, channel and radio power settings. Halcyon
 * leaves out its low-power wake schedule and statistics. Released under the
 * GNU General Public License v3.0. */
#include "link_espnow.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include <string.h>

static const uint8_t Broadcast[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
enum { kMaxUnicastPeers = 6 };      /* three players, plus a few recent ones */

static volatile bool On;
static QueueHandle_t RxQueue;
static TaskHandle_t NotifyTask;
static uint8_t Peers[kMaxUnicastPeers][6];
static int NumPeers, NextEvict;
static uint8_t OwnMac[6];

static void OnRecv(const esp_now_recv_info_t *Info, const uint8_t *Data, int Len)
{
    if (!On || !Info || !Data || Len <= 0 || Len > kLinkEspNow_MaxFrame || !RxQueue) return;
    LinkEspNowRx_t R = {.len = (uint8_t)Len};
    memcpy(R.src, Info->src_addr, 6);
    R.unicast = Info->des_addr && memcmp(Info->des_addr, Broadcast, 6) != 0;
    memcpy(R.f, Data, (size_t)Len);
    if (xQueueSend(RxQueue, &R, 0) == pdTRUE && NotifyTask) xTaskNotifyGive(NotifyTask);
}

static esp_err_t AddPeer(const uint8_t Mac[6])
{
    if (esp_now_is_peer_exist(Mac)) return ESP_OK;
    if (memcmp(Mac, Broadcast, 6) != 0)
    {
        if (NumPeers >= kMaxUnicastPeers)
        {
            (void)esp_now_del_peer(Peers[NextEvict]);
            memcpy(Peers[NextEvict], Mac, 6);
            NextEvict = (NextEvict + 1) % kMaxUnicastPeers;
        }
        else memcpy(Peers[NumPeers++], Mac, 6);
    }
    esp_now_peer_info_t P = {0};
    memcpy(P.peer_addr, Mac, 6);
    P.channel = 0;                  /* the current channel */
    P.ifidx = WIFI_IF_STA;
    P.encrypt = false;
    return esp_now_add_peer(&P);
}

esp_err_t LinkEspNow_Start(QueueHandle_t Rx, TaskHandle_t Notify, uint8_t Channel)
{
    if (On) return ESP_OK;
    RxQueue = Rx;
    NotifyTask = Notify;
    NumPeers = NextEvict = 0;
    if (Channel < 1 || Channel > 13) Channel = kLinkEspNow_Channel;
    (void)esp_wifi_set_channel(Channel, WIFI_SECOND_CHAN_NONE);
    esp_err_t R = esp_now_init();
    if (R != ESP_OK) return R;
    (void)esp_now_register_recv_cb(OnRecv);
    R = AddPeer(Broadcast);
    if (R != ESP_OK) { (void)esp_now_deinit(); return R; }
    (void)esp_wifi_get_mac(WIFI_IF_STA, OwnMac);
    (void)esp_wifi_set_ps(WIFI_PS_NONE);
    On = true;
    return ESP_OK;
}

void LinkEspNow_Stop(void)
{
    if (!On) return;
    On = false;
    (void)esp_now_unregister_recv_cb();
    (void)esp_now_deinit();
}

bool LinkEspNow_Send(const uint8_t Dest[6], const uint8_t *Frame, size_t Len)
{
    if (!On || Len == 0 || Len > ESP_NOW_MAX_DATA_LEN) return false;
    if (AddPeer(Dest) != ESP_OK) return false;
    return esp_now_send(Dest, Frame, Len) == ESP_OK;
}

void LinkEspNow_OwnMac(uint8_t Mac[6]) { memcpy(Mac, OwnMac, 6); }
