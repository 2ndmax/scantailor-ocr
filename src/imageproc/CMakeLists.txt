set(sources
    BinaryImage.cpp BinaryImage.h
    BinaryThreshold.cpp BinaryThreshold.h
    SlicedHistogram.cpp SlicedHistogram.h
    BWColor.h
    ConnComp.h Connectivity.h
    BitOps.h
    SeedFill.cpp SeedFill.h
    ConnCompEraser.cpp ConnCompEraser.h
    ConnCompEraserExt.cpp ConnCompEraserExt.h
    GrayImage.cpp GrayImage.h
    Grayscale.cpp Grayscale.h
    RasterOp.h RasterOpGeneric.h LocalPeaks.h
    UpscaleIntegerTimes.cpp UpscaleIntegerTimes.h
    ReduceThreshold.cpp ReduceThreshold.h
    Shear.cpp Shear.h
    SkewFinder.cpp SkewFinder.h
    RotateOrthogonally.cpp RotateOrthogonally.h
    Scale.cpp Scale.h
    Transform.cpp Transform.h
    Morphology.cpp Morphology.h
    HitMiss.cpp
    IntegralImage.h
    LocalWindow.h
    Binarize.cpp Binarize.h BinarizeRows.h
    PolygonUtils.cpp PolygonUtils.h
    PolygonRasterizer.cpp PolygonRasterizer.h
    HoughLineDetector.cpp HoughLineDetector.h
    GaussBlur.cpp GaussBlur.h
    WienerFilter.cpp WienerFilter.h
    SubtractBackground.cpp SubtractBackground.h
    BrightnessFilter.cpp BrightnessFilter.h
    ClampToByte.h
    ChromaDenoiser.cpp ChromaDenoiser.h
    ColoredDimming.cpp ColoredDimming.h
    ColorKMeans.cpp ColorKMeans.h
    KnnDenoiser.cpp KnnDenoiser.h
    ParallelFor.cpp ParallelFor.h
    Sharpen.cpp Sharpen.h
    ExperimentalBinarization.cpp ExperimentalBinarization.h
    Sobel.h
    MorphGradientDetect.cpp MorphGradientDetect.h
    PolynomialLine.cpp PolynomialLine.h
    PolynomialSurface.cpp PolynomialSurface.h
    SavGolKernel.cpp SavGolKernel.h
    SavGolFilter.cpp SavGolFilter.h
    SimdDispatch.h
    DrawOver.cpp DrawOver.h
    AdjustBrightness.cpp AdjustBrightness.h
    SEDM.cpp SEDM.h
    ConnectivityMap.cpp ConnectivityMap.h
    InfluenceMap.cpp InfluenceMap.h
    MaxWhitespaceFinder.cpp MaxWhitespaceFinder.h
    ColorInterpolation.cpp ColorInterpolation.h
    SeedFillGeneric.cpp SeedFillGeneric.h
    AreaSampler.h ColorMixer.h
    BackgroundColorCalculator.cpp BackgroundColorCalculator.h
    BadAllocIfNull.cpp BadAllocIfNull.h
    ColorSegmenter.cpp ColorSegmenter.h
    Posterizer.cpp Posterizer.h
    ImageCombination.h ImageCombination.cpp
    Dpi.cpp Dpi.h
    Dpm.cpp Dpm.h
    DebugImages.h)

add_library(imageproc STATIC ${sources})
target_link_libraries(imageproc PUBLIC foundation math)
target_include_directories(imageproc PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")

if (BUILD_TESTS)
  add_subdirectory(tests)
endif()

# The vectorized filter and its scalar reference must round each product before
# adding it. Fusing only some operations can move a pixel across a rounding boundary.
if (CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$" AND NOT MSVC)
  set_property(SOURCE SavGolFilter.cpp PolynomialSurface.cpp AdjustBrightness.cpp Binarize.cpp APPEND PROPERTY
               COMPILE_OPTIONS -ffp-contract=off)
  if (BUILD_TESTS)
    set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/tests/TestSavGolFilter.cpp"
                 TARGET_DIRECTORY imageproc_tests APPEND PROPERTY COMPILE_OPTIONS -ffp-contract=off)
  endif()
endif()
