#include "device_mcp_internal.h"

#include <math.h>
#include <stdio.h>

#include "esp_mcp_engine.h"

enum tool_property_kind {
    PROPERTY_STRING,
    PROPERTY_INTEGER,
    PROPERTY_STRING_DEFAULT,
    PROPERTY_INTEGER_RANGE,
};

struct tool_property_spec {
    const char             *name;
    enum tool_property_kind kind;
    int                     min_value;     // PROPERTY_INTEGER_RANGE
    int                     max_value;     // PROPERTY_INTEGER_RANGE
    const char             *default_value; // PROPERTY_STRING_DEFAULT
};

// read_only and idempotent are published as the MCP readOnlyHint and idempotentHint annotations.
struct device_tool_spec {
    const char                      *name;
    const char                      *description;
    esp_mcp_tool_callback_ex_t       callback;
    bool                             read_only;
    bool                             idempotent;
    const struct tool_property_spec *properties; // NULL or terminated by an empty name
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

static const struct tool_property_spec volume_properties[] = {
    {.name = "volume", .kind = PROPERTY_INTEGER_RANGE, .min_value = 0, .max_value = 100},
    {0},
};

static const struct tool_property_spec music_properties[] = {
    {.name = "id", .kind = PROPERTY_STRING_DEFAULT, .default_value = ""},
    {0},
};

static const struct tool_property_spec poll_interval_properties[] = {
    {.name = "source", .kind = PROPERTY_STRING},
    {.name = "seconds", .kind = PROPERTY_INTEGER},
    {0},
};

static const struct device_tool_spec device_tools[] = {
    {"self.get_current_time", "Read device local time; synchronized=false means time is unavailable.",
     mcp_tool_get_time, true, true, NULL},
    {"self.get_weather_forecast",
     "Read cached five-day/21-hour forecast plus current conditions, UV index, "
     "with the configured refresh_interval_seconds, "
     "and sunrise/sunset; no network. age: monotonic seconds; weather_code: "
     "WMO, unmapped=unknown. "
     "precip_probability: forecast percent, not observed rain. Hours: API "
     "order at fetch, each with local date "
     "(YYYY-MM-DD) and hour. A repeated local hour may appear twice near a "
     "clock change.",
     mcp_tool_get_forecast, true, true, NULL},
    {"self.get_sensor_reading",
     "Read device temperature, humidity, barometric pressure (hPa), sampled_at, "
     "sample_age_seconds, and up to 3h pressure trend; available=false means no valid reading.",
     mcp_tool_get_sensor, true, true, NULL},
    {"self.get_device_status",
     "Read battery percentage (estimated) and voltage, whether USB power is present and whether charging is active. "
     "Use for battery level or charging questions. In battery, available=false means percent/voltage are unavailable; "
     "power_status_available=false means USB/charging status is unknown. USB connected but not charging does not prove "
     "the battery is full. Also returns speaker volume (0–100), sensor_model, WiFi SSID/RSSI and "
     "poll_intervals_seconds with the same configured value for weather, sensor, wifi_rssi and battery.",
     mcp_tool_get_device_status, true, true, NULL},
    {"self.audio_speaker.set_volume",
     "Set the speaker volume (integer 0–100). Returns volume and saved=true "
     "after applying and saving for reboot.",
     mcp_tool_set_volume, false, true, volume_properties},
    {"self.audio_speaker.play_music",
     "Queue one song or live radio station after this voice reply, only on an explicit playback request. For "
     "named, random or radio playback, call music_search first and pass its exact id; never invent an id. "
     "Omit id or use an empty id for sequential songs only. A later accepted request replaces the pending selection. "
     "queued=true means accepted, not playing; only the last accepted item plays.",
     mcp_tool_queue_music, false, false, music_properties},
    {"self.device.set_poll_interval",
     "Set and persist the shared collection interval when explicitly requested. This changes the interval for "
     "weather, indoor sensors, displayed Wi-Fi RSSI and battery voltage together. Use source=weather and integer "
     "seconds from 300 to 21600. The legacy source names sensor, wifi_rssi and battery also update the shared "
     "interval. Read it with self.get_device_status. saved=true means applied and saved for reboot.",
     mcp_tool_set_poll_interval, false, true, poll_interval_properties},
};

static esp_err_t
add_property(esp_mcp_tool_t *tool, const struct tool_property_spec *spec)
{
    esp_mcp_property_t *property = NULL;
    switch (spec->kind) {
    case PROPERTY_STRING:
        property = esp_mcp_property_create(spec->name, ESP_MCP_PROPERTY_TYPE_STRING);
        break;
    case PROPERTY_INTEGER:
        property = esp_mcp_property_create(spec->name, ESP_MCP_PROPERTY_TYPE_INTEGER);
        break;
    case PROPERTY_STRING_DEFAULT:
        property = esp_mcp_property_create_with_string(spec->name, spec->default_value);
        break;
    case PROPERTY_INTEGER_RANGE:
        property = esp_mcp_property_create_with_range(spec->name, spec->min_value, spec->max_value);
        break;
    }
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
                 spec->read_only ? "true" : "false", spec->idempotent ? "true" : "false");
        esp_err_t err = esp_mcp_tool_set_annotations_json(tool, annotations);
        for (const struct tool_property_spec *prop = spec->properties; err == ESP_OK && prop && prop->name; prop++) {
            err = add_property(tool, prop);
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
