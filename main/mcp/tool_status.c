#include "device_mcp_internal.h"

#include "audio.h"
#include "config.h"
#include "net.h"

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
    cJSON *json = cJSON_CreateObject();
    cJSON *speaker = json ? cJSON_AddObjectToObject(json, "audio_speaker") : NULL;
    cJSON *battery = json ? cJSON_AddObjectToObject(json, "battery") : NULL;
    cJSON *wifi = json ? cJSON_AddObjectToObject(json, "wifi") : NULL;
    bool   ok =
        speaker && battery && wifi && cJSON_AddNumberToObject(speaker, "volume", volume)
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
        && cJSON_AddStringToObject(json, "sensor_model", copy.sensor_model[0] ? copy.sensor_model : "unknown")
        && cJSON_AddBoolToObject(wifi, "connected", net.connected)
        && (net.connected ? cJSON_AddStringToObject(wifi, "ssid", net.ssid) : cJSON_AddNullToObject(wifi, "ssid"))
        && (net.connected ? cJSON_AddNumberToObject(wifi, "rssi", net.rssi) : cJSON_AddNullToObject(wifi, "rssi"));
    cJSON *intervals = ok ? cJSON_AddObjectToObject(json, "poll_intervals_seconds") : NULL;
    ok = intervals != NULL;
    uint32_t seconds = config_poll_interval();
    for (config_poll_source_t source = 0; ok && source < CONFIG_POLL_COUNT; ++source) {
        ok = cJSON_AddNumberToObject(intervals, config_poll_source_name(source), seconds) != NULL;
    }
    return mcp_send_json(result, json, ok);
}
