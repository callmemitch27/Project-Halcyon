#include "link_port.h"
#include "trade_partner.h"
#include "wifi_link.h"
#include "freertos/FreeRTOS.h"

static portMUX_TYPE Lock = portMUX_INITIALIZER_UNLOCKED;
static LinkPortUser_t Now;

bool LinkPort_Claim(LinkPortUser_t User)
{
    portENTER_CRITICAL(&Lock);
    const bool Free = Now == kLinkPort_Physical && User != kLinkPort_Physical;
    if (Free) Now = User;
    portEXIT_CRITICAL(&Lock);
    return Free;
}
void LinkPort_Release(LinkPortUser_t User)
{
    portENTER_CRITICAL(&Lock);
    if (Now == User) Now = kLinkPort_Physical;
    portEXIT_CRITICAL(&Lock);
}
LinkPortUser_t LinkPort_User(void)
{
    portENTER_CRITICAL(&Lock); const LinkPortUser_t User = Now; portEXIT_CRITICAL(&Lock);
    return User;
}
void LinkPort_OnFpgaEvent(const uint8_t *Payload, size_t Len)
{
    if (LinkPort_User() == kLinkPort_Partner) TradePartner_OnFpgaEvent(Payload, Len);
    else WifiLink_OnFpgaEvent(Payload, Len);
}
