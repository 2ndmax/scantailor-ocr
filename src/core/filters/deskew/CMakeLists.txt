add_processing_filter(deskew NEXT select_content
  CORE
    DeskewParams.cpp DeskewParams.h
    UiData.h
    Dependencies.cpp Dependencies.h
    ObliqueFinder.cpp ObliqueFinder.h
    Params.cpp Params.h
    SkewDetection.h
  UI
    Thumbnail.cpp Thumbnail.h
    ApplyDialog.h
    ApplyDialog.ui)
