// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectInfoWriter.h"

#include <tiff.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineF>
#include <QRectF>
#include <QSizeF>
#include <QTextStream>

#include "CliJsonHelpers.h"
#include "DefaultParams.h"
#include "Margins.h"
#include "OcrEngine.h"
#include "PageInfo.h"
#include "PageSequence.h"
#include "PageSpec.h"
#include "PageView.h"
#include "PdfCompression.h"
#include "ProcessingOptions.h"
#include "ProjectPages.h"
#include "ProjectSession.h"
#include "StageSequence.h"
#include "TiffWriter.h"
#include "filters/deskew/Params.h"
#include "filters/deskew/Settings.h"
#include "filters/fix_orientation/ImageTrim.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/output/Filter.h"
#include "filters/page_layout/Alignment.h"
#include "filters/page_layout/OutputSizeOptions.h"
#include "filters/page_layout/Params.h"
#include "filters/page_layout/Settings.h"
#include "filters/page_split/LayoutType.h"
#include "filters/page_split/Params.h"
#include "filters/page_split/Settings.h"
#include "filters/page_split/SplitDetectionMethod.h"
#include "filters/select_content/DetectionOptions.h"
#include "filters/select_content/Params.h"
#include "filters/select_content/Settings.h"

namespace project_info {
namespace {

QString layoutTypeName(const page_split::LayoutType type) {
  switch (type) {
    case page_split::AUTO_LAYOUT_TYPE:
      return QStringLiteral("auto");
    case page_split::SINGLE_PAGE_UNCUT:
      return QStringLiteral("single-uncut");
    case page_split::PAGE_PLUS_OFFCUT:
      return QStringLiteral("page-plus-offcut");
    case page_split::TWO_PAGES:
      return QStringLiteral("two-pages");
  }
  return QStringLiteral("auto");
}

QString verticalAlignmentName(const page_layout::Alignment::Vertical v) {
  switch (v) {
    case page_layout::Alignment::TOP:
      return QStringLiteral("top");
    case page_layout::Alignment::VCENTER:
      return QStringLiteral("vcenter");
    case page_layout::Alignment::BOTTOM:
      return QStringLiteral("bottom");
    case page_layout::Alignment::VAUTO:
      return QStringLiteral("auto");
    case page_layout::Alignment::VORIGINAL:
      return QStringLiteral("original");
  }
  return QStringLiteral("vcenter");
}

QString horizontalAlignmentName(const page_layout::Alignment::Horizontal h) {
  switch (h) {
    case page_layout::Alignment::LEFT:
      return QStringLiteral("left");
    case page_layout::Alignment::HCENTER:
      return QStringLiteral("hcenter");
    case page_layout::Alignment::RIGHT:
      return QStringLiteral("right");
    case page_layout::Alignment::HAUTO:
      return QStringLiteral("auto");
    case page_layout::Alignment::HORIGINAL:
      return QStringLiteral("original");
  }
  return QStringLiteral("hcenter");
}

QJsonObject alignmentObject(const page_layout::Alignment& align) {
  QJsonObject obj;
  obj["vertical"] = verticalAlignmentName(align.vertical());
  obj["horizontal"] = horizontalAlignmentName(align.horizontal());
  obj["null"] = align.isNull();
  obj["scaleToFit"] = align.isScaleToFit();
  return obj;
}

QString ocrPageLayoutName(const int pageLayout) {
  switch (pageLayout) {
    case OcrEngine::AUTOMATIC_LAYOUT:
      return QStringLiteral("auto");
    case OcrEngine::SINGLE_COLUMN:
      return QStringLiteral("single-column");
    case OcrEngine::SINGLE_BLOCK:
      return QStringLiteral("single-block");
    default:
      return QStringLiteral("auto");
  }
}

QString pdfCompressionName(const PdfCompression comp) {
  switch (comp) {
    case PdfCompression::NONE:
      return QStringLiteral("none");
    case PdfCompression::DEFLATE:
      return QStringLiteral("deflate");
    case PdfCompression::JPEG:
      return QStringLiteral("jpeg");
    case PdfCompression::JPEG2000:
      return QStringLiteral("jpeg2000");
    case PdfCompression::CCITT_G4:
      return QStringLiteral("ccitt-g4");
    case PdfCompression::JBIG2:
      return QStringLiteral("jbig2");
  }
  return QStringLiteral("none");
}

QString tiffCompressionName(const int comp) {
  switch (comp) {
    case COMPRESSION_NONE:
      return QStringLiteral("none");
    case COMPRESSION_LZW:
      return QStringLiteral("lzw");
    case COMPRESSION_DEFLATE:
      return QStringLiteral("deflate");
    case COMPRESSION_LZMA:
      return QStringLiteral("lzma");
    case COMPRESSION_CCITTFAX4:
      return QStringLiteral("ccitt-g4");
    case COMPRESSION_JPEG:
      return QStringLiteral("jpeg");
    default:
      return QStringLiteral("none");
  }
}

QJsonObject sizeMMObject(const QSizeF& sz) {
  QJsonObject obj;
  obj["width"] = sz.isValid() ? sz.width() : 0.0;
  obj["height"] = sz.isValid() ? sz.height() : 0.0;
  return obj;
}

QJsonObject serializePdfOptions(const ProcessingOptions::Pdf& pdf) {
  QJsonObject obj;
  obj["colorCompression"] = pdfCompressionName(pdf.colorCompression);
  obj["colorQuality"] = pdf.colorQuality;
  obj["backgroundScale"] = pdf.backgroundScale;
  obj["paletteCompression"] = pdfCompressionName(pdf.paletteCompression);
  obj["paletteQuality"] = pdf.paletteQuality;
  obj["bitonalCompression"] = pdfCompressionName(pdf.bitonalCompression);
  obj["pdfA"] = pdf.pdfA;
  obj["textLayer"] = pdf.textLayer;
  return obj;
}

QJsonObject serializeTiffCompression(const TiffWriter::Compression& tiff) {
  QJsonObject obj;
  obj["bw"] = tiffCompressionName(tiff.bw);
  obj["color"] = tiffCompressionName(tiff.color);
  obj["jpegQuality"] = tiff.jpegQuality;
  obj["palette"] = tiffCompressionName(tiff.palette);
  return obj;
}

QJsonObject serializeOutputSizeOptions(const page_layout::OutputSizeOptions& oso) {
  QJsonObject obj;
  obj["ownTargetSize"] = oso.hasOwnTargetSize();
  obj["targetSizeMM"] = sizeMMObject(oso.targetSizeMM());
  obj["maxEnlargePercent"] = oso.maxEnlargePercent();
  obj["minReducePercent"] = oso.minReducePercent();
  return obj;
}

QJsonObject serializePageDetection(const select_content::Settings& scSettings) {
  QJsonObject obj;
  obj["boxMM"] = sizeMMObject(scSettings.pageDetectionBox());
  obj["tolerance"] = scSettings.pageDetectionTolerance();
  return obj;
}

QJsonObject serializeProjectMetadata(const ProjectSession& session) {
  const StageSequence& stages = *session.stages;
  const ProcessingOptions& procOpts = *stages.processingOptions();
  QJsonObject projectObj;
  projectObj["layoutDirection"]
      = (session.pages->layoutDirection() == Qt::RightToLeft) ? QStringLiteral("RTL") : QStringLiteral("LTR");
  QJsonObject ocrObj;
  ocrObj["languages"] = QJsonArray::fromStringList(procOpts.ocr.languages);
  ocrObj["pageLayout"] = ocrPageLayoutName(procOpts.ocr.pageLayout);
  projectObj["ocr"] = ocrObj;
  QJsonArray exportFormats;
  if (procOpts.formats.pdf) {
    exportFormats.append(QStringLiteral("pdf"));
  }
  if (procOpts.formats.txt) {
    exportFormats.append(QStringLiteral("txt"));
  }
  if (procOpts.formats.hocr) {
    exportFormats.append(QStringLiteral("hocr"));
  }
  if (procOpts.formats.alto) {
    exportFormats.append(QStringLiteral("alto"));
  }
  projectObj["exportFormats"] = exportFormats;
  projectObj["pdf"] = serializePdfOptions(procOpts.pdf);
  projectObj["tiffCompression"] = serializeTiffCompression(procOpts.tiffCompression);
  projectObj["blackOnWhiteDetection"] = procOpts.blackOnWhiteDetection;
  projectObj["blackOnWhiteAtOutput"] = procOpts.blackOnWhiteAtOutput;
  projectObj["outputSizeOptions"]
      = serializeOutputSizeOptions(stages.pageLayoutFilter()->settings()->outputSizeOptions());
  projectObj["pageDetection"] = serializePageDetection(*stages.selectContentFilter()->settings());
  return projectObj;
}

QJsonObject normalizedRectObject(const QRectF& rect, const QRectF& refRect) {
  QJsonObject obj;
  obj["x"] = (rect.left() - refRect.left()) / refRect.width();
  obj["y"] = (rect.top() - refRect.top()) / refRect.height();
  obj["w"] = rect.width() / refRect.width();
  obj["h"] = rect.height() / refRect.height();
  return obj;
}

QJsonObject detectionOptionsObject(const select_content::DetectionOptions& opts) {
  QJsonObject obj;
  obj["fillFactor"] = opts.fillFactor();
  obj["borderTolerance"] = opts.borderTolerance();
  obj["ignorePageBox"] = opts.ignorePageBox();
  return obj;
}

QJsonObject trimObject(const fix_orientation::ImageTrim& trim) {
  QJsonObject obj;
  obj["enabled"] = trim.enabled;
  obj["left"] = trim.left;
  obj["top"] = trim.top;
  obj["right"] = trim.right;
  obj["bottom"] = trim.bottom;
  return obj;
}

QJsonObject pictureShapeObject(const output::PictureShapeOptions& ps) {
  QJsonObject obj;
  obj["shape"] = output::Filter::formatPictureShapeName(ps.getPictureShape());
  obj["sensitivity"] = ps.getSensitivity();
  obj["higherSearchSensitivity"] = ps.isHigherSearchSensitivity();
  return obj;
}

QJsonObject splittingObject(const output::SplittingOptions& sp) {
  QJsonObject obj;
  obj["splitOutput"] = sp.isSplitOutput();
  obj["mode"] = output::Filter::formatSplittingModeName(sp.getSplittingMode());
  obj["originalBackground"] = sp.isOriginalBackgroundEnabled();
  return obj;
}

QJsonObject photoAdjustmentsObject(const output::PhotoAdjustments& pa) {
  QJsonObject obj;
  obj["temperature"] = pa.temperature();
  obj["tint"] = pa.tint();
  obj["exposure"] = pa.exposure();
  obj["contrast"] = pa.contrast();
  obj["highlights"] = pa.highlights();
  obj["shadows"] = pa.shadows();
  obj["whites"] = pa.whites();
  obj["blacks"] = pa.blacks();
  obj["keepWhite"] = pa.keepWhite();
  return obj;
}

QJsonObject wienerObject(const output::ColorCommonOptions& cc) {
  QJsonObject obj;
  obj["coef"] = cc.wienerCoef();
  obj["windowSize"] = cc.wienerWindowSize();
  return obj;
}

QJsonObject subtractBackgroundObject(const output::ColorCommonOptions& cc) {
  QJsonObject obj;
  obj["coef"] = cc.subtractBackgroundCoef();
  obj["radius"] = cc.subtractBackgroundRadius();
  obj["white"] = cc.subtractBackgroundWhite();
  return obj;
}

QJsonObject chromaDenoiseObject(const output::ColorCommonOptions& cc) {
  QJsonObject obj;
  obj["enabled"] = cc.chromaDenoise();
  obj["radius"] = cc.chromaRadius();
  obj["grayLimit"] = cc.chromaGrayLimit();
  return obj;
}

QJsonObject knnObject(const output::ColorCommonOptions& cc) {
  QJsonObject obj;
  obj["coef"] = cc.knnCoef();
  obj["radius"] = cc.knnRadius();
  return obj;
}

QJsonObject sharpenObject(const output::ColorCommonOptions& cc) {
  QJsonObject obj;
  obj["coef"] = cc.sharpenCoef();
  obj["radius"] = cc.sharpenRadius();
  return obj;
}

QJsonObject posterizationObject(const output::ColorCommonOptions::PosterizationOptions& post) {
  QJsonObject obj;
  obj["enabled"] = post.isEnabled();
  obj["level"] = post.getLevel();
  obj["normalizationEnabled"] = post.isNormalizationEnabled();
  obj["forceBlackAndWhite"] = post.isForceBlackAndWhite();
  return obj;
}

QJsonObject colorSegmenterObject(const output::BlackWhiteOptions::ColorSegmenterOptions& cs) {
  QJsonObject obj;
  obj["enabled"] = cs.isEnabled();
  obj["noiseReduction"] = cs.getNoiseReduction();
  obj["redThresholdAdjustment"] = cs.getRedThresholdAdjustment();
  obj["greenThresholdAdjustment"] = cs.getGreenThresholdAdjustment();
  obj["blueThresholdAdjustment"] = cs.getBlueThresholdAdjustment();
  obj["posterize"] = cs.isPosterizeEnabled();
  obj["kmeans"] = cs.isKMeansEnabled();
  obj["kmeansColors"] = cs.getKMeansColors();
  obj["kmeansBlackFixed"] = cs.isKMeansBlackFixed();
  return obj;
}

void appendColorCommonDetails(const output::ColorCommonOptions& cc, QJsonObject& op) {
  op["wiener"] = wienerObject(cc);
  op["subtractBackground"] = subtractBackgroundObject(cc);
  op["chromaDenoise"] = chromaDenoiseObject(cc);
  op["knn"] = knnObject(cc);
  op["sharpen"] = sharpenObject(cc);
  op["posterization"] = posterizationObject(cc.getPosterizationOptions());
}

void appendBlackWhiteDetails(const output::BlackWhiteOptions& bw, QJsonObject& op) {
  const output::BlackWhiteOptions::MethodValues vals = bw.values();
  op["savitzkyGolaySmoothing"] = bw.isSavitzkyGolaySmoothingEnabled();
  op["morphologicalSmoothing"] = bw.isMorphologicalSmoothingEnabled();
  op["methodCoef"] = vals.coef;
  op["methodWindowSize"] = vals.windowSize;
  op["lowerBound"] = bw.getLowerBound();
  op["upperBound"] = bw.getUpperBound();
  op["coloredDimming"] = bw.getColoredDimming();
  op["colorSegmenter"] = colorSegmenterObject(bw.getColorSegmenterOptions());
}

QJsonObject serializeDefaults(const DefaultParams& defParams) {
  const DefaultParams defMm = (defParams.getUnits() != MILLIMETRES) ? defParams.inUnits(MILLIMETRES) : defParams;
  QJsonObject defaultsObj;

  QJsonObject fo;
  fo["rotation"] = defMm.getFixOrientationParams().getImageRotation().toDegrees();
  defaultsObj["fixOrientation"] = fo;

  const DefaultParams::PageSplitParams& psDef = defMm.getPageSplitParams();
  QJsonObject ps;
  ps["layoutType"] = layoutTypeName(psDef.getLayoutType());
  ps["detectionMethod"] = page_split::splitDetectionMethodToString(psDef.getDetectionMethod());
  defaultsObj["pageSplit"] = ps;

  QJsonObject dk;
  dk["mode"] = cli_json::autoManualModeName(defMm.getDeskewParams().getMode());
  dk["angleDeg"] = deskew::degreesToSpinBox(defMm.getDeskewParams().getDeskewAngleDeg());
  dk["obliqueMode"] = defMm.getDeskewParams().isAutoOblique() ? QStringLiteral("auto") : QStringLiteral("manual");
  dk["detection"] = deskew::skewDetectionToString(defMm.getDeskewParams().getDetection());
  defaultsObj["deskew"] = dk;

  const DefaultParams::SelectContentParams& scDef = defMm.getSelectContentParams();
  QJsonObject sc;
  sc["mode"] = scDef.isContentDetectEnabled() ? QStringLiteral("auto") : QStringLiteral("manual");
  sc["pageDetectionMode"] = autoManualModeToString(scDef.getPageDetectMode());
  sc["pageRectSize"] = sizeMMObject(scDef.getPageRectSize());
  sc["fineTuneCorners"] = scDef.isFineTuneCorners();
  sc["detectionOptions"] = detectionOptionsObject(scDef.getDetectionOptions());
  defaultsObj["selectContent"] = sc;

  const DefaultParams::PageLayoutParams& pl = defMm.getPageLayoutParams();
  QJsonObject mg;
  mg["top"] = pl.getHardMargins().top();
  mg["bottom"] = pl.getHardMargins().bottom();
  mg["left"] = pl.getHardMargins().left();
  mg["right"] = pl.getHardMargins().right();
  mg["autoMargins"] = pl.isAutoMargins();
  mg["alignment"] = alignmentObject(pl.getAlignment());
  defaultsObj["margins"] = mg;

  const DefaultParams::OutputParams& outDef = defMm.getOutputParams();
  const output::BlackWhiteOptions& bw = outDef.getColorParams().blackWhiteOptions();
  const output::ColorCommonOptions& cc = outDef.getColorParams().colorCommonOptions();
  const output::DewarpingOptions& dw = outDef.getDewarpingOptions();
  QJsonObject op;
  op["dpi"] = outDef.getDpi().horizontal();
  if (outDef.getDpi().vertical() != outDef.getDpi().horizontal()) {
    op["dpiY"] = outDef.getDpi().vertical();
  }
  op["colorMode"] = cli_json::colorModeName(outDef.getColorParams().colorMode());
  op["binarizationMethod"] = output::Filter::formatBinarizationMethodName(bw.getBinarizationMethod());
  op["thresholdAdjustment"] = bw.values().thresholdAdjustment;
  op["despeckleLevel"] = outDef.getDespeckleLevel();
  op["dewarpingMode"] = output::DewarpingOptions::formatDewarpingMode(dw.dewarpingMode());
  op["fillOffcut"] = cc.fillOffcut();
  op["fillOutsidePageBox"] = cc.fillOutsidePageBox();
  op["fillMargins"] = cc.fillMargins();
  op["fillingColor"] = output::Filter::formatFillingColorName(cc.getFillingColor());
  op["normalizeIlluminationBW"] = bw.normalizeIllumination();
  op["normalizeIlluminationColor"] = cc.normalizeIllumination();
  op["grayscaleOutput"] = cc.isGrayscaleOutput();
  op["dewarpingPostDeskew"] = dw.needPostDeskew();
  op["dewarpingEvenOutLetterWidths"] = dw.evenOutLetterWidths();
  op["depthPerception"] = outDef.getDepthPerception().value();
  op["pictureShape"] = pictureShapeObject(outDef.getPictureShapeOptions());
  op["splitting"] = splittingObject(outDef.getSplittingOptions());
  op["photoAdjustments"] = photoAdjustmentsObject(outDef.getColorParams().photoAdjustments());
  appendColorCommonDetails(cc, op);
  appendBlackWhiteDetails(bw, op);
  defaultsObj["output"] = op;

  return defaultsObj;
}

QJsonArray serializeSplitLines(const page_split::PageLayout& layout, const QRectF& bounds, const int numCutters) {
  QJsonArray lines;
  for (int i = 0; i < numCutters; ++i) {
    const QLineF line = layout.inscribedCutterLine(i);
    QJsonObject p1;
    p1["x"] = (line.p1().x() - bounds.left()) / bounds.width();
    p1["y"] = (line.p1().y() - bounds.top()) / bounds.height();
    QJsonObject p2;
    p2["x"] = (line.p2().x() - bounds.left()) / bounds.width();
    p2["y"] = (line.p2().y() - bounds.top()) / bounds.height();
    QJsonObject lineObj;
    lineObj["p1"] = p1;
    lineObj["p2"] = p2;
    lines.append(lineObj);
  }
  return lines;
}

QJsonObject serializePageFixOrientation(const StageSequence& stages, const ImageId& imageId) {
  const auto foSettings = stages.fixOrientationFilter()->settings();
  QJsonObject fo;
  fo["rotation"] = foSettings->getRotationFor(imageId).toDegrees();
  fo["trim"] = trimObject(foSettings->getTrim(imageId));
  return fo;
}

QJsonObject serializePageSplit(const StageSequence& stages, const ImageId& imageId) {
  const auto splitSettings = stages.pageSplitFilter()->settings();
  const page_split::Settings::Record splitRecord = splitSettings->getPageRecord(imageId);
  QJsonObject ps;
  ps["layoutType"] = layoutTypeName(splitRecord.combinedLayoutType());
  ps["detectionMethod"] = page_split::splitDetectionMethodToString(splitSettings->detectionMethod(imageId));
  if (const page_split::Params* splitParams = splitRecord.params()) {
    ps["layoutType"] = cli_json::pageLayoutTypeName(splitParams->pageLayout().type());
    ps["mode"] = cli_json::autoManualModeName(splitParams->splitLineMode());
    const QRectF bounds = splitParams->pageLayout().uncutOutline().boundingRect();
    const int numCutters = splitParams->pageLayout().numCutters();
    if ((numCutters > 0) && (bounds.width() > 0.0) && (bounds.height() > 0.0)) {
      ps["splitLines"] = serializeSplitLines(splitParams->pageLayout(), bounds, numCutters);
    }
  }
  return ps;
}

void appendPageDeskew(const StageSequence& stages, const PageId& pageId, QJsonObject& pageObj) {
  const std::unique_ptr<deskew::Params> dkParams = stages.deskewFilter()->settings()->getPageParams(pageId);
  if (!dkParams) {
    return;
  }
  QJsonObject dk;
  dk["mode"] = cli_json::autoManualModeName(dkParams->mode());
  dk["angleDeg"] = deskew::degreesToSpinBox(dkParams->deskewAngle());
  dk["obliqueMode"] = cli_json::autoManualModeName(dkParams->obliqueMode());
  dk["obliqueDeg"] = dkParams->obliqueAngle();
  dk["detection"] = deskew::skewDetectionToString(dkParams->detection());
  pageObj["deskew"] = dk;
}

void appendPageSelectContent(const StageSequence& stages, const PageId& pageId, QJsonObject& pageObj) {
  const std::unique_ptr<select_content::Params> scParams
      = stages.selectContentFilter()->settings()->getPageParams(pageId);
  if (!scParams) {
    return;
  }
  QJsonObject sc;
  sc["mode"] = cli_json::autoManualModeName(scParams->contentDetectionMode());
  sc["pageDetectionMode"] = autoManualModeToString(scParams->pageDetectionMode());
  const QRectF contentRect = scParams->contentRect();
  const QRectF pageRect = scParams->pageRect();
  const QRectF outlineRect = scParams->dependencies().rotatedPageOutline().boundingRect();
  if (!pageRect.isEmpty() && (outlineRect.width() > 0.0) && (outlineRect.height() > 0.0)) {
    sc["pageRect"] = normalizedRectObject(pageRect, outlineRect);
  }
  if ((scParams->contentDetectionMode() != MODE_DISABLED) && !contentRect.isEmpty() && (pageRect.width() > 0.0)
      && (pageRect.height() > 0.0)) {
    sc["contentBox"] = normalizedRectObject(contentRect, pageRect);
  }
  if (!contentRect.isEmpty()) {
    sc["widthMM"] = scParams->contentSizeMM().width();
    sc["heightMM"] = scParams->contentSizeMM().height();
  }
  sc["fineTuneCorners"] = scParams->isFineTuningEnabled();
  if (scParams->detectionOptions()) {
    sc["detectionOptions"] = detectionOptionsObject(*scParams->detectionOptions());
  }
  pageObj["selectContent"] = sc;
}

void appendPageMargins(const StageSequence& stages, const PageId& pageId, QJsonObject& pageObj) {
  const std::unique_ptr<page_layout::Params> plParams = stages.pageLayoutFilter()->settings()->getPageParams(pageId);
  if (!plParams) {
    return;
  }
  QJsonObject mg;
  const Margins& m = plParams->hardMarginsMM();
  mg["top"] = m.top();
  mg["bottom"] = m.bottom();
  mg["left"] = m.left();
  mg["right"] = m.right();
  mg["autoMargins"] = plParams->isAutoMarginsEnabled();
  mg["alignment"] = alignmentObject(plParams->alignment());
  pageObj["margins"] = mg;
}

QJsonObject serializePageOutput(const StageSequence& stages, const PageId& pageId) {
  const output::Filter::PageSettingsSummary outSummary = stages.outputFilter()->pageSettingsSummary(pageId);
  QJsonObject op;
  op["dpi"] = outSummary.dpiX;
  if (outSummary.dpiY != outSummary.dpiX) {
    op["dpiY"] = outSummary.dpiY;
  }
  op["colorMode"] = cli_json::colorModeName(outSummary.colorMode);
  op["binarizationMethod"] = outSummary.binarizationMethod;
  op["thresholdAdjustment"] = outSummary.thresholdAdjustment;
  op["despeckleLevel"] = outSummary.despeckleLevel;
  op["dewarpingMode"] = outSummary.dewarpingMode;
  op["fillOffcut"] = outSummary.fillOffcut;
  op["fillOutsidePageBox"] = outSummary.fillOutsidePageBox;
  op["fillMargins"] = outSummary.fillMargins;
  op["fillingColor"] = output::Filter::formatFillingColorName(outSummary.fillingColor);
  op["normalizeIlluminationBW"] = outSummary.normalizeIlluminationBW;
  op["normalizeIlluminationColor"] = outSummary.normalizeIlluminationColor;
  op["grayscaleOutput"] = outSummary.grayscaleOutput;
  op["dewarpingPostDeskew"] = outSummary.dewarpingPostDeskew;
  op["dewarpingEvenOutLetterWidths"] = outSummary.dewarpingEvenOutLetterWidths;
  op["depthPerception"] = outSummary.depthPerception;
  op["blackOnWhite"] = outSummary.blackOnWhite;
  op["pictureShape"] = pictureShapeObject(outSummary.pictureShape);
  op["splitting"] = splittingObject(outSummary.splitting);
  op["photoAdjustments"] = photoAdjustmentsObject(outSummary.photoAdjustments);
  appendColorCommonDetails(outSummary.colorCommon, op);
  appendBlackWhiteDetails(outSummary.blackWhite, op);
  return op;
}

QJsonObject serializeImage(const PageInfo& image, const int imageIndex, const StageSequence& stages) {
  QJsonObject imgObj;
  imgObj["file"] = cli_json::nativePath(image.imageId().filePath());
  if (image.imageId().isMultiPageFile()) {
    imgObj["page"] = image.imageId().page();
  }
  imgObj["imageIndex"] = imageIndex;
  imgObj["dpi"] = cli_json::dpiObject(image.metadata().dpi());
  imgObj["dpiSource"] = QStringLiteral("file");
  imgObj["leftHalfRemoved"] = image.leftHalfRemoved();
  imgObj["rightHalfRemoved"] = image.rightHalfRemoved();
  imgObj["fixOrientation"] = serializePageFixOrientation(stages, image.imageId());
  imgObj["pageSplit"] = serializePageSplit(stages, image.imageId());
  return imgObj;
}

std::set<ImageId> collectSelectedImages(const PageSequence& allPages, const std::set<PageId>* selectedPages) {
  std::set<ImageId> selectedImages;
  if (!selectedPages) {
    return selectedImages;
  }
  for (const PageInfo& page : allPages) {
    if (page_spec::isPageInSelection(page.id(), selectedPages)) {
      selectedImages.insert(page.imageId());
    }
  }
  return selectedImages;
}

QJsonArray serializeImages(const ProjectSession& session,
                           const PageSequence& allPages,
                           const std::set<PageId>* selectedPages) {
  const StageSequence& stages = *session.stages;
  const PageSequence allImages = session.pages->toPageSequence(IMAGE_VIEW);
  const std::set<ImageId> selectedImages = collectSelectedImages(allPages, selectedPages);

  QJsonArray images;
  int imageIndex = 0;
  for (const PageInfo& image : allImages) {
    ++imageIndex;
    if (selectedPages && (selectedImages.count(image.imageId()) == 0)) {
      continue;
    }
    images.append(serializeImage(image, imageIndex, stages));
  }
  return images;
}

QJsonObject serializePage(const PageInfo& page, const int pageIndex, const ProjectSession& session) {
  const StageSequence& stages = *session.stages;
  const output::ColorMode mode = stages.outputFilter()->colorMode(page.id());
  QJsonObject pageObj = cli_json::basePageObject(page, session, QStringLiteral("file"), mode);
  pageObj["pageIndex"] = pageIndex;
  appendPageDeskew(stages, page.id(), pageObj);
  appendPageSelectContent(stages, page.id(), pageObj);
  appendPageMargins(stages, page.id(), pageObj);
  pageObj["output"] = serializePageOutput(stages, page.id());
  return pageObj;
}

QJsonArray serializePages(const ProjectSession& session,
                          const PageSequence& allPages,
                          const std::set<PageId>* selectedPages) {
  QJsonArray pages;
  int pageIndex = 0;
  for (const PageInfo& page : allPages) {
    ++pageIndex;
    if (selectedPages && !page_spec::isPageInSelection(page.id(), selectedPages)) {
      continue;
    }
    pages.append(serializePage(page, pageIndex, session));
  }
  return pages;
}

}  // namespace

void writeProjectInfo(const QString& projectFile,
                      const ProjectSession& session,
                      const std::set<PageId>* selectedPages,
                      QTextStream& out) {
  const StageSequence& stages = *session.stages;
  const PageSequence allPages = session.pages->toPageSequence(PAGE_VIEW);

  QJsonObject root;
  root["schemaVersion"] = 1;
  root["mode"] = QStringLiteral("project");
  root["projectFile"] = cli_json::nativePath(projectFile);
  root["outputFolder"] = cli_json::nativePath(session.outFileNameGen.outDir());
  root["project"] = serializeProjectMetadata(session);
  root["defaults"] = serializeDefaults(*stages.defaultParams());
  root["images"] = serializeImages(session, allPages, selectedPages);
  root["pages"] = serializePages(session, allPages, selectedPages);

  out << QJsonDocument(root).toJson(QJsonDocument::Indented);
}

}  // namespace project_info
