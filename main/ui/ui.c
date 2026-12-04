#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "config.h"
#include "epd.h"
#include "esp_timer.h"
#include "font_icons.h"
#include "net_portal.h"
#include "net_time.h"

// Five equal day columns, centered on the 296 visible pixels (18 + 5*52 + 18).
#define COL_W  52
#define GRID_X ((PANEL_H - WEATHER_DAYS * COL_W) / 2)

// Row anchors shared by both pages. DATE_BASE leaves the 16px CJK date clear of
// the header rule at y=22; the icons start below the date and end above the
// temperature.
#define DATE_BASE   42
#define ICON_TOP    46
#define TEMP_BASE   89
#define PRECIP_BASE 103

// Hourly strip: 10 columns, one per hour, covering the current hour .. +9 h.
#define HOUR_COLS   10
#define HOUR_COL_W  28
#define HOUR_GRID_X ((PANEL_H - HOUR_COLS * HOUR_COL_W) / 2)

#define WIFI_X        251
#define WIFI_Y        5
#define WIFI_W        15
#define CLOCK_RIGHT   (WIFI_X - 3)
#define CLOCK_LEFT    (CLOCK_RIGHT - 31) // Four 7px digits and the 3px colon.
#define BATTERY_X     269
#define BATTERY_Y     6
#define BATTERY_W     19
#define BATTERY_H     11
#define BATTERY_NUB_W 2
#define BATTERY_NUB_H 5

static struct {
    char text[6];
    bool visible;
    bool local_time;
    int  utc_offset;
} clock_display;

static struct {
    int  bars;
    bool charging;
    bool valid;
} battery_display;

static unsigned wifi_level;

static struct {
    char temp[24];
    char humidity[16];
    char pressure[24];
    bool drawn;
} sensor_display;

static struct {
    voice_feedback_t voice;
    bool             voice_known;
    ui_status_t      application;
    unsigned         attempt;
    unsigned         alerts;
} status_display;

static struct {
    char city[24];
    char label[32];
    char retry_title[64];
    bool retrying;
} weather_header;

static struct {
    bool             daily_page;
    char             first_date[11];
    bool             first_is_today;
    bool             stale;
    bool             stamp_set;
    forecast_stamp_t stamp;
} forecast_display;

static struct {
    weather_hour_t cache[WEATHER_HOURS];
    bool           available;
    int            start;
} hourly_display;

static bool date_label(const char date[11], char label[6]);
static void draw_first_date(void);
static void draw_hourly_cells(void);

_Static_assert(WEATHER_HOURS >= HOUR_COLS, "hourly strip needs 10 hours");

static void
text_center(int cx, int y_base, const aafont *f, const char *s)
{
    epd_text(cx - epd_text_w(f, s) / 2, y_base, f, s);
}

enum weather_icon {
    ICON_UNKNOWN,
    ICON_SUN,
    ICON_PARTLY_CLOUDY,
    ICON_CLOUD,
    ICON_FOG,
    ICON_DRIZZLE,
    ICON_RAIN,
    ICON_SNOW,
    ICON_SHOWERS,
    ICON_SNOW_SHOWERS,
    ICON_THUNDER,
    ICON_HAIL,
};

static enum weather_icon
icon_for_code(int code)
{
    // WMO ranges have gaps: undefined codes must stay unknown.
    switch (code) {
    case 0:
    case 1:
        return ICON_SUN;
    case 2:
        return ICON_PARTLY_CLOUDY;
    case 3:
        return ICON_CLOUD;
    case 45:
    case 48:
        return ICON_FOG;
    case 51:
    case 53:
    case 55:
    case 56:
    case 57:
        return ICON_DRIZZLE;
    case 61:
    case 63:
    case 65:
    case 66:
    case 67:
        return ICON_RAIN;
    case 71:
    case 73:
    case 75:
    case 77:
        return ICON_SNOW;
    case 80:
    case 81:
    case 82:
        return ICON_SHOWERS;
    case 85:
    case 86:
        return ICON_SNOW_SHOWERS;
    case 95:
        return ICON_THUNDER;
    case 96:
    case 99:
        return ICON_HAIL;
    default:
        return ICON_UNKNOWN;
    }
}

static int
rounded_probability(float value)
{
    return isfinite(value) && value >= 0 && value <= 100 ? (int)roundf(value) : -1;
}

