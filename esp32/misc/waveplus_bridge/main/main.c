#include "app_config.h"
#include "wifi_sta.h"
#include "ble_waveplus.h"
#include "http_post.h"

#include "esp_log.h"
#include "esp_sleep.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "main";

void app_main(void)
{
    ESP_LOGI(TAG, "waveplus_bridge starting");

    ble_waveplus_init();

    waveplus_reading_t reading;
    bool have_reading = ble_waveplus_read_once(&reading);

    if (have_reading) {
        ESP_LOGI(TAG, "radon(st/lt)=%u/%u Bq/m3 temp=%.2fC hum=%.1f%% "
                       "pressure=%.2fhPa co2=%uppm voc=%uppb",
                 reading.radon_st_avg_bq_m3, reading.radon_lt_avg_bq_m3,
                 reading.temperature_c, reading.humidity_pct,
                 reading.pressure_hpa, reading.co2_ppm, reading.voc_ppb);

        if (wifi_sta_connect()) {
            http_post_reading(&reading);
            wifi_sta_disconnect2();
        } else {
            ESP_LOGE(TAG, "skipping HTTP post, WiFi connect failed");
        }
    } else {
        ESP_LOGE(TAG, "failed to read Wave Plus over BLE this cycle");
    }

    ESP_LOGI(TAG, "sleeping for %d seconds", POLL_INTERVAL_SEC);
    esp_deep_sleep(POLL_INTERVAL_SEC * 1000000ULL);
    // Execution does not return from esp_deep_sleep(); on wake, app_main()
    // runs again from the top (this is not a loop, it's a fresh boot).
}
