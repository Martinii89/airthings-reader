#include "http_client.hpp"

#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#include "esp_crt_bundle.h"
#endif

#include <cstring>

namespace {

constexpr auto TAG = "HttpClient";

} // namespace

bool network::HttpClient::post_once(const char *url, const char *api_key,
                                    const char *body, int timeout_ms) {
  esp_http_client_config_t config = {};
  config.url = url;
  config.method = HTTP_METHOD_POST;
  config.timeout_ms = timeout_ms;
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
  // Used for https:// URLs; ignored for plain http.
  config.crt_bundle_attach = esp_crt_bundle_attach;
#endif

  esp_http_client_handle_t client = esp_http_client_init(&config);
  if (client == nullptr) {
    ESP_LOGE(TAG, "esp_http_client_init failed");
    return false;
  }

  esp_http_client_set_header(client, "Content-Type", "application/json");
  if (api_key != nullptr && api_key[0] != '\0') {
    esp_http_client_set_header(client, "X-API-Key", api_key);
  }
  esp_http_client_set_post_field(client, body, (int)strlen(body));

  esp_err_t err = esp_http_client_perform(client);
  bool ok = false;
  if (err == ESP_OK) {
    int status = esp_http_client_get_status_code(client);
    ok = (status >= 200 && status < 300);
    // The API returns a small JSON body ({"inserted":true|false}); log it so
    // a 2xx can be attributed to the origin, not a proxy interstitial.
    char resp[96];
    int rlen = esp_http_client_read(client, resp, sizeof(resp) - 1);
    if (rlen > 0) {
      resp[rlen] = '\0';
      ESP_LOGI(TAG, "POST %s -> HTTP %d: %s", url, status, resp);
    } else {
      ESP_LOGI(TAG, "POST %s -> HTTP %d", url, status);
    }
  } else {
    ESP_LOGW(TAG, "POST %s failed: %s", url, esp_err_to_name(err));
  }

  esp_http_client_cleanup(client);
  return ok;
}

bool network::HttpClient::post_json(const char *url, const char *api_key,
                                    const char *body, int timeout_ms,
                                    int retries, int backoff_ms) {
  for (int attempt = 1; attempt <= retries; attempt++) {
    if (post_once(url, api_key, body, timeout_ms)) {
      return true;
    }
    if (attempt < retries) {
      vTaskDelay(pdMS_TO_TICKS(backoff_ms * attempt));
    }
  }
  return false;
}
