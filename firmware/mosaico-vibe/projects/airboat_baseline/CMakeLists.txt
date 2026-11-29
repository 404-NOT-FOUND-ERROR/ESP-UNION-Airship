cmake_minimum_required(VERSION 3.16)
set(MOSAICO_UTILS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../submodule/esp-mosaico-utils")
set(MOSAICO_BSP_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../submodule/esp-mosaico-bsp")
if(NOT SDKCONFIG)
    set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
endif()
if(NOT SDKCONFIG_DEFAULTS)
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;sdkconfig.application.defaults;sdkconfig.camera-preview.defaults")
endif()
include("${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/gsp_compiler.cmake")
list(APPEND EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/third_party/bmp5_sensorapi"
    "${CMAKE_CURRENT_LIST_DIR}/third_party/esp-opus"
    "${CMAKE_CURRENT_LIST_DIR}/third_party/esp_xiaozhi"
    "${CMAKE_CURRENT_LIST_DIR}/../../../../research/concept/20261116-wake-word-audit/esp-sr"
    "${MOSAICO_UTILS_ROOT}/esp-mosaico-vibe-mode/components/esp_mosaico_app_recovery"
    "${MOSAICO_UTILS_ROOT}/mosaico-tools/components/esp_mosaico_gsp_bundle"
    "${MOSAICO_UTILS_ROOT}/mosaico-tools/components/esp_mosaico_gsp_iris"
    "${MOSAICO_BSP_ROOT}/components/mosaico_module_camera"
    "${CMAKE_CURRENT_LIST_DIR}/../../../../research/concept/20261109-person-follow-p0/esp-dl-512ed0b/esp-dl"
    "${CMAKE_CURRENT_LIST_DIR}/../../../../research/concept/20261109-person-follow-p0/esp-dl-512ed0b/models/pedestrian_detect")
include("${MOSAICO_UTILS_ROOT}/esp-mosaico-vibe-mode/cmake/mosaico_idf_project.cmake")
set(AIRBOAT_DESK_CSI "$ENV{AIRBOAT_DESK_CSI}")
if(AIRBOAT_DESK_CSI)
    set(AIRBOAT_VERSION 1.50.1)
else()
    set(AIRBOAT_VERSION 1.54.0)
endif()
project(airboat_baseline VERSION ${AIRBOAT_VERSION})
idf_build_get_property(AIRBOAT_PATCH_PYTHON PYTHON)
execute_process(COMMAND "${AIRBOAT_PATCH_PYTHON}"
    "${CMAKE_CURRENT_LIST_DIR}/tools/patch_i2c_recovery.py"
    --idf "$ENV{IDF_PATH}" --bsp "${MOSAICO_BSP_ROOT}"
    RESULT_VARIABLE AIRBOAT_I2C_PATCH_RESULT)
if(NOT AIRBOAT_I2C_PATCH_RESULT EQUAL 0)
    message(FATAL_ERROR "AirBoat S31 I2C recovery patch did not verify")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_LIST_DIR}/tools/patch_i2c_recovery.py"
    "$ENV{IDF_PATH}/components/esp_driver_i2c/i2c_master.c"
    "${MOSAICO_BSP_ROOT}/components/esp-mosaico-bsp/onboard/subboard.c")
if((AIRBOAT_DESK_CSI AND (NOT CONFIG_ESP_WIFI_CSI_ENABLED OR CONFIG_WIFI_RMT_CSI_ENABLED))
    OR (NOT AIRBOAT_DESK_CSI AND CONFIG_ESP_WIFI_CSI_ENABLED))
    message(FATAL_ERROR "Desk CSI requires explicit opt-in and local-only CSI in the effective sdkconfig.")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/cmake/websocket-coexistence.cmake")
# MCP 2.0.1 uses bounded strncpy into zeroed/explicitly terminated buffers at
# engine.c:978/991 and http_server.c:2693. GCC 16 warns despite that guarantee.
# Keep the diagnostics visible; scope their nonfatal status to this dependency.
idf_component_get_property(AIRBOAT_MCP_LIB espressif__mcp-c-sdk COMPONENT_LIB)
target_compile_options(${AIRBOAT_MCP_LIB} PRIVATE -Wno-error=stringop-truncation)
# The S31 hardware SHA path aborted while verifying the mapped ui_apps bundle.
# Check the effective config as reused build trees keep earlier sdkconfig values.
if(NOT CONFIG_CAMERA_SC101IOT_DVP_DEFAULT_FMT_YUV422_1280X720_15FPS OR
   NOT CONFIG_CAMERA_OV3640_DVP_DEFAULT_FMT_YUV422_UYVY_1280X720_15FPS)
    message(FATAL_ERROR "AirBoat requires 1280x720 UYVY camera defaults; update the effective sdkconfig.")
endif()
# Keep the font catalog and model weights in Flash; the camera and inference
# arena need the PSRAM released by disabling application XiP relocation.
if(CONFIG_SPIRAM_XIP_FROM_PSRAM OR CONFIG_SPIRAM_RODATA OR CONFIG_SPIRAM_FETCH_INSTRUCTIONS)
    message(FATAL_ERROR "AirBoat camera coexistence requires Flash execution/rodata; disable PSRAM XiP in the effective sdkconfig.")
endif()
if(NOT CONFIG_PEDESTRIAN_DETECT_MODEL_IN_FLASH_RODATA)
    message(FATAL_ERROR "AirBoat's checked detector requires the embedded Flash model.")
endif()
if(NOT CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM OR NOT CONFIG_SPIRAM_ALLOW_STACK_EXTERNAL_MEMORY)
    message(FATAL_ERROR "AirBoat vision requires explicitly allocated PSRAM task stacks; enable both external-stack options.")
endif()
if(CONFIG_MBEDTLS_HARDWARE_SHA)
    message(FATAL_ERROR "AirBoat requires CONFIG_MBEDTLS_HARDWARE_SHA=n for ui_apps verification; update the effective sdkconfig.")
endif()
# The S31 USB EP0 DMA setup path faulted with a null setup pointer on device.
# Keep High-Speed USB and both Iris CDC interfaces, using the supported IRQ mode.
if(NOT CONFIG_TINYUSB_MODE_SLAVE OR CONFIG_TINYUSB_MODE_DMA)
    message(FATAL_ERROR "AirBoat requires CONFIG_TINYUSB_MODE_SLAVE=y and CONFIG_TINYUSB_MODE_DMA=n; update the effective sdkconfig.")
endif()
include("${MOSAICO_UTILS_ROOT}/mosaico-tools/cmake/system_update.cmake")