static const char *
today_hint(const weather_t *w)
{
    if (!w || !w->ok) {
        return "预报待更新";
    }
    int probability = rounded_probability(w->days[0].precip_probability);
    if (probability < 0) {
        return "预报待更新";
    }
    enum weather_icon icon = icon_for_code(w->days[0].code);
    switch (icon) {
    case ICON_THUNDER:
    case ICON_HAIL:
        return "雷雨注意安全";
    default:
        if (probability >= 51) {
            return "今日带伞";
        }
        return icon == ICON_UNKNOWN ? "预报待更新" : "降水概率低";
    }
}

static void
draw_city(const char *city)
{
    // Do not silently omit missing glyphs and display a different city name.
    if (!epd_text_has_glyphs(&font_mid, city)) {
        city = "天气城市";
    }
    char   label[sizeof(weather_header.city) + 4];
    size_t length = strnlen(city, sizeof(weather_header.city));
    memcpy(label, city, length);
    label[length] = '\0';
    if (epd_text_w(&font_mid, label) > 96) {
        int prefix_width = 96 - epd_text_w(&font_mid, "...");
        do {
            do {
                length--;
            } while (length && ((unsigned char)label[length] & 0xc0) == 0x80);
            label[length] = '\0';
        } while (length && epd_text_w(&font_mid, label) > prefix_width);
        memcpy(label + length, "...", 4);
    }
    epd_text(8, 16, &font_mid, label);
}

static bool
format_number(char *buf, size_t size, float value, int decimals)
{
    if (!isfinite(value)) {
        return false;
    }
    int n = snprintf(buf, size, "%.*f", decimals, (double)value);
    return n >= 0 && (size_t)n < size;
}

// Compact footer sensor slots (font_mid, baseline 124), strictly clear of
// STATUS_LEFT (200).
#define SENSOR_TEMP_X     8
#define SENSOR_TEMP_W     56
#define SENSOR_HUMIDITY_X 68
#define SENSOR_HUMIDITY_W 52
#define SENSOR_PRESSURE_X 124
#define SENSOR_PRESSURE_W 72

static void
format_sensor_field(char *out, size_t cap, int max_width, float value, bool valid, int decimals, const char *unit,
                    const char *unknown)
{
    char        buf[48];
    int         n = valid && isfinite(value) ? snprintf(buf, sizeof(buf), "%.*f%s", decimals, (double)value, unit) : -1;
    const char *text =
        n >= 0 && (size_t)n < cap && (size_t)n < sizeof(buf) && epd_text_w(&font_mid, buf) <= max_width ? buf : unknown;
    size_t len = strnlen(text, cap - 1);
    memcpy(out, text, len);
    out[len] = '\0';
}

static void
format_sensor_fields(const sensor_reading_t *sensor, char temp[24], char humidity[16], char pressure[24])
{
    bool valid = sensor && sensor->valid;
    format_sensor_field(temp, 24, SENSOR_TEMP_W, valid ? sensor->temperature_c : NAN, valid, 1, "°C", "--.-°C");
    bool humidity_valid =
        valid && isfinite(sensor->humidity_percent) && sensor->humidity_percent >= 0 && sensor->humidity_percent <= 100;
    format_sensor_field(humidity, 16, SENSOR_HUMIDITY_W, humidity_valid ? sensor->humidity_percent : NAN,
                        humidity_valid, 1, "%", "--.-%");
    bool pressure_valid =
        valid && isfinite(sensor->pressure_hpa) && sensor->pressure_hpa >= 300 && sensor->pressure_hpa <= 1100;
    format_sensor_field(pressure, 24, SENSOR_PRESSURE_W, pressure_valid ? sensor->pressure_hpa * 0.1f : NAN,
                        pressure_valid, 1, "kPa", "---.-kPa");
}

static void
draw_sensor(const sensor_reading_t *sensor)
{
    format_sensor_fields(sensor, sensor_display.temp, sensor_display.humidity, sensor_display.pressure);
    sensor_display.drawn = true;
    epd_text(SENSOR_TEMP_X, 124, &font_mid, sensor_display.temp);
    epd_text(SENSOR_HUMIDITY_X, 124, &font_mid, sensor_display.humidity);
    epd_text(SENSOR_PRESSURE_X, 124, &font_mid, sensor_display.pressure);
}

