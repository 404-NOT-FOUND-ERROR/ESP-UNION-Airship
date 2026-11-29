idf_component_register(SRCS "platform_idf.c" INCLUDE_DIRS "include"
    PRIV_REQUIRES esp-sr esp_timer heap log)
if(NOT CONFIG_AIRBOAT_WAKE_PROBE)
    file(SHA256 "${CMAKE_CURRENT_LIST_DIR}/model/airboat_wake_model.bin" wake_model_sha256)
    if(NOT wake_model_sha256 STREQUAL "eef4e6122f6b291de95eabd47276d3bc2724ca8b82a349ab83cdd6d6e6d03795")
        message(FATAL_ERROR "AirBoat Xiaosurou WakeNet9 model hash mismatch")
    endif()
    target_add_binary_data(${COMPONENT_LIB}
        "${CMAKE_CURRENT_LIST_DIR}/model/airboat_wake_model.bin" BINARY)
endif()
