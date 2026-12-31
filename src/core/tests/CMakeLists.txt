set(sources
    main.cpp
    TestApplicationSettings.cpp
    CachePipelineTestHelpers.cpp
    CachePipelineTestHelpers.h
    TestCachePipeline.cpp
    TestCachePipelineOutput.cpp
    TestContentSpanFinder.cpp
    TestDebugImages.cpp
    TestDeskewParams.cpp
    TestDeskewTask.cpp
    TestDespeckle.cpp
    TestDeviationProvider.cpp
    TestObliqueFinder.cpp
    TestEstimateBackground.cpp
    TestImageId.cpp
    TestImageTrim.cpp
    ImageReaderTestHelpers.cpp
    ImageReaderTestHelpers.h
    TestImageReaders.cpp
    TestJp2Reader.cpp
    TestTiffWriter.cpp
    TestImageSizeLimit.cpp
    TestLoadFileTask.cpp
    TestWorkerThreadPool.cpp
    TestMargins.cpp
    TestGuideSnap.cpp
    TestPageId.cpp
    TestPageLayout.cpp
    TestPageLayoutSettings.cpp
    TestPageRange.cpp
    TestPageOrder.cpp
    TestPageOrderProviders.cpp
    TestProjectPagesLayout.cpp
    TestPageSequence.cpp
    TestPageSplitDependencies.cpp
    PdfWriterTestHelpers.cpp
    PdfWriterTestHelpers.h
    TestPdfImageEncoding.cpp
    TestPdfWriter.cpp
    TestNewScanTracker.cpp
    TestPdfPageOrder.cpp
    ProjectFileTestHelpers.h
    TestDefaultParamsProfiles.cpp
    TestProjectFile.cpp
    TestProjectFiles.cpp
    TestProjectSession.cpp
    TestPathNames.cpp
    TestExportFormats.cpp
    TestExportPipeline.cpp
    TestExportOnly.cpp
    TestExportQuality.cpp
    TestExportStatus.cpp
    TestRecentProjects.cpp
    TestRectHandleGeometry.cpp
    TestRelinkedKeys.cpp
    TestRegularPipeline.cpp
    TestRenderParams.cpp
    TestScanInsertion.cpp
    TestScannerClient.cpp
    TestSettingsSetup.cpp
    TestJbig2.cpp
    TestOcrLanguages.cpp
    TestOutputFileNames.cpp
    OutputGeneratorTestHelpers.cpp
    OutputGeneratorTestHelpers.h
    TestOutputGenerator.cpp
    TestOutputGeneratorDewarping.cpp
    TestOutputGeneratorPipeline.cpp
    TestBlackWhiteBinarization.cpp
    TestOutputSize.cpp
    TestPhotoAdjustments.cpp
    TestSelectContentApply.cpp
    TestStageSequence.cpp
    CommandLineTestHelpers.cpp
    CommandLineTestHelpers.h
    TestCommandLineApply.cpp
    TestCommandLineFolderMode.cpp
    TestCommandLinePageEditsAndRelink.cpp
    TestCommandLineReportAndPreview.cpp
    TestCommandLineRun.cpp
    TestSharedDefaultParams.cpp
    TestSelectContentTask.cpp
    TestPageSplitTask.cpp
    TestSmartFilenameOrdering.cpp
    TestSplitDetection.cpp
    TestTextLineRefiner.cpp
    TestThumbnailFiles.cpp
    TestUnits.cpp
    TestWidthCorrection.cpp
    TestWidthProfile.cpp
    TestZone.cpp
    TestZoneComparators.cpp
    TestUtils.cpp
    TestColorModeDetector.cpp
    TestOrientationDetector.cpp
    TestOrientationDetection.cpp
    TestOrientationDetectionRun.cpp
    TestColorModeDetectionProgress.cpp
    TestOcrEngine.cpp)

add_executable(mock_scanner_helper_x64 MockScannerHelper.cpp)
target_compile_definitions(mock_scanner_helper_x64 PRIVATE MOCK_ARCH="x64")
set_target_properties(mock_scanner_helper_x64 PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)

add_executable(mock_scanner_helper_x86 MockScannerHelper.cpp)
target_compile_definitions(mock_scanner_helper_x86 PRIVATE MOCK_ARCH="x86")
set_target_properties(mock_scanner_helper_x86 PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)

