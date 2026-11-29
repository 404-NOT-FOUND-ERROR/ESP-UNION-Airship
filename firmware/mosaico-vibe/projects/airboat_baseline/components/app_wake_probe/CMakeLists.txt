idf_component_register(SRCS "app_wake_probe.c" INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_timer heap freertos log esp-sr)
if(CONFIG_AIRBOAT_WAKE_PROBE)
    target_add_binary_data(${COMPONENT_LIB}
        "${PROJECT_DIR}/../../../../research/concept/20261116-wake-word-audit/selected-models/airboat-wake-model.bin"
        BINARY)
endif()
