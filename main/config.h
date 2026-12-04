#ifndef __CONFIG_H__
#define __CONFIG_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "voice_settings.h"
#include "weather_settings.h"

// Persisted settings live in NVS. This module owns every app-level namespace,
// key and commit boundary so the rest of the firmware never opens NVS directly.

#define WIFI_SSID_CAP 33
#define WIFI_PASS_CAP 65

// Initializes the NVS partition. Call once before any other config_* function.
esp_err_t config_init(void);

// Loads the stored Wi-Fi credentials. Returns false when nothing usable is
// stored; ssid and pass keep whatever the caller initialized. channel is
// updated only when a valid 0..14 value is stored, otherwise left untouched.
bool config_load_wifi(char *ssid, size_t ssid_cap, char *pass, size_t pass_cap, uint8_t *channel);

// Erases the stored Wi-Fi credentials and channel. Voice, weather and volume
// settings are kept.
esp_err_t config_forget_wifi(void);

// Stores the channel reported by the AP when it changed for the stored SSID,
// avoiding a flash write on every reconnect.
void config_save_channel(const char *ssid, uint8_t channel);

// Stores one portal submission. A write error can leave earlier keys updated.
// voice is required; NULL weather leaves the stored weather settings untouched.
esp_err_t config_save_portal(const char *ssid, const char *pass, const voice_settings_t *voice,
                             const weather_settings_t *weather);

// Missing entries yield defaults and ESP_OK. Other errors leave out untouched:
// callers must not use a half-configured service after a failed load.
esp_err_t config_load_voice(voice_settings_t *out);
esp_err_t config_load_weather(weather_settings_t *out);

// Returns fallback when no valid volume is stored or NVS is unavailable.
int       config_load_volume(int fallback);
esp_err_t config_save_volume(int volume);

typedef enum {
    CONFIG_POLL_WEATHER,
    CONFIG_POLL_SENSOR,
    CONFIG_POLL_WIFI_RSSI,
    CONFIG_POLL_BATTERY,
    CONFIG_POLL_COUNT,
} config_poll_source_t;

const char *config_poll_source_name(config_poll_source_t source);
uint32_t    config_poll_interval(config_poll_source_t source);
// The running interval changes only on success. ESP_ERR_NVS_REMOVE_FAILED
// leaves it unchanged for now, but NVS recovery at reboot may load the new value.
esp_err_t config_set_poll_interval(config_poll_source_t source, uint32_t seconds);

#endif
