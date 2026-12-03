#include "weather_settings.h"

#include <string.h>

#define WEATHER_SETTINGS_NAMESPACE "wifi"
#define WEATHER_SETTINGS_KEY       "weather_v1"

static bool
city_space(uint32_t cp)
{
    return cp == ' ' || cp == 0x00a0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200a) || cp == 0x202f || cp == 0x205f
           || cp == 0x3000;
}

// Validate the whole name, even if only a prefix will fit on the display.
static size_t
city_prefix(const char *city, size_t length, size_t limit)
{
    size_t prefix = 0;
    for (size_t i = 0; i < length;) {
        uint32_t cp = (uint8_t)city[i++];
        uint32_t minimum = 0;
        size_t   remaining = 0;
        if (cp >= 0xf0 && cp <= 0xf4) {
            cp &= 0x07;
            minimum = 0x10000;
            remaining = 3;
        } else if (cp >= 0xe0 && cp <= 0xef) {
            cp &= 0x0f;
            minimum = 0x800;
            remaining = 2;
        } else if (cp >= 0xc2 && cp <= 0xdf) {
            cp &= 0x1f;
            minimum = 0x80;
            remaining = 1;
        } else if (cp >= 0x80) {
            return 0;
        }
        if (remaining > length - i) {
            return 0;
        }
        for (; remaining; remaining--) {
            uint8_t byte = (uint8_t)city[i++];
            if ((byte & 0xc0) != 0x80) {
                return 0;
            }
            cp = (cp << 6) | (byte & 0x3f);
        }
        if (cp < minimum || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff) || cp < 0x20 || (cp >= 0x7f && cp <= 0x9f)
            || cp == 0x2028 || cp == 0x2029)
        {
            return 0;
        }
        if (i <= limit && !city_space(cp)) {
            prefix = i;
        }
    }
    return prefix;
}

bool
weather_city_label(const char *city, char *out, size_t cap)
{
    if (!city || !out || !cap) {
        return false;
    }
    size_t length = city_prefix(city, strlen(city), cap - 1);
    if (!length) {
        return false;
    }
    memcpy(out, city, length);
    out[length] = '\0';
    return true;
}

void
weather_settings_defaults(weather_settings_t *out)
{
    *out = (weather_settings_t){.temperature_high_c = WEATHER_TEMP_DISABLED};
}

esp_err_t
weather_settings_validate(const weather_settings_t *settings)
{
    if (!settings || settings->rain_percent > 100 || settings->humidity_high_percent > 100
        || (settings->temperature_high_c != WEATHER_TEMP_DISABLED
            && (settings->temperature_high_c < -40 || settings->temperature_high_c > 85)))
    {
        return ESP_ERR_INVALID_ARG;
    }
    const char *end = memchr(settings->city, '\0', sizeof(settings->city));
    if (!end) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t length = end - settings->city;
    return length && !city_prefix(settings->city, length, length) ? ESP_ERR_INVALID_ARG : ESP_OK;
}

esp_err_t
weather_settings_load(weather_settings_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t nvs;
    esp_err_t    err = nvs_open(WEATHER_SETTINGS_NAMESPACE, NVS_READONLY, &nvs);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        weather_settings_defaults(out);
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }

    weather_settings_t loaded;
    size_t             length = sizeof(loaded);
    err = nvs_get_blob(nvs, WEATHER_SETTINGS_KEY, &loaded, &length);
    nvs_close(nvs);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        weather_settings_defaults(out);
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }
    if (length != sizeof(loaded)) {
        return ESP_ERR_NVS_INVALID_LENGTH;
    }
    err = weather_settings_validate(&loaded);
    if (err == ESP_OK) {
        *out = loaded;
    }
    return err;
}

esp_err_t
weather_settings_store(nvs_handle_t nvs, const weather_settings_t *settings)
{
    esp_err_t err = weather_settings_validate(settings);
    if (err != ESP_OK) {
        return err;
    }
    weather_settings_t stored = {
        .temperature_high_c = settings->temperature_high_c,
        .rain_percent = settings->rain_percent,
        .humidity_high_percent = settings->humidity_high_percent,
    };
    strcpy(stored.city, settings->city);
    return nvs_set_blob(nvs, WEATHER_SETTINGS_KEY, &stored, sizeof(stored));
}
