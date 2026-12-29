// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputGeneratorTestHelpers.h"

namespace Tests::output_gen {

QImage syntheticPage(const bool colored, const QRgb strokeColor) {
  QImage image(WIDTH, HEIGHT, QImage::Format_RGB32);
  image.fill(qRgb(250, 250, 250));
  for (int y = TEXT_RECT.top(); y <= TEXT_RECT.bottom(); ++y) {
    if ((y / 6) % 3 != 0) {
      continue;  // Lines of strokes with white between them.
    }
    for (int x = TEXT_RECT.left(); x <= TEXT_RECT.right(); ++x) {
      if ((x / 5) % 2 == 0) {
        image.setPixel(x, y, qRgb(0, 0, 0));
      }
    }
  }
  for (int y = PICTURE_RECT.top(); y <= PICTURE_RECT.bottom(); ++y) {
    for (int x = PICTURE_RECT.left(); x <= PICTURE_RECT.right(); ++x) {
      const int v = 60 + (x - PICTURE_RECT.left()) * 140 / PICTURE_RECT.width();
      image.setPixel(x, y, colored ? qRgb(v, 255 - v, 128) : qRgb(v, v, v));
    }
  }
  for (int y = COLORED_RECT.top(); y <= COLORED_RECT.bottom(); ++y) {
    for (int x = COLORED_RECT.left(); x <= COLORED_RECT.right(); ++x) {
      if (((y / 6) % 3 == 0) && ((x / 5) % 2 == 0)) {
        image.setPixel(x, y, strokeColor);
      }
    }
  }
  const Dpm dpm(DPI);
  image.setDotsPerMeterX(dpm.horizontal());
  image.setDotsPerMeterY(dpm.vertical());
  return image;
}

ZoneSet pictureZone() {
  PropertySet props;
  props.locateOrCreate<PictureLayerProperty>()->setLayer(PictureLayerProperty::ZONEPAINTER2);
  ZoneSet zones;
  zones.add(Zone(SerializableSpline(QPolygonF(QRectF(PICTURE_RECT))), props));
  return zones;
}

ZoneSet fillZone(const QRect& rect, const QRgb color) {
  PropertySet props;
  props.locateOrCreate<FillColorProperty>()->setColor(color);
  ZoneSet zones;
  zones.add(Zone(SerializableSpline(QPolygonF(QRectF(rect))), props));
  return zones;
}

dewarping::DistortionModel undistortedModel(const QRectF& content) {
  dewarping::DistortionModel model;
  model.setTopCurve(dewarping::Curve(std::vector<QPointF>{content.topLeft(), content.topRight()}));
  model.setBottomCurve(dewarping::Curve(std::vector<QPointF>{content.bottomLeft(), content.bottomRight()}));
  BOOST_REQUIRE(model.isValid());
  return model;
}


OutputImage generate(const Run& run) {
  const PageId pageId(ImageId(QStringLiteral("page.png")), PageId::SINGLE_PAGE);
  auto settings = std::make_shared<Settings>();
  Dpi outputDpi = DPI;
  if (!run.outputDpiAttribute.isEmpty()) {
    QDomDocument doc;
    QDomElement el = doc.createElement(QStringLiteral("dpi"));
    el.setAttribute(QStringLiteral("horizontal"), run.outputDpiAttribute);
    el.setAttribute(QStringLiteral("vertical"), run.outputDpiAttribute);
    outputDpi = Params::outputDpiFromXml(el);
  }
  Params params;
  params.setOutputDpi(outputDpi);
  ColorParams colorParams;
  colorParams.setColorMode(run.mode);
  colorParams.setPhotoAdjustments(run.adjustments);
  BlackWhiteOptions blackWhiteOptions = colorParams.blackWhiteOptions();
  blackWhiteOptions.setColoredDimming(run.coloredDimming);
  blackWhiteOptions.setBinarizationMethod(run.binarization);
  blackWhiteOptions.setLowerBound(run.lowerBound);
  blackWhiteOptions.setUpperBound(run.upperBound);
  if (run.normalizeIlluminationBW) {
    blackWhiteOptions.setNormalizeIllumination(*run.normalizeIlluminationBW);
  }
  if (run.morphologicalSmoothing) {
    blackWhiteOptions.setMorphologicalSmoothingEnabled(*run.morphologicalSmoothing);
  }
  if (run.kmeansColors > 0) {
    auto& segmenterOptions = blackWhiteOptions.segmenter();
    segmenterOptions.enabled = true;
    segmenterOptions.kmeans = true;
    segmenterOptions.kmeansColors = run.kmeansColors;
  }
  if (!run.windowSizeAttribute.isEmpty()) {
    QDomDocument doc;
    QDomElement el = blackWhiteOptions.toXml(doc, QStringLiteral("black-white-options"));
    QDomElement methodEl = el.firstChildElement(QStringLiteral("method"));
    methodEl.setAttribute(QStringLiteral("window"), run.windowSizeAttribute);
    blackWhiteOptions = BlackWhiteOptions(el);
  }
  colorParams.setBlackWhiteOptions(blackWhiteOptions);
  params.setColorParams(colorParams);
  // By default only a manual zone counts as a picture, so the results don't depend on picture
  // detection. Individual tests opt into the automatic shapes.
  PictureShapeOptions shapeOptions;
  shapeOptions.setPictureShape(run.pictureShape);
  shapeOptions.setHigherSearchSensitivity(run.higherSearchSensitivity);
  params.setPictureShapeOptions(shapeOptions);
  SplittingOptions splittingOptions;
  splittingOptions.setSplitOutput(run.splitOutput);
  params.setSplittingOptions(splittingOptions);
  params.setDespeckleLevel(run.despeckleLevel);
  params.setBlackOnWhite(run.blackOnWhite);
  if (run.thinManualDewarping || run.manualModel) {
    params.setDewarpingOptions(DewarpingOptions(MANUAL));
  }
  if (run.trapezoidDewarping) {
    params.setDewarpingOptions(DewarpingOptions(TRAPEZOID));
  }
  if (run.dewarpingMode) {
    DewarpingOptions dewarpingOptions(*run.dewarpingMode);
    dewarpingOptions.setEvenOutLetterWidths(run.evenOutLetterWidths);
    params.setDewarpingOptions(dewarpingOptions);
  }
  ColorCommonOptions colorCommonOptions = params.colorParams().colorCommonOptions();
  colorCommonOptions.setFillMargins(run.fillMargins);
  if (run.normalizeIlluminationColor) {
    colorCommonOptions.setNormalizeIllumination(*run.normalizeIlluminationColor);
  }
  if (run.fillingColor) {
    colorCommonOptions.setFillingColor(*run.fillingColor);
  }
  ColorParams colorParamsWithMargins = params.colorParams();
  colorParamsWithMargins.setColorCommonOptions(colorCommonOptions);
  params.setColorParams(colorParamsWithMargins);
  settings->setParams(pageId, params);

  QImage page = run.page.isNull() ? syntheticPage(run.colored, run.strokeColor) : run.page;
  if (run.blankPage) {
    page.fill(Qt::white);
  }
  const FilterData data(page);
  ImageTransformation xform(data.xform());
  xform.setPostRotation(run.postRotation);
  xform.postScaleToDpi(outputDpi);
  if (run.postScaleFactor != 1.0) {
    xform.setPostScaleFactor(run.postScaleFactor);
  }
  const OutputGenerator generator(xform, QPolygonF(run.content));
  if (run.announcedSize) {
    *run.announcedSize = generator.outputImageSize();
  }

  ZoneSet pictureZones = run.withPictureZone ? pictureZone() : ZoneSet();
  dewarping::DistortionModel distortionModel;
  if (run.manualModel) {
    distortionModel = *run.manualModel;
  } else if (run.thinManualDewarping) {
    distortionModel.setTopCurve(dewarping::Curve(std::vector<QPointF>{QPointF(100, 100), QPointF(100.3, 100)}));
    distortionModel.setBottomCurve(dewarping::Curve(std::vector<QPointF>{QPointF(100, 200), QPointF(100.3, 200)}));
    BOOST_REQUIRE(distortionModel.isValid());
  }
  OutputImage output = generator.process(NullTaskStatus(), data, pictureZones, run.fillZones, distortionModel,
                                         DepthPerception(), run.autoPictureMask, run.specklesImage, run.dbg,
                                         pageForRendering(settings, pageId, run.takeOverBlackOnWhite));
  if (run.noModelFound) {
    *run.noModelFound = settings->getParams(pageId).dewarpingOptions().noModelFound();
  }
  if (run.resultingModel) {
    *run.resultingModel = distortionModel;
  }
  if (run.resultingPictureZones) {
    *run.resultingPictureZones = pictureZones;
  }
  if (run.settingsOut) {
    *run.settingsOut = settings;
  }
  return output;
}

QImage process(const Run& run) {
  const OutputImage output = generate(run);
  BOOST_REQUIRE(!output.isNull());
  return output.toImage().convertToFormat(QImage::Format_RGB32);
}

std::set<int> grayLevels(const QImage& image, const QRect& rect) {
  std::set<int> levels;
  for (int y = rect.top(); y <= rect.bottom(); ++y) {
    for (int x = rect.left(); x <= rect.right(); ++x) {
      levels.insert(qGray(image.pixel(x, y)));
    }
  }
  return levels;
}

double meanGray(const QImage& image, const QRect& rect) {
  double sum = 0;
  for (int y = rect.top(); y <= rect.bottom(); ++y) {
    for (int x = rect.left(); x <= rect.right(); ++x) {
      sum += qGray(image.pixel(x, y));
    }
  }
  return sum / (rect.width() * rect.height());
}

bool samePixels(const QImage& a, const QImage& b, const QRect& rect) {
  for (int y = rect.top(); y <= rect.bottom(); ++y) {
    for (int x = rect.left(); x <= rect.right(); ++x) {
      if (a.pixel(x, y) != b.pixel(x, y)) {
        return false;
      }
    }
  }
  return true;
}

// The inner part of a rect, away from the edges where filters blend neighbors.
QRect inner(const QRect& rect) {
  return rect.adjusted(8, 8, -8, -8);
}

PhotoAdjustments brighter() {
  PhotoAdjustments adjustments;
  adjustments.setExposure(1.0);
  return adjustments;
}
}  // namespace Tests::output_gen
