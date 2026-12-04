#ifndef __NET_H__
#define __NET_H__

#include <stdbool.h>

// Wi-Fi station lifecycle and stored credentials (net.c).
// The optional callback runs on the event loop when IP is obtained or lost; it must not block.
void net_init(void (*on_ip_change)(bool ready));
bool net_try_stored(int timeout_ms);        // Connect using credentials from NVS.
bool net_has_stored(void);                  // Whether Wi-Fi credentials are saved in NVS.
bool net_has_ip(void);                      // The station has obtained an IP address.
void net_request_reconnect(void);           // Bring the next retry forward for a voice request.
void net_forget_creds(void);                // Clear saved Wi-Fi credentials on a long press.
void net_set_wifi_low_latency(bool enable); // Disable Wi-Fi power saving during calls; restore it when idle.

typedef struct {
    bool connected;
    char ssid[33];
    int  rssi;
} net_status_t;

void net_get_status(net_status_t *out); // Read the current connection state, SSID, and RSSI.

#endif
