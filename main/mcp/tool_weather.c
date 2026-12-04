#include "device_mcp_internal.h"

#include <stdio.h>

#include "config.h"
#include "esp_timer.h"

static cJSON *
day_json(const weather_day_t *day)
{
    cJSON *json = cJSON_CreateObject();
    if (!json || !cJSON_AddStringToObject(json, "date", day->date)
        || !cJSON_AddNumberToObject(json, "temperature_min_c", mcp_round2(day->tmin))
        || !cJSON_AddNumberToObject(json, "temperature_max_c", mcp_round2(day->tmax))
        || !cJSON_AddNumberToObject(json, "weather_code", day->code)
        || !cJSON_AddNumberToObject(json, "precip_probability", mcp_round2(day->precip_probability))
        || (day->uv_valid && !cJSON_AddNumberToObject(json, "uv_index_max", mcp_round2(day->uv_index_max)))
        || (day->sunrise[0] && !cJSON_AddStringToObject(json, "sunrise", day->sunrise))
        || (day->sunset[0] && !cJSON_AddStringToObject(json, "sunset", day->sunset)))
    {
        cJSON_Delete(json);
        return NULL;
    }
    return json;
}

static cJSON *
hour_json(const weather_hour_t *hour)
{
    cJSON *json = cJSON_CreateObject();
    if (!json || !cJSON_AddNumberToObject(json, "hour", hour->hour)
        || !cJSON_AddNumberToObject(json, "temperature_c", mcp_round2(hour->temperature_c))
        || !cJSON_AddNumberToObject(json, "weather_code", hour->code)
        || !cJSON_AddNumberToObject(json, "precip_probability", mcp_round2(hour->precip_probability)))
    {
        cJSON_Delete(json);
        return NULL;
    }
    if (hour->date > 0 && hour->date <= 99991231) {
        char date[16];
        snprintf(date, sizeof(date), "%04d-%02d-%02d", hour->date / 10000, hour->date / 100 % 100, hour->date % 100);
        if (!cJSON_AddStringToObject(json, "date", date)) {
            cJSON_Delete(json);
            return NULL;
        }
    }
    return json;
}

esp_err_t
mcp_tool_get_forecast(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result)
{
    (void)properties;
    struct device_snapshot copy = mcp_snapshot();
    int64_t                uptime = esp_timer_get_time();
    int64_t                elapsed_us = uptime - copy.stamp.fetched_uptime_us;
    double                 age = elapsed_us > 0 ? (double)elapsed_us / 1000000.0 : 0;
    bool                   fetched_at_known = copy.stamp.fetched_at != 0;
    uint32_t               refresh_seconds = config_poll_interval(CONFIG_POLL_WEATHER);
    bool                   stale = forecast_is_stale(copy.stamp, uptime, refresh_seconds);
    cJSON                 *json = cJSON_CreateObject();
    bool                   ok = json && cJSON_AddBoolToObject(json, "available", copy.weather.ok)
              && cJSON_AddStringToObject(json, "source", "Open-Meteo_cached_forecast")
              && cJSON_AddBoolToObject(json, "retrying", copy.stamp.retrying);
    if (!copy.weather.ok) {
        ok = ok && cJSON_AddStringToObject(json, "reason", "forecast_not_available");
        return mcp_send_json(result, json, ok);
    }
    double next_refresh = (double)refresh_seconds - age;
    if (next_refresh < 0) {
        next_refresh = 0;
    }
    ok = ok && cJSON_AddStringToObject(json, "city", copy.weather.city)
         && cJSON_AddNumberToObject(json, "utc_offset_seconds", copy.weather.utc_offset)
         && cJSON_AddBoolToObject(json, "fetched_at_known", fetched_at_known)
         && (fetched_at_known ? cJSON_AddNumberToObject(json, "fetched_at", (double)copy.stamp.fetched_at)
                              : cJSON_AddNullToObject(json, "fetched_at"))
         && cJSON_AddNumberToObject(json, "age", age) && cJSON_AddBoolToObject(json, "stale", stale)
         && cJSON_AddNumberToObject(json, "refresh_interval_seconds", refresh_seconds)
         && (!copy.stamp.retrying ? cJSON_AddNumberToObject(json, "next_refresh_in_seconds", next_refresh)
                                  : cJSON_AddNullToObject(json, "next_refresh_in_seconds"));
    if (ok && copy.weather.current.valid) {
        cJSON *cur = cJSON_AddObjectToObject(json, "current");
        ok = cur && cJSON_AddNumberToObject(cur, "temperature_c", mcp_round2(copy.weather.current.temperature_c))
             && cJSON_AddNumberToObject(cur, "apparent_temperature_c",
                                        mcp_round2(copy.weather.current.apparent_temperature_c))
             && cJSON_AddNumberToObject(cur, "relative_humidity", mcp_round2(copy.weather.current.relative_humidity))
             && cJSON_AddNumberToObject(cur, "wind_speed_kmh", mcp_round2(copy.weather.current.wind_speed_kmh))
             && cJSON_AddNumberToObject(cur, "wind_direction_deg", copy.weather.current.wind_direction_deg)
             && cJSON_AddNumberToObject(cur, "weather_code", copy.weather.current.code);
    }
    cJSON *days = ok ? cJSON_AddArrayToObject(json, "days") : NULL;
    cJSON *hours = ok ? cJSON_AddArrayToObject(json, "hours") : NULL;
    ok = ok && days && hours;
    for (int i = 0; ok && i < WEATHER_DAYS; i++) {
        cJSON *day = day_json(&copy.weather.days[i]);
        ok = day && cJSON_AddItemToArray(days, day);
        if (!ok) {
            cJSON_Delete(day);
        }
    }
    for (int i = 0; ok && i < WEATHER_HOURS; i++) {
        cJSON *hour = hour_json(&copy.weather.hours[i]);
        ok = hour && cJSON_AddItemToArray(hours, hour);
        if (!ok) {
            cJSON_Delete(hour);
        }
    }
    return mcp_send_json(result, json, ok);
}
