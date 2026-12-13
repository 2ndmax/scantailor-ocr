# Fuzz targets for libFuzzer, built only with BUILD_FUZZERS (see the top-level CMakeLists.txt).
# Each target is one program; FuzzSetup.cpp is compiled into every one of them, as it defines
# LLVMFuzzerInitialize, which libFuzzer would not pull out of a static library.
# The seed files are in corpus/, scripts/analysis/windows\fuzz.ps1 runs the targets.

# All fuzz targets link into the same build directory and run vcpkg z-applocal in POST_BUILD.
# Serializing their link steps in Ninja avoids parallel DLL copy races on Windows.
set_property(GLOBAL APPEND PROPERTY JOB_POOLS fuzz_link=1)

function(add_fuzzer name)
  add_executable(${name} ${ARGN} FuzzSetup.cpp FuzzSetup.h)
  # Adds the libFuzzer runtime with its main(); the libraries only have the instrumentation.
  target_compile_options(${name} PRIVATE /fsanitize=fuzzer)
  target_link_libraries(${name} PRIVATE core dewarping)
  set_target_properties(${name} PROPERTIES JOB_POOL_LINK fuzz_link)
  set_property(GLOBAL APPEND PROPERTY SCANTAILOR_FUZZ_TARGETS ${name})
endfunction()

add_fuzzer(fuzz_image_metadata FuzzImageMetadata.cpp)
add_fuzzer(fuzz_project_reader FuzzProjectReader.cpp)
add_fuzzer(fuzz_filter_params FuzzFilterParams.cpp)
add_fuzzer(fuzz_image_loader FuzzImageLoader.cpp)
add_fuzzer(fuzz_image_processing FuzzImageProcessing.cpp)
add_fuzzer(fuzz_profile_reader FuzzProfileReader.cpp)
add_fuzzer(fuzz_page_output FuzzPageOutput.cpp)
add_fuzzer(fuzz_project_geometry FuzzProjectGeometry.cpp)
add_fuzzer(fuzz_pdf_export FuzzPdfExport.cpp)
add_fuzzer(fuzz_project_edit_applier FuzzProjectEditApplier.cpp)
add_fuzzer(fuzz_imageproc_diff FuzzImageprocDiff.cpp)
add_fuzzer(fuzz_text_and_relink FuzzTextAndRelink.cpp)
add_fuzzer(fuzz_imageproc_extra FuzzImageprocExtra.cpp)
add_fuzzer(fuzz_image_encoders FuzzImageEncoders.cpp)
add_fuzzer(fuzz_cli_and_specs FuzzCliAndSpecs.cpp)
add_fuzzer(fuzz_preview_renderer FuzzPreviewRenderer.cpp)
