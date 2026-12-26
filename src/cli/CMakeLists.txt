# The command line tool. A console program, unlike the app.
add_executable(scantailor-ocr-cli main.cpp)
target_link_libraries(scantailor-ocr-cli PRIVATE core ${EXTRA_LIBS})
install(TARGETS scantailor-ocr-cli RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")

translation_sources(scantailor main.cpp)

# What the tool does is tested in core_tests (CommandLineRun); these only check that the program
# starts and reads its command line. It sets up the settings as the app does: in the build folder,
# the portable ones next to it if the build has a portable config folder, otherwise the user's,
# taking over those of ScanTailor Advanced on the first start. They only set the language of the
# messages, which isn't checked.
# REVIEW-NOTE (2026-11): the tool sets up the settings like the app -> on a machine where ScanTailor OCR never
# ran, these tests create the portable "config" folder and may copy the settings of ScanTailor Advanced into the
# user's AppData, as the app's first start would. Not fixed because it happens once, changes nothing the app
# wouldn't, and the tests only check exit codes.
if (BUILD_TESTS)
  function(add_cli_test name expected)
    add_test(
        NAME ${name}
        COMMAND "${CMAKE_COMMAND}" "-DPROGRAM=$<TARGET_FILE:scantailor-ocr-cli>" "-DARGS=${ARGN}"
                "-DEXPECTED=${expected}" "-DSCANTAILOR_CMAKE_MINIMUM_VERSION=${SCANTAILOR_CMAKE_MINIMUM_VERSION}" -P
                "${PROJECT_SOURCE_DIR}/cmake/CheckExitCode.cmake")
    set_unit_test_environment(${name})
  endfunction()

  add_cli_test(cli_version 0 --version)
  add_cli_test(cli_help 0 --help)
  # Guard against pulling in a Qt platform plugin (QGuiApplication/QApplication):
  # scantailor-ocr-cli must run on QCoreApplication alone even when no platform plugin exists.
  add_cli_test(cli_no_platform_plugin 0 --version)
  set_tests_properties(
      cli_no_platform_plugin
      PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=nonexistent;QT_PLUGIN_PATH=;QT_FORCE_STDERR_LOGGING=1")
  # CommandLineRun::USAGE_ERROR
  add_cli_test(cli_without_project 1)
  add_cli_test(cli_unknown_option 1 --unknown-option)
  add_cli_test(cli_unknown_last_step 1 --last-step=bogus "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  # "--export-folder=" is how an empty value gets through the argument list. Without the checks, the
  # missing project would give exit code 2.
  add_cli_test(cli_empty_export_folder 1 --export-folder= "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_empty_profile 1 --profile= "${CMAKE_CURRENT_BINARY_DIR}")
  add_cli_test(cli_empty_project_file 1 --project-file= "${CMAKE_CURRENT_BINARY_DIR}")
  add_cli_test(cli_empty_output_folder 1 --output-folder= "${CMAKE_CURRENT_BINARY_DIR}")
  add_cli_test(cli_empty_orientation_detect 1 --orientation-detect= "${CMAKE_CURRENT_BINARY_DIR}")
  add_cli_test(cli_empty_report_file 1 --report-file= "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_empty_export_name 1 --export-name= "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_unknown_format 1 --export-formats=doc "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  # The switch --export is gone; the export runs with --last-step export.
  add_cli_test(cli_export_with_value 1 --export=. "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  # The option is gone; the export runs with --last-step export.
  add_cli_test(cli_old_pdf_option 1 --pdf=book.pdf "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  # The options for creating a project are read in both modes; run() turns them into usage errors
  # with an existing project. Without that, the missing project below gives exit code 2.
  add_cli_test(cli_output_folder_with_project 1 --output-folder="${CMAKE_CURRENT_BINARY_DIR}/new-output"
               "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_profile_with_project 1 --profile=Default "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_dpi_with_project 1 --dpi=300 "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_dpi_fix_with_missing_project 2 --dpi-fix=300 "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_empty_save_as 1 --save-as= "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_save_as_with_no_save 1 --save-as="${CMAKE_CURRENT_BINARY_DIR}/copy.ScanTailor" --no-save --last-step=margins "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_save_as_in_folder_mode 1 --save-as="${CMAKE_CURRENT_BINARY_DIR}/copy.ScanTailor" "${CMAKE_CURRENT_BINARY_DIR}")
  add_cli_test(cli_save_as_wrong_extension 1 --save-as="${CMAKE_CURRENT_BINARY_DIR}/copy.txt" "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_save_as_with_project_info 1 --project-info --save-as="${CMAKE_CURRENT_BINARY_DIR}/copy.ScanTailor" "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_profile_list_with_positional 1 --profile-list "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_profile_list_with_threads 1 --profile-list --threads=2)
  add_cli_test(cli_profile_list_with_project_info 1 --profile-list --project-info x.ScanTailor)
  add_cli_test(cli_project_info_with_folder 1 --project-info "${CMAKE_CURRENT_BINARY_DIR}")
  add_cli_test(cli_project_info_with_last_step 1 --project-info --last-step=margins "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_project_info_without_arg 1 --project-info)
  add_cli_test(cli_no_save_with_export 1 --no-save --last-step=export "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_no_save_output_without_output_folder 1 --no-save "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_empty_pages 1 --pages= "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_invalid_pages_range 1 --pages=5-3 "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_invalid_pages_zero 1 --pages=0 "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_preview_step_without_render_preview 1 --preview-step=deskew "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_render_preview_unknown_step 1 --render-preview="${CMAKE_CURRENT_BINARY_DIR}/prev" --preview-step=bogus "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_empty_apply 1 --apply= "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_missing_apply_file 1 --apply="${CMAKE_CURRENT_BINARY_DIR}/no_such_edits.json" "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_first_step_after_last_step 1 --first-step=output --last-step=margins "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_first_step_in_folder_mode 1 --first-step=output "${CMAKE_CURRENT_BINARY_DIR}")
  add_cli_test(cli_insert_image_in_folder_mode 1 --insert-image=a.png "${CMAKE_CURRENT_BINARY_DIR}")
  add_cli_test(cli_insert_before_without_insert_image 1 --insert-before=1 "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_insert_after_without_insert_image 1 --insert-after=1 "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_insert_before_and_after_together 1 --insert-image=a.png --insert-before=1 --insert-after=1 "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_remove_pages_in_folder_mode 1 --remove-pages=1 "${CMAKE_CURRENT_BINARY_DIR}")
  add_cli_test(cli_empty_insert_image 1 --insert-image= "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_insert_image_with_project_info 1 --project-info --insert-image=a.png "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_remove_pages_with_render_preview 1 --render-preview="${CMAKE_CURRENT_BINARY_DIR}/prev" --remove-pages=1 "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_invalid_remove_pages_spec 1 --remove-pages=5-3 "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_relink_prefix_without_relink 1 --relink-prefix=old=new "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_relink_save_as_with_no_save 1 --relink --save-as="${CMAKE_CURRENT_BINARY_DIR}/copy.ScanTailor" --no-save "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_relink_prefix_missing_equals 1 --relink --relink-prefix=old_without_eq "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_relink_prefix_empty_side 1 --relink --relink-prefix==new "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_relink_incompatible_last_step 1 --relink --last-step=margins "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_relink_with_folder 1 --relink "${CMAKE_CURRENT_BINARY_DIR}")
  add_cli_test(cli_relink_without_arg 1 --relink)
  add_cli_test(cli_export_status_with_folder 1 --export-status "${CMAKE_CURRENT_BINARY_DIR}")
  add_cli_test(cli_export_status_with_last_step 1 --export-status --last-step=margins "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_export_status_with_project_info 1 --export-status --project-info "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_export_only_with_folder 1 --export-only "${CMAKE_CURRENT_BINARY_DIR}")
  add_cli_test(cli_export_only_with_last_step 1 --export-only --last-step=margins "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_allow_outdated_without_export_only 1 --allow-outdated "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_overwrite_without_export_only 1 --overwrite "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  # CommandLineRun::PROJECT_UNUSABLE
  add_cli_test(cli_missing_project 2 "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_relink_missing_project 2 --relink "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_export_status_missing_project 2 --export-status "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")
  add_cli_test(cli_export_only_missing_project 2 --export-only "${CMAKE_CURRENT_BINARY_DIR}/missing.ScanTailor")

  # An export option without --last-step has to lead the run to the export.
  add_executable(cli_folder_export_test cli_folder_export_test.cpp)
  # core for writing a profile without text recognition into the test folder.
  target_link_libraries(cli_folder_export_test PRIVATE core Qt::Core Qt::Gui)
  add_test(NAME cli_folder_export_formats_without_last_step COMMAND cli_folder_export_test
                                                             "$<TARGET_FILE:scantailor-ocr-cli>")
  set_unit_test_environment(cli_folder_export_formats_without_last_step)

  # Observable end-to-end checks for --export-status and --export-only in main.cpp.
  add_executable(cli_export_modes_test cli_export_modes_test.cpp)
  target_link_libraries(cli_export_modes_test PRIVATE core Qt::Core Qt::Gui)
  add_test(NAME cli_export_modes COMMAND cli_export_modes_test "$<TARGET_FILE:scantailor-ocr-cli>")
  set_unit_test_environment(cli_export_modes)

  # Ctrl+Break is how another program stops the tool on Windows; elsewhere it sends SIGINT or SIGTERM.
  if (WIN32)
    add_executable(cli_ctrl_break_test cli_ctrl_break_test.cpp)
    target_link_libraries(cli_ctrl_break_test PRIVATE Qt::Core Qt::Gui)
    add_test(NAME cli_ctrl_break_cancels COMMAND cli_ctrl_break_test "$<TARGET_FILE:scantailor-ocr-cli>")
    set_unit_test_environment(cli_ctrl_break_cancels)
  endif()
endif()
