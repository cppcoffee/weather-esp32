#include "device_mcp_internal.h"

#include <math.h>
#include <stdio.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "net_time.h"

// Retain about three hours of trend history even if the sensor samples faster.
#define PRESSURE_HISTORY_STEP_US (10LL * 60 * 1000000)

static struct device_snapshot published_snapshot;
static portMUX_TYPE           snapshot_lock = portMUX_INITIALIZER_UNLOCKED;

forecast_stamp_t
device_mcp_publish_forecast(const weather_t *weather, const forecast_stamp_t *fetched, bool retrying)
{
    portENTER_CRITICAL(&snapshot_lock);
    if (fetched && weather && weather->ok) {
        published_snapshot.weather = *weather;
        published_snapshot.stamp = *fetched;
    } else if (weather && weather->tz_known && !published_snapshot.weather.ok) {
        published_snapshot.weather.utc_offset = weather->utc_offset;
        published_snapshot.weather.tz_known = true;
    }
    published_snapshot.stamp.retrying = retrying;
    forecast_stamp_t stamp = published_snapshot.stamp;
    portEXIT_CRITICAL(&snapshot_lock);
    return stamp;
}

void
device_mcp_publish_sensor(const sensor_reading_t *sensor)
{
    struct sensor_snapshot sample = {0};
    int64_t                now_us = esp_timer_get_time();
    if (sensor) {
        sample.reading = *sensor;
        if (sensor->valid) {
            sample.sampled_at = net_synchronized_time();
            sample.sampled_uptime_us = now_us;
        }
    }
    bool pressure_ok = sensor && sensor->valid && isfinite(sensor->pressure_hpa) && sensor->pressure_hpa >= 300
                       && sensor->pressure_hpa <= 1100;
    portENTER_CRITICAL(&snapshot_lock);
    published_snapshot.sensor = sample;
    if (pressure_ok) {
        bool should_record = published_snapshot.pressure_count == 0;
        if (!should_record) {
            size_t last_idx = (published_snapshot.pressure_head + PRESSURE_HISTORY_CAP - 1) % PRESSURE_HISTORY_CAP;
            if (now_us - published_snapshot.pressure_history[last_idx].uptime_us >= PRESSURE_HISTORY_STEP_US) {
                should_record = true;
            }
        }
        if (should_record) {
            published_snapshot.pressure_history[published_snapshot.pressure_head] = (struct pressure_point){
                .uptime_us = now_us,
                .pressure_hpa = sensor->pressure_hpa,
            };
            published_snapshot.pressure_head = (published_snapshot.pressure_head + 1) % PRESSURE_HISTORY_CAP;
            if (published_snapshot.pressure_count < PRESSURE_HISTORY_CAP) {
                published_snapshot.pressure_count++;
            }
        }
    }
    portEXIT_CRITICAL(&snapshot_lock);
}

void
device_mcp_publish_battery(const battery_status_t *battery)
{
    battery_status_t sample = {0};
    if (battery) {
        sample = *battery;
    }
    portENTER_CRITICAL(&snapshot_lock);
    published_snapshot.battery = sample;
    portEXIT_CRITICAL(&snapshot_lock);
}

void
device_mcp_set_sensor_model(const char *model)
{
    portENTER_CRITICAL(&snapshot_lock);
    snprintf(published_snapshot.sensor_model, sizeof(published_snapshot.sensor_model), "%s",
             (model && model[0]) ? model : "none");
    portEXIT_CRITICAL(&snapshot_lock);
}

void
device_mcp_publish_display_page(const char *page)
{
    portENTER_CRITICAL(&snapshot_lock);
    snprintf(published_snapshot.display_page, sizeof(published_snapshot.display_page), "%s",
             (page && page[0]) ? page : "unknown");
    portEXIT_CRITICAL(&snapshot_lock);
}

struct device_snapshot
mcp_snapshot(void)
{
    struct device_snapshot copy;
    // Never allocate JSON or wait for network/audio while holding this lock.
    portENTER_CRITICAL(&snapshot_lock);
    copy = published_snapshot;
    portEXIT_CRITICAL(&snapshot_lock);
    return copy;
}
