set(sources
    main.cpp
    TestBinaryImage.cpp TestReduceThreshold.cpp
    TestSlicedHistogram.cpp
    TestConnCompEraser.cpp TestConnCompEraserExt.cpp
    TestConnectivityMap.cpp
    TestDpi.cpp
    TestParallelFor.cpp
    TestGrayscale.cpp
    TestRasterOp.cpp TestShear.cpp
    TestRotateOrthogonally.cpp
    TestSkewFinder.cpp
    TestScale.cpp
    TestTransform.cpp
    TestMaxWhitespaceFinder.cpp
    TestMorphology.cpp
    TestMorphologyParallel.cpp
    TestBinarize.cpp
    TestPolygonRasterizer.cpp
    TestPolygonUtils.cpp
    TestSeedFill.cpp SeedFillSlow.h
    TestSEDM.cpp
    TestSubtractBackground.cpp
    TestColorKMeans.cpp
    TestPosterizer.cpp
    TestColoredDimming.cpp
    TestEnhanceFilters.cpp
    TestPolynomial.cpp
    TestSavGolFilter.cpp
    TestHoughLineDetector.cpp
    TestImageCombination.cpp
    TestExperimentalBinarization.cpp
    TestGaussBlur.cpp
    TestImageprocModules.cpp
    Utils.cpp Utils.h)

remove_definitions(-DBUILDING_IMAGEPROC)
add_executable(imageproc_tests ${sources})
target_link_libraries(
    imageproc_tests
    PRIVATE imageproc math foundation Qt::Widgets Qt::Xml
    Boost::unit_test_framework ${EXTRA_LIBS})

add_test(NAME imageproc_tests COMMAND imageproc_tests --log_level=message)
set_unit_test_environment(imageproc_tests)
