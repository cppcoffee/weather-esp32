#ifndef __DEVICE_MCP_INTERNAL_H__
#define __DEVICE_MCP_INTERNAL_H__

#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "cJSON.h"
#include "device_mcp.h"
#include "esp_mcp_tool.h"

#define PRESSURE_HISTORY_CAP 24

struct pressure_point {
    int64_t uptime_us;
    float   pressure_hpa;
};

struct sensor_snapshot {
    sensor_reading_t reading;
    time_t           sampled_at;
    int64_t          sampled_uptime_us;
};

struct device_snapshot {
    weather_t              weather;
    struct sensor_snapshot sensor;
    battery_status_t       battery;
    forecast_stamp_t       stamp;
    char                   sensor_model[32];
    char                   display_page[16];
    struct pressure_point  pressure_history[PRESSURE_HISTORY_CAP];
    size_t                 pressure_count;
    size_t                 pressure_head;
};

struct device_snapshot mcp_snapshot(void);
esp_err_t              mcp_send_json(esp_mcp_tool_result_t *result, cJSON *json, bool complete);
double                 mcp_round2(double value);
bool                   mcp_timezone_known(const weather_t *weather);
bool                   mcp_add_timestamp(cJSON *json, const char *key, time_t timestamp, int offset);

esp_err_t mcp_tool_get_time(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result);
esp_err_t mcp_tool_get_forecast(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result);
esp_err_t mcp_tool_get_sensor(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result);
esp_err_t mcp_tool_get_device_status(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result);
esp_err_t mcp_tool_set_volume(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result);
esp_err_t mcp_tool_set_display_page(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result);
esp_err_t mcp_tool_queue_music(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result);
esp_err_t mcp_tool_set_poll_interval(const esp_mcp_property_list_t *properties, esp_mcp_tool_result_t *result);

#endif
