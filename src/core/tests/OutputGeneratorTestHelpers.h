// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_TESTS_OUTPUTGENERATORTESTHELPERS_H_
#define SCANTAILOR_CORE_TESTS_OUTPUTGENERATORTESTHELPERS_H_

#include <BinaryImage.h>
#include <Constants.h>
#include <DebugImages.h>
#include <DefaultParams.h>
#include <DistortionModel.h>
#include <Dpi.h>
#include <Dpm.h>
#include <FileNameDisambiguator.h>
#include <FilterData.h>
#include <GrayImage.h>
#include <ImageSizeLimit.h>
#include <ImageTransformation.h>
#include <NullTaskStatus.h>
#include <OutputFileNameGenerator.h>
#include <PageId.h>
#include <PictureDetection.h>
#include <PropertySet.h>
#include <ThreadBudget.h>
#include <filters/output/BlackWhiteOptions.h>
#include <filters/output/ColorCommonOptions.h>
#include <filters/output/ColorParams.h>
#include <filters/output/DepthPerception.h>
#include <filters/output/DewarpingOptions.h>
#include <filters/output/FillColorProperty.h>
#include <filters/output/OutputGenerator.h>
#include <filters/output/OutputImage.h>
#include <filters/output/OutputImageOps.h>
#include <filters/output/OutputParams.h>
#include <filters/output/OutputRectFinder.h>
#include <filters/output/OutputRenderPlan.h>
#include <filters/output/OutputZoneOps.h>
#include <filters/output/Params.h>
#include <filters/output/PictureLayerProperty.h>
#include <filters/output/PictureShapeOptions.h>
#include <filters/output/Settings.h>
#include <filters/output/SplittingOptions.h>
#include <filters/output/Task.h>
#include <zones/SerializableSpline.h>
#include <zones/Zone.h>
#include <zones/ZoneSet.h>

#include <QDir>
#include <QDomDocument>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QPolygonF>
#include <QTemporaryDir>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace Tests::output_gen {
using namespace output;

inline constexpr int WIDTH = 400;
inline constexpr int HEIGHT = 360;
inline const Dpi DPI(300, 300);
inline const QSize A4_PAGE_SIZE(2480, 3508);

inline const QRect PICTURE_RECT(220, 20, 160, 260);
inline const QRect TEXT_RECT(20, 20, 160, 260);
inline const QRect COLORED_RECT(20, 300, 160, 40);

QImage syntheticPage(bool colored, QRgb strokeColor);

ZoneSet pictureZone();

ZoneSet fillZone(const QRect& rect, QRgb color);

dewarping::DistortionModel undistortedModel(const QRectF& content);

struct Run {
  ColorMode mode = BLACK_AND_WHITE;
  PhotoAdjustments adjustments;
  bool withPictureZone = false;
  bool colored = false;
  QRgb strokeColor = qRgb(0, 0, 0);
  double coloredDimming = 0.0;
  int lowerBound = 1;
  int upperBound = 254;
  // Color segmentation with K-means, the number of colors; 0 is off.
  int kmeansColors = 0;
  double postScaleFactor = 1.0;
  QRectF content = QRectF(0, 0, WIDTH, HEIGHT);
  // A manual distortion model that is valid, but less than half a pixel wide, so that
  // its model domain is empty.
  bool thinManualDewarping = false;
  // A valid model to use instead: no deformation, but the dewarping path is taken.
  std::optional<dewarping::DistortionModel> manualModel;
  bool trapezoidDewarping = false;
  bool blankPage = false;
  // Replaces the synthetic page, if set.
  QImage page;
  std::optional<DewarpingMode> dewarpingMode;
  bool evenOutLetterWidths = false;
  bool fillMargins = true;
  double postRotation = 0.0;
  // Gets the distortion model after the processing, if set.
  dewarping::DistortionModel* resultingModel = nullptr;
  // Gets whether the dewarping found no model, if set.
  bool* noModelFound = nullptr;
  BinarizationMethod binarization = T_OTSU;
  // Values as read from a project file (attribute values); empty keeps the defaults of the test.
  QString windowSizeAttribute;
  QString outputDpiAttribute;
  // Gets the size the generator announces for the output, if set.
  QSize* announcedSize = nullptr;
  // Fill zones in original image coordinates. Empty by default, like a project without zones.
  ZoneSet fillZones;
  // Split output, despeckling and rectangular picture detection, as in a project file.
  bool splitOutput = false;
  double despeckleLevel = 0.0;
  PictureShape pictureShape = OFF_SHAPE;
  bool higherSearchSensitivity = false;
  // Only set when a test asks, so BlackWhiteOptions and ColorCommonOptions keep their own defaults.
  std::optional<bool> normalizeIlluminationBW;
  std::optional<bool> normalizeIlluminationColor;
  std::optional<bool> morphologicalSmoothing;
  std::optional<FillingColor> fillingColor;
  bool blackOnWhite = true;
  bool takeOverBlackOnWhite = true;
  // Receives the images the generator writes as a side effect, if set.
  imageproc::BinaryImage* autoPictureMask = nullptr;
  imageproc::BinaryImage* specklesImage = nullptr;
  DebugImages* dbg = nullptr;
  ZoneSet* resultingPictureZones = nullptr;
  std::shared_ptr<Settings>* settingsOut = nullptr;
};

OutputImage generate(const Run& run);

QImage process(const Run& run);

std::set<int> grayLevels(const QImage& image, const QRect& rect);

double meanGray(const QImage& image, const QRect& rect);

bool samePixels(const QImage& a, const QImage& b, const QRect& rect);

QRect inner(const QRect& rect);

PhotoAdjustments brighter();

}  // namespace Tests::output_gen

#endif  // ifndef SCANTAILOR_CORE_TESTS_OUTPUTGENERATORTESTHELPERS_H_
