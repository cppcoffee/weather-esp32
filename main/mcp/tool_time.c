#include "device_mcp_internal.h"

#include <stdio.h>
#include <stdlib.h>

#include "net_time.h"

bool
mcp_timezone_known(const weather_t *weather)
{
    int offset = weather->utc_offset;
    return (weather->ok || weather->tz_known) && offset >= -14 * 3600 && offset <= 14 * 3600 && offset % 60 == 0;
}

static bool
format_local_time(char iso[40], time_t timestamp, int offset)
{
    if (!timestamp) {
        return false;
    }
    // Use an explicit offset to avoid racing global TZ updates.
    time_t    local = timestamp + offset;
    struct tm tm;
    char      date[24];
    if (!gmtime_r(&local, &tm) || !strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%S", &tm)) {
        return false;
    }
    snprintf(iso, 40, "%s%c%02d:%02d", date, offset < 0 ? '-' : '+', abs(offset / 3600), abs(offset % 3600) / 60);
    return true;
}

bool
mcp_add_timestamp(cJSON *json, const char *key, time_t timestamp, int offset)
{
    char iso[40];
    return format_local_time(iso, timestamp, offset) ? cJSON_AddStringToObject(json, key, iso) != NULL
                                                     : cJSON_AddNullToObject(json, key) != NULL;
}

esp_err_t
mcp_tool_get_time(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result)
{
    (void)properties;
    struct device_snapshot copy = mcp_snapshot();
    time_t                 now = net_synchronized_time();
    int                    offset = copy.weather.utc_offset;
    bool                   tz_known = mcp_timezone_known(&copy.weather);
    char                   iso[40];
    bool                   synchronized = tz_known && format_local_time(iso, now, offset);
    cJSON                 *json = cJSON_CreateObject();
    bool                   ok = json && cJSON_AddBoolToObject(json, "synchronized", synchronized)
              && cJSON_AddStringToObject(json, "source", "device_clock_sntp")
              && cJSON_AddBoolToObject(json, "timezone_known", tz_known);
    if (ok && synchronized) {
        ok = cJSON_AddStringToObject(json, "local_time", iso) && cJSON_AddNumberToObject(json, "unix_time", (double)now)
             && cJSON_AddNumberToObject(json, "utc_offset_seconds", offset);
    } else if (ok) {
        ok = cJSON_AddNullToObject(json, "local_time")
             && cJSON_AddStringToObject(json, "reason", tz_known ? "clock_not_synchronized" : "timezone_unknown");
    }
    return mcp_send_json(result, json, ok);
}
