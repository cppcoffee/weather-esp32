#ifndef __UI_H__
#define __UI_H__

#include "voice_feedback.h"
#include "weather.h"

typedef struct {
    float temperature_c;
    float humidity_percent;
    float pressure_hpa;
    bool  valid;
} sensor_reading_t;

typedef struct {
    int  voltage_mv;
    int  percent;
    bool usb_present;
    bool charging;
    bool valid;
    bool power_status_valid;
} battery_status_t;

// What the device is doing right now, shown in the footer's right corner.
typedef enum {
    UI_STATUS_NONE,
    UI_STATUS_CONNECTING, // Connecting to Wi-Fi.
    UI_STATUS_FETCHING,   // Fetching the forecast.
    UI_STATUS_SYNCING,    // Synchronizing the clock.
    UI_STATUS_UPDATED,    // Forecast updated.
    UI_STATUS_RETRY,      // Retry attempt number.
} ui_status_t;

// NULL/invalid or oversized footer values use placeholders; values must be
// finite, humidity in [0, 100]. Umbrella advice uses the rounded daily maximum
// probability, not current rain conditions. Draw into the framebuffer; the
// caller decides when to call epd_refresh().
void ui_draw_weather(const weather_t *weather, const sensor_reading_t *sensor);
// Hourly strip for the current local hour and the next 9, one column per hour.
void ui_draw_hourly(const weather_t *weather, const sensor_reading_t *sensor);
// Set metadata from device_mcp_publish_forecast before drawing the page. NULL
// means no forecast.
void ui_set_forecast_stamp(const forecast_stamp_t *stamp);
// Redraw only the footer status corner; attempt is used by UI_STATUS_RETRY.
void ui_draw_status(ui_status_t status, unsigned attempt);
// Update the application status snapshot and redraw only the status corner if
// visible and the displayed text changed. Reset and setup screens take
// precedence.
bool ui_update_status(ui_status_t status, unsigned attempt);
// Update the clock and calendar-dependent forecast labels on a weather page.
// The caller serializes drawing/refreshes and refreshes the panel only when
// true.
bool ui_update_clock(void);
// Apply a copied voice snapshot; redraw only the status corner and, for
// pairing, the title. Reset and setup screens take precedence. Caller
// serializes and refreshes.
bool ui_update_voice(const voice_feedback_t *feedback);
enum ui_alert {
    UI_ALERT_RAIN = 1u << 0,
    UI_ALERT_HEAT = 1u << 1,
    UI_ALERT_HUMIDITY = 1u << 2,
};

// Show active threshold reminders in the status corner on weather pages only.
bool ui_update_alerts(unsigned alerts);
// Redraw only the footer sensor area if visible and the formatted values
// changed. Reset and setup screens take precedence. Caller serializes and
// refreshes.
bool ui_update_sensor(const sensor_reading_t *sensor);
// Update the battery snapshot and redraw the top-right battery icon if visible
// and the displayed bars or charging state changed.
bool ui_update_battery(const battery_status_t *battery);
// Update the Wi-Fi icon only when its displayed RSSI level changes.
bool ui_update_wifi(bool connected, int rssi);
// Replace only the title; attempt is the next retry number (1 after the first
// failure).
void ui_draw_retry(unsigned attempt, unsigned retry_seconds);
void ui_draw_resetting(void);
void ui_draw_portal_hint(void);

#endif