add_executable(core_tests ${sources})
target_compile_definitions(
    core_tests
    PRIVATE
    MOCK_SCANNER_HELPER_X64="$<TARGET_FILE:mock_scanner_helper_x64>"
    MOCK_SCANNER_HELPER_X86="$<TARGET_FILE:mock_scanner_helper_x86>")
add_dependencies(core_tests mock_scanner_helper_x64 mock_scanner_helper_x86)
target_link_libraries(
    core_tests
    PRIVATE core core_base dewarping TIFF::TIFF JPEG::JPEG ${OPENJPEG_TARGET} Boost::unit_test_framework ${EXTRA_LIBS})

add_test(NAME core_tests COMMAND core_tests --log_level=message)
set_unit_test_environment(core_tests)

# Validates a PDF/A file if veraPDF is installed (see TestPdfWriter.cpp).
find_program(VERAPDF_EXECUTABLE NAMES verapdf verapdf.bat)
if (VERAPDF_EXECUTABLE)
  set_property(TEST core_tests APPEND PROPERTY ENVIRONMENT "VERAPDF=${VERAPDF_EXECUTABLE}")
endif()
# Links every object file of core, zones and the steps' processing libraries, not only those a program
# happens to use, and without Qt Widgets. A link error here means code that must work without widgets
# needs core_gui, a <step>_ui library or Qt Widgets (see BUILDING.md, Libraries).
set(core_base_check_libs
    core_base zones fix_orientation page_split deskew select_content page_layout output)
set(core_check_libs core ${core_base_check_libs})

add_executable(core_link_check CoreLinkCheck.cpp)
add_executable(core_base_link_check CoreLinkCheck.cpp)
add_test(NAME core_base_link_check COMMAND core_base_link_check)

if (MSVC OR APPLE)
  list(JOIN core_check_libs "," core_check_libs_csv)
  list(JOIN core_base_check_libs "," core_base_check_libs_csv)
  target_link_libraries(core_link_check PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,${core_check_libs_csv}>" ${EXTRA_LIBS})
  target_link_libraries(core_base_link_check PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,${core_base_check_libs_csv}>"
                                                     ${EXTRA_LIBS})
else()
  # On GNU ld with CMake < 3.30, LINK_LIBRARY:WHOLE_ARCHIVE can emit cyclic static libraries twice
  # inside --whole-archive (multiple definition). Passing each archive once via $<TARGET_FILE:...>
  # forces every object file in while the trailing target list brings in transitive dependencies.
  set(core_check_archives "")
  foreach (lib IN LISTS core_check_libs)
    list(APPEND core_check_archives "$<TARGET_FILE:${lib}>")
  endforeach()
  set(core_base_check_archives "")
  foreach (lib IN LISTS core_base_check_libs)
    list(APPEND core_base_check_archives "$<TARGET_FILE:${lib}>")
  endforeach()
  target_link_libraries(
      core_link_check PRIVATE -Wl,--whole-archive ${core_check_archives} -Wl,--no-whole-archive ${core_check_libs}
                              ${EXTRA_LIBS})
  target_link_libraries(
      core_base_link_check PRIVATE -Wl,--whole-archive ${core_base_check_archives} -Wl,--no-whole-archive
                                   ${core_base_check_libs} ${EXTRA_LIBS})
endif()

# Checks that a step includes only headers of steps it links (see cmake/CheckStepIncludes.cmake).
# The links are read when the build is generated, so the steps' targets may be defined after this file.
set(steps fix_orientation page_split deskew select_content page_layout output)
set(step_link_args "")
foreach (step IN LISTS steps)
  list(APPEND step_link_args "-DLINKS_${step}=$<JOIN:$<TARGET_PROPERTY:${step},LINK_LIBRARIES>,|>")
endforeach()
list(JOIN steps "|" steps_arg)
add_test(
    NAME step_include_check
    COMMAND "${CMAKE_COMMAND}" "-DFILTERS_DIR=${PROJECT_SOURCE_DIR}/src/core/filters" "-DSTEPS=${steps_arg}"
            ${step_link_args} "-DSCANTAILOR_CMAKE_MINIMUM_VERSION=${SCANTAILOR_CMAKE_MINIMUM_VERSION}" -P
            "${PROJECT_SOURCE_DIR}/cmake/CheckStepIncludes.cmake")
set_unit_test_environment(step_include_check)
