#include "device_mcp_internal.h"

#include <math.h>

#include "esp_timer.h"

#define PRESSURE_WINDOW_US          (3LL * 3600 * 1000000)
#define PRESSURE_MIN_SPAN_US        (30LL * 60 * 1000000)

esp_err_t
mcp_tool_get_sensor(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result)
{
    (void)properties;
    struct device_snapshot copy = mcp_snapshot();
    sensor_reading_t       sensor = copy.sensor.reading;
    int64_t                now_us = esp_timer_get_time();
    bool available = sensor.valid && isfinite(sensor.temperature_c) && isfinite(sensor.humidity_percent)
                     && sensor.humidity_percent >= 0 && sensor.humidity_percent <= 100;
    bool pressure_ok =
        available && isfinite(sensor.pressure_hpa) && sensor.pressure_hpa >= 300 && sensor.pressure_hpa <= 1100;
    cJSON *json = cJSON_CreateObject();
    bool   ok = json && cJSON_AddBoolToObject(json, "available", available)
              && cJSON_AddStringToObject(json, "source", "local_sensor")
              && cJSON_AddStringToObject(json, "sensor_model", copy.sensor_model[0] ? copy.sensor_model : "unknown");
    if (ok && available) {
        int     offset = mcp_timezone_known(&copy.weather) ? copy.weather.utc_offset : 0;
        int64_t elapsed_us = now_us - copy.sensor.sampled_uptime_us;
        double  age = elapsed_us > 0 ? (double)elapsed_us / 1000000.0 : 0;
        ok = cJSON_AddNumberToObject(json, "temperature_c", mcp_round2(sensor.temperature_c))
             && cJSON_AddNumberToObject(json, "humidity_percent", mcp_round2(sensor.humidity_percent))
             && (pressure_ok ? cJSON_AddNumberToObject(json, "pressure_hpa", mcp_round2(sensor.pressure_hpa))
                             : cJSON_AddNullToObject(json, "pressure_hpa"))
             && mcp_add_timestamp(json, "sampled_at", copy.sensor.sampled_at, offset)
             && cJSON_AddNumberToObject(json, "sample_age_seconds", mcp_round2(age));
        if (ok && pressure_ok && copy.pressure_count >= 2) {
            size_t oldest_idx =
                (copy.pressure_head + PRESSURE_HISTORY_CAP - copy.pressure_count) % PRESSURE_HISTORY_CAP;
            const struct pressure_point *ref = NULL;
            for (size_t i = 0; i < copy.pressure_count; i++) {
                size_t idx = (oldest_idx + i) % PRESSURE_HISTORY_CAP;
                if (now_us - copy.pressure_history[idx].uptime_us <= PRESSURE_WINDOW_US) {
                    ref = &copy.pressure_history[idx];
                    break;
                }
            }
            if (ref && now_us - ref->uptime_us >= PRESSURE_MIN_SPAN_US) {
                double      delta = mcp_round2((double)sensor.pressure_hpa - (double)ref->pressure_hpa);
                const char *trend = delta >= 1.0 ? "rising" : (delta <= -1.0 ? "falling" : "steady");
                int         window_min = (int)((now_us - ref->uptime_us) / 60000000LL);
                ok = cJSON_AddNumberToObject(json, "pressure_delta_hpa", delta)
                     && cJSON_AddStringToObject(json, "pressure_trend", trend)
                     && cJSON_AddNumberToObject(json, "pressure_trend_window_minutes", window_min);
            }
        }
    } else if (ok) {
        ok = cJSON_AddNullToObject(json, "temperature_c") && cJSON_AddNullToObject(json, "humidity_percent")
             && cJSON_AddNullToObject(json, "pressure_hpa")
             && cJSON_AddStringToObject(json, "reason", sensor.valid ? "invalid_sensor_reading" : "sensor_unavailable");
    }
    return mcp_send_json(result, json, ok);
}
