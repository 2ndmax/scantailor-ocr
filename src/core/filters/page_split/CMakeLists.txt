add_processing_filter(page_split NEXT deskew
  CORE
    SplitLineObject.h
    SplitDetectionMethod.cpp SplitDetectionMethod.h
    SpineLineFinder.cpp SpineLineFinder.h
    Params.cpp Params.h
    Dependencies.cpp Dependencies.h
    PageLayout.cpp PageLayout.h
    PageLayoutEstimator.cpp PageLayoutEstimator.h
    VertLineFinder.cpp VertLineFinder.h
    PageSplitParams.cpp PageSplitParams.h
    UiData.h
    LayoutType.cpp LayoutType.h
    OrderBySplitTypeProvider.cpp OrderBySplitTypeProvider.h
    PageLayoutAdapter.cpp PageLayoutAdapter.h
  UI
    UnremoveButton.cpp UnremoveButton.h
    Thumbnail.cpp Thumbnail.h
    SplitModeDialog.cpp SplitModeDialog.h
    SplitModeDialog.ui)
