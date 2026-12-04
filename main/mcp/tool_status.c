#include "device_mcp_internal.h"

#include "audio.h"
#include "config.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "net.h"
#include "net_time.h"

esp_err_t
mcp_tool_get_device_status(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result)
{
    (void)properties;
    int       volume;
    esp_err_t err = audio_get_volume(&volume);
    if (err != ESP_OK) {
        return err;
    }
    struct device_snapshot copy = mcp_snapshot();
    net_status_t           net = {0};
    net_get_status(&net);
    double uptime_s = (double)esp_timer_get_time() / 1000000.0;
    if (uptime_s < 0) {
        uptime_s = 0;
    }
    cJSON *json = cJSON_CreateObject();
    cJSON *speaker = json ? cJSON_AddObjectToObject(json, "audio_speaker") : NULL;
    cJSON *battery = json ? cJSON_AddObjectToObject(json, "battery") : NULL;
    cJSON *wifi = json ? cJSON_AddObjectToObject(json, "wifi") : NULL;
    cJSON *memory = json ? cJSON_AddObjectToObject(json, "memory") : NULL;
    bool   ok =
        speaker && battery && wifi && memory && cJSON_AddNumberToObject(speaker, "volume", volume)
        && cJSON_AddBoolToObject(battery, "available", copy.battery.valid)
        && (copy.battery.valid ? cJSON_AddNumberToObject(battery, "voltage_mv", copy.battery.voltage_mv)
                               : cJSON_AddNullToObject(battery, "voltage_mv"))
        && (copy.battery.valid ? cJSON_AddNumberToObject(battery, "percent", copy.battery.percent)
                               : cJSON_AddNullToObject(battery, "percent"))
        && cJSON_AddBoolToObject(battery, "power_status_available", copy.battery.power_status_valid)
        && (copy.battery.power_status_valid ? cJSON_AddBoolToObject(battery, "usb_powered", copy.battery.usb_present)
                                            : cJSON_AddNullToObject(battery, "usb_powered"))
        && (copy.battery.power_status_valid ? cJSON_AddBoolToObject(battery, "charging", copy.battery.charging)
                                            : cJSON_AddNullToObject(battery, "charging"))
        && mcp_add_timestamp(json, "read_at", net_synchronized_time(), 0)
        && cJSON_AddNumberToObject(json, "uptime_seconds", (double)(int64_t)uptime_s)
        && cJSON_AddStringToObject(json, "display_page", copy.display_page[0] ? copy.display_page : "placeholder")
        && cJSON_AddStringToObject(json, "sensor_model", copy.sensor_model[0] ? copy.sensor_model : "unknown")
        && cJSON_AddBoolToObject(wifi, "connected", net.connected)
        && (net.connected ? cJSON_AddStringToObject(wifi, "ssid", net.ssid) : cJSON_AddNullToObject(wifi, "ssid"))
        && (net.connected ? cJSON_AddNumberToObject(wifi, "rssi", net.rssi) : cJSON_AddNullToObject(wifi, "rssi"))
        && cJSON_AddNumberToObject(memory, "free_heap_bytes", (double)esp_get_free_heap_size())
        && cJSON_AddNumberToObject(memory, "free_internal_bytes", (double)esp_get_free_internal_heap_size());
    cJSON *intervals = ok ? cJSON_AddObjectToObject(json, "poll_intervals_seconds") : NULL;
    ok = intervals != NULL;
    for (config_poll_source_t source = 0; ok && source < CONFIG_POLL_COUNT; ++source) {
        ok = cJSON_AddNumberToObject(intervals, config_poll_source_name(source), config_poll_interval(source)) != NULL;
    }
    return mcp_send_json(result, json, ok);
}