// Status corner: right of the sensor values, so it never collides with them.
#define STATUS_LEFT  200
#define STATUS_RIGHT (PANEL_H - 6)
#define STATUS_MAX_W (STATUS_RIGHT - STATUS_LEFT)

bool
ui_update_sensor(const sensor_reading_t *sensor)
{
    char temp[24], humidity[16], pressure[24];
    format_sensor_fields(sensor, temp, humidity, pressure);
    if (!clock_display.visible) {
        return false;
    }
    if (sensor_display.drawn && strcmp(sensor_display.temp, temp) == 0 && strcmp(sensor_display.humidity, humidity) == 0
        && strcmp(sensor_display.pressure, pressure) == 0)
    {
        return false;
    }
    epd_fill_rect(0, 110, STATUS_LEFT, EPD_H - 110, EPD_WHITE);
    draw_sensor(sensor);
    return true;
}

static const char *
status_text(ui_status_t status, unsigned attempt, char *buf, size_t size)
{
    switch (status) {
    case UI_STATUS_CONNECTING:
        return "正在联网";
    case UI_STATUS_FETCHING:
        return "正在取数";
    case UI_STATUS_SYNCING:
        return "同步时间";
    case UI_STATUS_UPDATED:
        return "已更新";
    case UI_STATUS_RETRY:
        snprintf(buf, size, "重试 #%u", attempt);
        return buf;
    default:
        return "";
    }
}

static const char *
selected_status(char *buf, size_t size)
{
    if (status_display.voice_known) {
        switch (status_display.voice.state) {
        case VOICE_STATE_CONNECTING:
            return "语音连接";
        case VOICE_STATE_OFFLINE:
            if (!status_display.alerts) {
                return "无网络";
            }
            break;
        case VOICE_STATE_ACTIVATION:
            return "等待激活";
        case VOICE_STATE_LISTENING:
            return "正在聆听";
        case VOICE_STATE_FOLLOWUP:
            return "等待追问";
        case VOICE_STATE_WAITING:
            return "等待回答";
        case VOICE_STATE_SPEAKING:
            return "正在说话";
        case VOICE_STATE_MUSIC:
            return "音乐播放";
        default:
            break;
        }
    }
    if (status_display.application == UI_STATUS_CONNECTING || status_display.application == UI_STATUS_FETCHING) {
        return status_text(status_display.application, status_display.attempt, buf, size);
    }
    switch (status_display.alerts) {
    case UI_ALERT_RAIN:
        return "降水提醒";
    case UI_ALERT_HEAT:
        return "室温偏高";
    case UI_ALERT_HUMIDITY:
        return "湿度偏高";
    case UI_ALERT_HEAT | UI_ALERT_HUMIDITY:
        return "温湿偏高";
    case UI_ALERT_RAIN | UI_ALERT_HEAT:
        return "降水高温";
    case UI_ALERT_RAIN | UI_ALERT_HUMIDITY:
        return "降水高湿";
    case UI_ALERT_RAIN | UI_ALERT_HEAT | UI_ALERT_HUMIDITY:
        return "降水高温湿";
    default:
        break;
    }
    if (status_display.application == UI_STATUS_RETRY) {
        return status_text(status_display.application, status_display.attempt, buf, size);
    }
    if (status_display.voice_known) {
        switch (status_display.voice.state) {
        case VOICE_STATE_DISABLED:
            return "语音不可用";
        case VOICE_STATE_NEED_SETUP:
            return "设置语音";
        case VOICE_STATE_ERROR:
            return "语音失败";
        case VOICE_STATE_READY:
            if (status_display.application != UI_STATUS_SYNCING) {
                return "待唤醒";
            }
            break;
        default:
            break;
        }
    }
    return status_text(status_display.application, status_display.attempt, buf, size);
}

static void
draw_status(void)
{
    char        buf[24];
    const char *text = selected_status(buf, sizeof(buf));
    epd_fill_rect(STATUS_LEFT, 110, PANEL_H - STATUS_LEFT, EPD_H - 110, EPD_WHITE);
    int width = epd_text_w(&font_mid, text);
    if (*text && width <= STATUS_MAX_W) {
        epd_text(STATUS_RIGHT - width, 124, &font_mid, text);
    }
}

