#ifndef __VOICE_SETTINGS_H__
#define __VOICE_SETTINGS_H__

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#define VOICE_URL_CAP 256

typedef struct {
    char    info_url[VOICE_URL_CAP];
    uint8_t followup; // Legacy NVS field retained for firmware compatibility.
} voice_settings_t;

// Zeroes the settings to mark them as unconfigured. Persistence lives in config.c.
void voice_settings_defaults(voice_settings_t *settings);

// ESP_ERR_INVALID_ARG for NULL, an unterminated array or a disallowed URL.
// info_url is required: there is no built-in default OTA address, and the
// WebSocket address always comes from the info response.
esp_err_t voice_settings_validate(const voice_settings_t *settings);

#endif
