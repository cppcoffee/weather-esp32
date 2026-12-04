#ifndef NIGHT_SLEEP_H
#define NIGHT_SLEEP_H

#include <time.h>

void   night_sleep_init(void);
void   night_sleep_set_utc_offset(int seconds);
time_t night_sleep_wake_time(void); // UTC deadline, or zero when the device should stay awake.
void   night_sleep_enter(time_t wake_at);

#endif