void
ui_draw_status(ui_status_t status, unsigned attempt)
{
    status_display.application = status;
    status_display.attempt = attempt;
    draw_status();
}

bool
ui_update_status(ui_status_t status, unsigned attempt)
{
    char old_status[24], buf[24];
    snprintf(old_status, sizeof(old_status), "%s", selected_status(buf, sizeof(buf)));
    status_display.application = status;
    status_display.attempt = attempt;
    if (!clock_display.visible) {
        return false;
    }
    if (strcmp(old_status, selected_status(buf, sizeof(buf))) == 0) {
        return false;
    }
    draw_status();
    return true;
}

bool
ui_update_alerts(unsigned alerts)
{
    if (alerts == status_display.alerts) {
        return false;
    }
    char old_status[24], buf[24];
    snprintf(old_status, sizeof(old_status), "%s", selected_status(buf, sizeof(buf)));
    status_display.alerts = alerts;
    if (!clock_display.visible || strcmp(old_status, selected_status(buf, sizeof(buf))) == 0) {
        return false;
    }
    draw_status();
    return true;
}

static bool
clock_is_known(time_t now)
{
    return now >= NET_MIN_SYNCED_EPOCH && net_time_is_synced();
}

static bool
local_time_tm(time_t now, struct tm *tm)
{
#ifdef ESP_PLATFORM
    time_t local = now + clock_display.utc_offset;
    return gmtime_r(&local, tm) != NULL;
#else
    return localtime_r(&now, tm) != NULL;
#endif
}

static int
battery_bars_for_status(const battery_status_t *battery)
{
    if (!battery || !battery->valid) {
        return 0;
    }
    if (battery->usb_present && !battery->charging) {
        return 4;
    }
    if (battery->percent >= 75) {
        return 4;
    }
    if (battery->percent >= 50) {
        return 3;
    }
    if (battery->percent >= 25) {
        return 2;
    }
    if (battery->percent >= 10) {
        return 1;
    }
    return 0;
}

static void
draw_battery(void)
{
    static const uint8_t bolt_rows[7] = {
        0x06, // ..##.
        0x0C, // .##..
        0x1F, // #####
        0x0E, // .###.
        0x1F, // #####
        0x06, // ..##.
        0x0C, // .##..
    };

    epd_fill_rect(BATTERY_X, 0, PANEL_H - BATTERY_X, 22, EPD_WHITE);
    epd_fill_rect(BATTERY_X, BATTERY_Y, BATTERY_W, BATTERY_H, EPD_BLACK);
    epd_fill_rect(BATTERY_X + 1, BATTERY_Y + 1, BATTERY_W - 2, BATTERY_H - 2, EPD_WHITE);
    epd_fill_rect(BATTERY_X + BATTERY_W, BATTERY_Y + (BATTERY_H - BATTERY_NUB_H) / 2, BATTERY_NUB_W, BATTERY_NUB_H,
                  EPD_BLACK);

    for (int i = 0; i < battery_display.bars && i < 4; i++) {
        epd_fill_rect(BATTERY_X + 2 + i * 4, BATTERY_Y + 2, 3, BATTERY_H - 4, EPD_BLACK);
    }

    if (battery_display.charging) {
        int bx = BATTERY_X + (BATTERY_W - 5) / 2;
        int by = BATTERY_Y + 2;
        for (int r = 0; r < 7; r++) {
            for (int c = 0; c < 5; c++) {
                if ((bolt_rows[r] & (1u << (4 - c))) == 0) {
                    continue;
                }
                for (int dy = -1; dy <= 1; dy++) {
                    for (int dx = -1; dx <= 1; dx++) {
                        int px = bx + c + dx;
                        int py = by + r + dy;
                        if (px > BATTERY_X && px < BATTERY_X + BATTERY_W - 1 && py > BATTERY_Y
                            && py < BATTERY_Y + BATTERY_H - 1)
                        {
                            epd_pixel(px, py, EPD_WHITE);
                        }
                    }
                }
            }
        }
        for (int r = 0; r < 7; r++) {
            for (int c = 0; c < 5; c++) {
                if (bolt_rows[r] & (1u << (4 - c))) {
                    epd_pixel(bx + c, by + r, EPD_BLACK);
                }
            }
        }
    }
}

