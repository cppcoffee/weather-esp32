#ifndef __WEATHER_SETTINGS_H__
#define __WEATHER_SETTINGS_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define WEATHER_CITY_CAP      64 // Bytes including the terminating NUL.
#define WEATHER_TEMP_DISABLED INT16_MIN

typedef struct weather_settings_t {
    char    city[WEATHER_CITY_CAP]; // Empty selects exit-IP location.
    int16_t temperature_high_c;     // -40..85 or WEATHER_TEMP_DISABLED.
    uint8_t rain_percent;           // 0 disables; otherwise 1..100.
    uint8_t humidity_high_percent;  // 0 disables; otherwise 1..100.
} weather_settings_t;

void weather_settings_defaults(weather_settings_t *out);

// Persistence lives in config.c; this module owns validation and formatting.
esp_err_t weather_settings_validate(const weather_settings_t *settings);

// Copy a nonblank, valid UTF-8 city name to the display buffer, shortening it
// on a code point boundary if needed. Leaves out unchanged on failure.
bool weather_city_label(const char *city, char *out, size_t cap);

#endif
