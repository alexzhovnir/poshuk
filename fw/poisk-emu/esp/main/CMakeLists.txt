idf_component_register(
    SRCS "app_main.c" "board.c" "lcd.c" "usb_kbd.c" "ini.c" "svc_esp.c"
    INCLUDE_DIRS "."
    REQUIRES poisk_core driver esp_lcd esp_timer fatfs sdmmc vfs usb heap esp_hw_support
             esp_adc esp_wifi esp_netif esp_event nvs_flash esp-tls esp_http_client mbedtls lwip)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Wno-unused-parameter)
set_source_files_properties("lcd.c" PROPERTIES COMPILE_OPTIONS "-O3")
