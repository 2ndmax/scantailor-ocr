cmake_minimum_required(VERSION 3.24 FATAL_ERROR)

if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project("ScanTailor TWAIN Helper" LANGUAGES CXX)
  set(CMAKE_CXX_STANDARD 17)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()

if (NOT WIN32)
  return()
endif()

set(DTWAIN_DIR "${CMAKE_BINARY_DIR}/dtwain" CACHE PATH "Path to unpacked DTWAIN v5.10.1 directory")
set(NLOHMANN_JSON_DIR "${CMAKE_BINARY_DIR}/nlohmann_json" CACHE PATH "Path to unpacked nlohmann/json v3.12.0 directory")
set(TWAIN_DEPLOY_DIR "" CACHE PATH "Output directory for the deployed twain/<arch> files")

if (CMAKE_SIZEOF_VOID_P EQUAL 8)
  set(_twain_arch "x64")
  set(_dtwain_base "dtwain64u")
elseif (CMAKE_SIZEOF_VOID_P EQUAL 4)
  set(_twain_arch "x86")
  set(_dtwain_base "dtwain32u")
else()
  message(FATAL_ERROR "Unsupported pointer size for twain_helper: ${CMAKE_SIZEOF_VOID_P}")
endif()

set(_helper_target "twain_helper_${_twain_arch}")
set(_dtwain_include "${DTWAIN_DIR}/include")
set(_dtwain_lib "${DTWAIN_DIR}/${_twain_arch}/no_vcruntime/${_dtwain_base}.lib")
set(_dtwain_dll "${DTWAIN_DIR}/${_twain_arch}/no_vcruntime/${_dtwain_base}.dll")
set(_dtwain_res_en "${DTWAIN_DIR}/resources/twainresourcestrings_english.txt")
set(_dtwain_res_de "${DTWAIN_DIR}/resources/twainresourcestrings_german.txt")

foreach (_required "${_dtwain_include}/dtwain.h" "${_dtwain_lib}" "${_dtwain_dll}" "${_dtwain_res_en}" "${_dtwain_res_de}")
  if (NOT EXISTS "${_required}")
    message(FATAL_ERROR
        "Missing DTWAIN file '${_required}'. Run scripts/fetch-dtwain.ps1 first or disable ENABLE_TWAIN_SCANNING.")
  endif()
endforeach()

set(_nlohmann_json_include "")
if (EXISTS "${NLOHMANN_JSON_DIR}/include/nlohmann/json.hpp")
  set(_nlohmann_json_include "${NLOHMANN_JSON_DIR}/include")
elseif (EXISTS "${NLOHMANN_JSON_DIR}/single_include/nlohmann/json.hpp")
  set(_nlohmann_json_include "${NLOHMANN_JSON_DIR}/single_include")
else()
  message(FATAL_ERROR
      "Missing nlohmann/json header under '${NLOHMANN_JSON_DIR}'. Run scripts/fetch-nlohmann-json.ps1 first, pass -DNLOHMANN_JSON_DIR=<path>, or disable ENABLE_TWAIN_SCANNING.")
endif()

add_library(twain_nlohmann_json INTERFACE)
target_include_directories(twain_nlohmann_json SYSTEM INTERFACE "${_nlohmann_json_include}")
target_compile_definitions(twain_nlohmann_json INTERFACE JSON_USE_IMPLICIT_CONVERSIONS=0)

if (NOT TWAIN_DEPLOY_DIR)
  if (CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(TWAIN_DEPLOY_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/twain")
  else()
    set(TWAIN_DEPLOY_DIR "${CMAKE_BINARY_DIR}/twain")
  endif()
endif()

add_executable(${_helper_target} main.cpp RequestJson.h)
set_target_properties(${_helper_target} PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
target_include_directories(${_helper_target} PRIVATE "${_dtwain_include}")
target_compile_definitions(
    ${_helper_target}
    PRIVATE
    DTWAIN_NOIMPORTLIB
    TWAIN_HELPER_ARCH="${_twain_arch}"
    UNICODE
    _UNICODE
    NOMINMAX)
target_link_libraries(${_helper_target} PRIVATE "${_dtwain_lib}" user32 twain_nlohmann_json)

if (MSVC)
  # Use static CRT (/MT) alongside DTWAIN's no_vcruntime build so the helper needs no VC++ runtime DLLs.
  set_property(TARGET ${_helper_target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(_arch_deploy_dir "${TWAIN_DEPLOY_DIR}/${_twain_arch}")
add_custom_command(
    TARGET ${_helper_target}
    POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${_arch_deploy_dir}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:${_helper_target}>" "${_arch_deploy_dir}/"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_dtwain_dll}" "${_arch_deploy_dir}/"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_dtwain_res_en}" "${_arch_deploy_dir}/"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_dtwain_res_de}" "${_arch_deploy_dir}/"
    COMMENT "Deploying ${_helper_target} and DTWAIN runtime into ${_arch_deploy_dir}")
