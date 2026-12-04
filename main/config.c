#include "config.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *log_tag = "config";

// Namespace and key names are part of the on-device format: renaming one
// silently discards settings saved by older firmware.
#define WIFI_NAMESPACE    "wifi"
#define KEY_SSID          "ssid"
#define KEY_PASS          "pass"
#define KEY_CHANNEL       "channel"
#define KEY_VOICE         "voice_v3"
#define KEY_WEATHER       "weather_v1"
#define AUDIO_NAMESPACE   "audio"
#define KEY_VOLUME        "volume"
#define POLLING_NAMESPACE "polling"

#define WIFI_CHANNEL_MAX 14
#define VOLUME_MAX       100

static struct {
    const char      *key;
    uint32_t         min_seconds;
    uint32_t         max_seconds;
    _Atomic uint32_t seconds;
    bool             write_uncertain; // Guarded by polling_write_lock.
} polling[CONFIG_POLL_COUNT] = {
    [CONFIG_POLL_WEATHER] = {"weather", 300, 21600, 1800, false},
    [CONFIG_POLL_SENSOR] = {"sensor", 30, 3600, 600, false},
    [CONFIG_POLL_WIFI_RSSI] = {"wifi_rssi", 10, 600, 30, false},
    [CONFIG_POLL_BATTERY] = {"battery", 30, 3600, 60, false},
};
static SemaphoreHandle_t polling_write_lock;

static bool
poll_interval_valid(config_poll_source_t source, uint32_t seconds)
{
    return (unsigned)source < CONFIG_POLL_COUNT && seconds >= polling[source].min_seconds
           && seconds <= polling[source].max_seconds;
}

static void
load_polling(void)
{
    nvs_handle_t handle;
    esp_err_t    err = nvs_open(POLLING_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        if (err != ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGW(log_tag, "using default poll intervals: %s", esp_err_to_name(err));
        }
        return;
    }
    for (config_poll_source_t source = 0; source < CONFIG_POLL_COUNT; ++source) {
        uint32_t seconds;
        err = nvs_get_u32(handle, polling[source].key, &seconds);
        if (err == ESP_OK && poll_interval_valid(source, seconds)) {
            atomic_store_explicit(&polling[source].seconds, seconds, memory_order_relaxed);
        } else if (err != ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGW(log_tag, "using default %s interval", polling[source].key);
        }
    }
    nvs_close(handle);
}

// NVS setters can write immediately. Skipping commit on error does not undo earlier writes.
static esp_err_t
commit_and_close(nvs_handle_t handle, esp_err_t err)
{
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err;
}

// Reads a string and reports its stored length (including the terminating
// NUL). Missing keys and undersized buffers both return false.
static bool
read_str(nvs_handle_t handle, const char *key, char *out, size_t cap, size_t *stored_len)
{
    size_t    length = cap;
    esp_err_t err = nvs_get_str(handle, key, out, &length);
    if (err != ESP_OK) {
        return false;
    }
    if (stored_len) {
        *stored_len = length;
    }
    return true;
}

// Reads a u8 and accepts it only when it is <= max. Callers keep the handle
// open so a single NVS read can validate several keys.
static bool
read_u8(nvs_handle_t handle, const char *key, uint8_t max, uint8_t *out)
{
    uint8_t value;
    if (nvs_get_u8(handle, key, &value) != ESP_OK || value > max) {
        return false;
    }
    *out = value;
    return true;
}

// Reads a blob of at most `size` bytes. A missing namespace or key surfaces as
// ESP_ERR_NVS_NOT_FOUND so callers can apply their own defaults. `stored_len`
// receives the actual stored size on success.
static esp_err_t
read_blob(const char *ns, const char *key, void *out, size_t size, size_t *stored_len)
{
    nvs_handle_t handle;
    esp_err_t    err = nvs_open(ns, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return err;
    }
    size_t length = size;
    err = nvs_get_blob(handle, key, out, &length);
    nvs_close(handle);
    if (err == ESP_OK && stored_len) {
        *stored_len = length;
    }
    return err;
}

typedef void (*blob_defaults_fn)(void *out);
typedef esp_err_t (*blob_adopt_fn)(void *out, const void *raw, size_t stored_len);

// Shared load path for persisted structs: defaults when missing, otherwise let
// `adopt` validate/migrate the raw blob. `raw` is only scratch of `size` bytes.
static esp_err_t
load_blob(const char *ns, const char *key, void *out, void *raw, size_t size, blob_defaults_fn defaults,
          blob_adopt_fn adopt)
{
    memset(raw, 0, size);
    size_t    stored_len = 0;
    esp_err_t err = read_blob(ns, key, raw, size, &stored_len);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        defaults(out);
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }
    return adopt(out, raw, stored_len);
}

static esp_err_t
write_weather(nvs_handle_t handle, const weather_settings_t *weather)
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