bool
ui_update_battery(const battery_status_t *battery)
{
    int  bars = battery_bars_for_status(battery);
    bool charging = battery && battery->charging;
    bool valid = battery && battery->valid;
    bool changed =
        bars != battery_display.bars || charging != battery_display.charging || valid != battery_display.valid;
    battery_display.bars = bars;
    battery_display.charging = charging;
    battery_display.valid = valid;
    if (!clock_display.visible || !changed) {
        return false;
    }
    draw_battery();
    return true;
}

static void
draw_wifi(void)
{
    // Three nested arcs and a dot, top to bottom.
    static const uint16_t rows[] = {
        0x07f0, 0x1ffc, 0x380e, 0x6003, 0x03e0, 0x0ff8, 0x0c18, 0x01c0, 0x03e0, 0x0000, 0x0080, 0x01c0,
    };
    static const unsigned first_row[] = {0, 7, 4, 0};
    unsigned              end = wifi_level ? sizeof(rows) / sizeof(rows[0]) : 4;
    epd_fill_rect(WIFI_X, 0, WIFI_W, 22, EPD_WHITE);
    for (unsigned row = first_row[wifi_level]; row < end; ++row) {
        for (unsigned col = 0; col < WIFI_W; ++col) {
            if (rows[row] & (1u << (WIFI_W - 1 - col))) {
                epd_pixel(WIFI_X + col, WIFI_Y + row, EPD_BLACK);
            }
        }
    }
    if (!wifi_level) {
        // Keep the outer arc and replace the signal with a disconnected mark.
        for (int i = 0; i < 5; ++i) {
            epd_pixel(WIFI_X + 5 + i, WIFI_Y + 7 + i, EPD_BLACK);
            epd_pixel(WIFI_X + 9 - i, WIFI_Y + 7 + i, EPD_BLACK);
        }
    }
}

bool
ui_update_wifi(bool connected, int rssi)
{
    unsigned level = !connected ? 0 : (rssi >= -60 ? 3 : (rssi >= -72 ? 2 : 1));
    if (level == wifi_level) {
        return false;
    }
    wifi_level = level;
    if (!clock_display.visible) {
        return false;
    }
    draw_wifi();
    return true;
}

static bool
render_clock(time_t now)
{
    char      buf[sizeof(clock_display.text)] = "--:--";
    struct tm tm;
    if (clock_display.local_time && clock_is_known(now)) {
        if (!local_time_tm(now, &tm) || strftime(buf, sizeof(buf), "%H:%M", &tm) == 0) {
            strcpy(buf, "--:--");
        }
    }
    if (strcmp(buf, clock_display.text) == 0) {
        return false;
    }
    epd_fill_rect(CLOCK_LEFT, 0, CLOCK_RIGHT - CLOCK_LEFT, 22, EPD_WHITE);
    epd_text(CLOCK_RIGHT - epd_text_w(&font_clock, buf), 16, &font_clock, buf);
    memcpy(clock_display.text, buf, sizeof(clock_display.text));
    return true;
}

static void
update_forecast_date(time_t now)
{
    forecast_display.first_is_today = false;
    forecast_display.stale =
        forecast_display.stamp_set
        && forecast_is_stale(forecast_display.stamp, esp_timer_get_time(), config_poll_interval(CONFIG_POLL_WEATHER));
    struct tm local;
    char      today[11];
    if (clock_display.local_time && forecast_display.first_date[0] && clock_is_known(now) && local_time_tm(now, &local)
        && strftime(today, sizeof(today), "%Y-%m-%d", &local) > 0)
    {
        int relation = strcmp(today, forecast_display.first_date);
        forecast_display.first_is_today = relation == 0;
        forecast_display.stale = forecast_display.stale || relation > 0;
    }
}

static void
render_header(void)
{
    epd_fill_rect(0, 0, EPD_W, 22, EPD_WHITE);
    if (status_display.voice_known && status_display.voice.state == VOICE_STATE_ACTIVATION) {
        epd_text(8, 16, &font_mid, "激活");
        const char   *code = status_display.voice.activation_code;
        const aafont *font = &font_mid;
        int           x = 52;
        if (epd_text_w(font, code) > CLOCK_LEFT - x) {
            font = &font_small;
            int width = epd_text_w(font, code);
            if (x + width > CLOCK_LEFT) {
                x = CLOCK_LEFT - width;
            }
        }
        epd_text(x, 16, font, code);
    } else if (weather_header.retrying) {
        epd_text(8, 16, &font_mid, weather_header.retry_title);
    } else {
        draw_city(weather_header.city);
        text_center(164, 16, &font_mid,
                    (forecast_display.stale || (forecast_display.daily_page && !forecast_display.first_is_today))
                        ? "预报待更新"
                        : weather_header.label);
    }
    clock_display.visible = true;
    clock_display.text[0] = '\0';
    (void)render_clock(time(NULL));
    draw_wifi();
    draw_battery();
}

