#include "device_mcp_internal.h"

#include <math.h>
#include <stdio.h>

#include "esp_mcp_engine.h"

enum tool_arg {
    TOOL_NO_ARG,
    TOOL_VOLUME_ARG,
    TOOL_PAGE_ARG,
    TOOL_PLAY_MUSIC,
    TOOL_POLL_INTERVAL,
};

struct device_tool_spec {
    const char                *name;
    const char                *description;
    esp_mcp_tool_callback_ex_t callback;
    enum tool_arg              arg;
};

esp_err_t
mcp_send_json(esp_mcp_tool_result_t *result, cJSON *json, bool complete)
{
    char *text = complete ? cJSON_PrintUnformatted(json) : NULL;
    cJSON_Delete(json);
    if (!text) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = esp_mcp_tool_result_add_text(result, text);
    cJSON_free(text);
    return err;
}

double
mcp_round2(double value)
{
    // Strip 32-bit float -> double promotion noise (e.g. 11.7f
    // -> 11.699999809265137) so MCP tool JSON stays compact for LLM prefill.
    return round(value * 100.0) / 100.0;
}

static const struct device_tool_spec device_tools[] = {
    {"self.get_current_time", "Read device local time; synchronized=false means time is unavailable.",
     mcp_tool_get_time, TOOL_NO_ARG},
    {"self.get_weather_forecast",
     "Read cached five-day/21-hour forecast plus current conditions, UV index, "
     "with the configured refresh_interval_seconds, "
     "and sunrise/sunset; no network. age: monotonic seconds; weather_code: "
     "WMO, unmapped=unknown. "
     "precip_probability: forecast percent, not observed rain. Hours: API "
     "order at fetch, each with local date "
     "(YYYY-MM-DD) and hour. A repeated local hour may appear twice near a "
     "clock change.",
     mcp_tool_get_forecast, TOOL_NO_ARG},
    {"self.get_sensor_reading",
     "Read device temperature, humidity, barometric pressure (hPa), "
     "sensor_model, sampled_at, sample_age_seconds, "
     "and up to 3h pressure trend; available=false means no valid reading.",
     mcp_tool_get_sensor, TOOL_NO_ARG},
    {"self.get_device_status",
     "Read battery percentage (estimated) and voltage, whether USB power is present and whether charging is active. "
     "Use for battery level or charging questions. In battery, available=false means percent/voltage are unavailable; "
     "power_status_available=false means USB/charging status is unknown. USB connected but not charging does not prove "
     "the battery is full. Also returns speaker volume (0–100), read_at, display_page, uptime_seconds, sensor_model, "
     "WiFi SSID/RSSI, free memory and poll_intervals_seconds for weather, sensor, wifi_rssi and battery.",
     mcp_tool_get_device_status, TOOL_NO_ARG},
    {"self.audio_speaker.set_volume",
     "Set the speaker volume (integer 0–100). Returns volume and saved=true "
     "after applying and saving for reboot.",
     mcp_tool_set_volume, TOOL_VOLUME_ARG},
    {"self.display.set_page",
     "Switch the device e-paper display. Required page: daily (five-day forecast), hourly (hourly forecast), or next "
     "(toggle only when the user gives no target). Use only when asked to change what is displayed, not to answer a "
     "weather question. queued=true means the display task accepted the request; queued=false means it was not queued.",
     mcp_tool_set_display_page, TOOL_PAGE_ARG},
    {"self.audio_speaker.play_music",
     "Queue one song or live radio station after this voice reply, only on an explicit playback request. For "
     "named, random or radio playback, call music_search first and pass its exact id; never invent an id. "
     "Omit id or use an empty id for sequential songs only. A later accepted request replaces the pending selection. "
     "queued=true means accepted, not playing; only the last accepted item plays.",
     mcp_tool_queue_music, TOOL_PLAY_MUSIC},
    {"self.device.set_poll_interval",
     "Only when explicitly requested, set and persist one data collection interval. Required source and integer "
     "seconds: weather=300–21600, sensor=30–3600, wifi_rssi=10–600, battery=30–3600 (battery voltage only). "
     "Read current intervals with self.get_device_status. saved=true means applied and saved for reboot.",
     mcp_tool_set_poll_interval, TOOL_POLL_INTERVAL},
};

static esp_err_t
add_property(esp_mcp_tool_t *tool, esp_mcp_property_t *property)
{
    if (!property) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = esp_mcp_tool_add_property(tool, property);
    if (err != ESP_OK) {
        esp_mcp_property_destroy(property);
    }
    return err;
}

static esp_err_t
register_tools(esp_mcp_t *mcp)
{
    for (size_t i = 0; i < sizeof(device_tools) / sizeof(device_tools[0]); i++) {
        const struct device_tool_spec *spec = &device_tools[i];
        esp_mcp_tool_t *tool = esp_mcp_tool_create_ex(spec->name, NULL, spec->description, spec->callback);
        if (!tool) {
            return ESP_ERR_NO_MEM;
        }
        char annotations[128];
        snprintf(annotations, sizeof(annotations),
                 "{\"readOnlyHint\":%s,\"destructiveHint\":false,\"idempotentHint\":%s,\"openWorldHint\":false}",
                 spec->arg == TOOL_NO_ARG ? "true" : "false",
                 (spec->arg == TOOL_PAGE_ARG || spec->arg == TOOL_PLAY_MUSIC) ? "false" : "true");
        esp_err_t err = esp_mcp_tool_set_annotations_json(tool, annotations);
        if (err == ESP_OK) {
            switch (spec->arg) {
            case TOOL_NO_ARG:
                break;
            case TOOL_VOLUME_ARG:
                err = add_property(tool, esp_mcp_property_create_with_range("volume", 0, 100));
                break;
            case TOOL_PAGE_ARG:
                err = add_property(tool, esp_mcp_property_create("page", ESP_MCP_PROPERTY_TYPE_STRING));
                break;
            case TOOL_PLAY_MUSIC:
                err = add_property(tool, esp_mcp_property_create_with_string("id", ""));
                break;
            case TOOL_POLL_INTERVAL:
                err = add_property(tool, esp_mcp_property_create("source", ESP_MCP_PROPERTY_TYPE_STRING));
                if (err == ESP_OK) {
                    err = add_property(tool, esp_mcp_property_create("seconds", ESP_MCP_PROPERTY_TYPE_INTEGER));
                }
                break;
            }
        }
        if (err == ESP_OK) {
            err = esp_mcp_add_tool(mcp, tool);
        }
        if (err != ESP_OK) {
            esp_mcp_tool_destroy(tool);
            return err;
        }
    }
    return ESP_OK;
}

esp_err_t
device_mcp_create(esp_mcp_t **out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_mcp_t *mcp = NULL;
    esp_err_t  err = esp_mcp_create(&mcp);
    if (err != ESP_OK) {
        return err;
    }
    err = register_tools(mcp);
    if (err != ESP_OK) {
        esp_mcp_destroy(mcp);
        return err;
    }
    *out = mcp;
    return ESP_OK;
}
