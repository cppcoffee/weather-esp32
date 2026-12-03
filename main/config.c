#include "config.h"

#include <string.h>

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *log_tag = "config";

// Namespace and key names are part of the on-device format: renaming one
// silently discards settings saved by older firmware.
#define WIFI_NAMESPACE  "wifi"
#define KEY_SSID        "ssid"
#define KEY_PASS        "pass"
#define KEY_CHANNEL     "channel"
#define KEY_VOICE       "voice_v3"
#define KEY_WEATHER     "weather_v1"
#define AUDIO_NAMESPACE "audio"
#define KEY_VOLUME      "volume"

#define WIFI_CHANNEL_MAX 14
#define VOLUME_MAX       100

static esp_err_t
stage_weather(nvs_handle_t handle, const weather_settings_t *weather)
{
    // Copy field by field so padding bytes stay deterministic in the blob.
    weather_settings_t stored = {
        .temperature_high_c = weather->temperature_high_c,
        .rain_percent = weather->rain_percent,
        .humidity_high_percent = weather->humidity_high_percent,
    };
    strcpy(stored.city, weather->city);
    return nvs_set_blob(handle, KEY_WEATHER, &stored, sizeof(stored));
}

esp_err_t
config_init(void)
{
    return nvs_flash_init();
}

bool
config_load_wifi(char *ssid, size_t ssid_cap, char *pass, size_t pass_cap, uint8_t *channel)
{
    if (!ssid || !pass || ssid_cap == 0 || pass_cap == 0) {
        return false;
    }
    nvs_handle_t handle;
    if (nvs_open(WIFI_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }
    size_t ssid_len = ssid_cap, pass_len = pass_cap;
    bool   ok = nvs_get_str(handle, KEY_SSID, ssid, &ssid_len) == ESP_OK && ssid_len > 1
              && nvs_get_str(handle, KEY_PASS, pass, &pass_len) == ESP_OK;
    if (ok && channel) {
        uint8_t saved;
        if (nvs_get_u8(handle, KEY_CHANNEL, &saved) == ESP_OK && saved <= WIFI_CHANNEL_MAX) {
            *channel = saved;
        }
    }
    nvs_close(handle);
    return ok;
}

esp_err_t
config_forget_wifi(void)
{
    nvs_handle_t handle;
    esp_err_t    err = nvs_open(WIFI_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    esp_err_t ssid_err = nvs_erase_key(handle, KEY_SSID);
    esp_err_t pass_err = nvs_erase_key(handle, KEY_PASS);
    (void)nvs_erase_key(handle, KEY_CHANNEL);
    if ((ssid_err != ESP_OK && ssid_err != ESP_ERR_NVS_NOT_FOUND)
        || (pass_err != ESP_OK && pass_err != ESP_ERR_NVS_NOT_FOUND))
    {
        ESP_LOGW(log_tag, "failed to erase WiFi credentials: %s / %s", esp_err_to_name(ssid_err),
                 esp_err_to_name(pass_err));
        err = ssid_err != ESP_OK && ssid_err != ESP_ERR_NVS_NOT_FOUND ? ssid_err : pass_err;
    }
    esp_err_t commit_err = nvs_commit(handle);
    nvs_close(handle);
    return err != ESP_OK ? err : commit_err;
}

void
config_save_channel(const char *ssid, uint8_t channel)
{
    if (!ssid || channel == 0 || channel > WIFI_CHANNEL_MAX) {
        return;
    }
    nvs_handle_t handle;
    if (nvs_open(WIFI_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) {
        return;
    }
    uint8_t saved = 0;
    char    stored[WIFI_SSID_CAP];
    size_t  len = sizeof(stored);
    (void)nvs_get_u8(handle, KEY_CHANNEL, &saved);
    if (saved != channel && nvs_get_str(handle, KEY_SSID, stored, &len) == ESP_OK
        && strncmp(stored, ssid, sizeof(stored)) == 0 && nvs_set_u8(handle, KEY_CHANNEL, channel) == ESP_OK)
    {
        (void)nvs_commit(handle);
    }
    nvs_close(handle);
}

esp_err_t
config_save_portal(const char *ssid, const char *pass, const voice_settings_t *voice, const weather_settings_t *weather)
{
    if (!ssid || !pass || !voice) {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = voice_settings_validate(voice);
    if (err == ESP_OK && weather) {
        err = weather_settings_validate(weather);
    }
    if (err != ESP_OK) {
        return err;
    }

    nvs_handle_t handle;
    err = nvs_open(WIFI_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_str(handle, KEY_SSID, ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(handle, KEY_PASS, pass);
    }
    if (err == ESP_OK) {
        err = nvs_set_u8(handle, KEY_CHANNEL, 0);
    }
    if (err == ESP_OK) {
        err = nvs_set_blob(handle, KEY_VOICE, voice, sizeof(*voice));
    }
    if (err == ESP_OK && weather) {
        err = stage_weather(handle, weather);
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}

// Older firmware stored only the URL in this blob; keep follow-up enabled for
// those devices.
static esp_err_t
load_voice_blob(nvs_handle_t handle, voice_settings_t *out)
{
    voice_settings_t loaded = {0};
    size_t           length = sizeof(loaded);
    esp_err_t        err = nvs_get_blob(handle, KEY_VOICE, &loaded, &length);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        voice_settings_defaults(out);
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }
    if (length == sizeof(loaded.info_url)) {
        loaded.followup = 1;
    } else if (length != sizeof(loaded)) {
        return ESP_ERR_NVS_INVALID_LENGTH;
    }
    err = voice_settings_validate(&loaded);
    if (err == ESP_OK) {
        *out = loaded;
    }
    return err;
}

esp_err_t
config_load_voice(voice_settings_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t handle;
    esp_err_t    err = nvs_open(WIFI_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        voice_settings_defaults(out);
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }
    err = load_voice_blob(handle, out);
    nvs_close(handle);
    return err;
}

esp_err_t
config_load_weather(weather_settings_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t handle;
    esp_err_t    err = nvs_open(WIFI_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        weather_settings_defaults(out);
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }
    weather_settings_t loaded;
    size_t             length = sizeof(loaded);
    err = nvs_get_blob(handle, KEY_WEATHER, &loaded, &length);
    nvs_close(handle);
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

int
config_load_volume(int fallback)
{
    int          volume = fallback;
    nvs_handle_t handle;
    if (nvs_open(AUDIO_NAMESPACE, NVS_READONLY, &handle) == ESP_OK) {
        uint8_t saved;
        if (nvs_get_u8(handle, KEY_VOLUME, &saved) == ESP_OK && saved <= VOLUME_MAX) {
            volume = saved;
        }
        nvs_close(handle);
    }
    return volume;
}

esp_err_t
config_save_volume(int volume)
{
    if (volume < 0 || volume > VOLUME_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t handle;
    esp_err_t    err = nvs_open(AUDIO_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(handle, KEY_VOLUME, (uint8_t)volume);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}
