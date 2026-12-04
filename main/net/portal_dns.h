#ifndef __PORTAL_DNS_H__
#define __PORTAL_DNS_H__

// Use the ESP-IDF captive portal DNS component to answer all A queries with the SoftAP address.
void portal_dns_start(void);
void portal_dns_stop(void);

#endif
