idf_component_register(SRCS "app_audio_engine.c" "app_audio_service.c"
    "app_audio_roundtrip.c"
    "app_audio_voice_core.c" "app_audio_voice_service.c"
    "app_audio_wake_core.c" "app_audio_wake_service.c"
    "platform_os_idf.c" "platform_codec_idf.c"
    INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "private"
    REQUIRES app_audio_opus
    PRIV_REQUIRES app_wake esp-mosaico-bsp esp_codec_dev esp_driver_i2s esp_driver_gpio esp_timer)
