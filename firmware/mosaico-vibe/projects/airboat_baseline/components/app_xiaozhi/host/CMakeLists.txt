cmake_minimum_required(VERSION 3.20)
project(airboat_connection_policy LANGUAGES C)
include_directories(../../app_experience/include)
add_executable(test_policy test_policy.c ../session_policy.c ../../app_network/network_policy.c)
target_include_directories(test_policy PRIVATE ../private ../../app_network/private)
target_compile_options(test_policy PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_executable(test_worker test_worker.c ../session_policy.c ../session_voice.c ../session_dialogue.c fakes/voice_disabled.c fakes/tools_disabled.c)
target_include_directories(test_worker PRIVATE fakes ../include ../private ../../app_network/include
    ../../app_audio/include ../../app_audio_opus/include ../../../third_party/esp_xiaozhi/include)
target_compile_options(test_worker PRIVATE -Wall -Wextra -Werror -UNDEBUG)
enable_testing()
add_test(NAME policy COMMAND test_policy)
add_test(NAME worker_timing COMMAND test_worker)
add_executable(test_voice test_voice.c ../session_voice.c)
target_include_directories(test_voice PRIVATE fakes ../include ../private ../../app_network/include
    ../../app_audio/include ../../app_audio_opus/include)
target_compile_options(test_voice PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME voice_protocol COMMAND test_voice)
add_executable(test_dialogue test_dialogue.c ../session_dialogue.c ../../app_airboat_ui/dialogue_layout.c)
target_include_directories(test_dialogue PRIVATE ../include ../private ../../app_network/include
    ../../app_audio/include ../../app_airboat_ui/private)
target_compile_options(test_dialogue PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME dialogue_presentation COMMAND test_dialogue)
add_executable(test_tools test_tools.c)
target_include_directories(test_tools PRIVATE fakes ../include ../private ../../app_network/include
    ../../app_audio/include ../../app_audio_opus/include ../../app_vision/include
    ../../app_person_detect/include ../../../third_party/esp_xiaozhi/include)
target_compile_options(test_tools PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME photo_tools COMMAND test_tools)
add_executable(test_vision_http test_vision_http.c ../../../third_party/esp_xiaozhi/src/esp_xiaozhi_vision.c)
target_include_directories(test_vision_http PRIVATE http_fakes fakes
    ../../../third_party/esp_xiaozhi/include ../../../third_party/esp_xiaozhi/src/priv_include)
target_compile_options(test_vision_http PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME vision_https COMMAND test_vision_http)
