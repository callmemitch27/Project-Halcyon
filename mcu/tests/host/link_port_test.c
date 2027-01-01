/* Who has the link port (main/link_port.c). */
#undef NDEBUG
#include "link_port.h"
#include <assert.h>
#include <stdio.h>

static int Wireless, Partner;
void WifiLink_OnFpgaEvent(const uint8_t *P, size_t Len) { assert(P && Len == 2); Wireless++; }
void TradePartner_OnFpgaEvent(const uint8_t *P, size_t Len) { assert(P && Len == 2); Partner++; }

int main(void)
{
    const uint8_t Ev[2] = {3, 1};
    /* Nobody: the wireless link's own guard turns the bridge off, as it always did. */
    LinkPort_OnFpgaEvent(Ev, 2); assert(Wireless == 1 && Partner == 0);
    assert(LinkPort_Claim(kLinkPort_Partner) && LinkPort_User() == kLinkPort_Partner);
    assert(!LinkPort_Claim(kLinkPort_Wireless) && !LinkPort_Claim(kLinkPort_Partner));
    LinkPort_OnFpgaEvent(Ev, 2); assert(Wireless == 1 && Partner == 1);
    LinkPort_Release(kLinkPort_Wireless); assert(LinkPort_User() == kLinkPort_Partner);
    LinkPort_Release(kLinkPort_Partner); assert(LinkPort_User() == kLinkPort_Physical);
    assert(LinkPort_Claim(kLinkPort_Wireless) && !LinkPort_Claim(kLinkPort_Partner));
    LinkPort_OnFpgaEvent(Ev, 2); assert(Wireless == 2 && Partner == 1);
    LinkPort_Release(kLinkPort_Wireless); assert(!LinkPort_Claim(kLinkPort_Physical) && LinkPort_User() == kLinkPort_Physical);
    puts("link port: ok");
    return 0;
}
