set(common_sources
    AtomicFilePublish.cpp AtomicFilePublish.h
    BackgroundExecutor.cpp BackgroundExecutor.h
    BackgroundTask.cpp BackgroundTask.h
    CachedPage.cpp
    CliExport.cpp
    CliFolderProject.cpp
    CliJsonHelpers.cpp CliJsonHelpers.h
    CliOptionValidation.cpp
    CliProgressJson.cpp
    CliProjectMutations.cpp
    CliProjectSession.cpp
    CliSubcommands.cpp
    CommandLineInternal.h
    CommandLineRun.cpp CommandLineRun.h
    ConnectionManager.h
    ConsoleMain.h
    DefaultParams.cpp DefaultParams.h
    ProjectProfile.h
    DefaultParamsProfileManager.cpp DefaultParamsProfileManager.h
    DefaultParamsProvider.cpp DefaultParamsProvider.h
    ExportJob.cpp ExportJob.h
    ExportPage.cpp ExportPage.h
    ExportPagePreparer.cpp
    ExportPaths.cpp
    ExportPipeline.h
    ExportQuality.cpp ExportQuality.h
    ExportStatus.cpp ExportStatus.h
    ExportStatusWriter.cpp ExportStatusWriter.h
    GlyphLessFont.cpp GlyphLessFont.h
    LoadFileTask.cpp LoadFileTask.h
    NewScanTracker.cpp NewScanTracker.h
    OcrEngine.cpp OcrEngine.h
    OcrLanguages.cpp OcrLanguages.h
    OcrTextOutputs.cpp OcrTextOutputs.h
    PageGeometry.h
    PageProcessor.cpp PageProcessor.h
    PageSelectionModel.cpp PageSelectionModel.h
    PageSpec.cpp PageSpec.h
    PathNames.cpp PathNames.h
    PdfImageEncoder.cpp PdfImageEncoder.h
    PdfPageOrder.cpp PdfPageOrder.h
    PdfWriter.cpp PdfWriter.h
    PreviewRenderer.cpp PreviewRenderer.h
    ProcessingTaskQueue.cpp ProcessingTaskQueue.h
    ProjectEditApplier.cpp ProjectEditApplier.h ProjectJsonFields.h ProjectJsonValues.h
    ProjectEditParser.cpp
    ProjectEditSelectors.cpp ProjectEditSelectors.h
    ProjectFiles.cpp ProjectFiles.h
    ProjectInfoWriter.cpp ProjectInfoWriter.h
    ProjectLock.cpp ProjectLock.h
    ProjectReader.cpp ProjectReader.h
    ProjectSession.cpp ProjectSession.h
    ProjectWriter.cpp ProjectWriter.h
    RecentProjects.cpp RecentProjects.h
    RunReportWriter.cpp RunReportWriter.h
    ScanInsertion.cpp ScanInsertion.h
    scanner/ScannerClient.cpp scanner/ScannerClient.h
    scanner/ScannerDiscovery.cpp scanner/ScannerDiscovery.h
    scanner/ScannerSession.cpp scanner/ScannerSession.h
    scanner/ScannerProtocol.cpp scanner/ScannerProtocol.h
    scanner/ScannerTypes.h
    SelectedPage.cpp SelectedPage.h
    SettingsSetup.cpp SettingsSetup.h
    SmartFilenameOrdering.cpp SmartFilenameOrdering.h
    StageSequence.cpp StageSequence.h ProcessingStep.h
    StageSequenceMarginsReplay.h
    TessdataDownloader.cpp TessdataDownloader.h
    Translations.cpp Translations.h
    WorkerThreadPool.cpp WorkerThreadPool.h
    ImagePresentation.h
    NullTaskStatus.h
    PayloadEvent.h
    jbig2enc/jbig2arith.cpp jbig2enc/jbig2arith.h)

# Everything that works without widgets: processing, project files, export, the command line run.
add_subdirectory(zones)
add_subdirectory(base)
add_library(core STATIC ${common_sources})

# Third-party code, kept as in jbig2enc: no warnings for it.
if(MSVC)
  set_source_files_properties(jbig2enc/jbig2arith.cpp PROPERTIES COMPILE_OPTIONS "/w")
else()
  set_source_files_properties(jbig2enc/jbig2arith.cpp PROPERTIES COMPILE_OPTIONS "-w")
endif()

target_link_libraries(
  core
  PRIVATE TIFF::TIFF PNG::PNG ZLIB::ZLIB JPEG::JPEG ${OPENJPEG_TARGET}
  PUBLIC Qt::Core Qt::Gui Qt::Xml Qt::Network Qt::OpenGL Qt::Svg
  core_base
  imageproc zones
  fix_orientation page_split deskew select_content page_layout output)
target_include_directories(core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
translation_sources(scantailor ${common_sources})

target_sources(core PRIVATE OcrEngine.cpp)
target_link_libraries(core PRIVATE ${TESSERACT_TARGET})
translation_sources(scantailor OcrEngine.cpp)

if (NOT BUILD_FUZZERS)
  add_subdirectory(gui)
endif()
if (BUILD_TESTS)
  add_subdirectory(tests)
endif()
# Each processing stage has a widget-free library and a separate GUI library.
function(add_processing_filter name)
  cmake_parse_arguments(STAGE "" "" "CORE;UI" ${ARGN})
  set(CMAKE_AUTOUIC ON)
  set(sources
      Filter.cpp Filter.h Settings.cpp Settings.h
      Task.cpp Task.h TaskResult.h ThumbnailData.h
      Utils.cpp Utils.h
      ${STAGE_CORE})
  set(ui_sources
      FilterUi.cpp ImageView.cpp ImageView.h
      OptionsWidget.cpp OptionsWidget.h OptionsWidget.ui
      ${STAGE_UI})
  list(TRANSFORM ui_sources PREPEND "ui/")

  add_library(${name} STATIC ${sources})
  target_link_libraries(${name} PUBLIC core_base)
  target_include_directories(${name} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
  if (NOT BUILD_FUZZERS)
    add_library(${name}_ui STATIC ${ui_sources})
    target_link_libraries(${name}_ui PUBLIC ${name} core_gui)
  endif()
  translation_sources(scantailor ${sources} ${ui_sources})
endfunction()

add_subdirectory(filters/fix_orientation)
add_subdirectory(filters/page_split)
add_subdirectory(filters/deskew)
add_subdirectory(filters/select_content)
add_subdirectory(filters/page_layout)
add_subdirectory(filters/output)
