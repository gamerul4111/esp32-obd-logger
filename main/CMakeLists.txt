set(srcs
    "main.cpp"
    "can_obd.cpp"
    "sd_logger.cpp"
    "wifi_manager.cpp"
    "web_server.cpp"
    "ml_stub.cpp"
    "dtc_lookup.cpp"
)

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "."
    REQUIRES
        fatfs
        sdmmc
        driver
        esp_hw_support
        esp_wifi
        esp_event
        nvs_flash
        esp_netif
        esp_http_server
        freertos
        esp_timer
    WHOLE_ARCHIVE
)
