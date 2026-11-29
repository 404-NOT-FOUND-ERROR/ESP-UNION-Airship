idf_component_register(SRCS "app_vision.c" "vision_geometry.c"
    INCLUDE_DIRS "include"
    REQUIRES app_person_detect esp_common
    PRIV_REQUIRES mosaico_module_camera esp_driver_ppa esp_hw_support esp_new_jpeg
        esp_timer heap freertos log)
