add_processing_filter(output
  CORE
    ImageViewTab.h
    LastImageViewTab.h
    DefaultOutputParams.cpp DefaultOutputParams.h
    OutputParams.cpp OutputParams.h
    OrderByColorModeProvider.cpp OrderByColorModeProvider.h
    TaskResult.cpp
    GeometryCollector.h
    OutputStatusCollector.h
    OutputGenerator.cpp OutputGenerator.h
    OutputGeneratorDewarping.cpp
    OutputGeneratorNoDewarping.cpp
    OutputGeneratorProcessor.h
    OutputImageOps.cpp OutputImageOps.h
    OutputMorphologyOps.cpp OutputMorphologyOps.h
    OutputRectFinder.cpp OutputRectFinder.h
    OutputZoneOps.cpp OutputZoneOps.h
    OutputMargins.h
    Params.cpp Params.h
    BlackWhiteOptions.cpp BlackWhiteOptions.h
    BlackWhiteBinarization.cpp BlackWhiteBinarization.h
    ColorCommonOptions.cpp ColorCommonOptions.h
    ColorModeDetection.cpp ColorModeDetection.h
    RenderParams.cpp RenderParams.h
    ColorParams.cpp ColorParams.h
    PhotoAdjustments.cpp PhotoAdjustments.h
    OutputImageParams.cpp OutputImageParams.h
    OutputFileParams.cpp OutputFileParams.h
    PictureLayerProperty.cpp PictureLayerProperty.h
    ZoneCategoryProperty.cpp ZoneCategoryProperty.h
    PictureZonePropFactory.cpp PictureZonePropFactory.h
    PictureZoneComparator.cpp PictureZoneComparator.h
    FillColorProperty.cpp FillColorProperty.h
    FillZonePropFactory.cpp FillZonePropFactory.h
    FillZoneComparator.cpp FillZoneComparator.h
    DespeckleState.cpp DespeckleState.h
    DespeckleVisualization.cpp DespeckleVisualization.h
    OutputOptions.cpp OutputOptions.h
    DewarpingOptions.cpp DewarpingOptions.h
    DepthPerception.cpp DepthPerception.h
    SplittingOptions.cpp SplittingOptions.h
    PictureShapeOptions.cpp PictureShapeOptions.h
    OutputProcessingParams.cpp OutputProcessingParams.h
    OutputImage.h
    OutputImageWithForeground.h
    OutputImageWithOriginalBackground.h
    OutputImagePlain.cpp OutputImagePlain.h
    OutputImageWithForegroundMask.cpp OutputImageWithForegroundMask.h
    OutputImageWithOriginalBackgroundMask.cpp OutputImageWithOriginalBackgroundMask.h
    OutputImageBuilder.cpp OutputImageBuilder.h ForegroundType.h
  UI
    ApplyParamsDialog.h
    TabbedImageView.cpp TabbedImageView.h
    EnhancementControls.h ColorReductionControls.h
    PhotoAdjustmentsControls.cpp PhotoAdjustmentsControls.h
    Thumbnail.cpp Thumbnail.h
    BinarizationMethods.cpp BinarizationMethods.h
    PictureZonePropDialog.cpp PictureZonePropDialog.h
    PictureZoneEditor.cpp PictureZoneEditor.h
    FillZoneEditor.cpp FillZoneEditor.h
    ColorPickupInteraction.cpp ColorPickupInteraction.h
    DespeckleView.cpp DespeckleView.h
    DewarpingView.cpp DewarpingView.h
    DewarpingMethodBox.cpp DewarpingMethodBox.h
    OptionsWidgetBinarizationOtsu.h
    OptionsWidgetBinarizationLocal.h
    OptionsWidgetBinarization.cpp OptionsWidgetBinarization.h
    ApplyParamsDialog.ui
    OptionsWidgetBinarizationOtsu.ui
    OptionsWidgetBinarizationLocal.ui
    PictureZonePropDialog.ui)

target_link_libraries(output PRIVATE dewarping)
target_link_libraries(output_ui PRIVATE dewarping)
target_include_directories(output PRIVATE "$<TARGET_PROPERTY:TIFF::TIFF,INTERFACE_INCLUDE_DIRECTORIES>")
target_include_directories(output_ui PRIVATE "$<TARGET_PROPERTY:TIFF::TIFF,INTERFACE_INCLUDE_DIRECTORIES>")
