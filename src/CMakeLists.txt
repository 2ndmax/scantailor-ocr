include_directories("${CMAKE_CURRENT_SOURCE_DIR}")

# Every test folder calls this right after add_test(), so that every ctest run
# (CI, build-deb.sh, local) gets the same environment.
# The tests show no windows, so on Linux they set QT_QPA_PLATFORM=offscreen to run without a display.
# On Windows, local runs have a display (no offscreen plugin is copied to the build folder), while
# CI sets QT_QPA_PLATFORM=offscreen and QT_PLUGIN_PATH in the runner environment.
function(set_unit_test_environment test_name)
  if (UNIX)
    set_property(TEST ${test_name} APPEND PROPERTY ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  elseif (WIN32)
    # Without a console, as in the CI, Qt sends qCritical() and the like to the debugger, so a failed
    # test would say nothing in the output of ctest.
    set_property(TEST ${test_name} APPEND PROPERTY ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
  endif()
endfunction()

add_subdirectory(foundation)
add_subdirectory(math)
add_subdirectory(imageproc)
add_subdirectory(dewarping)
add_subdirectory(core)
if (BUILD_FUZZERS)
  add_subdirectory(fuzz)
else()
  add_subdirectory(app)
  add_subdirectory(cli)
  if (WIN32 AND ENABLE_TWAIN_SCANNING)
    add_subdirectory(twain_helper)
  endif()
endif()

if (BUILD_TESTS)
  add_subdirectory(qt_tests)
endif()

if (BUILD_DEV_TOOLS)
  add_subdirectory(tools/binarization_compare)
  add_subdirectory(tools/despeckle_compare)
  add_subdirectory(tools/dewarp_compare)
  add_subdirectory(tools/oblique_compare)
  add_subdirectory(tools/split_compare)
  add_subdirectory(tools/color_detect)
endif()
