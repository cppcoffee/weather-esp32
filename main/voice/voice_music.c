#include "voice_music.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "config.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// At most one entry, including JSON escaping of the 255-byte ID and its name.
#define MUSIC_SELECTION_CAP (4 * 1024)

#define MUSIC_CONNECT_MS 1500
#define MUSIC_READ_MS    150
#define MUSIC_IDLE_MS    2500
#define RADIO_IDLE_MS    15000
#define RADIO_ID_PREFIX  "radio://"
#define MUSIC_LIST_PATH  "/xiaozhi/music/list"
#define MUSIC_PLAY_PATH  "/xiaozhi/music/play?id="
#define MUSIC_URL_CAP    (VOICE_URL_CAP + sizeof(MUSIC_PLAY_PATH) + 3 * MUSIC_ID_CAP)

static const char *log_tag = "music";

static bool
append_id(char *dst, size_t cap, const char *id)
{
    size_t bytes = strnlen(id, MUSIC_ID_CAP);
    if (bytes == 0 || bytes == MUSIC_ID_CAP || bytes * 3 >= cap) {
        return false;
    }
    const char *hex = "0123456789ABCDEF";
    for (size_t i = 0; i < bytes; ++i) {
        unsigned char c = (unsigned char)id[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || strchr("-._~", c)) {
            *dst++ = (char)c;
        } else {
            *dst++ = '%';
            *dst++ = hex[c >> 4];
            *dst++ = hex[c & 15];
        }
    }
    *dst = '\0';
    return true;
}

static esp_err_t
set_play_url(char *url, size_t origin, const char *id)
{
    memcpy(url + origin, MUSIC_PLAY_PATH, sizeof(MUSIC_PLAY_PATH));
    size_t start = origin + sizeof(MUSIC_PLAY_PATH) - 1;
    if (!id || !append_id(url + start, MUSIC_URL_CAP - start, id)) {
        return ESP_ERR_INVALID_ARG;
    }
    ESP_LOGI(log_tag, "selected %s", id);
    return ESP_OK;
}

// The media type identifies the framing. The decoder checks the actual audio frame.
static esp_err_t
on_header(esp_http_client_event_t *event)
{
    if (event->event_id == HTTP_EVENT_ON_HEADER && strcasecmp(event->header_key, "content-type") == 0) {
        bool *is_opus = event->user_data;
        *is_opus = strcmp(event->header_value, "application/x-opus-frames") == 0;
    }
    return ESP_OK;
}

static esp_err_t
open_get(const char *url, bool *is_opus, const voice_music_output_t *output, esp_http_client_handle_t *client)
{
    if (!output->active()) {
        return ESP_ERR_INVALID_STATE;
    }
    const esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = MUSIC_CONNECT_MS,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .event_handler = is_opus ? on_header : NULL,
        .user_data = is_opus,
    };
    *client = esp_http_client_init(&cfg);
    if (!*client) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = esp_http_client_open(*client, 0);
    if (err != ESP_OK) {
        return err;
    }
    if (!output->active()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (esp_http_client_fetch_headers(*client) < 0) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    int status = esp_http_client_get_status_code(*client);
    if (status != 200) {
        ESP_LOGW(log_tag, "HTTP status %d", status);
        return ESP_ERR_INVALID_RESPONSE;
    }
    return esp_http_client_set_timeout_ms(*client, MUSIC_READ_MS);
}

// A short read at a complete HTTP message is EOF. A transport close without
// message completion is not EOF, even when it happens between Opus records.
static esp_err_t
read_bytes(esp_http_client_handle_t client, void *dst, size_t cap, size_t *got, TickType_t idle,
           const voice_music_output_t *output)
{
    *got = 0;
    TickType_t last = xTaskGetTickCount();
    while (*got < cap) {
        if (!output->active()) {
            return ESP_ERR_INVALID_STATE;
        }
        size_t remaining = cap - *got;
        int    n = esp_http_client_read(client, (char *)dst + *got, (int)(remaining > 512 ? 512 : remaining));
        if (n > 0) {
            *got += (size_t)n;
            last = xTaskGetTickCount();
        } else if (n == -ESP_ERR_HTTP_EAGAIN) {
            if (xTaskGetTickCount() - last >= idle) {
                return ESP_ERR_TIMEOUT;
            }
        } else if (n == 0 && esp_http_client_is_complete_data_received(client)) {
            break;
        } else {
            return ESP_ERR_INVALID_RESPONSE;
        }
    }
    return ESP_OK;
}

