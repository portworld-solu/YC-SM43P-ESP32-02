# YC-S3-02 · LVGL9 · ESP-EFC + GIF demo

set(MAIN_REQUIRES
        esp_wifi
        esp_netif
        esp_eth
        esp_event
        esp_timer
        esp_driver_spi
        esp_driver_gpio
        esp_driver_i2c
        espressif__ch390
        espressif__esp_lvgl_port
        espressif__esp_lcd_panel_io_additions
        espressif__esp_lcd_st7701
        espressif__esp_lcd_touch_gt911
        espressif__esp_io_expander
        espressif__esp_efc_codec
        board_bsp
        cloud_wifi
        lvgl__lvgl
        nvs_flash
        spiffs
        gui_task
)

set(MAIN_SRCS
        main.c
        efc_demo/efc_demo.c
        efc_demo/ui_runtime_stubs_min.c
        app/app_spiffs.c
)

set(MAIN_INCLUDE_DIRS
        .
        app
        efc_demo
        hub_ui/stubs
)

idf_component_register(
    SRCS ${MAIN_SRCS}
    INCLUDE_DIRS ${MAIN_INCLUDE_DIRS}
    REQUIRES ${MAIN_REQUIRES}
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)

idf_component_get_property(LVGL_DIR lvgl__lvgl COMPONENT_DIR)
target_include_directories(${COMPONENT_LIB} PRIVATE "${LVGL_DIR}")

idf_component_get_property(LVGL_LIB lvgl__lvgl COMPONENT_LIB)
idf_component_get_property(BOARD_BSP_DIR board_bsp COMPONENT_DIR)
target_include_directories(${LVGL_LIB} PRIVATE "${BOARD_BSP_DIR}/include")
target_compile_definitions(${LVGL_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)
