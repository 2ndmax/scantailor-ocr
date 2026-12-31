set(sources
    main.cpp
    color_reduction_fields.h
    filter_ui_checks.h
    test_project.h
    tst_app_ui_dialogs_qt.cpp
    tst_auto_import_qt.cpp
    tst_insert_file_dialog_qt.cpp
    tst_app_ui_qt.cpp
    tst_core_qt.cpp
    tst_deskew_qt.cpp
    tst_end_to_end_qt.cpp
    tst_fix_orientation_qt.cpp
    tst_main_window_batch_cli_qt.cpp
    tst_main_window_batch_cli_qt.h
    tst_output_qt.cpp
    tst_page_layout_qt.cpp
    tst_page_split_qt.cpp
    tst_scanner_ui_qt.cpp
    tst_select_content_qt.cpp
    tst_ux_interactions_qt.cpp
    tst_ux_qt.cpp)

add_executable(qt_tests ${sources})
target_link_libraries(
    qt_tests
    PRIVATE app_lib stages_ui dewarping foundation Qt::Test Qt::Core Qt::Gui Qt::Widgets TIFF::TIFF ${EXTRA_LIBS})
target_include_directories(qt_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}/src")
# The tests of the options widgets need the headers that uic generates for them. These have the same
# names in each filter, so each test file only gets the directory of its filter.
set_source_files_properties(tst_core_qt.cpp PROPERTIES INCLUDE_DIRECTORIES
                                                       "$<TARGET_PROPERTY:output_ui,BINARY_DIR>/output_ui_autogen/include")
set_source_files_properties(
  tst_page_layout_qt.cpp PROPERTIES INCLUDE_DIRECTORIES
                         "$<TARGET_PROPERTY:page_layout_ui,BINARY_DIR>/page_layout_ui_autogen/include")
set_source_files_properties(tst_deskew_qt.cpp PROPERTIES INCLUDE_DIRECTORIES
                                                         "$<TARGET_PROPERTY:deskew_ui,BINARY_DIR>/deskew_ui_autogen/include")
set_source_files_properties(
  tst_fix_orientation_qt.cpp PROPERTIES INCLUDE_DIRECTORIES
                             "$<TARGET_PROPERTY:fix_orientation_ui,BINARY_DIR>/fix_orientation_ui_autogen/include")
set_source_files_properties(
  tst_select_content_qt.cpp PROPERTIES INCLUDE_DIRECTORIES
                            "$<TARGET_PROPERTY:select_content_ui,BINARY_DIR>/select_content_ui_autogen/include")
set_source_files_properties(tst_output_qt.cpp PROPERTIES INCLUDE_DIRECTORIES
                                                         "$<TARGET_PROPERTY:output_ui,BINARY_DIR>/output_ui_autogen/include")
set_source_files_properties(
  tst_page_split_qt.cpp PROPERTIES INCLUDE_DIRECTORIES
                        "$<TARGET_PROPERTY:page_split_ui,BINARY_DIR>/page_split_ui_autogen/include")

add_test(NAME qt_tests COMMAND qt_tests)
set_unit_test_environment(qt_tests)
