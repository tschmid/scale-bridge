idf_component_register(SRCS "app.cpp" "ble.cpp" "garmin.cpp" "web.cpp" "store.cpp" "portal.cpp"
 INCLUDE_DIRS "." "$ENV{SB_PRIVATE}"
 REQUIRES bootloader_support bt nvs_flash esp_https_server esp_http_client esp_wifi esp_netif lwip esp_event app_update mbedtls esp_timer json espressif__mdns esp_psram esp_driver_gpio
 EMBED_TXTFILES "index.html" "setup.html")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
target_compile_definitions(${COMPONENT_LIB} PRIVATE SB_TIMEZONE="${SB_TIMEZONE}")
