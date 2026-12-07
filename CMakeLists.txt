cmake_minimum_required(VERSION 3.19)

# YC-S3-02 + ESP-EFC (Emote Frame Codec) demo
set(SDKCONFIG_DEFAULTS
    "${CMAKE_CURRENT_LIST_DIR}/config/sdkconfig.common.defaults"
    "${CMAKE_CURRENT_LIST_DIR}/config/sdkconfig.lvgl.defaults"
    "${CMAKE_CURRENT_LIST_DIR}/config/sdkconfig.board.yc_s3_02.defaults"
    "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults"
)

# Re-pin managed esp_lvgl_port -> lvgl 8.4.* after component downloads (IDF 5.5).
execute_process(
    COMMAND python "${CMAKE_CURRENT_LIST_DIR}/tools/pin_esp_lvgl_port_lvgl.py"
    WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
    RESULT_VARIABLE _pin_lvgl_rc
)
if(NOT _pin_lvgl_rc EQUAL 0)
    message(WARNING "pin_esp_lvgl_port_lvgl.py failed (rc=${_pin_lvgl_rc})")
endif()

# board_display_present_fb needs lvgl_port_disp_wait_rgb_trans_done (local LVGL8 patch).
execute_process(
    COMMAND python "${CMAKE_CURRENT_LIST_DIR}/tools/patch_esp_lvgl_port_wait_rgb.py"
    COMMAND python "${CMAKE_CURRENT_LIST_DIR}/tools/patch_esp_lvgl_port_touch_softfail.py"
    WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
    RESULT_VARIABLE _patch_wait_rgb_rc
)
if(NOT _patch_wait_rgb_rc EQUAL 0)
    message(WARNING "patch_esp_lvgl_port_wait_rgb.py failed (rc=${_patch_wait_rgb_rc})")
endif()

# esp_efc_codec ships lv_efc for LVGL9 — keep decoder-only path on this LVGL 8.4 BSP.
execute_process(
    COMMAND python "${CMAKE_CURRENT_LIST_DIR}/tools/patch_esp_efc_for_lvgl8.py"
    WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
    RESULT_VARIABLE _patch_efc_rc
)
if(NOT _patch_efc_rc EQUAL 0)
    message(WARNING "patch_esp_efc_for_lvgl8.py failed (rc=${_patch_efc_rc})")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
add_compile_options(-Wno-format)
project(lvgl_customer_sdk_yc_s3_02_efc)

include("${CMAKE_CURRENT_LIST_DIR}/cmake/lvgl_psram_heap.cmake")
lvgl_psram_heap_force_link()

spiffs_create_partition_image(storage spiffs_image FLASH_IN_PROJECT)
