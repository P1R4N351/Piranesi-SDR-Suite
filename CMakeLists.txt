cmake_minimum_required(VERSION 3.22)

set(SDR_BOARD "sensecap-watcher" CACHE STRING "Board: sensecap-watcher or m5sticks3")
set_property(CACHE SDR_BOARD PROPERTY STRINGS sensecap-watcher m5sticks3)
set(SDR_APP_PROFILE "suite" CACHE STRING "Profile: suite, ble, or radar")
set_property(CACHE SDR_APP_PROFILE PROPERTY STRINGS suite ble radar)
set(SDR_ENABLE_TX OFF CACHE BOOL "Enable opt-in SoftSIM-gated RX/TX variant (NoRange v1.0.0)")

if(NOT SDR_BOARD STREQUAL "sensecap-watcher" AND NOT SDR_BOARD STREQUAL "m5sticks3")
  message(FATAL_ERROR "SDR_BOARD must be sensecap-watcher or m5sticks3 (got '${SDR_BOARD}')")
endif()
if(NOT SDR_APP_PROFILE STREQUAL "suite" AND NOT SDR_APP_PROFILE STREQUAL "ble" AND NOT SDR_APP_PROFILE STREQUAL "radar")
  message(FATAL_ERROR "SDR_APP_PROFILE must be suite, ble, or radar (got '${SDR_APP_PROFILE}')")
endif()

set(ENV{IDF_COMPONENT_MANAGER} 0)
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/components")
set(SDKCONFIG_DEFAULTS
    "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults"
    "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.${SDR_BOARD}")
if(SDR_ENABLE_TX)
  list(APPEND SDKCONFIG_DEFAULTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.tx")
endif()

set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
idf_build_set_property(MINIMAL_BUILD ON)

if(SDR_BOARD STREQUAL "sensecap-watcher")
  idf_build_set_property(COMPILE_DEFINITIONS "SDR_BOARD_WATCHER=1" APPEND)
endif()
if(SDR_APP_PROFILE STREQUAL "ble")
  idf_build_set_property(COMPILE_DEFINITIONS "SDR_PROFILE_BLE=1" APPEND)
  set(SDR_PROJECT_NAME "piranesi-ble")
elseif(SDR_APP_PROFILE STREQUAL "radar")
  idf_build_set_property(COMPILE_DEFINITIONS "SDR_PROFILE_RADAR=1" APPEND)
  set(SDR_PROJECT_NAME "piranesi-radar")
else()
  idf_build_set_property(COMPILE_DEFINITIONS "SDR_PROFILE_SUITE=1" APPEND)
  set(SDR_PROJECT_NAME "piranesi-sdr")
endif()

get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)
file(TO_CMAKE_PATH "$ENV{HOME}" home_dir)
file(TO_CMAKE_PATH "$ENV{IDF_PATH}" idf_dir)
foreach(map "${home_dir}=~" "${idf_dir}=/IDF" "${repo}=.")
  if(NOT map MATCHES "^=")
    idf_build_set_property(COMPILE_OPTIONS "-ffile-prefix-map=${map}" APPEND)
  endif()
endforeach()

if(SDR_ENABLE_TX)
  idf_build_set_property(COMPILE_DEFINITIONS "SDR_ENABLE_TX=1" APPEND)
  set(SDR_PROJECT_NAME "${SDR_PROJECT_NAME}-tx")
endif()

set(PROJECT_VER "16.0.0")
project(${SDR_PROJECT_NAME})

if(NOT SDR_ENABLE_TX)
  add_custom_command(TARGET ${CMAKE_PROJECT_NAME}.elf POST_BUILD
    COMMAND ${CMAKE_COMMAND} -DNM=${CMAKE_NM} -DELF=$<TARGET_FILE:${CMAKE_PROJECT_NAME}.elf>
            -P ${CMAKE_CURRENT_LIST_DIR}/no_tx.cmake
    VERBATIM)
endif()
