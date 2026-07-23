idf_component_register(
    SRCS
        "main.c"
        "wifi_sta.c"
        "ble_waveplus.c"
        "http_post.c"
    INCLUDE_DIRS "."
    REQUIRES
        esp_wifi
        nvs_flash
        esp_netif
        bt
        esp_http_client
        esp-tls
)