static void
voice_defaults(void *out)
{
    voice_settings_defaults(out);
}

static esp_err_t
adopt_voice(void *out, const void *raw, size_t stored_len)
{
    voice_settings_t loaded = *(const voice_settings_t *)raw;
    // Older firmware stored only the URL in this blob; keep follow-up enabled
    // for those devices.
    if (stored_len == sizeof(loaded.info_url)) {
        loaded.followup = 1;
    } else if (stored_len != sizeof(loaded)) {
        return ESP_ERR_NVS_INVALID_LENGTH;
    }
    esp_err_t err = voice_settings_validate(&loaded);
    if (err == ESP_OK) {
        *(voice_settings_t *)out = loaded;
    }
    return err;
}

static void
weather_defaults(void *out)
{
    weather_settings_defaults(out);
}

static esp_err_t
adopt_weather(void *out, const void *raw, size_t stored_len)
{
    if (stored_len != sizeof(weather_settings_t)) {
        return ESP_ERR_NVS_INVALID_LENGTH;
    }
    const weather_settings_t *loaded = raw;
    esp_err_t                 err = weather_settings_validate(loaded);
    if (err == ESP_OK) {
        *(weather_settings_t *)out = *loaded;
    }
    return err;
}

esp_err_t
config_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) {
        return err;
    }
    polling_write_lock = xSemaphoreCreateMutex();
    if (!polling_write_lock) {
        return ESP_ERR_NO_MEM;
    }
    load_polling();
    return ESP_OK;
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
    size_t ssid_len = 0;
    bool   ok = read_str(handle, KEY_SSID, ssid, ssid_cap, &ssid_len) && ssid_len > 1
              && read_str(handle, KEY_PASS, pass, pass_cap, NULL);
    if (ok && channel) {
        uint8_t saved;
        if (read_u8(handle, KEY_CHANNEL, WIFI_CHANNEL_MAX, &saved)) {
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
    (void)read_u8(handle, KEY_CHANNEL, WIFI_CHANNEL_MAX, &saved);
    if (saved != channel && read_str(handle, KEY_SSID, stored, sizeof(stored), NULL)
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
        err = write_weather(handle, weather);
    }
    return commit_and_close(handle, err);
}

esp_err_t
config_load_voice(voice_settings_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    voice_settings_t raw;
    return load_blob(WIFI_NAMESPACE, KEY_VOICE, out, &raw, sizeof(raw), voice_defaults, adopt_voice);
}

esp_err_t
config_load_weather(weather_settings_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }
    weather_settings_t raw;
    return load_blob(WIFI_NAMESPACE, KEY_WEATHER, out, &raw, sizeof(raw), weather_defaults, adopt_weather);
}

int
config_load_volume(int fallback)
{
    nvs_handle_t handle;
    uint8_t      saved;
    if (nvs_open(AUDIO_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) {
        return fallback;
    }
    int volume = read_u8(handle, KEY_VOLUME, VOLUME_MAX, &saved) ? saved : fallback;
    nvs_close(handle);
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
    return commit_and_close(handle, err);
}

const char *
config_poll_source_name(config_poll_source_t source)
{
    return (unsigned)source < CONFIG_POLL_COUNT ? polling[source].key : NULL;
}

uint32_t
config_poll_interval(config_poll_source_t source)
{
    return (unsigned)source < CONFIG_POLL_COUNT ? atomic_load_explicit(&polling[source].seconds, memory_order_relaxed)
                                                : 0;
}

esp_err_t
config_set_poll_interval(config_poll_source_t source, uint32_t seconds)
{
    if (!poll_interval_valid(source, seconds)) {
        return ESP_ERR_INVALID_ARG;
    }
    if (!polling_write_lock) {
        return ESP_ERR_INVALID_STATE;
    }
    xSemaphoreTake(polling_write_lock, portMAX_DELAY);
    esp_err_t err = ESP_OK;
    if (polling[source].write_uncertain || config_poll_interval(source) != seconds) {
        nvs_handle_t handle;
        err = nvs_open(POLLING_NAMESPACE, NVS_READWRITE, &handle);
        if (err == ESP_OK) {
            err = commit_and_close(handle, nvs_set_u32(handle, polling[source].key, seconds));
        }
        if (err == ESP_OK) {
            polling[source].write_uncertain = false;
            atomic_store_explicit(&polling[source].seconds, seconds, memory_order_relaxed);
        } else if (err == ESP_ERR_NVS_REMOVE_FAILED) {
            // The new value may take effect after NVS recovery, even though the running value did not change.
            polling[source].write_uncertain = true;
            ESP_LOGW(log_tag, "%s interval may change after reboot; NVS write could not be confirmed",
                     polling[source].key);
        }
    }
    xSemaphoreGive(polling_write_lock);
    return err;
}
