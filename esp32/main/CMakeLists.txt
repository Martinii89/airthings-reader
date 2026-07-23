
# Gather all .cpp files in this folder AND all subfolders
file(GLOB_RECURSE SOURCES "*.cpp")

idf_component_register(SRCS ${SOURCES}
                    PRIV_REQUIRES esp_wifi nvs_flash bt esp_http_client esp-tls mbedtls esp_netif lwip
                    INCLUDE_DIRS ".")
