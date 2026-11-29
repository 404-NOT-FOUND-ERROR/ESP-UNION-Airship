idf_component_register(SRCS "app_person_detect.cpp"
    INCLUDE_DIRS "include"
    REQUIRES pedestrian_detect)

# ESP-SR enables global ESP-DL stripping. Register the visual requirements
# as well, so the final set is the union of speech and pedestrian detection.
idf_component_get_property(airboat_espdl_dir esp-dl COMPONENT_DIR)
idf_build_get_property(airboat_python PYTHON)
execute_process(
    COMMAND "${airboat_python}" "${PROJECT_DIR}/tools/quality/check_vision_requirements.py"
        --espdl-dir "${airboat_espdl_dir}"
    RESULT_VARIABLE airboat_vision_requirements_result)
if(NOT airboat_vision_requirements_result EQUAL 0)
    message(FATAL_ERROR "AirBoat visual model requirements are incomplete.")
endif()
include("${airboat_espdl_dir}/cmake/compile_register.cmake")
esp_dl_compile_add_yml("${CMAKE_CURRENT_LIST_DIR}/model.compile_req.yml")
