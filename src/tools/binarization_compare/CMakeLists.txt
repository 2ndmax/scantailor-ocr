set(sources
    main.cpp
    Methods.cpp Methods.h
    ColorMethods.cpp ColorMethods.h
    Viewer.cpp Viewer.h)

add_executable(binarization_compare ${sources})
target_link_libraries(binarization_compare PRIVATE core ${EXTRA_LIBS})

if (BUILD_TESTS)
  add_executable(binarization_viewer_tests TestViewer.cpp Viewer.cpp Viewer.h)
  target_link_libraries(binarization_viewer_tests PRIVATE Qt6::Core)
  add_test(NAME binarization_viewer_tests COMMAND binarization_viewer_tests)
  set_unit_test_environment(binarization_viewer_tests)
endif()