static void
draw_header(const weather_t *w, const char *label)
{
    const char *city = w && w->ok ? w->city : "无数据";
    snprintf(weather_header.city, sizeof(weather_header.city), "%.*s", (int)sizeof(weather_header.city) - 1, city);
    snprintf(weather_header.label, sizeof(weather_header.label), "%s", label);
    bool has_tz = w && (w->ok || w->tz_known);
    clock_display.local_time =
        has_tz && w->utc_offset >= -14 * 3600 && w->utc_offset <= 14 * 3600 && w->utc_offset % 60 == 0;
    clock_display.utc_offset = clock_display.local_time ? w->utc_offset : 0;
    char label_date[6];
    if (w && w->ok && date_label(w->days[0].date, label_date)) {
        memcpy(forecast_display.first_date, w->days[0].date, sizeof(forecast_display.first_date));
    } else {
        forecast_display.first_date[0] = '\0';
    }
    update_forecast_date(time(NULL));
    weather_header.retrying = false;
    render_header();
    epd_hline(6, 22, EPD_W - 12, EPD_BLACK);
}

void
ui_set_forecast_stamp(const forecast_stamp_t *stamp)
{
    forecast_display.stamp_set = stamp != NULL;
    if (forecast_display.stamp_set) {
        forecast_display.stamp = *stamp;
    }
}

static int
select_hourly_start(time_t now)
{
    if (!hourly_display.available || !clock_display.local_time || !clock_is_known(now)) {
        return 0;
    }
    time_t fetched_at = forecast_display.stamp_set ? forecast_display.stamp.fetched_at : 0;
    int    start = weather_hour_index(hourly_display.cache, clock_display.utc_offset, fetched_at, now);
    return start < 0 ? 0 : start;
}

bool
ui_update_clock(void)
{
    if (!clock_display.visible) {
        return false;
    }
    time_t now = time(NULL);
    bool   was_today = forecast_display.first_is_today;
    bool   was_stale = forecast_display.stale;
    update_forecast_date(now);
    bool date_changed = forecast_display.daily_page && was_today != forecast_display.first_is_today;
    bool hours_changed = false;
    if (!forecast_display.daily_page) {
        int start = select_hourly_start(now);
        if (start != hourly_display.start) {
            hourly_display.start = start;
            epd_fill_rect(0, 23, PANEL_H, 108 - 23, EPD_WHITE);
            draw_hourly_cells();
            hours_changed = true;
        }
    }
    if (date_changed) {
        epd_fill_rect(GRID_X, 23, COL_W, ICON_TOP - 23, EPD_WHITE);
        draw_first_date();
    }
    if (date_changed || was_stale != forecast_display.stale) {
        if (!weather_header.retrying
            && !(status_display.voice_known && status_display.voice.state == VOICE_STATE_ACTIVATION))
        {
            render_header();
            return true;
        }
    }
    return render_clock(now) || date_changed || hours_changed;
}

bool
ui_update_voice(const voice_feedback_t *feedback)
{
    if (feedback == NULL) {
        return false;
    }
    char old_status[24], buf[24];
    snprintf(old_status, sizeof(old_status), "%s", selected_status(buf, sizeof(buf)));
    bool was_activation = status_display.voice_known && status_display.voice.state == VOICE_STATE_ACTIVATION;
    bool header_changed =
        was_activation != (feedback->state == VOICE_STATE_ACTIVATION)
        || (was_activation && strcmp(status_display.voice.activation_code, feedback->activation_code) != 0);
    status_display.voice = *feedback;
    status_display.voice_known = true;
    // Keep the snapshot current while the reset or setup screen is visible.
    if (!clock_display.visible) {
        return false;
    }
    bool status_changed = strcmp(old_status, selected_status(buf, sizeof(buf))) != 0;
    if (header_changed) {
        render_header();
    }
    if (status_changed) {
        draw_status();
    }
    return header_changed || status_changed;
}