static esp_err_t
select_song(char *url, size_t origin, size_t *next, const voice_music_output_t *output)
{
    size_t cap = MUSIC_URL_CAP - origin;
    int    len = snprintf(url + origin, cap, MUSIC_LIST_PATH "?index=%zu", *next);
    if (len < 0 || (size_t)len >= cap) {
        return ESP_ERR_INVALID_SIZE;
    }
    esp_http_client_handle_t client = NULL;
    esp_err_t                err = open_get(url, NULL, output, &client);
    char                    *json = NULL;
    size_t                   got = 0;
    if (err == ESP_OK) {
        json = heap_caps_malloc(MUSIC_SELECTION_CAP + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        err = json ? read_bytes(client, json, MUSIC_SELECTION_CAP + 1, &got, pdMS_TO_TICKS(MUSIC_IDLE_MS), output)
                   : ESP_ERR_NO_MEM;
    }
    if (client) {
        esp_http_client_cleanup(client);
    }
    if (err != ESP_OK || got > MUSIC_SELECTION_CAP) {
        free(json);
        return err != ESP_OK ? err : ESP_ERR_INVALID_SIZE;
    }
    json[got] = '\0';
    cJSON *root = cJSON_ParseWithLengthOpts(json, got + 1, NULL, true);
    free(json);
    const cJSON *songs = cJSON_GetObjectItemCaseSensitive(root, "songs");
    const cJSON *next_index = cJSON_GetObjectItemCaseSensitive(root, "next_index");
    int          count = cJSON_GetArraySize(songs);
    if (!cJSON_IsArray(songs) || count > 1) {
        err = ESP_ERR_INVALID_RESPONSE;
    } else if (count == 0) {
        err = ESP_ERR_NOT_FOUND;
    } else if (!cJSON_IsNumber(next_index) || next_index->valueint < 0
               || next_index->valuedouble != next_index->valueint)
    {
        err = ESP_ERR_INVALID_RESPONSE;
    } else {
        const cJSON *song = cJSON_GetArrayItem(songs, 0);
        const char  *id = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(song, "id"));
        if (set_play_url(url, origin, id) == ESP_OK) {
            // Advance before opening the stream so a broken track cannot stall sequential playback.
            *next = (size_t)next_index->valueint;
        } else {
            err = ESP_ERR_INVALID_RESPONSE;
        }
    }
    cJSON_Delete(root);
    return err;
}

esp_err_t
voice_music_play(const char *id, size_t *next, uint8_t packet[VOICE_RX_OPUS_MAX], const voice_music_output_t *output)
{
    voice_settings_t settings;
    esp_err_t        err = config_load_voice(&settings);
    if (err != ESP_OK) {
        return err;
    }
    // config_load_voice returns a validated URL, or an empty URL when not configured.
    const char *scheme_end = strstr(settings.info_url, "://");
    if (!scheme_end) {
        return ESP_ERR_INVALID_STATE;
    }
    const char *authority = scheme_end + 3;
    size_t      origin = (size_t)(authority - settings.info_url) + strcspn(authority, "/?");
    char        url[MUSIC_URL_CAP];
    memcpy(url, settings.info_url, origin);
    err = *id ? set_play_url(url, origin, id) : select_song(url, origin, next, output);
    if (err != ESP_OK) {
        return err;
    }

    esp_http_client_handle_t client = NULL;
    bool                     is_opus = false;
    err = open_get(url, &is_opus, output, &client);
    if (err == ESP_OK && !is_opus) {
        err = ESP_ERR_NOT_SUPPORTED;
    }
    // Internet stations can take longer to send first audio or another HLS segment.
    bool       radio = strncmp(id, RADIO_ID_PREFIX, sizeof(RADIO_ID_PREFIX) - 1) == 0;
    TickType_t idle = pdMS_TO_TICKS(radio ? RADIO_IDLE_MS : MUSIC_IDLE_MS);
    bool       played = false;
    while (err == ESP_OK) {
        uint8_t prefix[2];
        size_t  got;
        err = read_bytes(client, prefix, sizeof(prefix), &got, idle, output);
        if (err != ESP_OK || (got == 0 && played)) {
            break;
        }
        size_t len = got == sizeof(prefix) ? ((size_t)prefix[0] << 8) | prefix[1] : 0;
        if (!len || len > VOICE_RX_OPUS_MAX) {
            err = ESP_ERR_INVALID_RESPONSE;
            break;
        }
        err = read_bytes(client, packet, len, &got, idle, output);
        if (err == ESP_OK) {
            if (got != len) {
                err = ESP_ERR_INVALID_RESPONSE;
            } else if (!output->active()) {
                err = ESP_ERR_INVALID_STATE;
            } else {
                err = output->write_frame(output->ctx, packet, len);
                played = err == ESP_OK;
            }
        }
    }
    if (client) {
        esp_http_client_cleanup(client);
    }
    return err;
}
