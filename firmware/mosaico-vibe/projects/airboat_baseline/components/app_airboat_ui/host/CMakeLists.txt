cmake_minimum_required(VERSION 3.20)
project(airboat_ui_backend LANGUAGES C)

if(NOT ESP_GSP_COMPONENT_DIR AND DEFINED ENV{ESP_GSP_COMPONENT_DIR})
    set(ESP_GSP_COMPONENT_DIR "$ENV{ESP_GSP_COMPONENT_DIR}")
endif()
if(NOT ESP_GSP_COMPONENT_DIR)
    foreach(candidate IN ITEMS
            "${CMAKE_CURRENT_LIST_DIR}/../../../managed_components/espressif__esp-gsp")
        get_filename_component(candidate "${candidate}" ABSOLUTE)
        if(EXISTS "${candidate}/tools/sim_bridge/CMakeLists.txt")
            set(ESP_GSP_COMPONENT_DIR "${candidate}")
            break()
        endif()
    endforeach()
endif()
if(NOT EXISTS "${ESP_GSP_COMPONENT_DIR}/tools/sim_bridge/CMakeLists.txt")
    message(FATAL_ERROR
        "Install espressif/esp-gsp first, or set ESP_GSP_COMPONENT_DIR")
endif()

add_subdirectory("${ESP_GSP_COMPONENT_DIR}/tools/sim_bridge" sim_bridge)
include("${CMAKE_CURRENT_LIST_DIR}/../../app_companion_assets/embed.cmake")
airboat_embed_expressions(asset_source)
include("${CMAKE_CURRENT_LIST_DIR}/../../../third_party/esp-opus-host.cmake")
airboat_add_host_opus()
gsp_add_backend(airboat_ui_backend
    SOURCES ../../app_idle_play/app_idle_play.c ../ui_body_control.c ../../app_body_response/app_body_response.c
        ../../app_motor_control/app_motor_control_motion.c
        ../../app_motion_profile/app_motion_profile.c ../../app_motion_arbiter/app_motion_arbiter.c
        ../../app_body_choreography/app_body_choreography.c
        ../../app_flight/app_flight.c ../../app_flight/flight_math.c ../../app_flight/flight_preview.c
        ../../app_peripherals/host/platform_pc.c ../ui_peripherals.c ../app_airboat_ui.c ../ui_device.c ../ui_experience.c ../ui_comfort.c ../ui_presence.c ../../app_experience/app_experience.c ../../app_time/app_time.c ../ui_navigation.c ../ui_motor_bench.c ../ui_manual_control.c ../ui_remote.c
        ../../app_remote/remote_service.c ../../app_remote/remote_protocol.c ../../app_remote/remote_journal.c
        ../../app_remote/remote_radio.c ../../app_radio_probe/app_radio_probe.c
        ../../app_remote/host/platform_pc.c ../../app_remote/host/remote_http_pc.c ../dialogue_layout.c ../../app_motor_control/app_motor_control_core.c ../../app_motor_control/app_motor_control_manual.c
        ../app_follow_view.c ../app_expression_view.c ../ui_face_raster.c ../ui_follow_control.c ../../app_visual_follow/app_visual_follow.c ../app_audio_view.c ../app_connection_view.c
        platform_connection_pc.c platform_posture_pc.c ../../app_imu/imu_shake.c
        ../../app_xiaozhi/session_dialogue.c
        ../../app_settings/app_settings.c ../../app_settings/host/platform_pc.c
        ../../app_audio/app_audio_engine.c ../../app_audio/app_audio_service.c
        ../../app_audio/app_audio_roundtrip.c ../../app_audio_opus/app_audio_opus.c
        ../../app_audio/app_audio_voice_core.c ../../app_audio/app_audio_voice_service.c
        ../../app_audio/app_audio_wake_core.c ../../app_audio/app_audio_wake_service.c
        ../../app_wake/host/platform_pc.c
        ../../app_audio/host/platform_os_pc.c ../../app_audio/host/platform_codec_pc.c
        ../../app_person_follow/app_person_follow.c platform_source_pc.c
        ../../app_expression_player/app_expression_player.c
        ../../app_expression_player/afm_renderer.c
        ../../app_expression_player/eaf_decoder.c "${asset_source}"
        ../../app_motor_control/app_motor_control_inbox.c
        ../../app_motor_control/app_motor_control_task_pc.c
        ../../app_motor_safety/app_motor_safety.c
        ../../app_motor_output_gate/app_motor_output_gate.c
        ../../app_motor_drv8833/app_motor_drv8833.c ../../app_motor_drv8833/host/platform_pc.c
        ../../app_companion_state/app_companion_state.c
        ../../app_expression_timeline/app_expression_timeline.c
        ../../app_response/app_response.c
        ../../app_response/app_response_triggers.c
        platform_pc.c
        platform_clock_pc.c
    INCLUDE_DIRECTORIES ../../app_body_choreography/include ../../app_visual_follow/include ../../app_peripherals/include ../../app_idle_play/include ../../app_body_response/include ../../app_motion_profile/include ../../app_motion_arbiter/include
        ../../app_radio_probe/include
        ../../app_flight/include ../../app_flight/private ../../app_experience/include ../../app_time/include ../../app_remote/include ../../app_remote/private compat ../include ../private ../../app_motor_control/include
        ../../app_audio/include ../../app_audio/private
        ../../app_wake/include
        ../../app_audio_opus/include
        ../../app_network/include ../../app_xiaozhi/include ../../app_xiaozhi/private
        ../../app_settings/include ../../app_settings/private
        ../../app_motor_control/private ../../app_motor_safety/include
        ../../app_motor_output_gate/include ../../app_motor_drv8833/include ../../app_motor_drv8833/private
        ../../app_companion_state/include ../../app_expression_timeline/include
        ../../app_response/include ../../app_imu/include ../../app_imu/private
        ../../app_vision/include ../../app_person_detect/include ../../app_person_follow/include
        ../../app_expression_player/include ../../app_expression_player/private ../../app_companion_assets/include
    SCENES ../ui/main.json)
target_link_libraries(airboat_ui_backend PRIVATE airboat_opus ws2_32 bcrypt)
