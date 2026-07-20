#include "http_post.h"
#include "app_config.h"

#include <stdio.h>
#include <string.h>
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"

static const char *TAG = "http_post";

bool http_post_reading(const waveplus_reading_t *reading)
{
    char body[256];
    int n = snprintf(body, sizeof(body),
        "{"
        "\"radon_st_avg_bq_m3\":%u,"
        "\"radon_lt_avg_bq_m3\":%u,"
        "\"temperature_c\":%.2f,"
        "\"humidity_pct\":%.1f,"
        "\"pressure_hpa\":%.2f,"
        "\"co2_ppm\":%u,"
        "\"voc_ppb\":%u"
        "}",
        reading->radon_st_avg_bq_m3,
        reading->radon_lt_avg_bq_m3,
        reading->temperature_c,
        reading->humidity_pct,
        reading->pressure_hpa,
        reading->co2_ppm,
        reading->voc_ppb);

    if (n < 0 || n >= (int)sizeof(body)) {
        ESP_LOGE(TAG, "failed to build JSON body");
        return false;
    }

    esp_http_client_config_t config = {
        .url = API_ENDPOINT_URL,
        .method = HTTP_METHOD_POST,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .crt_bundle_attach = esp_crt_bundle_attach, // needs CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    esp_http_client_set_header(client, "Content-Type", "application/json");

    if (strlen(API_BEARER_TOKEN) > 0) {
        char auth_header[160];
        snprintf(auth_header, sizeof(auth_header), "Bearer %s", API_BEARER_TOKEN);
        esp_http_client_set_header(client, "Authorization", auth_header);
    }

    esp_http_client_set_post_field(client, body, n);

    esp_err_t err = esp_http_client_perform(client);
    bool ok = false;
    if (err == ESP_OK) {
        int status = esp_http_client_get_status_code(client);
        ok = (status >= 200 && status < 300);
        ESP_LOGI(TAG, "POST status=%d ok=%d", status, ok);
    } else {
        ESP_LOGE(TAG, "HTTP POST failed: %s", esp_err_to_name(err));
    }

    esp_http_client_cleanup(client);
    return ok;
}
