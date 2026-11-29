idf_component_register(SRCS "app_xiaozhi.c" "session_policy.c" "session_nvs.c" "session_voice.c" "session_dialogue.c" "session_tools.c"
    INCLUDE_DIRS "include" PRIV_INCLUDE_DIRS "private"
    REQUIRES app_network app_audio app_experience PRIV_REQUIRES app_vision esp_xiaozhi esp_timer nvs_flash)
