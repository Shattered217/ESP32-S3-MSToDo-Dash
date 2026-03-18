# ESP-IDF 6.0: MQTT 已移为托管组件 espressif/mqtt（在 idf_component.yml 中声明）。
# HTTP 模式: todo_backend_mqtt.c 内所有 MQTT 代码均被 #ifdef 保护，无需链接 MQTT 库。
# MQTT 模式: CMake 读取 Kconfig 后将 espressif__mqtt 加入 REQUIRES，完成链接。
if(CONFIG_TODO_MODE_MQTT)
    set(MQTT_REQUIRES espressif__mqtt)
else()
    set(MQTT_REQUIRES "")
endif()

idf_component_register(SRCS 
                        "main.c"
                        "Vernon_ST7789T/Vernon_ST7789T.c"
                        "lvgl_driver.c"
                        "wifi_manager.c"
                        "todo_client.c"
                        "todo_snapshot_parser.c"
                        "todo_backend_http.c"
                        "todo_backend_mqtt.c"
                        "todo_ui.c"
                        "lv_font_chinese_14.c"
                        "touch_driver.c"
                        "touch_cst328.c"
                        "esp_lcd_touch.c"
                    INCLUDE_DIRS
                        "."
                        "Vernon_ST7789T"
                    REQUIRES
                        esp_http_client
                        nvs_flash
                        espressif__cjson
                        esp_lcd
                        driver
                        esp_wifi
                        esp_netif
                        esp_driver_ledc
                        esp_driver_spi
                        esp_driver_i2c
                        ${MQTT_REQUIRES})
