add_processing_filter(fix_orientation
  CORE
    ImageTrim.cpp ImageTrim.h
    FixOrientationParams.cpp FixOrientationParams.h
    OrientationDetection.cpp OrientationDetection.h
  UI
    ApplyDialog.h
    OrientationDetectionDialog.cpp OrientationDetectionDialog.h
    ApplyDialog.ui
    OrientationDetectionDialog.ui)
