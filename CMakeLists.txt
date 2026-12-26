cmake_minimum_required(VERSION 3.22)

set(SDR_BOARD "sensecap-watcher" CACHE STRING "Board: sensecap-watcher or m5sticks3")
set_property(CACHE SDR_BOARD PROPERTY STRINGS sensecap-watcher m5sticks3)

if(NOT SDR_BOARD STREQUAL "sensecap-watcher" AND NOT SDR_BOARD STREQUAL "m5sticks3")
  message(FATAL_ERROR "SDR_BOARD must be sensecap-watcher or m5sticks3 (got '${SDR_BOARD}')")
endif()

set(ENV{IDF_COMPONENT_MANAGER} 0)
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/components")
set(SDKCONFIG_DEFAULTS
    "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults"
    "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.${SDR_BOARD}")

set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)

get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)
file(TO_CMAKE_PATH "$ENV{HOME}" home_dir)
file(TO_CMAKE_PATH "$ENV{IDF_PATH}" idf_dir)
foreach(map "${home_dir}=~" "${idf_dir}=/IDF" "${repo}=.")
  if(NOT map MATCHES "^=")
    idf_build_set_property(COMPILE_OPTIONS "-ffile-prefix-map=${map}" APPEND)
  endif()
endforeach()

set(PROJECT_VER "5.0.0")
project(piranesi-sdr)

add_custom_command(TARGET ${CMAKE_PROJECT_NAME}.elf POST_BUILD
  COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DELF=$<TARGET_FILE:${CMAKE_PROJECT_NAME}.elf>
          -P ${CMAKE_CURRENT_LIST_DIR}/no_tx.cmake
  VERBATIM)
