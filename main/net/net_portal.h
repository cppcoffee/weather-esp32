#ifndef __NET_PORTAL_H__
#define __NET_PORTAL_H__

#define NET_AP_URL "192.168.1.1"

// Captive portal provisioning (net_portal.c)
void        net_portal(void);  // Run the SoftAP and setup page until credentials are saved.
const char *net_ap_ssid(void); // AP name: "weather-XXXXXX", with a MAC-derived suffix.

#endif