// The generated glyph metrics center visible ink within each fixed icon cell.
static void
draw_icon(int cx, int code, const aafont *font)
{
    static const char *const glyphs[] = {
        [ICON_SUN] = WI_SUN,
        [ICON_PARTLY_CLOUDY] = WI_PARTLY_CLOUDY,
        [ICON_CLOUD] = WI_CLOUD,
        [ICON_FOG] = WI_FOG,
        [ICON_DRIZZLE] = WI_DRIZZLE,
        [ICON_RAIN] = WI_RAIN,
        [ICON_SNOW] = WI_SNOW,
        [ICON_SHOWERS] = WI_SHOWERS,
        [ICON_SNOW_SHOWERS] = WI_SNOW_SHOWERS,
        [ICON_THUNDER] = WI_THUNDER,
        [ICON_HAIL] = WI_HAIL,
    };
    enum weather_icon icon = icon_for_code(code);
    if (icon == ICON_UNKNOWN) {
        bool compact = font == &font_icon;
        text_center(cx, ICON_TOP + (compact ? 16 : 20), compact ? &font_small : &font_mid, "?");
        return;
    }
    text_center(cx, ICON_TOP + font->line_height, font, glyphs[icon]);
}

static bool
date_label(const char date[11], char label[6])
{
    if (date[4] != '-' || date[7] != '-' || date[10] != '\0') {
        return false;
    }
    for (int i = 0; i < 10; i++) {
        if (i != 4 && i != 7 && (date[i] < '0' || date[i] > '9')) {
            return false;
        }
    }
    int month = (date[5] - '0') * 10 + date[6] - '0';
    int day = (date[8] - '0') * 10 + date[9] - '0';
    if (month < 1 || month > 12 || day < 1 || day > 31) {
        return false;
    }
    snprintf(label, 6, "%.2s/%.2s", date + 5, date + 8);
    return true;
}

static void
draw_first_date(void)
{
    char        date[6];
    const char *label = date_label(forecast_display.first_date, date) ? date : "--/--";
    text_center(GRID_X + COL_W / 2, DATE_BASE, forecast_display.first_is_today ? &font_mid : &font_small,
                forecast_display.first_is_today ? "今天" : label);
}

static void
forecast_range(int cx, const weather_day_t *day)
{
    char        low[48], high[48], buf[100];
    const char *text = "--";
    if (day && day->tmin <= day->tmax && format_number(low, sizeof(low), day->tmin, 0)
        && format_number(high, sizeof(high), day->tmax, 0))
    {
        // "12°-25°" is 53px at 16px and does not fit the 48px cap, but 47px at
        // 14px: the range row uses font_temp so both values keep their degree
        // sign and the dash.
        snprintf(buf, sizeof(buf), "%s°-%s°", low, high);
        text = buf;
    }
    const aafont *font = &font_temp;
    if (epd_text_w(font, text) > 48) {
        font = &font_small;
    }
    if (epd_text_w(font, text) > 48) {
        text = "--";
        font = &font_temp;
    }
    text_center(cx, TEMP_BASE, font, text);
}

void
ui_draw_weather(const weather_t *w, const sensor_reading_t *sensor)
{
    char buf[32];
    bool have_weather = w && w->ok;
    epd_clear(EPD_WHITE);

    forecast_display.daily_page = true;
    draw_header(w, today_hint(w));
    draw_first_date();

    for (int i = 0; i < WEATHER_DAYS; i++) {
        int  cx = GRID_X + COL_W / 2 + i * COL_W;
        char date[6];
        if (i > 0) {
            bool known_date = have_weather && date_label(w->days[i].date, date);
            text_center(cx, DATE_BASE, &font_small, known_date ? date : "--/--");
        }
        draw_icon(cx, have_weather ? w->days[i].code : -1, &font_icon_daily);
        forecast_range(cx, have_weather ? &w->days[i] : NULL);
        int probability = have_weather ? rounded_probability(w->days[i].precip_probability) : -1;
        if (probability >= 0) {
            snprintf(buf, sizeof(buf), "%d%%", probability);
        }
        text_center(cx, PRECIP_BASE, &font_small, probability >= 0 ? buf : "--%");
    }
    epd_hline(6, 108, EPD_W - 12, EPD_BLACK);
    draw_sensor(sensor);
}

