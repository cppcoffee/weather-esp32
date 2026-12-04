#ifndef __NET_TIME_H__
#define __NET_TIME_H__

#include <stdbool.h>
#include <time.h>

#define NET_MIN_SYNCED_EPOCH 1704067200 // 2024-01-01 UTC

// SNTP time sync and timezone (net_time.c)
void net_time_start(void);                 // Start or restart background SNTP once the station is online.
bool net_time_is_synced(void);             // Whether SNTP has reported a successful sync since boot.
void net_apply_tz(int utc_offset_seconds); // Set TZ from the forecast location's UTC offset.

// Absolute timestamps are only meaningful after this boot's SNTP sync.
static inline time_t
net_synchronized_time(void)
{
    time_t now = net_time_is_synced() ? time(NULL) : 0;
    return now >= NET_MIN_SYNCED_EPOCH ? now : 0;
}

#endif
