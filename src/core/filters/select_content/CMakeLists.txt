add_processing_filter(select_content
  CORE
    SelectContentParams.cpp SelectContentParams.h
    ContentBoxFinder.cpp ContentBoxFinder.h
    PageFinder.cpp PageFinder.h
    Dependencies.cpp Dependencies.h
    DetectionOptions.cpp DetectionOptions.h
    Params.cpp Params.h
    PhysSizeCalc.cpp PhysSizeCalc.h
    OrderBySizeProvider.cpp OrderBySizeProvider.h
  UI
    DetectionPanel.cpp DetectionPanel.h DetectionPanel.ui
    ApplyDialog.h
    Thumbnail.cpp Thumbnail.h
    ApplyDialog.ui)