static void
draw_hourly_cells(void)
{
    char buf[32];
    for (int i = 0; i < HOUR_COLS; i++) {
        int                   index = hourly_display.start + i;
        const weather_hour_t *hour =
            hourly_display.available && index < WEATHER_HOURS ? &hourly_display.cache[index] : NULL;
        int cx = HOUR_GRID_X + HOUR_COL_W / 2 + i * HOUR_COL_W;
        if (hour) {
            snprintf(buf, sizeof(buf), "%02d", hour->hour);
        } else {
            strcpy(buf, "--");
        }
        text_center(cx, DATE_BASE, &font_small, buf);
        draw_icon(cx, hour ? hour->code : -1, &font_icon);

        char          temp[sizeof buf];
        const char   *text = "--";
        const aafont *font = &font_temp;
        if (hour && format_number(temp, sizeof(temp), hour->temperature_c, 0)) {
            // Append the degree sign in place: a plain snprintf("%s°") makes
            // the compiler prove a truncation that cannot happen with a rounded
            // integer.
            size_t digits = strlen(temp);
            if (digits + sizeof("°") <= sizeof(temp)) {
                memcpy(temp + digits, "°", sizeof("°"));
            }
            text = temp;
            if (epd_text_w(font, text) > HOUR_COL_W - 2) {
                font = &font_small;
            }
            if (epd_text_w(font, text) > HOUR_COL_W - 2) {
                text = "--";
                font = &font_temp;
            }
        }
        text_center(cx, TEMP_BASE, font, text);

        int probability = hour ? rounded_probability(hour->precip_probability) : -1;
        if (probability >= 0) {
            snprintf(buf, sizeof(buf), "%d%%", probability);
            // 100% is wider than a 26px column; drop the sign rather than
            // overlap.
            if (epd_text_w(&font_small, buf) > HOUR_COL_W - 2) {
                snprintf(buf, sizeof(buf), "%d", probability);
            }
        }
        text_center(cx, PRECIP_BASE, &font_small, probability >= 0 ? buf : "--%");
    }
}

void
ui_draw_hourly(const weather_t *w, const sensor_reading_t *sensor)
{
    epd_clear(EPD_WHITE);
    forecast_display.daily_page = false;
    hourly_display.available = w && w->ok;
    if (hourly_display.available) {
        memcpy(hourly_display.cache, w->hours, sizeof(hourly_display.cache));
    }
    draw_header(w, "未来10小时");
    hourly_display.start = select_hourly_start(time(NULL));
    draw_hourly_cells();
    epd_hline(6, 108, EPD_W - 12, EPD_BLACK);
    draw_sensor(sensor);
}

void
ui_draw_retry(unsigned attempt, unsigned retry_seconds)
{
    snprintf(weather_header.retry_title, sizeof(weather_header.retry_title), "无网络 %us后重试 #%u", retry_seconds,
             attempt);
    if (8 + epd_text_w(&font_mid, weather_header.retry_title) > CLOCK_LEFT) {
        snprintf(weather_header.retry_title, sizeof(weather_header.retry_title), "无网络 %us重试 #%u", retry_seconds,
                 attempt);
    }
    if (8 + epd_text_w(&font_mid, weather_header.retry_title) > CLOCK_LEFT) {
        snprintf(weather_header.retry_title, sizeof(weather_header.retry_title), "无网络 #%u", attempt);
    }
    weather_header.retrying = true;
    render_header();
}

void
ui_draw_resetting(void)
{
    clock_display.visible = false;
    epd_clear(EPD_WHITE);
    text_center(PANEL_H / 2, PANEL_W / 2 + 6, &font_mid, "WiFi 重置中");
}

void
ui_draw_portal_hint(void)
{
    clock_display.visible = false;
    epd_clear(EPD_WHITE);
    char buf[48];
    epd_text(8, 16, &font_mid, "初始化设置");
    epd_hline(6, 22, EPD_W - 12, EPD_BLACK);
    snprintf(buf, sizeof(buf), "WiFi: %s", net_ap_ssid());
    text_center(EPD_W / 2, 56, &font_mid, buf);
    text_center(EPD_W / 2, 96, &font_mid, "使用浏览器打开 " NET_AP_URL);
}
