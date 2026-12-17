add_processing_filter(output
  CORE
    ImageViewTab.h
    LastImageViewTab.h
    OutputParams.cpp OutputParams.h
    OrderByColorModeProvider.cpp OrderByColorModeProvider.h
    TaskResult.cpp
    OutputGeometry.h
    OutputGenerator.cpp OutputGenerator.h
    OutputGeneratorDewarping.cpp
    OutputGeneratorNoDewarping.cpp
    OutputGeneratorProcessor.h
    OutputImageOps.cpp OutputImageOps.h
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
    FillColorProperty.cpp FillColorProperty.h
    FillZonePropFactory.cpp FillZonePropFactory.h
    DespeckleState.cpp DespeckleState.h
    DespeckleVisualization.cpp DespeckleVisualization.h
    OutputOptions.cpp OutputOptions.h
    DewarpingOptions.cpp DewarpingOptions.h
    DepthPerception.cpp DepthPerception.h
    SplittingOptions.cpp SplittingOptions.h
    PictureShapeOptions.cpp PictureShapeOptions.h
    OutputProcessingParams.cpp OutputProcessingParams.h
    OutputImage.cpp OutputImage.h
  UI
    ApplyParamsDialog.h
    TabbedImageView.cpp TabbedImageView.h
    EnhancementPanel.cpp EnhancementPanel.h EnhancementPanel.ui
    OutputPanels.cpp OutputPanels.h ColorModePanel.ui FillingPanel.ui PictureShapePanel.ui
    SplittingPanel.ui DewarpingPanel.ui
    ColorReductionPanel.cpp ColorReductionPanel.h ColorReductionPanel.ui
    OutputControls.h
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
target_include_directories(output PRIVATE "$<TARGET_PROPERTY:TIFF::TIFF,INTERFACE_INCLUDE_DIRECTORIES>")
if (TARGET output_ui)
  target_link_libraries(output_ui PRIVATE dewarping)
  target_include_directories(output_ui PRIVATE "$<TARGET_PROPERTY:TIFF::TIFF,INTERFACE_INCLUDE_DIRECTORIES>")
endif()
