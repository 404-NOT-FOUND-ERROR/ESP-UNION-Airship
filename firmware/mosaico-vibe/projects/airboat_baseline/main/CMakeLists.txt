idf_component_register(SRCS "main.c"
    PRIV_REQUIRES app_peripherals app_flight app_remote app_display app_airboat_ui app_imu app_audio app_network app_xiaozhi app_settings app_motor_control app_person_detect app_person_probe app_vision app_wake_probe esp_iris esp_mosaico_app_recovery
        esp_mosaico_gsp_bundle esp_mosaico_gsp_iris nvs_flash log)
