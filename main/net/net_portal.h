#ifndef __NET_PORTAL_H__
#define __NET_PORTAL_H__

#include <time.h>

#define NET_AP_URL "192.168.1.1"

// Captive portal provisioning (net_portal.c)
void        net_portal(time_t (*sleep_deadline)(void)); // Run until credentials are saved or sleep is due.
const char *net_ap_ssid(void); // AP name: "weather-XXXXXX", with a MAC-derived suffix.

#endif
