cmake_minimum_required(VERSION 3.20)
project(airboat_vision_geometry LANGUAGES C)
add_executable(test_geometry test_geometry.c ../vision_geometry.c ../../app_person_follow/app_person_follow.c)
target_include_directories(test_geometry PRIVATE stubs ../include .. ../../app_person_detect/include ../../app_person_follow/include)
target_compile_options(test_geometry PRIVATE -Wall -Wextra -Werror -UNDEBUG)
enable_testing()
add_test(NAME vision_geometry COMMAND test_geometry)

# Compile the production owner; only platform/driver boundaries are substituted.
add_executable(test_owner test_owner.c ../app_vision.c ../vision_geometry.c)
target_include_directories(test_owner PRIVATE stubs ../include .. ../../app_person_detect/include)
target_compile_options(test_owner PRIVATE -Wall -Wextra -Werror -UNDEBUG)
add_test(NAME vision_owner COMMAND test_owner)
