idf_component_register(SRCS "app_settings.c" "platform_idf.c"
    INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "private"
    REQUIRES app_motion_profile app_audio PRIV_REQUIRES app_display nvs_flash esp_timer)
