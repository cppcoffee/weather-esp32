#include "night_sleep.h"

#include <stdint.h>
#include <sys/time.h>

#include "button.h"
#include "driver/rtc_io.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "net_time.h"
#include "voice.h"

#define NIGHT_END_HOUR     4
#define UNKNOWN_UTC_OFFSET (24 * 3600)
#define MANUAL_WAKE_US     (5LL * 60 * 1000000)
#define BUTTON_WAKE_MASK   (1ULL << BUTTON_GPIO)

static const char *log_tag = "night_sleep";
// Deep-sleep wakeups retain the RTC clock but must recover the forecast's UTC offset.
static RTC_DATA_ATTR int retained_offset = UNKNOWN_UTC_OFFSET;
static int               utc_offset = UNKNOWN_UTC_OFFSET;
static bool              rtc_time_valid;
static int64_t           stay_awake_until_us;

void
night_sleep_init(void)
{
    if (esp_reset_reason() != ESP_RST_DEEPSLEEP) {
        return;
    }
    ESP_ERROR_CHECK(rtc_gpio_deinit(BUTTON_GPIO));
    utc_offset = retained_offset;
    rtc_time_valid = utc_offset != UNKNOWN_UTC_OFFSET;
    if (esp_sleep_get_wakeup_causes() & (1u << ESP_SLEEP_WAKEUP_EXT1)) {
        stay_awake_until_us = esp_timer_get_time() + MANUAL_WAKE_US;
    }
}

void
night_sleep_set_utc_offset(int seconds)
{
    utc_offset = seconds;
}

time_t
night_sleep_wake_time(void)
{
    if (utc_offset == UNKNOWN_UTC_OFFSET || !(rtc_time_valid || net_time_is_synced())
        || esp_timer_get_time() < stay_awake_until_us)
    {
        return 0;
    }

    time_t    now = time(NULL);
    time_t    local = now + utc_offset;
    struct tm clock;
    if (now < NET_MIN_SYNCED_EPOCH || !gmtime_r(&local, &clock) || clock.tm_hour >= NIGHT_END_HOUR) {
        return 0;
    }
    return now + (NIGHT_END_HOUR - clock.tm_hour) * 3600 - clock.tm_min * 60 - clock.tm_sec;
}

void
night_sleep_enter(time_t wake_at)
{
    if (time(NULL) >= wake_at) {
        return;
    }

    ESP_ERROR_CHECK(rtc_gpio_pullup_en(BUTTON_GPIO));
    ESP_ERROR_CHECK(rtc_gpio_pulldown_dis(BUTTON_GPIO));
    ESP_ERROR_CHECK(esp_sleep_enable_ext1_wakeup_io(BUTTON_WAKE_MASK, ESP_EXT1_WAKEUP_ANY_LOW));
    retained_offset = utc_offset;

    voice_net_pause();
    esp_err_t err = esp_wifi_stop();
    if (err != ESP_OK && err != ESP_ERR_WIFI_NOT_INIT) {
        ESP_LOGW(log_tag, "Wi-Fi stop: %s", esp_err_to_name(err));
    }

    struct timeval now;
    gettimeofday(&now, NULL);
    int64_t delay_us = (wake_at - now.tv_sec) * INT64_C(1000000) - now.tv_usec;
    ESP_ERROR_CHECK(esp_sleep_enable_timer_wakeup(delay_us > 1000 ? (uint64_t)delay_us : 1000));
    ESP_LOGI(log_tag, "deep sleep until 04:00 local time or page button press");
    esp_deep_sleep_start();
}
