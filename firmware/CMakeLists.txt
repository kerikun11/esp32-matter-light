cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esp32-matter-light)

include("${CMAKE_CURRENT_LIST_DIR}/components/device_common/cmake/project_defaults.cmake")

# Match the SDK's C++17 mode in consumers of its public headers as well.
# IDF's C++23 default otherwise deprecates types still used by Matter.
idf_component_get_property(matter_lib espressif__esp_matter COMPONENT_LIB)
target_compile_options(${matter_lib} INTERFACE "$<$<COMPILE_LANGUAGE:CXX>:-std=gnu++17>")
