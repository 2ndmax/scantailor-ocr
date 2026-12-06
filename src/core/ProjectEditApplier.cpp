// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectEditApplier.h"

#include <tiff.h>

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <utility>

#include "DefaultParams.h"
#include "Dpi.h"
#include "ImageFileInfo.h"
#include "ImageInfo.h"
#include "ImageTransformation.h"
#include "Margins.h"
#include "OcrEngine.h"
#include "OrthogonalRotation.h"
#include "PageSequence.h"
#include "PageSpec.h"
#include "PageView.h"
#include "ProjectPages.h"
#include "ProjectSession.h"
#include "StageSequence.h"
#include "UnitsConverter.h"
#include "filters/deskew/Dependencies.h"
#include "filters/deskew/Params.h"
#include "filters/deskew/Settings.h"
#include "filters/fix_orientation/ImageTrim.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/fix_orientation/Utils.h"
#include "filters/output/DespeckleLevel.h"
#include "filters/output/Utils.h"
#include "filters/page_layout/OutputSizeOptions.h"
#include "filters/page_layout/Params.h"
#include "filters/page_layout/Settings.h"
#include "filters/page_layout/Utils.h"
#include "filters/page_split/Dependencies.h"
#include "filters/page_split/PageLayout.h"
#include "filters/page_split/Params.h"
#include "filters/page_split/Settings.h"
#include "filters/page_split/Utils.h"
#include "filters/select_content/Dependencies.h"
#include "filters/select_content/DetectionOptions.h"
#include "filters/select_content/Params.h"
#include "filters/select_content/Settings.h"

namespace {
bool checkAllowedKeys(const QJsonObject& obj,
                      const QString& context,
                      const std::set<QString>& allowed,
                      QString* error) {
  for (auto it = obj.begin(); it != obj.end(); ++it) {
    if (allowed.count(it.key()) == 0) {
      *error = QStringLiteral("Unknown field \"%1\" in %2.").arg(it.key(), context);
      return false;
    }
  }
  return true;
}

bool parseAutoManualMode(const QJsonValue& val, const QString& ctx, AutoManualMode* out, QString* error) {
  if (!val.isString()) {
    *error = QStringLiteral("%1 must be \"auto\" or \"manual\".").arg(ctx);
    return false;
  }
  const QString s = val.toString().trimmed().toLower();
  if (s == QLatin1String("auto")) {
    *out = MODE_AUTO;
    return true;
  }
  if (s == QLatin1String("manual")) {
    *out = MODE_MANUAL;
    return true;
  }
  *error = QStringLiteral("Invalid mode \"%1\" in %2 (expected \"auto\" or \"manual\").").arg(val.toString(), ctx);
  return false;
}

bool parseLayoutType(const QJsonValue& val, const QString& ctx, page_split::LayoutType* out, QString* error) {
  if (!val.isString()) {
    *error = QStringLiteral("%1 must be a string.").arg(ctx);
    return false;
  }
  const QString s = val.toString().trimmed().toLower();
  if (s == QLatin1String("auto")) {
    *out = page_split::AUTO_LAYOUT_TYPE;
    return true;
  }
  if (s == QLatin1String("single-uncut")) {
    *out = page_split::SINGLE_PAGE_UNCUT;
    return true;
  }
  if (s == QLatin1String("page-plus-offcut")) {
    *out = page_split::PAGE_PLUS_OFFCUT;
    return true;
  }
  if (s == QLatin1String("two-pages")) {
    *out = page_split::TWO_PAGES;
    return true;
  }
  *error = QStringLiteral("Unknown layoutType \"%1\" in %2.").arg(val.toString(), ctx);
  return false;
}

bool parseColorMode(const QJsonValue& val, const QString& ctx, output::ColorMode* out, QString* error) {
  if (!val.isString()) {
    *error = QStringLiteral("%1 must be a string.").arg(ctx);
    return false;
  }
  const QString s = val.toString().trimmed().toLower();
  if (s == QLatin1String("black-and-white")) {
    *out = output::BLACK_AND_WHITE;
    return true;
  }
  if (s == QLatin1String("color-grayscale") || s == QLatin1String("color")) {
    *out = output::COLOR_GRAYSCALE;
    return true;
  }
  if (s == QLatin1String("mixed")) {
    *out = output::MIXED;
    return true;
  }
  *error = QStringLiteral("Unknown colorMode \"%1\" in %2.").arg(val.toString(), ctx);
  return false;
}

bool parseDespeckle(const QJsonValue& val, const QString& ctx, double* out, QString* error) {
  if (val.isDouble()) {
    const double d = val.toDouble();
    if (!std::isfinite(d) || (d < 0.0) || (d > 3.0)) {
      *error = QStringLiteral("despeckle value out of range (0..3) in %1.").arg(ctx);
      return false;
    }
    *out = d;
    return true;
  }
  if (val.isString()) {
    const QString s = val.toString().trimmed().toLower();
    if (s == QLatin1String("off")) {
      *out = 0.0;
      return true;
    }
    if (s == QLatin1String("cautious")) {
      *out = 1.0;
      return true;
    }
    if (s == QLatin1String("normal")) {
      *out = 2.0;
      return true;
    }
    if (s == QLatin1String("aggressive")) {
      *out = 3.0;
      return true;
    }
  }
  *error = QStringLiteral("Invalid despeckle value in %1 (use off/cautious/normal/aggressive or 0..3).").arg(ctx);
  return false;
}

bool parseDewarpingMode(const QJsonValue& val, const QString& ctx, output::DewarpingMode* out, QString* error) {
  if (!val.isString()) {
    *error = QStringLiteral("%1 must be a string.").arg(ctx);
    return false;
  }
  const QString s = val.toString().trimmed().toLower();
  if (s == QLatin1String("off")) {
    *out = output::OFF;
    return true;
  }
  if (s == QLatin1String("auto")) {
    *out = output::AUTO;
    return true;
  }
  if (s == QLatin1String("manual")) {
    *out = output::MANUAL;
    return true;
  }
  if (s == QLatin1String("marginal")) {
    *out = output::MARGINAL;
    return true;
  }
  if (s == QLatin1String("trapezoid")) {
    *out = output::TRAPEZOID;
    return true;
  }
  *error = QStringLiteral("Unknown dewarping mode \"%1\" in %2.").arg(val.toString(), ctx);
  return false;
}

bool parsePoint01(const QJsonValue& val, const QString& ctx, QPointF* out, QString* error) {
  if (!val.isObject()) {
    *error = QStringLiteral("%1 must be an object with x and y.").arg(ctx);
    return false;
  }
  const QJsonObject obj = val.toObject();
  if (!checkAllowedKeys(obj, ctx, {QStringLiteral("x"), QStringLiteral("y")}, error)) {
    return false;
  }
  if (!obj.contains(QStringLiteral("x")) || !obj.contains(QStringLiteral("y")) || !obj["x"].isDouble()
      || !obj["y"].isDouble()) {
    *error = QStringLiteral("%1 needs numeric x and y.").arg(ctx);
    return false;
  }
  const double x = obj["x"].toDouble();
  const double y = obj["y"].toDouble();
  if (!std::isfinite(x) || !std::isfinite(y) || (x < 0.0) || (x > 1.0) || (y < 0.0) || (y > 1.0)) {
    *error = QStringLiteral("%1 coordinates must be in [0, 1].").arg(ctx);
    return false;
  }
  *out = QPointF(x, y);
  return true;
}

template <typename EnumT, size_t N>
bool parseMappedField(const QJsonObject& obj,
                      const QString& ctx,
                      const QString& key,
                      const std::pair<const char*, EnumT> (&entries)[N],
                      std::optional<EnumT>* out,
                      QString* error) {
  if (!obj.contains(key)) {
    return true;
  }
  const QJsonValue val = obj[key];
  const QString fieldCtx = ctx + QLatin1Char('.') + key;
  if (!val.isString()) {
    *error = QStringLiteral("%1 must be a string.").arg(fieldCtx);
    return false;
  }
  const QString s = val.toString().trimmed().toLower();
  for (const auto& entry : entries) {
    if (s == QLatin1String(entry.first)) {
      *out = entry.second;
      return true;
    }
  }
  *error = QStringLiteral("Unknown value \"%1\" in %2.").arg(val.toString(), fieldCtx);
  return false;
}

bool parseOptionalBool(const QJsonObject& obj,
                       const QString& ctx,
                       const QString& key,
                       std::optional<bool>* out,
                       QString* error) {
  if (!obj.contains(key)) {
    return true;
  }
  if (!obj[key].isBool()) {
    *error = QStringLiteral("%1.%2 must be a boolean.").arg(ctx, key);
    return false;
  }
  *out = obj[key].toBool();
  return true;
}

bool parseOptionalIntInRange(const QJsonObject& obj,
                             const QString& ctx,
                             const QString& key,
                             const int minVal,
                             const int maxVal,
                             std::optional<int>* out,
                             QString* error) {
  if (!obj.contains(key)) {
    return true;
  }
  const QJsonValue val = obj[key];
  if (!val.isDouble()) {
    *error = QStringLiteral("%1.%2 must be an integer in [%3, %4].").arg(ctx, key).arg(minVal).arg(maxVal);
    return false;
  }
  const double raw = val.toDouble();
  if (!std::isfinite(raw) || (raw < static_cast<double>(minVal)) || (raw > static_cast<double>(maxVal))) {
    *error = QStringLiteral("%1.%2 must be an integer in [%3, %4].").arg(ctx, key).arg(minVal).arg(maxVal);
    return false;
  }
  const int rounded = static_cast<int>(std::lround(raw));
  if (std::abs(raw - rounded) > 1e-6) {
    *error = QStringLiteral("%1.%2 must be an integer in [%3, %4].").arg(ctx, key).arg(minVal).arg(maxVal);
    return false;
  }
  *out = rounded;
  return true;
}

bool parseOptionalIntAtLeast(const QJsonObject& obj,
                             const QString& ctx,
                             const QString& key,
                             const int minVal,
                             std::optional<int>* out,
                             QString* error) {
  if (!obj.contains(key)) {
    return true;
  }
  const QJsonValue val = obj[key];
  if (!val.isDouble()) {
    *error = QStringLiteral("%1.%2 must be an integer >= %3.").arg(ctx, key).arg(minVal);
    return false;
  }
  const double raw = val.toDouble();
  if (!std::isfinite(raw) || (raw < static_cast<double>(minVal))
      || (raw > static_cast<double>(std::numeric_limits<int>::max()))) {
    *error = QStringLiteral("%1.%2 must be an integer >= %3.").arg(ctx, key).arg(minVal);
    return false;
  }
  const int rounded = static_cast<int>(std::lround(raw));
  if (std::abs(raw - rounded) > 1e-6) {
    *error = QStringLiteral("%1.%2 must be an integer >= %3.").arg(ctx, key).arg(minVal);
    return false;
  }
  *out = rounded;
  return true;
}

bool parseOptionalDoubleInRange(const QJsonObject& obj,
                                const QString& ctx,
                                const QString& key,
                                const double minVal,
                                const double maxVal,
                                std::optional<double>* out,
                                QString* error) {
  if (!obj.contains(key)) {
    return true;
  }
  const QJsonValue val = obj[key];
  if (!val.isDouble()) {
    *error = QStringLiteral("%1.%2 must be a number in [%3, %4].").arg(ctx, key).arg(minVal).arg(maxVal);
    return false;
  }
  const double v = val.toDouble();
  if (!std::isfinite(v) || (v < minVal) || (v > maxVal)) {
    *error = QStringLiteral("%1.%2 must be a number in [%3, %4].").arg(ctx, key).arg(minVal).arg(maxVal);
    return false;
  }
  *out = v;
  return true;
}

bool parseOptionalKnnCoef(const QJsonObject& obj,
                          const QString& ctx,
                          const QString& key,
                          std::optional<double>* out,
                          QString* error) {
  if (!obj.contains(key)) {
    return true;
  }
  const QJsonValue val = obj[key];
  if (!val.isDouble()) {
    *error = QStringLiteral("%1.%2 must be 0.0 or a number in [0.01, 1.0].").arg(ctx, key);
    return false;
  }
  const double v = val.toDouble();
  if (!std::isfinite(v) || ((v != 0.0) && ((v < 0.01) || (v > 1.0)))) {
    *error = QStringLiteral("%1.%2 must be 0.0 or a number in [0.01, 1.0].").arg(ctx, key);
    return false;
  }
  *out = (v == 0.0) ? 0.0 : v;
  return true;
}

bool extractAllowedSubObject(const QJsonObject& parent,
                             const QString& parentCtx,
                             const QString& key,
                             const std::set<QString>& allowed,
                             QJsonObject* outObj,
                             QString* outCtx,
                             bool* present,
                             QString* error) {
  if (!parent.contains(key)) {
    *present = false;
    return true;
  }
  *outCtx = parentCtx + QLatin1Char('.') + key;
  if (!parent[key].isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(*outCtx);
    return false;
  }
  *outObj = parent[key].toObject();
  if (!checkAllowedKeys(*outObj, *outCtx, allowed, error)) {
    return false;
  }
  *present = true;
  return true;
}

bool parseOptionalSizeMM(const QJsonObject& obj,
                         const QString& ctx,
                         const QString& key,
                         std::optional<QSizeF>* out,
                         QString* error,
                         const bool allowZero = true) {
  if (!obj.contains(key)) {
    return true;
  }
  const QString fieldCtx = ctx + QLatin1Char('.') + key;
  if (!obj[key].isObject()) {
    *error = QStringLiteral("%1 must be an object with width and height.").arg(fieldCtx);
    return false;
  }
  const QJsonObject sz = obj[key].toObject();
  if (!checkAllowedKeys(sz, fieldCtx, {QStringLiteral("width"), QStringLiteral("height")}, error)) {
    return false;
  }
  const QJsonValue wVal = sz.value(QStringLiteral("width"));
  const QJsonValue hVal = sz.value(QStringLiteral("height"));
  if (!wVal.isDouble() || !hVal.isDouble()) {
    *error = QStringLiteral("%1 requires numeric width and height.").arg(fieldCtx);
    return false;
  }
  const double w = wVal.toDouble();
  const double h = hVal.toDouble();
  constexpr double kMaxMM = page_layout::OutputSizeOptions::MAX_TARGET_SIZE_MM;
  const bool validLower = allowZero ? ((w >= 0.0) && (h >= 0.0)) : ((w > 0.0) && (h > 0.0));
  if (!std::isfinite(w) || !std::isfinite(h) || !validLower || (w > kMaxMM) || (h > kMaxMM)) {
    *error = QStringLiteral("%1 dimensions must be finite numbers in %2, %3].")
                 .arg(fieldCtx, allowZero ? QStringLiteral("[0") : QStringLiteral("(0"))
                 .arg(kMaxMM);
    return false;
  }
  *out = QSizeF(w, h);
  return true;
}

bool parseLayoutDirection(const QJsonObject& projectObj, ProjectEditApplier::ProjectPatch* out, QString* error) {
  if (!projectObj.contains(QStringLiteral("layoutDirection"))) {
    return true;
  }
  const QJsonValue val = projectObj["layoutDirection"];
  if (!val.isString()) {
    *error = QStringLiteral("project.layoutDirection must be \"LTR\" or \"RTL\".");
    return false;
  }
  const QString dir = val.toString().trimmed().toUpper();
  if (dir == QLatin1String("LTR")) {
    out->layoutDirection = Qt::LeftToRight;
    return true;
  }
  if (dir == QLatin1String("RTL")) {
    out->layoutDirection = Qt::RightToLeft;
    return true;
  }
  *error = QStringLiteral("Invalid project.layoutDirection \"%1\" (expected LTR or RTL).").arg(dir);
  return false;
}

bool parseOcrLanguagesList(const QJsonValue& langsVal, QStringList* out, QString* error) {
  if (!langsVal.isArray()) {
    *error = QStringLiteral("project.ocr.languages must be an array of language codes.");
    return false;
  }
  QStringList langs;
  const QJsonArray langArr = langsVal.toArray();
  for (const auto& v : langArr) {
    if (!v.isString() || v.toString().trimmed().isEmpty()) {
      *error = QStringLiteral("project.ocr.languages entries must be non-empty strings.");
      return false;
    }
    langs.append(v.toString().trimmed());
  }
  *out = std::move(langs);
  return true;
}

bool parseOcrPatch(const QJsonObject& projectObj, ProjectEditApplier::ProjectPatch* out, QString* error) {
  if (!projectObj.contains(QStringLiteral("ocr"))) {
    return true;
  }
  if (!projectObj["ocr"].isObject()) {
    *error = QStringLiteral("project.ocr must be an object.");
    return false;
  }
  const QJsonObject ocrObj = projectObj["ocr"].toObject();
  const QString ctx = QStringLiteral("project.ocr");
  if (!checkAllowedKeys(ocrObj, ctx, {QStringLiteral("languages"), QStringLiteral("pageLayout")}, error)) {
    return false;
  }
  if (ocrObj.contains(QStringLiteral("languages"))) {
    QStringList langs;
    if (!parseOcrLanguagesList(ocrObj["languages"], &langs, error)) {
      return false;
    }
    out->ocrLanguages = std::move(langs);
  }
  static constexpr std::pair<const char*, int> kOcrLayoutMap[] = {
      {"auto", OcrEngine::AUTOMATIC_LAYOUT},
      {"single-column", OcrEngine::SINGLE_COLUMN},
      {"single-block", OcrEngine::SINGLE_BLOCK},
  };
  return parseMappedField(ocrObj, ctx, QStringLiteral("pageLayout"), kOcrLayoutMap, &out->ocrPageLayout, error);
}

bool parseExportFormats(const QJsonObject& projectObj, ProjectEditApplier::ProjectPatch* out, QString* error) {
  if (!projectObj.contains(QStringLiteral("exportFormats"))) {
    return true;
  }
  const QJsonValue fmtVal = projectObj["exportFormats"];
  if (!fmtVal.isArray()) {
    *error = QStringLiteral("project.exportFormats must be an array.");
    return false;
  }
  QStringList fmts;
  const QJsonArray fmtArr = fmtVal.toArray();
  for (const auto& v : fmtArr) {
    if (!v.isString()) {
      *error = QStringLiteral("project.exportFormats entries must be strings.");
      return false;
    }
    const QString f = v.toString().trimmed().toLower();
    if ((f != QLatin1String("pdf")) && (f != QLatin1String("txt")) && (f != QLatin1String("hocr"))
        && (f != QLatin1String("alto"))) {
      *error = QStringLiteral("Unknown export format \"%1\" in project.exportFormats.").arg(v.toString());
      return false;
    }
    fmts.append(f);
  }
  out->exportFormats = fmts;
  return true;
}

bool parsePdfPatch(const QJsonObject& projectObj, ProjectEditApplier::ProjectPatch* out, QString* error) {
  if (!projectObj.contains(QStringLiteral("pdf"))) {
    return true;
  }
  const QString ctx = QStringLiteral("project.pdf");
  if (!projectObj["pdf"].isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(ctx);
    return false;
  }
  const QJsonObject pdfObj = projectObj["pdf"].toObject();
  if (!checkAllowedKeys(
          pdfObj, ctx,
          {QStringLiteral("colorCompression"), QStringLiteral("colorQuality"), QStringLiteral("backgroundScale"),
           QStringLiteral("paletteCompression"), QStringLiteral("paletteQuality"), QStringLiteral("bitonalCompression"),
           QStringLiteral("pdfA"), QStringLiteral("textLayer")},
          error)) {
    return false;
  }
  static constexpr std::pair<const char*, PdfCompression> kPdfColorMap[] = {
      {"none", PdfCompression::NONE},
      {"deflate", PdfCompression::DEFLATE},
      {"jpeg", PdfCompression::JPEG},
      {"jpeg2000", PdfCompression::JPEG2000},
  };
  static constexpr std::pair<const char*, PdfCompression> kPdfBitonalMap[] = {
      {"none", PdfCompression::NONE},
      {"deflate", PdfCompression::DEFLATE},
      {"ccitt-g4", PdfCompression::CCITT_G4},
      {"jbig2", PdfCompression::JBIG2},
  };
  ProjectEditApplier::PdfPatch patch;
  const bool ok
      = parseMappedField(pdfObj, ctx, QStringLiteral("colorCompression"), kPdfColorMap, &patch.colorCompression, error)
        && parseOptionalIntInRange(pdfObj, ctx, QStringLiteral("colorQuality"), 10, 100, &patch.colorQuality, error)
        && parseOptionalIntInRange(pdfObj, ctx, QStringLiteral("backgroundScale"), 1, 3, &patch.backgroundScale, error)
        && parseMappedField(pdfObj, ctx, QStringLiteral("paletteCompression"), kPdfColorMap, &patch.paletteCompression,
                            error)
        && parseOptionalIntInRange(pdfObj, ctx, QStringLiteral("paletteQuality"), 10, 100, &patch.paletteQuality, error)
        && parseMappedField(pdfObj, ctx, QStringLiteral("bitonalCompression"), kPdfBitonalMap,
                            &patch.bitonalCompression, error)
        && parseOptionalBool(pdfObj, ctx, QStringLiteral("pdfA"), &patch.pdfA, error)
        && parseOptionalBool(pdfObj, ctx, QStringLiteral("textLayer"), &patch.textLayer, error);
  if (!ok) {
    return false;
  }
  out->pdf = patch;
  return true;
}

bool parseTiffCompressionPatch(const QJsonObject& projectObj, ProjectEditApplier::ProjectPatch* out, QString* error) {
  if (!projectObj.contains(QStringLiteral("tiffCompression"))) {
    return true;
  }
  const QString ctx = QStringLiteral("project.tiffCompression");
  if (!projectObj["tiffCompression"].isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(ctx);
    return false;
  }
  const QJsonObject tcObj = projectObj["tiffCompression"].toObject();
  if (!checkAllowedKeys(
          tcObj, ctx,
          {QStringLiteral("bw"), QStringLiteral("color"), QStringLiteral("jpegQuality"), QStringLiteral("palette")},
          error)) {
    return false;
  }
  static constexpr std::pair<const char*, int> kTiffBwMap[] = {
      {"none", COMPRESSION_NONE},          {"lzw", COMPRESSION_LZW},
      {"deflate", COMPRESSION_DEFLATE},    {"lzma", COMPRESSION_LZMA},
      {"ccitt-g4", COMPRESSION_CCITTFAX4},
  };
  static constexpr std::pair<const char*, int> kTiffColorMap[] = {
      {"none", COMPRESSION_NONE}, {"lzw", COMPRESSION_LZW},   {"deflate", COMPRESSION_DEFLATE},
      {"lzma", COMPRESSION_LZMA}, {"jpeg", COMPRESSION_JPEG},
  };
  static constexpr std::pair<const char*, int> kTiffPaletteMap[] = {
      {"none", COMPRESSION_NONE},
      {"lzw", COMPRESSION_LZW},
      {"deflate", COMPRESSION_DEFLATE},
      {"lzma", COMPRESSION_LZMA},
  };
  ProjectEditApplier::TiffCompressionPatch patch;
  const bool ok
      = parseMappedField(tcObj, ctx, QStringLiteral("bw"), kTiffBwMap, &patch.bw, error)
        && parseMappedField(tcObj, ctx, QStringLiteral("color"), kTiffColorMap, &patch.color, error)
        && parseOptionalIntInRange(tcObj, ctx, QStringLiteral("jpegQuality"), TiffWriter::Compression::MIN_JPEG_QUALITY,
                                   TiffWriter::Compression::MAX_JPEG_QUALITY, &patch.jpegQuality, error)
        && parseMappedField(tcObj, ctx, QStringLiteral("palette"), kTiffPaletteMap, &patch.palette, error);
  if (!ok) {
    return false;
  }
  out->tiffCompression = patch;
  return true;
}

bool parseOutputSizeOptionsPatch(const QJsonObject& projectObj, ProjectEditApplier::ProjectPatch* out, QString* error) {
  if (!projectObj.contains(QStringLiteral("outputSizeOptions"))) {
    return true;
  }
  const QString ctx = QStringLiteral("project.outputSizeOptions");
  if (!projectObj["outputSizeOptions"].isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(ctx);
    return false;
  }
  const QJsonObject osObj = projectObj["outputSizeOptions"].toObject();
  if (!checkAllowedKeys(osObj, ctx,
                        {QStringLiteral("ownTargetSize"), QStringLiteral("targetSizeMM"),
                         QStringLiteral("maxEnlargePercent"), QStringLiteral("minReducePercent")},
                        error)) {
    return false;
  }
  ProjectEditApplier::OutputSizeOptionsPatch patch;
  const bool ok = parseOptionalBool(osObj, ctx, QStringLiteral("ownTargetSize"), &patch.ownTargetSize, error)
                  && parseOptionalSizeMM(osObj, ctx, QStringLiteral("targetSizeMM"), &patch.targetSizeMM, error)
                  && parseOptionalIntInRange(osObj, ctx, QStringLiteral("maxEnlargePercent"), 100, 1000,
                                             &patch.maxEnlargePercent, error)
                  && parseOptionalIntInRange(osObj, ctx, QStringLiteral("minReducePercent"), 1, 100,
                                             &patch.minReducePercent, error);
  if (!ok) {
    return false;
  }
  out->outputSizeOptions = patch;
  return true;
}

bool parsePageDetectionPatch(const QJsonObject& projectObj, ProjectEditApplier::ProjectPatch* out, QString* error) {
  if (!projectObj.contains(QStringLiteral("pageDetection"))) {
    return true;
  }
  const QString ctx = QStringLiteral("project.pageDetection");
  if (!projectObj["pageDetection"].isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(ctx);
    return false;
  }
  const QJsonObject pdObj = projectObj["pageDetection"].toObject();
  if (!checkAllowedKeys(pdObj, ctx, {QStringLiteral("boxMM"), QStringLiteral("tolerance")}, error)) {
    return false;
  }
  ProjectEditApplier::PageDetectionPatch patch;
  const bool ok
      = parseOptionalSizeMM(pdObj, ctx, QStringLiteral("boxMM"), &patch.boxMM, error)
        && parseOptionalDoubleInRange(pdObj, ctx, QStringLiteral("tolerance"), 0.0, 1.0, &patch.tolerance, error);
  if (!ok) {
    return false;
  }
  out->pageDetection = patch;
  return true;
}

bool parseProjectPatch(const QJsonObject& obj, ProjectEditApplier::ProjectPatch* out, QString* error) {
  const QString ctx = QStringLiteral("project");
  if (!checkAllowedKeys(obj, ctx,
                        {QStringLiteral("layoutDirection"), QStringLiteral("ocr"), QStringLiteral("exportFormats"),
                         QStringLiteral("pdf"), QStringLiteral("tiffCompression"),
                         QStringLiteral("blackOnWhiteDetection"), QStringLiteral("blackOnWhiteAtOutput"),
                         QStringLiteral("outputSizeOptions"), QStringLiteral("pageDetection")},
                        error)) {
    return false;
  }
  return parseLayoutDirection(obj, out, error) && parseOcrPatch(obj, out, error) && parseExportFormats(obj, out, error)
         && parsePdfPatch(obj, out, error) && parseTiffCompressionPatch(obj, out, error)
         && parseOptionalBool(obj, ctx, QStringLiteral("blackOnWhiteDetection"), &out->blackOnWhiteDetection, error)
         && parseOptionalBool(obj, ctx, QStringLiteral("blackOnWhiteAtOutput"), &out->blackOnWhiteAtOutput, error)
         && parseOutputSizeOptionsPatch(obj, out, error) && parsePageDetectionPatch(obj, out, error);
}

bool parseOptionalNonNegativeInt(const QJsonObject& obj,
                                 const QString& ctx,
                                 const QString& key,
                                 std::optional<int>* out,
                                 QString* error) {
  if (!obj.contains(key)) {
    return true;
  }
  const QJsonValue val = obj[key];
  if (!val.isDouble()) {
    *error = QStringLiteral("%1.%2 must be an integer >= 0.").arg(ctx, key);
    return false;
  }
  const double raw = val.toDouble();
  if (!std::isfinite(raw) || (raw < 0.0) || (raw > static_cast<double>(std::numeric_limits<int>::max()))) {
    *error = QStringLiteral("%1.%2 must be an integer >= 0.").arg(ctx, key);
    return false;
  }
  const int rounded = static_cast<int>(std::lround(raw));
  if (std::abs(raw - rounded) > 1e-6) {
    *error = QStringLiteral("%1.%2 must be an integer >= 0.").arg(ctx, key);
    return false;
  }
  *out = rounded;
  return true;
}

bool parseImageTrimPatch(const QJsonValue& val,
                         const QString& context,
                         ProjectEditApplier::ImageTrimPatch* out,
                         QString* error) {
  const QString trimCtx = context + QStringLiteral(".fixOrientation.trim");
  if (!val.isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(trimCtx);
    return false;
  }
  const QJsonObject trimObj = val.toObject();
  if (!checkAllowedKeys(trimObj, trimCtx,
                        {QStringLiteral("enabled"), QStringLiteral("left"), QStringLiteral("top"),
                         QStringLiteral("right"), QStringLiteral("bottom")},
                        error)) {
    return false;
  }
  ProjectEditApplier::ImageTrimPatch patch;
  const bool ok = parseOptionalBool(trimObj, trimCtx, QStringLiteral("enabled"), &patch.enabled, error)
                  && parseOptionalNonNegativeInt(trimObj, trimCtx, QStringLiteral("left"), &patch.left, error)
                  && parseOptionalNonNegativeInt(trimObj, trimCtx, QStringLiteral("top"), &patch.top, error)
                  && parseOptionalNonNegativeInt(trimObj, trimCtx, QStringLiteral("right"), &patch.right, error)
                  && parseOptionalNonNegativeInt(trimObj, trimCtx, QStringLiteral("bottom"), &patch.bottom, error);
  if (!ok) {
    return false;
  }
  *out = patch;
  return true;
}

bool parseFixOrientationPatch(const QJsonObject& obj,
                              const QString& context,
                              const bool isDefaults,
                              std::optional<ProjectEditApplier::FixOrientationPatch>* out,
                              QString* error) {
  if (!obj.contains(QStringLiteral("fixOrientation"))) {
    return true;
  }
  if (!obj["fixOrientation"].isObject()) {
    *error = QStringLiteral("%1.fixOrientation must be an object.").arg(context);
    return false;
  }
  const QJsonObject fo = obj["fixOrientation"].toObject();
  std::set<QString> allowed = {QStringLiteral("rotation")};
  if (!isDefaults) {
    allowed.insert(QStringLiteral("trim"));
  }
  if (!checkAllowedKeys(fo, context + QStringLiteral(".fixOrientation"), allowed, error)) {
    return false;
  }
  ProjectEditApplier::FixOrientationPatch patch;
  if (fo.contains(QStringLiteral("rotation"))) {
    if (!fo["rotation"].isDouble()) {
      *error = QStringLiteral("%1.fixOrientation.rotation must be 0, 90, 180 or 270.").arg(context);
      return false;
    }
    const double raw = fo["rotation"].toDouble();
    if (!std::isfinite(raw) || (raw < 0.0) || (raw > 270.0)) {
      *error = QStringLiteral("%1.fixOrientation.rotation must be 0, 90, 180 or 270.").arg(context);
      return false;
    }
    const int deg = static_cast<int>(std::lround(raw));
    if ((std::abs(raw - deg) > 1e-6) || ((deg != 0) && (deg != 90) && (deg != 180) && (deg != 270))) {
      *error = QStringLiteral("%1.fixOrientation.rotation must be 0, 90, 180 or 270.").arg(context);
      return false;
    }
    patch.rotationDeg = deg;
  }
  if (fo.contains(QStringLiteral("trim"))) {
    ProjectEditApplier::ImageTrimPatch trimPatch;
    if (!parseImageTrimPatch(fo["trim"], context, &trimPatch, error)) {
      return false;
    }
    patch.trim = trimPatch;
  }
  *out = patch;
  return true;
}

bool parseSplitLineSpec(const QJsonValue& sl,
                        const QString& context,
                        ProjectEditApplier::SplitLineSpec* out,
                        QString* error) {
  if (sl.isDouble()) {
    const double x = sl.toDouble();
    if (!std::isfinite(x) || (x <= 0.0) || (x >= 1.0)) {
      *error = QStringLiteral("%1 scalar x must be in (0, 1).").arg(context);
      return false;
    }
    out->p1 = QPointF(x, 0.0);
    out->p2 = QPointF(x, 1.0);
    return true;
  }
  if (sl.isObject()) {
    const QJsonObject slObj = sl.toObject();
    if (!checkAllowedKeys(slObj, context, {QStringLiteral("p1"), QStringLiteral("p2")}, error)) {
      return false;
    }
    if (!parsePoint01(slObj["p1"], context + QStringLiteral(".p1"), &out->p1, error)
        || !parsePoint01(slObj["p2"], context + QStringLiteral(".p2"), &out->p2, error)) {
      return false;
    }
    return true;
  }
  *error = QStringLiteral("%1 must be a number in (0,1) or {p1, p2}.").arg(context);
  return false;
}

bool parseSplitLinesArray(const QJsonValue& val,
                          const QString& context,
                          std::vector<ProjectEditApplier::SplitLineSpec>* out,
                          QString* error) {
  if (!val.isArray()) {
    *error = QStringLiteral("%1.pageSplit.splitLines must be an array.").arg(context);
    return false;
  }
  const QJsonArray arr = val.toArray();
  if (arr.isEmpty() || (arr.size() > 2)) {
    *error = QStringLiteral("%1.pageSplit.splitLines must contain 1 or 2 split lines.").arg(context);
    return false;
  }
  for (int i = 0; i < arr.size(); ++i) {
    ProjectEditApplier::SplitLineSpec spec;
    if (!parseSplitLineSpec(arr[i], QStringLiteral("%1.pageSplit.splitLines[%2]").arg(context).arg(i), &spec, error)) {
      return false;
    }
    out->push_back(spec);
  }
  return true;
}

bool validatePageSplitPatch(const ProjectEditApplier::PageSplitPatch& patch, const QString& context, QString* error) {
  if (patch.mode && (*patch.mode == MODE_AUTO) && !patch.splitLines.empty()) {
    *error
        = QStringLiteral("Contradiction in %1.pageSplit: mode \"auto\" cannot be combined with splitLine/splitLines.")
              .arg(context);
    return false;
  }
  if (patch.layoutType
      && ((*patch.layoutType == page_split::SINGLE_PAGE_UNCUT) || (*patch.layoutType == page_split::AUTO_LAYOUT_TYPE))
      && !patch.splitLines.empty()) {
    *error = QStringLiteral(
                 "Contradiction in %1.pageSplit: layoutType \"%2\" cannot be combined with splitLine/splitLines.")
                 .arg(context, (*patch.layoutType == page_split::SINGLE_PAGE_UNCUT) ? QStringLiteral("single-uncut")
                                                                                    : QStringLiteral("auto"));
    return false;
  }
  if (patch.layoutType && (*patch.layoutType == page_split::TWO_PAGES) && (patch.splitLines.size() > 1)) {
    *error = QStringLiteral("Contradiction in %1.pageSplit: layoutType \"two-pages\" accepts at most 1 split line.")
                 .arg(context);
    return false;
  }
  return true;
}

bool parsePageSplitPatch(const QJsonObject& obj,
                         const QString& context,
                         const bool isDefaults,
                         std::optional<ProjectEditApplier::PageSplitPatch>* out,
                         QString* error) {
  if (!obj.contains(QStringLiteral("pageSplit"))) {
    return true;
  }
  if (!obj["pageSplit"].isObject()) {
    *error = QStringLiteral("%1.pageSplit must be an object.").arg(context);
    return false;
  }
  const QJsonObject ps = obj["pageSplit"].toObject();
  std::set<QString> psKeys = {QStringLiteral("layoutType"), QStringLiteral("detectionMethod")};
  if (!isDefaults) {
    psKeys.insert(QStringLiteral("mode"));
    psKeys.insert(QStringLiteral("splitLine"));
    psKeys.insert(QStringLiteral("splitLines"));
  }
  if (!checkAllowedKeys(ps, context + QStringLiteral(".pageSplit"), psKeys, error)) {
    return false;
  }
  if (ps.contains(QStringLiteral("splitLine")) && ps.contains(QStringLiteral("splitLines"))) {
    *error
        = QStringLiteral("Contradiction in %1.pageSplit: use either splitLine or splitLines, not both.").arg(context);
    return false;
  }
  ProjectEditApplier::PageSplitPatch patch;
  if (ps.contains(QStringLiteral("layoutType"))) {
    page_split::LayoutType lt = page_split::AUTO_LAYOUT_TYPE;
    if (!parseLayoutType(ps["layoutType"], context + QStringLiteral(".pageSplit.layoutType"), &lt, error)) {
      return false;
    }
    patch.layoutType = lt;
  }
  static constexpr std::pair<const char*, page_split::SplitDetectionMethod> kDetectionMethodMap[] = {
      {"edges", page_split::EDGES_DETECTION},
      {"spine-line", page_split::SPINE_LINE_DETECTION},
  };
  if (!parseMappedField(ps, context + QStringLiteral(".pageSplit"), QStringLiteral("detectionMethod"),
                        kDetectionMethodMap, &patch.detectionMethod, error)) {
    return false;
  }
  if (ps.contains(QStringLiteral("mode"))) {
    AutoManualMode m = MODE_AUTO;
    if (!parseAutoManualMode(ps["mode"], context + QStringLiteral(".pageSplit.mode"), &m, error)) {
      return false;
    }
    patch.mode = m;
  }
  if (ps.contains(QStringLiteral("splitLine"))) {
    ProjectEditApplier::SplitLineSpec spec;
    if (!parseSplitLineSpec(ps["splitLine"], context + QStringLiteral(".pageSplit.splitLine"), &spec, error)) {
      return false;
    }
    patch.splitLines.push_back(spec);
  }
  if (ps.contains(QStringLiteral("splitLines"))
      && !parseSplitLinesArray(ps["splitLines"], context, &patch.splitLines, error)) {
    return false;
  }
  if (!validatePageSplitPatch(patch, context, error)) {
    return false;
  }
  *out = std::move(patch);
  return true;
}

bool parseDeskewAngle(const QJsonValue& val,
                      const QString& context,
                      const QString& fieldName,
                      const double maxAbs,
                      std::optional<double>* out,
                      QString* error) {
  if (!val.isDouble()) {
    *error = QStringLiteral("%1.deskew.%2 must be a number.").arg(context, fieldName);
    return false;
  }
  const double angle = val.toDouble();
  if (!std::isfinite(angle) || (angle < -maxAbs) || (angle > maxAbs)) {
    *error = QStringLiteral("%1.deskew.%2 must be within [-%3, %3].").arg(context, fieldName).arg(maxAbs);
    return false;
  }
  *out = angle;
  return true;
}

bool parseDeskewPatch(const QJsonObject& obj,
                      const QString& context,
                      const bool isDefaults,
                      ProjectEditApplier::StepPatches* out,
                      QString* error) {
  if (!obj.contains(QStringLiteral("deskew"))) {
    return true;
  }
  if (!obj["deskew"].isObject()) {
    *error = QStringLiteral("%1.deskew must be an object.").arg(context);
    return false;
  }
  const QJsonObject dk = obj["deskew"].toObject();
  std::set<QString> allowed = {QStringLiteral("mode"), QStringLiteral("angleDeg"), QStringLiteral("obliqueMode"),
                               QStringLiteral("detection")};
  if (!isDefaults) {
    allowed.insert(QStringLiteral("obliqueDeg"));
  }
  if (!checkAllowedKeys(dk, context + QStringLiteral(".deskew"), allowed, error)) {
    return false;
  }
  ProjectEditApplier::DeskewPatch patch;
  if (dk.contains(QStringLiteral("mode"))) {
    AutoManualMode m = MODE_AUTO;
    if (!parseAutoManualMode(dk["mode"], context + QStringLiteral(".deskew.mode"), &m, error)) {
      return false;
    }
    patch.mode = m;
  }
  if (dk.contains(QStringLiteral("angleDeg"))
      && !parseDeskewAngle(dk["angleDeg"], context, QStringLiteral("angleDeg"), deskew::MAX_DESKEW_ANGLE_DEG,
                           &patch.angleDegGui, error)) {
    return false;
  }
  if (dk.contains(QStringLiteral("obliqueMode"))) {
    AutoManualMode om = MODE_AUTO;
    if (!parseAutoManualMode(dk["obliqueMode"], context + QStringLiteral(".deskew.obliqueMode"), &om, error)) {
      return false;
    }
    patch.obliqueMode = om;
  }
  if (dk.contains(QStringLiteral("obliqueDeg"))
      && !parseDeskewAngle(dk["obliqueDeg"], context, QStringLiteral("obliqueDeg"), deskew::MAX_OBLIQUE_ANGLE_DEG,
                           &patch.obliqueDeg, error)) {
    return false;
  }
  static constexpr std::pair<const char*, deskew::SkewDetection> kDeskewDetectionMap[] = {
      {"content", deskew::DETECT_CONTENT},
      {"top-edge", deskew::DETECT_TOP_EDGE},
  };
  if (!parseMappedField(dk, context + QStringLiteral(".deskew"), QStringLiteral("detection"), kDeskewDetectionMap,
                        &patch.detection, error)) {
    return false;
  }
  // Intra-entry contradiction checks (D-18)
  if (patch.mode && (*patch.mode == MODE_AUTO) && patch.angleDegGui) {
    *error = QStringLiteral("Contradiction in %1.deskew: mode \"auto\" cannot be combined with angleDeg.").arg(context);
    return false;
  }
  if (patch.obliqueMode && (*patch.obliqueMode == MODE_AUTO) && patch.obliqueDeg) {
    *error = QStringLiteral("Contradiction in %1.deskew: obliqueMode \"auto\" cannot be combined with obliqueDeg.")
                 .arg(context);
    return false;
  }
  out->deskew = patch;
  return true;
}

bool parseNormalizedRect01(const QJsonValue& val, const QString& fieldCtx, QRectF* out, QString* error) {
  if (!val.isObject()) {
    *error = QStringLiteral("%1 must be an object {x, y, w, h}.").arg(fieldCtx);
    return false;
  }
  const QJsonObject box = val.toObject();
  if (!checkAllowedKeys(box, fieldCtx,
                        {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("w"), QStringLiteral("h")}, error)) {
    return false;
  }
  if (!box["x"].isDouble() || !box["y"].isDouble() || !box["w"].isDouble() || !box["h"].isDouble()) {
    *error = QStringLiteral("%1 requires numeric x, y, w, h.").arg(fieldCtx);
    return false;
  }
  const double x = box["x"].toDouble();
  const double y = box["y"].toDouble();
  const double w = box["w"].toDouble();
  const double h = box["h"].toDouble();
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) || !std::isfinite(h) || (x < 0.0) || (y < 0.0)
      || (w <= 0.0) || (h <= 0.0) || (x + w > 1.001) || (y + h > 1.001)) {
    *error = QStringLiteral("%1 values must lie in [0, 1] with w > 0, h > 0.").arg(fieldCtx);
    return false;
  }
  *out = QRectF(x, y, std::min(w, 1.0 - x), std::min(h, 1.0 - y));
  return true;
}

bool parseDetectionOptionsPatch(const QJsonValue& val,
                                const QString& ctx,
                                ProjectEditApplier::DetectionOptionsPatch* out,
                                QString* error) {
  const QString detCtx = ctx + QStringLiteral(".selectContent.detectionOptions");
  if (!val.isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(detCtx);
    return false;
  }
  const QJsonObject detObj = val.toObject();
  if (!checkAllowedKeys(
          detObj, detCtx,
          {QStringLiteral("fillFactor"), QStringLiteral("borderTolerance"), QStringLiteral("ignorePageBox")}, error)) {
    return false;
  }
  ProjectEditApplier::DetectionOptionsPatch patch;
  const bool ok = parseOptionalIntInRange(detObj, detCtx, QStringLiteral("fillFactor"),
                                          select_content::DetectionOptions::MIN_FILL_FACTOR,
                                          select_content::DetectionOptions::MAX_FILL_FACTOR, &patch.fillFactor, error)
                  && parseOptionalIntInRange(detObj, detCtx, QStringLiteral("borderTolerance"), 0,
                                             select_content::DetectionOptions::MAX_BORDER_TOLERANCE,
                                             &patch.borderTolerance, error)
                  && parseOptionalBool(detObj, detCtx, QStringLiteral("ignorePageBox"), &patch.ignorePageBox, error);
  if (!ok) {
    return false;
  }
  *out = patch;
  return true;
}

bool validateSelectContentPatch(const ProjectEditApplier::SelectContentPatch& patch,
                                const QString& context,
                                QString* error) {
  if (patch.mode && (*patch.mode != MODE_MANUAL) && patch.contentBoxRel) {
    *error = QStringLiteral("Contradiction in %1.selectContent: contentBox cannot be combined with mode \"%2\".")
                 .arg(context, autoManualModeToString(*patch.mode));
    return false;
  }
  if (patch.pageDetectionMode && (*patch.pageDetectionMode != MODE_MANUAL) && patch.pageRectRel) {
    *error = QStringLiteral(
                 "Contradiction in %1.selectContent: pageDetectionMode \"%2\" cannot be combined with pageRect.")
                 .arg(context, autoManualModeToString(*patch.pageDetectionMode));
    return false;
  }
  return true;
}

bool parseOptionalNormalizedRect01(const QJsonObject& obj,
                                   const QString& ctx,
                                   const QString& key,
                                   std::optional<QRectF>* out,
                                   QString* error) {
  if (!obj.contains(key)) {
    return true;
  }
  QRectF rect;
  if (!parseNormalizedRect01(obj[key], ctx + QLatin1Char('.') + key, &rect, error)) {
    return false;
  }
  *out = rect;
  return true;
}

bool parseOptionalDetectionOptions(const QJsonObject& obj,
                                   const QString& context,
                                   std::optional<ProjectEditApplier::DetectionOptionsPatch>* out,
                                   QString* error) {
  if (!obj.contains(QStringLiteral("detectionOptions"))) {
    return true;
  }
  ProjectEditApplier::DetectionOptionsPatch detPatch;
  if (!parseDetectionOptionsPatch(obj["detectionOptions"], context, &detPatch, error)) {
    return false;
  }
  *out = detPatch;
  return true;
}

bool parseSelectContentMode(const QJsonObject& sc,
                            const QString& scCtx,
                            const bool isDefaults,
                            std::optional<AutoManualMode>* out,
                            QString* error) {
  if (!sc.contains(QStringLiteral("mode"))) {
    return true;
  }
  if (isDefaults) {
    AutoManualMode m = MODE_AUTO;
    if (!parseAutoManualMode(sc["mode"], scCtx + QStringLiteral(".mode"), &m, error)) {
      return false;
    }
    *out = m;
    return true;
  }
  static constexpr std::pair<const char*, AutoManualMode> kContentModeMap[] = {
      {"auto", MODE_AUTO},
      {"manual", MODE_MANUAL},
      {"disabled", MODE_DISABLED},
  };
  return parseMappedField(sc, scCtx, QStringLiteral("mode"), kContentModeMap, out, error);
}

bool parseSelectContentPatch(const QJsonObject& obj,
                             const QString& context,
                             const bool isDefaults,
                             ProjectEditApplier::StepPatches* out,
                             QString* error) {
  if (!obj.contains(QStringLiteral("selectContent"))) {
    return true;
  }
  const QString scCtx = context + QStringLiteral(".selectContent");
  if (!obj["selectContent"].isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(scCtx);
    return false;
  }
  const QJsonObject sc = obj["selectContent"].toObject();
  if (!isDefaults && sc.contains(QStringLiteral("pageRectSize"))) {
    *error
        = QStringLiteral("%1.pageRectSize is only valid in defaults.selectContent; use pageRect for pages.").arg(scCtx);
    return false;
  }
  const std::set<QString> scKeys
      = isDefaults
            ? std::set<QString>{QStringLiteral("mode"), QStringLiteral("pageDetectionMode"),
                                QStringLiteral("pageRectSize"), QStringLiteral("fineTuneCorners"),
                                QStringLiteral("detectionOptions")}
            : std::set<QString>{
                  QStringLiteral("mode"),     QStringLiteral("contentBox"),      QStringLiteral("pageDetectionMode"),
                  QStringLiteral("pageRect"), QStringLiteral("fineTuneCorners"), QStringLiteral("detectionOptions")};
  if (!checkAllowedKeys(sc, scCtx, scKeys, error)) {
    return false;
  }
  static constexpr std::pair<const char*, AutoManualMode> kPageDetectionModeMap[] = {
      {"auto", MODE_AUTO},
      {"manual", MODE_MANUAL},
      {"disabled", MODE_DISABLED},
  };
  ProjectEditApplier::SelectContentPatch patch;
  const bool ok = parseSelectContentMode(sc, scCtx, isDefaults, &patch.mode, error)
                  && parseMappedField(sc, scCtx, QStringLiteral("pageDetectionMode"), kPageDetectionModeMap,
                                      &patch.pageDetectionMode, error)
                  && parseOptionalSizeMM(sc, scCtx, QStringLiteral("pageRectSize"), &patch.pageRectSizeMM, error, false)
                  && parseOptionalBool(sc, scCtx, QStringLiteral("fineTuneCorners"), &patch.fineTuneCorners, error)
                  && parseOptionalDetectionOptions(sc, context, &patch.detectionOptions, error)
                  && parseOptionalNormalizedRect01(sc, scCtx, QStringLiteral("contentBox"), &patch.contentBoxRel, error)
                  && parseOptionalNormalizedRect01(sc, scCtx, QStringLiteral("pageRect"), &patch.pageRectRel, error)
                  && validateSelectContentPatch(patch, context, error);
  if (!ok) {
    return false;
  }
  out->selectContent = patch;
  return true;
}

bool parseMarginValue(const QJsonObject& mg,
                      const QString& context,
                      const QString& key,
                      std::optional<double>* dst,
                      QString* error) {
  if (!mg.contains(key)) {
    return true;
  }
  if (!mg[key].isDouble()) {
    *error = QStringLiteral("%1.margins.%2 must be a non-negative number.").arg(context, key);
    return false;
  }
  const double v = mg[key].toDouble();
  if (!std::isfinite(v) || (v < 0.0)) {
    *error = QStringLiteral("%1.margins.%2 must be >= 0.").arg(context, key);
    return false;
  }
  *dst = v;
  return true;
}

bool parseVerticalAlignment(const QJsonValue& val,
                            const QString& context,
                            std::optional<page_layout::Alignment::Vertical>* out,
                            QString* error) {
  const QString v = val.toString().trimmed().toLower();
  if (v == QLatin1String("top")) {
    *out = page_layout::Alignment::TOP;
    return true;
  }
  if (v == QLatin1String("vcenter") || v == QLatin1String("center")) {
    *out = page_layout::Alignment::VCENTER;
    return true;
  }
  if (v == QLatin1String("bottom")) {
    *out = page_layout::Alignment::BOTTOM;
    return true;
  }
  if (v == QLatin1String("auto")) {
    *out = page_layout::Alignment::VAUTO;
    return true;
  }
  if (v == QLatin1String("original")) {
    *out = page_layout::Alignment::VORIGINAL;
    return true;
  }
  *error = QStringLiteral("Invalid vertical alignment \"%1\" in %2.").arg(val.toString(), context);
  return false;
}

bool parseHorizontalAlignment(const QJsonValue& val,
                              const QString& context,
                              std::optional<page_layout::Alignment::Horizontal>* out,
                              QString* error) {
  const QString h = val.toString().trimmed().toLower();
  if (h == QLatin1String("left")) {
    *out = page_layout::Alignment::LEFT;
    return true;
  }
  if (h == QLatin1String("hcenter") || h == QLatin1String("center")) {
    *out = page_layout::Alignment::HCENTER;
    return true;
  }
  if (h == QLatin1String("right")) {
    *out = page_layout::Alignment::RIGHT;
    return true;
  }
  if (h == QLatin1String("auto")) {
    *out = page_layout::Alignment::HAUTO;
    return true;
  }
  if (h == QLatin1String("original")) {
    *out = page_layout::Alignment::HORIGINAL;
    return true;
  }
  *error = QStringLiteral("Invalid horizontal alignment \"%1\" in %2.").arg(val.toString(), context);
  return false;
}

bool parseAlignmentPatch(const QJsonValue& val,
                         const QString& context,
                         ProjectEditApplier::AlignmentPatch* out,
                         QString* error) {
  if (!val.isObject()) {
    *error = QStringLiteral("%1.margins.alignment must be an object.").arg(context);
    return false;
  }
  const QJsonObject al = val.toObject();
  if (!checkAllowedKeys(al, context + QStringLiteral(".margins.alignment"),
                        {QStringLiteral("vertical"), QStringLiteral("horizontal"), QStringLiteral("null"),
                         QStringLiteral("scaleToFit")},
                        error)) {
    return false;
  }
  ProjectEditApplier::AlignmentPatch ap;
  if (al.contains(QStringLiteral("vertical"))
      && !parseVerticalAlignment(al["vertical"], context, &ap.vertical, error)) {
    return false;
  }
  if (al.contains(QStringLiteral("horizontal"))
      && !parseHorizontalAlignment(al["horizontal"], context, &ap.horizontal, error)) {
    return false;
  }
  if (al.contains(QStringLiteral("null"))) {
    if (!al["null"].isBool()) {
      *error = QStringLiteral("%1.margins.alignment.null must be a boolean.").arg(context);
      return false;
    }
    ap.isNull = al["null"].toBool();
  }
  if (al.contains(QStringLiteral("scaleToFit"))) {
    if (!al["scaleToFit"].isBool()) {
      *error = QStringLiteral("%1.margins.alignment.scaleToFit must be a boolean.").arg(context);
      return false;
    }
    ap.scaleToFit = al["scaleToFit"].toBool();
  }
  *out = ap;
  return true;
}

bool parseMarginsPatch(const QJsonObject& obj,
                       const QString& context,
                       ProjectEditApplier::StepPatches* out,
                       QString* error) {
  if (!obj.contains(QStringLiteral("margins"))) {
    return true;
  }
  if (!obj["margins"].isObject()) {
    *error = QStringLiteral("%1.margins must be an object.").arg(context);
    return false;
  }
  const QJsonObject mg = obj["margins"].toObject();
  if (!checkAllowedKeys(mg, context + QStringLiteral(".margins"),
                        {QStringLiteral("top"), QStringLiteral("bottom"), QStringLiteral("left"),
                         QStringLiteral("right"), QStringLiteral("autoMargins"), QStringLiteral("alignment")},
                        error)) {
    return false;
  }
  ProjectEditApplier::MarginsPatch patch;
  if (!parseMarginValue(mg, context, QStringLiteral("top"), &patch.top, error)
      || !parseMarginValue(mg, context, QStringLiteral("bottom"), &patch.bottom, error)
      || !parseMarginValue(mg, context, QStringLiteral("left"), &patch.left, error)
      || !parseMarginValue(mg, context, QStringLiteral("right"), &patch.right, error)) {
    return false;
  }
  if (mg.contains(QStringLiteral("autoMargins"))) {
    if (!mg["autoMargins"].isBool()) {
      *error = QStringLiteral("%1.margins.autoMargins must be a boolean.").arg(context);
      return false;
    }
    patch.autoMargins = mg["autoMargins"].toBool();
  }
  if (mg.contains(QStringLiteral("alignment"))) {
    ProjectEditApplier::AlignmentPatch ap;
    if (!parseAlignmentPatch(mg["alignment"], context, &ap, error)) {
      return false;
    }
    patch.alignment = ap;
  }
  out->margins = patch;
  return true;
}

bool parseDpiAxisValue(const QJsonValue& val, const QString& fieldCtx, int* out, QString* error) {
  if (!val.isDouble()) {
    *error = QStringLiteral("%1 must be an integer >= 72.").arg(fieldCtx);
    return false;
  }
  const double raw = val.toDouble();
  if (!std::isfinite(raw) || (raw < 72.0) || (raw > static_cast<double>(std::numeric_limits<int>::max()))) {
    *error = QStringLiteral("%1 must be an integer >= 72.").arg(fieldCtx);
    return false;
  }
  const int dpi = static_cast<int>(std::lround(raw));
  if ((std::abs(raw - dpi) > 1e-6) || (dpi < 72)) {
    *error = QStringLiteral("%1 must be an integer >= 72.").arg(fieldCtx);
    return false;
  }
  *out = dpi;
  return true;
}

bool parseOutputDpiField(const QJsonObject& op,
                         const QString& context,
                         const QString& key,
                         std::optional<int>* dst,
                         QString* error) {
  if (!op.contains(key)) {
    return true;
  }
  int dpi = 0;
  if (!parseDpiAxisValue(op[key], QStringLiteral("%1.output.%2").arg(context, key), &dpi, error)) {
    return false;
  }
  *dst = dpi;
  return true;
}

bool parseOutputThreshold(const QJsonObject& op, const QString& context, std::optional<int>* dst, QString* error) {
  if (!op.contains(QStringLiteral("thresholdAdjustment"))) {
    return true;
  }
  if (!op["thresholdAdjustment"].isDouble()) {
    *error = QStringLiteral("%1.output.thresholdAdjustment must be an integer.").arg(context);
    return false;
  }
  const double raw = op["thresholdAdjustment"].toDouble();
  if (!std::isfinite(raw) || (raw < -50.0) || (raw > 50.0)) {
    *error = QStringLiteral("%1.output.thresholdAdjustment must be an integer in [-50, 50].").arg(context);
    return false;
  }
  const int adj = static_cast<int>(std::lround(raw));
  if ((std::abs(raw - adj) > 1e-6) || (adj < -50) || (adj > 50)) {
    *error = QStringLiteral("%1.output.thresholdAdjustment must be an integer in [-50, 50].").arg(context);
    return false;
  }
  *dst = adj;
  return true;
}

bool parseOutputBinarization(const QJsonObject& op,
                             const QString& context,
                             std::optional<output::BinarizationMethod>* dst,
                             QString* error) {
  if (!op.contains(QStringLiteral("binarizationMethod"))) {
    return true;
  }
  output::BinarizationMethod bm = output::T_OTSU;
  if (!op["binarizationMethod"].isString()
      || !output::Filter::parseBinarizationMethodName(op["binarizationMethod"].toString(), &bm)) {
    *error = QStringLiteral("Unknown binarizationMethod \"%1\" in %2.output.")
                 .arg(op["binarizationMethod"].toString(), context);
    return false;
  }
  *dst = bm;
  return true;
}

bool parseOutputColorAndFilling(const QJsonObject& op,
                                const QString& context,
                                output::Filter::PageSettingsPatch* patch,
                                QString* error) {
  const QString outCtx = context + QStringLiteral(".output");
  if (op.contains(QStringLiteral("colorMode"))) {
    output::ColorMode cm = output::BLACK_AND_WHITE;
    if (!parseColorMode(op["colorMode"], outCtx + QStringLiteral(".colorMode"), &cm, error)) {
      return false;
    }
    patch->colorMode = cm;
  }
  static constexpr std::pair<const char*, output::FillingColor> kFillingColorMap[] = {
      {"background", output::FILL_BACKGROUND},
      {"white", output::FILL_WHITE},
      {"black", output::FILL_BLACK},
  };
  return parseOutputBinarization(op, context, &patch->binarizationMethod, error)
         && parseOutputThreshold(op, context, &patch->thresholdAdjustment, error)
         && parseOptionalBool(op, outCtx, QStringLiteral("fillOffcut"), &patch->fillOffcut, error)
         && parseOptionalBool(op, outCtx, QStringLiteral("fillOutsidePageBox"), &patch->fillOutsidePageBox, error)
         && parseOptionalBool(op, outCtx, QStringLiteral("fillMargins"), &patch->fillMargins, error)
         && parseMappedField(op, outCtx, QStringLiteral("fillingColor"), kFillingColorMap, &patch->fillingColor, error)
         && parseOptionalBool(op, outCtx, QStringLiteral("normalizeIlluminationBW"), &patch->normalizeIlluminationBW,
                              error)
         && parseOptionalBool(op, outCtx, QStringLiteral("normalizeIlluminationColor"),
                              &patch->normalizeIlluminationColor, error)
         && parseOptionalBool(op, outCtx, QStringLiteral("grayscaleOutput"), &patch->grayscaleOutput, error);
}

bool parseOutputDewarpingAndDepth(const QJsonObject& op,
                                  const QString& context,
                                  output::Filter::PageSettingsPatch* patch,
                                  QString* error) {
  const QString outCtx = context + QStringLiteral(".output");
  const QString dewarpKey
      = op.contains(QStringLiteral("dewarping")) ? QStringLiteral("dewarping") : QStringLiteral("dewarpingMode");
  if (op.contains(dewarpKey)) {
    output::DewarpingMode dm = output::OFF;
    if (!parseDewarpingMode(op[dewarpKey], outCtx + QLatin1Char('.') + dewarpKey, &dm, error)) {
      return false;
    }
    patch->dewarpingMode = dm;
  }
  return parseOptionalBool(op, outCtx, QStringLiteral("dewarpingPostDeskew"), &patch->dewarpingPostDeskew, error)
         && parseOptionalBool(op, outCtx, QStringLiteral("dewarpingEvenOutLetterWidths"),
                              &patch->dewarpingEvenOutLetterWidths, error)
         && parseOptionalDoubleInRange(op, outCtx, QStringLiteral("depthPerception"),
                                       output::DepthPerception::minValue(), output::DepthPerception::maxValue(),
                                       &patch->depthPerception, error);
}

bool parsePictureShapePatch(const QJsonObject& op,
                            const QString& outCtx,
                            std::optional<output::Filter::PictureShapePatch>* out,
                            QString* error) {
  if (!op.contains(QStringLiteral("pictureShape"))) {
    return true;
  }
  const QString ctx = outCtx + QStringLiteral(".pictureShape");
  if (!op["pictureShape"].isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(ctx);
    return false;
  }
  const QJsonObject psObj = op["pictureShape"].toObject();
  if (!checkAllowedKeys(
          psObj, ctx,
          {QStringLiteral("shape"), QStringLiteral("sensitivity"), QStringLiteral("higherSearchSensitivity")}, error)) {
    return false;
  }
  static constexpr std::pair<const char*, output::PictureShape> kShapeMap[] = {
      {"off", output::OFF_SHAPE},
      {"free", output::FREE_SHAPE},
      {"rectangular", output::RECTANGULAR_SHAPE},
  };
  output::Filter::PictureShapePatch patch;
  const bool ok
      = parseMappedField(psObj, ctx, QStringLiteral("shape"), kShapeMap, &patch.shape, error)
        && parseOptionalIntInRange(psObj, ctx, QStringLiteral("sensitivity"), 0, 100, &patch.sensitivity, error)
        && parseOptionalBool(psObj, ctx, QStringLiteral("higherSearchSensitivity"), &patch.higherSearchSensitivity,
                             error);
  if (!ok) {
    return false;
  }
  *out = patch;
  return true;
}

bool parseSplittingPatch(const QJsonObject& op,
                         const QString& outCtx,
                         std::optional<output::Filter::SplittingPatch>* out,
                         QString* error) {
  if (!op.contains(QStringLiteral("splitting"))) {
    return true;
  }
  const QString ctx = outCtx + QStringLiteral(".splitting");
  if (!op["splitting"].isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(ctx);
    return false;
  }
  const QJsonObject spObj = op["splitting"].toObject();
  if (!checkAllowedKeys(spObj, ctx,
                        {QStringLiteral("splitOutput"), QStringLiteral("mode"), QStringLiteral("originalBackground")},
                        error)) {
    return false;
  }
  static constexpr std::pair<const char*, output::SplittingMode> kSplittingModeMap[] = {
      {"bw", output::BLACK_AND_WHITE_FOREGROUND},
      {"color", output::COLOR_FOREGROUND},
  };
  output::Filter::SplittingPatch patch;
  const bool ok
      = parseOptionalBool(spObj, ctx, QStringLiteral("splitOutput"), &patch.splitOutput, error)
        && parseMappedField(spObj, ctx, QStringLiteral("mode"), kSplittingModeMap, &patch.mode, error)
        && parseOptionalBool(spObj, ctx, QStringLiteral("originalBackground"), &patch.originalBackground, error);
  if (!ok) {
    return false;
  }
  *out = patch;
  return true;
}

bool parsePhotoAdjustmentsPatch(const QJsonObject& op,
                                const QString& outCtx,
                                std::optional<output::Filter::PhotoAdjustmentsPatch>* out,
                                QString* error) {
  if (!op.contains(QStringLiteral("photoAdjustments"))) {
    return true;
  }
  const QString ctx = outCtx + QStringLiteral(".photoAdjustments");
  if (!op["photoAdjustments"].isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(ctx);
    return false;
  }
  const QJsonObject paObj = op["photoAdjustments"].toObject();
  if (!checkAllowedKeys(paObj, ctx,
                        {QStringLiteral("temperature"), QStringLiteral("tint"), QStringLiteral("exposure"),
                         QStringLiteral("contrast"), QStringLiteral("highlights"), QStringLiteral("shadows"),
                         QStringLiteral("whites"), QStringLiteral("blacks"), QStringLiteral("keepWhite")},
                        error)) {
    return false;
  }
  output::Filter::PhotoAdjustmentsPatch patch;
  const std::pair<const char*, std::optional<int>*> intFields[] = {
      {"temperature", &patch.temperature}, {"tint", &patch.tint},       {"contrast", &patch.contrast},
      {"highlights", &patch.highlights},   {"shadows", &patch.shadows}, {"whites", &patch.whites},
      {"blacks", &patch.blacks},
  };
  for (const auto& f : intFields) {
    if (!parseOptionalIntInRange(paObj, ctx, QLatin1String(f.first), output::PhotoAdjustments::MIN_VALUE,
                                 output::PhotoAdjustments::MAX_VALUE, f.second, error)) {
      return false;
    }
  }
  if (!parseOptionalDoubleInRange(paObj, ctx, QStringLiteral("exposure"), output::PhotoAdjustments::MIN_EXPOSURE,
                                  output::PhotoAdjustments::MAX_EXPOSURE, &patch.exposure, error)
      || !parseOptionalBool(paObj, ctx, QStringLiteral("keepWhite"), &patch.keepWhite, error)) {
    return false;
  }
  *out = patch;
  return true;
}

bool parseWienerPatch(const QJsonObject& op,
                      const QString& outCtx,
                      std::optional<output::Filter::WienerPatch>* out,
                      QString* error) {
  QJsonObject obj;
  QString ctx;
  bool present = false;
  if (!extractAllowedSubObject(op, outCtx, QStringLiteral("wiener"),
                               {QStringLiteral("coef"), QStringLiteral("windowSize")}, &obj, &ctx, &present, error)) {
    return false;
  }
  if (!present) {
    return true;
  }
  output::Filter::WienerPatch patch;
  if (!parseOptionalDoubleInRange(obj, ctx, QStringLiteral("coef"), 0.0, 1.0, &patch.coef, error)
      || !parseOptionalIntInRange(obj, ctx, QStringLiteral("windowSize"), 3, 99, &patch.windowSize, error)) {
    return false;
  }
  *out = patch;
  return true;
}

bool parseSubtractBackgroundPatch(const QJsonObject& op,
                                  const QString& outCtx,
                                  std::optional<output::Filter::SubtractBackgroundPatch>* out,
                                  QString* error) {
  QJsonObject obj;
  QString ctx;
  bool present = false;
  if (!extractAllowedSubObject(op, outCtx, QStringLiteral("subtractBackground"),
                               {QStringLiteral("coef"), QStringLiteral("radius"), QStringLiteral("white")}, &obj, &ctx,
                               &present, error)) {
    return false;
  }
  if (!present) {
    return true;
  }
  output::Filter::SubtractBackgroundPatch patch;
  if (!parseOptionalDoubleInRange(obj, ctx, QStringLiteral("coef"), 0.0, 1.0, &patch.coef, error)
      || !parseOptionalIntInRange(obj, ctx, QStringLiteral("radius"), 1, 300, &patch.radius, error)
      || !parseOptionalBool(obj, ctx, QStringLiteral("white"), &patch.white, error)) {
    return false;
  }
  *out = patch;
  return true;
}

bool parseChromaDenoisePatch(const QJsonObject& op,
                             const QString& outCtx,
                             std::optional<output::Filter::ChromaDenoisePatch>* out,
                             QString* error) {
  QJsonObject obj;
  QString ctx;
  bool present = false;
  if (!extractAllowedSubObject(op, outCtx, QStringLiteral("chromaDenoise"),
                               {QStringLiteral("enabled"), QStringLiteral("radius"), QStringLiteral("grayLimit")}, &obj,
                               &ctx, &present, error)) {
    return false;
  }
  if (!present) {
    return true;
  }
  output::Filter::ChromaDenoisePatch patch;
  if (!parseOptionalBool(obj, ctx, QStringLiteral("enabled"), &patch.enabled, error)
      || !parseOptionalIntInRange(obj, ctx, QStringLiteral("radius"), 1, 10, &patch.radius, error)
      || !parseOptionalIntInRange(obj, ctx, QStringLiteral("grayLimit"), 0, 255, &patch.grayLimit, error)) {
    return false;
  }
  *out = patch;
  return true;
}

bool parseKnnPatch(const QJsonObject& op,
                   const QString& outCtx,
                   std::optional<output::Filter::KnnPatch>* out,
                   QString* error) {
  QJsonObject obj;
  QString ctx;
  bool present = false;
  if (!extractAllowedSubObject(op, outCtx, QStringLiteral("knn"), {QStringLiteral("coef"), QStringLiteral("radius")},
                               &obj, &ctx, &present, error)) {
    return false;
  }
  if (!present) {
    return true;
  }
  output::Filter::KnnPatch patch;
  if (!parseOptionalKnnCoef(obj, ctx, QStringLiteral("coef"), &patch.coef, error)
      || !parseOptionalIntInRange(obj, ctx, QStringLiteral("radius"), 1, 20, &patch.radius, error)) {
    return false;
  }
  *out = patch;
  return true;
}

bool parseSharpenPatch(const QJsonObject& op,
                       const QString& outCtx,
                       std::optional<output::Filter::SharpenPatch>* out,
                       QString* error) {
  QJsonObject obj;
  QString ctx;
  bool present = false;
  if (!extractAllowedSubObject(op, outCtx, QStringLiteral("sharpen"),
                               {QStringLiteral("coef"), QStringLiteral("radius")}, &obj, &ctx, &present, error)) {
    return false;
  }
  if (!present) {
    return true;
  }
  output::Filter::SharpenPatch patch;
  if (!parseOptionalDoubleInRange(obj, ctx, QStringLiteral("coef"), 0.0, 3.0, &patch.coef, error)
      || !parseOptionalIntInRange(obj, ctx, QStringLiteral("radius"), 1, 10, &patch.radius, error)) {
    return false;
  }
  *out = patch;
  return true;
}

bool parsePosterizationPatch(const QJsonObject& op,
                             const QString& outCtx,
                             std::optional<output::Filter::PosterizationPatch>* out,
                             QString* error) {
  QJsonObject obj;
  QString ctx;
  bool present = false;
  if (!extractAllowedSubObject(op, outCtx, QStringLiteral("posterization"),
                               {QStringLiteral("enabled"), QStringLiteral("level"),
                                QStringLiteral("normalizationEnabled"), QStringLiteral("forceBlackAndWhite")},
                               &obj, &ctx, &present, error)) {
    return false;
  }
  if (!present) {
    return true;
  }
  output::Filter::PosterizationPatch patch;
  if (!parseOptionalBool(obj, ctx, QStringLiteral("enabled"), &patch.enabled, error)
      || !parseOptionalIntInRange(obj, ctx, QStringLiteral("level"), 2, 255, &patch.level, error)
      || !parseOptionalBool(obj, ctx, QStringLiteral("normalizationEnabled"), &patch.normalizationEnabled, error)
      || !parseOptionalBool(obj, ctx, QStringLiteral("forceBlackAndWhite"), &patch.forceBlackAndWhite, error)) {
    return false;
  }
  *out = patch;
  return true;
}

bool parseColorSegmenterPatch(const QJsonObject& op,
                              const QString& outCtx,
                              std::optional<output::Filter::ColorSegmenterPatch>* out,
                              QString* error) {
  QJsonObject obj;
  QString ctx;
  bool present = false;
  if (!extractAllowedSubObject(
          op, outCtx, QStringLiteral("colorSegmenter"),
          {QStringLiteral("enabled"), QStringLiteral("noiseReduction"), QStringLiteral("redThresholdAdjustment"),
           QStringLiteral("greenThresholdAdjustment"), QStringLiteral("blueThresholdAdjustment"),
           QStringLiteral("posterize"), QStringLiteral("kmeans"), QStringLiteral("kmeansColors"),
           QStringLiteral("kmeansBlackFixed")},
          &obj, &ctx, &present, error)) {
    return false;
  }
  if (!present) {
    return true;
  }
  output::Filter::ColorSegmenterPatch patch;
  const bool ok
      = parseOptionalBool(obj, ctx, QStringLiteral("enabled"), &patch.enabled, error)
        && parseOptionalIntInRange(obj, ctx, QStringLiteral("noiseReduction"), 0, 999, &patch.noiseReduction, error)
        && parseOptionalIntInRange(obj, ctx, QStringLiteral("redThresholdAdjustment"), -99, 99,
                                   &patch.redThresholdAdjustment, error)
        && parseOptionalIntInRange(obj, ctx, QStringLiteral("greenThresholdAdjustment"), -99, 99,
                                   &patch.greenThresholdAdjustment, error)
        && parseOptionalIntInRange(obj, ctx, QStringLiteral("blueThresholdAdjustment"), -99, 99,
                                   &patch.blueThresholdAdjustment, error)
        && parseOptionalBool(obj, ctx, QStringLiteral("posterize"), &patch.posterize, error)
        && parseOptionalBool(obj, ctx, QStringLiteral("kmeans"), &patch.kmeans, error)
        && parseOptionalIntInRange(obj, ctx, QStringLiteral("kmeansColors"),
                                   output::BlackWhiteOptions::ColorSegmenterOptions::MIN_KMEANS_COLORS,
                                   output::BlackWhiteOptions::ColorSegmenterOptions::MAX_KMEANS_COLORS,
                                   &patch.kmeansColors, error)
        && parseOptionalBool(obj, ctx, QStringLiteral("kmeansBlackFixed"), &patch.kmeansBlackFixed, error);
  if (!ok) {
    return false;
  }
  *out = patch;
  return true;
}

bool parseColorCommonDetailPatches(const QJsonObject& op,
                                   const QString& outCtx,
                                   output::Filter::PageSettingsPatch* patch,
                                   QString* error) {
  return parseWienerPatch(op, outCtx, &patch->wiener, error)
         && parseSubtractBackgroundPatch(op, outCtx, &patch->subtractBackground, error)
         && parseChromaDenoisePatch(op, outCtx, &patch->chromaDenoise, error)
         && parseKnnPatch(op, outCtx, &patch->knn, error) && parseSharpenPatch(op, outCtx, &patch->sharpen, error)
         && parsePosterizationPatch(op, outCtx, &patch->posterization, error);
}

bool parseBlackWhiteDetailFields(const QJsonObject& op,
                                 const QString& outCtx,
                                 output::Filter::PageSettingsPatch* patch,
                                 QString* error) {
  return parseOptionalBool(op, outCtx, QStringLiteral("savitzkyGolaySmoothing"), &patch->savitzkyGolaySmoothing, error)
         && parseOptionalBool(op, outCtx, QStringLiteral("morphologicalSmoothing"), &patch->morphologicalSmoothing,
                              error)
         && parseOptionalDoubleInRange(op, outCtx, QStringLiteral("methodCoef"), -1000.0, 1000.0, &patch->methodCoef,
                                       error)
         && parseOptionalIntAtLeast(op, outCtx, QStringLiteral("methodWindowSize"),
                                    output::BlackWhiteOptions::MIN_WINDOW_SIZE, &patch->methodWindowSize, error)
         && parseOptionalIntInRange(op, outCtx, QStringLiteral("lowerBound"), 0, 255, &patch->lowerBound, error)
         && parseOptionalIntInRange(op, outCtx, QStringLiteral("upperBound"), 0, 255, &patch->upperBound, error)
         && parseOptionalDoubleInRange(op, outCtx, QStringLiteral("coloredDimming"),
                                       output::BlackWhiteOptions::MIN_COLORED_DIMMING,
                                       output::BlackWhiteOptions::MAX_COLORED_DIMMING, &patch->coloredDimming, error)
         && parseColorSegmenterPatch(op, outCtx, &patch->colorSegmenter, error);
}

bool parseOutputPatch(const QJsonObject& obj,
                      const QString& context,
                      const bool isDefaults,
                      ProjectEditApplier::StepPatches* out,
                      QString* error) {
  if (!obj.contains(QStringLiteral("output"))) {
    return true;
  }
  const QString outCtx = context + QStringLiteral(".output");
  if (!obj["output"].isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(outCtx);
    return false;
  }
  const QJsonObject op = obj["output"].toObject();
  std::set<QString> allowed = {
      QStringLiteral("dpi"),
      QStringLiteral("dpiY"),
      QStringLiteral("colorMode"),
      QStringLiteral("binarizationMethod"),
      QStringLiteral("thresholdAdjustment"),
      QStringLiteral("despeckle"),
      QStringLiteral("despeckleLevel"),
      QStringLiteral("dewarping"),
      QStringLiteral("dewarpingMode"),
      QStringLiteral("fillOffcut"),
      QStringLiteral("fillOutsidePageBox"),
      QStringLiteral("fillMargins"),
      QStringLiteral("fillingColor"),
      QStringLiteral("normalizeIlluminationBW"),
      QStringLiteral("normalizeIlluminationColor"),
      QStringLiteral("grayscaleOutput"),
      QStringLiteral("dewarpingPostDeskew"),
      QStringLiteral("dewarpingEvenOutLetterWidths"),
      QStringLiteral("depthPerception"),
      QStringLiteral("pictureShape"),
      QStringLiteral("splitting"),
      QStringLiteral("photoAdjustments"),
      QStringLiteral("wiener"),
      QStringLiteral("subtractBackground"),
      QStringLiteral("chromaDenoise"),
      QStringLiteral("knn"),
      QStringLiteral("sharpen"),
      QStringLiteral("posterization"),
      QStringLiteral("savitzkyGolaySmoothing"),
      QStringLiteral("morphologicalSmoothing"),
      QStringLiteral("methodCoef"),
      QStringLiteral("methodWindowSize"),
      QStringLiteral("lowerBound"),
      QStringLiteral("upperBound"),
      QStringLiteral("coloredDimming"),
      QStringLiteral("colorSegmenter"),
  };
  if (!isDefaults) {
    allowed.insert(QStringLiteral("blackOnWhite"));
  }
  if (!checkAllowedKeys(op, outCtx, allowed, error)) {
    return false;
  }
  if (op.contains(QStringLiteral("despeckle")) && op.contains(QStringLiteral("despeckleLevel"))) {
    *error = QStringLiteral("%1: use either despeckle or despeckleLevel, not both.").arg(outCtx);
    return false;
  }
  if (op.contains(QStringLiteral("dewarping")) && op.contains(QStringLiteral("dewarpingMode"))) {
    *error = QStringLiteral("%1: use either dewarping or dewarpingMode, not both.").arg(outCtx);
    return false;
  }
  output::Filter::PageSettingsPatch patch;
  if (!parseOutputDpiField(op, context, QStringLiteral("dpi"), &patch.dpi, error)
      || !parseOutputDpiField(op, context, QStringLiteral("dpiY"), &patch.dpiY, error)) {
    return false;
  }
  const QString despeckleKey
      = op.contains(QStringLiteral("despeckle")) ? QStringLiteral("despeckle") : QStringLiteral("despeckleLevel");
  if (op.contains(despeckleKey)) {
    double level = 0.0;
    if (!parseDespeckle(op[despeckleKey], outCtx + QLatin1Char('.') + despeckleKey, &level, error)) {
      return false;
    }
    patch.despeckleLevel = level;
  }
  if (!parseOutputColorAndFilling(op, context, &patch, error)
      || !parseOutputDewarpingAndDepth(op, context, &patch, error)
      || !parseOptionalBool(op, outCtx, QStringLiteral("blackOnWhite"), &patch.blackOnWhite, error)
      || !parsePictureShapePatch(op, outCtx, &patch.pictureShape, error)
      || !parseSplittingPatch(op, outCtx, &patch.splitting, error)
      || !parsePhotoAdjustmentsPatch(op, outCtx, &patch.photoAdjustments, error)
      || !parseColorCommonDetailPatches(op, outCtx, &patch, error)
      || !parseBlackWhiteDetailFields(op, outCtx, &patch, error)) {
    return false;
  }
  out->output = patch;
  return true;
}

bool parseStepPatches(const QJsonObject& obj,
                      const QString& context,
                      const bool isDefaults,
                      ProjectEditApplier::StepPatches* out,
                      QString* error) {
  std::set<QString> allowed = {QStringLiteral("deskew"), QStringLiteral("selectContent"), QStringLiteral("margins"),
                               QStringLiteral("output")};
  if (isDefaults) {
    allowed.insert(QStringLiteral("fixOrientation"));
    allowed.insert(QStringLiteral("pageSplit"));
  } else {
    allowed.insert(QStringLiteral("pages"));
    if (obj.contains(QStringLiteral("fixOrientation"))) {
      *error = QStringLiteral("%1: fixOrientation is an image-level setting; use imageEdits instead of edits.")
                   .arg(context);
      return false;
    }
    if (obj.contains(QStringLiteral("pageSplit"))) {
      *error = QStringLiteral("%1: pageSplit is an image-level setting; use imageEdits instead of edits.").arg(context);
      return false;
    }
  }
  if (!checkAllowedKeys(obj, context, allowed, error)) {
    return false;
  }
  if (isDefaults
      && (!parseFixOrientationPatch(obj, context, true, &out->fixOrientation, error)
          || !parsePageSplitPatch(obj, context, true, &out->pageSplit, error))) {
    return false;
  }
  return parseDeskewPatch(obj, context, isDefaults, out, error)
         && parseSelectContentPatch(obj, context, isDefaults, out, error) && parseMarginsPatch(obj, context, out, error)
         && parseOutputPatch(obj, context, isDefaults, out, error);
}

bool isWindowsDrivePrefixColon(const QString& part, const qsizetype colonPos) {
  return (colonPos == 1) && part[0].isLetter()
         && ((part.size() <= 2) || (part[2] == QLatin1Char('/')) || (part[2] == QLatin1Char('\\')));
}

bool validateImageSpecToken(const QString& part, const QString& ctx, QString* error) {
  static const QRegularExpression indexRe(QStringLiteral("^(\\d+)(?:-(\\d+))?$"));
  const QRegularExpressionMatch idxMatch = indexRe.match(part);
  if (idxMatch.hasMatch()) {
    bool okStart = false;
    const int start = idxMatch.captured(1).toInt(&okStart);
    int end = start;
    bool okEnd = true;
    if (!idxMatch.captured(2).isEmpty()) {
      end = idxMatch.captured(2).toInt(&okEnd);
    }
    if (!okStart || !okEnd || (start < 1) || (end < start)) {
      *error = QStringLiteral("Invalid image range \"%1\" in %2.").arg(part, ctx);
      return false;
    }
    return true;
  }
  const qsizetype lastColon = part.lastIndexOf(QLatin1Char(':'));
  if ((lastColon >= 1) && !isWindowsDrivePrefixColon(part, lastColon)) {
    const QString suffix = part.mid(lastColon + 1).toLower();
    if ((suffix == QLatin1String("l")) || (suffix == QLatin1String("left")) || (suffix == QLatin1String("r"))
        || (suffix == QLatin1String("right"))) {
      *error
          = QStringLiteral("Side suffix \"%1\" in %2 is not allowed; imageEdits target whole images.").arg(part, ctx);
      return false;
    }
    *error = QStringLiteral("Invalid colon suffix \"%1\" in %2.").arg(part, ctx);
    return false;
  }
  if (part.startsWith(QLatin1Char('-'))) {
    *error = QStringLiteral("Invalid entry \"%1\" in %2.").arg(part, ctx);
    return false;
  }
  return true;
}

bool validateImageSpecString(const QString& spec, const QString& ctx, QString* error) {
  const QString trimmed = spec.trimmed();
  if (trimmed.isEmpty()) {
    *error = QStringLiteral("%1.images spec string must not be empty.").arg(ctx);
    return false;
  }
  static const QRegularExpression sep(QStringLiteral("[,;]"));
  const QStringList parts = trimmed.split(sep);
  for (const QString& rawPart : parts) {
    const QString part = rawPart.trimmed();
    if (part.isEmpty()) {
      *error = QStringLiteral("Empty entry in %1.images: %2").arg(ctx, spec);
      return false;
    }
    if (!validateImageSpecToken(part, ctx, error)) {
      return false;
    }
  }
  return true;
}

bool parseImageFileTargetObject(const QJsonValue& item,
                                const QString& itemCtx,
                                ProjectEditApplier::ImageSelector::FileTarget* out,
                                QString* error) {
  if (!item.isObject()) {
    *error = QStringLiteral("%1 must be an object {file, page?}.").arg(itemCtx);
    return false;
  }
  const QJsonObject obj = item.toObject();
  if (!checkAllowedKeys(obj, itemCtx, {QStringLiteral("file"), QStringLiteral("page")}, error)) {
    return false;
  }
  if (!obj.contains(QStringLiteral("file")) || !obj["file"].isString() || obj["file"].toString().trimmed().isEmpty()) {
    *error = QStringLiteral("%1 requires a non-empty \"file\" string.").arg(itemCtx);
    return false;
  }
  out->file = obj["file"].toString().trimmed();
  if (obj.contains(QStringLiteral("page"))) {
    if (!obj["page"].isDouble()) {
      *error = QStringLiteral("%1.page must be an integer >= 1.").arg(itemCtx);
      return false;
    }
    const double raw = obj["page"].toDouble();
    if (!std::isfinite(raw) || (raw < 1.0) || (raw > static_cast<double>(std::numeric_limits<int>::max()))) {
      *error = QStringLiteral("%1.page must be an integer >= 1.").arg(itemCtx);
      return false;
    }
    const int page = static_cast<int>(std::lround(raw));
    if ((std::abs(raw - page) > 1e-6) || (page < 1)) {
      *error = QStringLiteral("%1.page must be an integer >= 1.").arg(itemCtx);
      return false;
    }
    out->page = page;
  }
  return true;
}

bool parseImageSelector(const QJsonValue& val,
                        const QString& ctx,
                        ProjectEditApplier::ImageSelector* out,
                        QString* error) {
  if (val.isString()) {
    const QString s = val.toString().trimmed();
    if (s.compare(QStringLiteral("all"), Qt::CaseInsensitive) == 0) {
      out->kind = ProjectEditApplier::ImageSelector::ALL;
      return true;
    }
    if (!validateImageSpecString(s, ctx, error)) {
      return false;
    }
    out->kind = ProjectEditApplier::ImageSelector::SPEC_STRING;
    out->specString = s;
    return true;
  }
  if (val.isArray()) {
    const QJsonArray arr = val.toArray();
    if (arr.isEmpty()) {
      *error = QStringLiteral("%1.images array must not be empty.").arg(ctx);
      return false;
    }
    out->kind = ProjectEditApplier::ImageSelector::FILE_OBJECT_LIST;
    for (int i = 0; i < arr.size(); ++i) {
      const QString itemCtx = QStringLiteral("%1.images[%2]").arg(ctx).arg(i);
      ProjectEditApplier::ImageSelector::FileTarget ft;
      if (!parseImageFileTargetObject(arr[i], itemCtx, &ft, error)) {
        return false;
      }
      out->fileTargets.push_back(std::move(ft));
    }
    return true;
  }
  *error = QStringLiteral("%1.images must be \"all\", an image spec string, or an array of {file, page?}.").arg(ctx);
  return false;
}

bool parseFileTargetObject(const QJsonValue& item,
                           const QString& itemCtx,
                           ProjectEditApplier::PageSelector::FileTarget* out,
                           QString* error) {
  if (!item.isObject()) {
    *error = QStringLiteral("%1 must be an object {file, side?}.").arg(itemCtx);
    return false;
  }
  const QJsonObject obj = item.toObject();
  if (!checkAllowedKeys(obj, itemCtx, {QStringLiteral("file"), QStringLiteral("side")}, error)) {
    return false;
  }
  if (!obj.contains(QStringLiteral("file")) || !obj["file"].isString() || obj["file"].toString().trimmed().isEmpty()) {
    *error = QStringLiteral("%1 requires a non-empty \"file\" string.").arg(itemCtx);
    return false;
  }
  out->file = obj["file"].toString().trimmed();
  if (obj.contains(QStringLiteral("side"))) {
    if (!obj["side"].isString()) {
      *error = QStringLiteral("%1.side must be \"left\" or \"right\".").arg(itemCtx);
      return false;
    }
    const QString side = obj["side"].toString().trimmed().toLower();
    if ((side == QLatin1String("left")) || (side == QLatin1String("l"))) {
      out->side = PageId::LEFT_PAGE;
    } else if ((side == QLatin1String("right")) || (side == QLatin1String("r"))) {
      out->side = PageId::RIGHT_PAGE;
    } else {
      *error = QStringLiteral("Invalid side \"%1\" in %2 (expected \"left\" or \"right\").")
                   .arg(obj["side"].toString(), itemCtx);
      return false;
    }
  }
  return true;
}

bool parsePageSelector(const QJsonValue& val,
                       const QString& ctx,
                       ProjectEditApplier::PageSelector* out,
                       QString* error) {
  if (val.isString()) {
    const QString s = val.toString().trimmed();
    if (s.compare(QStringLiteral("all"), Qt::CaseInsensitive) == 0) {
      out->kind = ProjectEditApplier::PageSelector::ALL;
      return true;
    }
    QString specErr;
    if (!page_spec::validate(s, &specErr)) {
      *error = QStringLiteral("Invalid pages selector in %1: %2").arg(ctx, specErr);
      return false;
    }
    out->kind = ProjectEditApplier::PageSelector::SPEC_STRING;
    out->specString = s;
    return true;
  }
  if (val.isArray()) {
    const QJsonArray arr = val.toArray();
    if (arr.isEmpty()) {
      *error = QStringLiteral("%1.pages array must not be empty.").arg(ctx);
      return false;
    }
    out->kind = ProjectEditApplier::PageSelector::FILE_OBJECT_LIST;
    for (int i = 0; i < arr.size(); ++i) {
      const QString itemCtx = QStringLiteral("%1.pages[%2]").arg(ctx).arg(i);
      ProjectEditApplier::PageSelector::FileTarget ft;
      if (!parseFileTargetObject(arr[i], itemCtx, &ft, error)) {
        return false;
      }
      out->fileTargets.push_back(std::move(ft));
    }
    return true;
  }
  *error = QStringLiteral("%1.pages must be \"all\", a page spec string, or an array of {file, side?}.").arg(ctx);
  return false;
}

bool resolveSpecStringSelector(const QString& specString,
                               const PageSequence& allPages,
                               const QString& ctx,
                               std::set<PageId>* matched,
                               QString* error) {
  QString specErr;
  if (!page_spec::resolve(specString, allPages, matched, &specErr)) {
    *error = QStringLiteral("%1: %2").arg(ctx, specErr);
    return false;
  }
  return true;
}

bool matchSingleFileTarget(const ProjectEditApplier::PageSelector::FileTarget& ft,
                           const PageSequence& allPages,
                           std::set<PageId>* matched) {
  if (ft.file.contains(QChar(0))) {
    return false;
  }
  const bool hasSep = ft.file.contains(QLatin1Char('/')) || ft.file.contains(QLatin1Char('\\'));
  const QString cleanedPattern = hasSep ? QDir::cleanPath(QFileInfo(ft.file).absoluteFilePath()) : ft.file;
  bool anyForTarget = false;
  for (const PageInfo& page : allPages) {
    const QFileInfo info(page.imageId().filePath());
    const QString candidate = hasSep ? QDir::cleanPath(info.absoluteFilePath()) : info.fileName();
    if (!page_spec::pathsEqualForMatch(candidate, cleanedPattern)) {
      continue;
    }
    if (ft.side && (page.id().subPage() != *ft.side)) {
      continue;
    }
    matched->insert(page.id());
    anyForTarget = true;
  }
  return anyForTarget;
}

bool resolveFileTargetsSelector(const std::vector<ProjectEditApplier::PageSelector::FileTarget>& fileTargets,
                                const PageSequence& allPages,
                                const QString& ctx,
                                std::set<PageId>* matched,
                                QString* error) {
  for (const ProjectEditApplier::PageSelector::FileTarget& ft : fileTargets) {
    if (!matchSingleFileTarget(ft, allPages, matched)) {
      *error = QStringLiteral("%1: no page matches file \"%2\".").arg(ctx, ft.file);
      return false;
    }
  }
  return true;
}

bool resolveEditPages(const ProjectEditApplier::PageSelector& selector,
                      const PageSequence& allPages,
                      const QString& ctx,
                      std::vector<PageId>* outPages,
                      QString* error) {
  std::set<PageId> matched;
  if (selector.kind == ProjectEditApplier::PageSelector::ALL) {
    for (const PageInfo& p : allPages) {
      matched.insert(p.id());
    }
  } else if (selector.kind == ProjectEditApplier::PageSelector::SPEC_STRING) {
    if (!resolveSpecStringSelector(selector.specString, allPages, ctx, &matched, error)) {
      return false;
    }
  } else {
    if (!resolveFileTargetsSelector(selector.fileTargets, allPages, ctx, &matched, error)) {
      return false;
    }
  }
  for (const PageInfo& p : allPages) {
    if (matched.count(p.id()) != 0) {
      outPages->push_back(p.id());
    }
  }
  return true;
}

bool resolveImageSpecToken(const QString& part,
                           const PageSequence& allImages,
                           const QString& ctx,
                           std::set<ImageId>* matched,
                           QString* error) {
  static const QRegularExpression indexRe(QStringLiteral("^(\\d+)(?:-(\\d+))?$"));
  const QRegularExpressionMatch idxMatch = indexRe.match(part);
  if (idxMatch.hasMatch()) {
    const int start = idxMatch.captured(1).toInt();
    const int end = idxMatch.captured(2).isEmpty() ? start : idxMatch.captured(2).toInt();
    const int count = static_cast<int>(allImages.numPages());
    if (end > count) {
      *error
          = QStringLiteral("%1: image index out of range \"%2\" (project has %3 image(s)).").arg(ctx, part).arg(count);
      return false;
    }
    for (int idx = start; idx <= end; ++idx) {
      matched->insert(allImages.pageAt(static_cast<size_t>(idx - 1)).imageId());
    }
    return true;
  }

  if (part.contains(QChar(0))) {
    *error = QStringLiteral("%1: no image in the project matches \"%2\".").arg(ctx, part);
    return false;
  }
  const bool hasSep = part.contains(QLatin1Char('/')) || part.contains(QLatin1Char('\\'));
  const QString cleanedPattern = hasSep ? QDir::cleanPath(QFileInfo(part).absoluteFilePath()) : part;
  bool anyMatched = false;
  for (const PageInfo& img : allImages) {
    const QFileInfo info(img.imageId().filePath());
    const QString candidate = hasSep ? QDir::cleanPath(info.absoluteFilePath()) : info.fileName();
    if (page_spec::pathsEqualForMatch(candidate, cleanedPattern)) {
      matched->insert(img.imageId());
      anyMatched = true;
    }
  }
  if (!anyMatched) {
    *error = QStringLiteral("%1: no image in the project matches \"%2\".").arg(ctx, part);
    return false;
  }
  return true;
}

bool matchSingleImageFileTarget(const ProjectEditApplier::ImageSelector::FileTarget& ft,
                                const PageSequence& allImages,
                                std::set<ImageId>* matched) {
  if (ft.file.contains(QChar(0))) {
    return false;
  }
  const bool hasSep = ft.file.contains(QLatin1Char('/')) || ft.file.contains(QLatin1Char('\\'));
  const QString cleanedPattern = hasSep ? QDir::cleanPath(QFileInfo(ft.file).absoluteFilePath()) : ft.file;
  bool anyForTarget = false;
  for (const PageInfo& img : allImages) {
    const QFileInfo info(img.imageId().filePath());
    const QString candidate = hasSep ? QDir::cleanPath(info.absoluteFilePath()) : info.fileName();
    if (!page_spec::pathsEqualForMatch(candidate, cleanedPattern)) {
      continue;
    }
    if (ft.page && (img.imageId().page() != *ft.page)) {
      continue;
    }
    matched->insert(img.imageId());
    anyForTarget = true;
  }
  return anyForTarget;
}

bool resolveEditImages(const ProjectEditApplier::ImageSelector& selector,
                       const PageSequence& allImages,
                       const QString& ctx,
                       std::vector<ImageId>* outImages,
                       QString* error) {
  std::set<ImageId> matched;
  if (selector.kind == ProjectEditApplier::ImageSelector::ALL) {
    for (const PageInfo& img : allImages) {
      matched.insert(img.imageId());
    }
  } else if (selector.kind == ProjectEditApplier::ImageSelector::SPEC_STRING) {
    static const QRegularExpression sep(QStringLiteral("[,;]"));
    for (const QString& rawPart : selector.specString.split(sep)) {
      if (!resolveImageSpecToken(rawPart.trimmed(), allImages, ctx, &matched, error)) {
        return false;
      }
    }
  } else {
    for (const ProjectEditApplier::ImageSelector::FileTarget& ft : selector.fileTargets) {
      if (!matchSingleImageFileTarget(ft, allImages, &matched)) {
        *error = QStringLiteral("%1: no image matches file \"%2\".").arg(ctx, ft.file);
        return false;
      }
    }
  }
  for (const PageInfo& img : allImages) {
    if (matched.count(img.imageId()) != 0) {
      outImages->push_back(img.imageId());
    }
  }
  return true;
}

page_layout::Alignment mergeAlignment(page_layout::Alignment base, const ProjectEditApplier::AlignmentPatch& patch) {
  if (patch.vertical) {
    base.setVertical(*patch.vertical);
  }
  if (patch.horizontal) {
    base.setHorizontal(*patch.horizontal);
  }
  if (patch.isNull) {
    base.setNull(*patch.isNull);
  }
  if (patch.scaleToFit) {
    base.setScaleToFit(*patch.scaleToFit);
  }
  return base;
}

template <typename T>
void assignIfSet(const std::optional<T>& src, T& dst) {
  if (src) {
    dst = *src;
  }
}

void applyPdfPatch(const ProjectEditApplier::PdfPatch& patch, ProcessingOptions::Pdf& pdf) {
  assignIfSet(patch.colorCompression, pdf.colorCompression);
  assignIfSet(patch.colorQuality, pdf.colorQuality);
  assignIfSet(patch.backgroundScale, pdf.backgroundScale);
  assignIfSet(patch.paletteCompression, pdf.paletteCompression);
  assignIfSet(patch.paletteQuality, pdf.paletteQuality);
  assignIfSet(patch.bitonalCompression, pdf.bitonalCompression);
  assignIfSet(patch.pdfA, pdf.pdfA);
  assignIfSet(patch.textLayer, pdf.textLayer);
}

void applyTiffCompressionPatch(const ProjectEditApplier::TiffCompressionPatch& patch, TiffWriter::Compression& tiff) {
  assignIfSet(patch.bw, tiff.bw);
  assignIfSet(patch.color, tiff.color);
  assignIfSet(patch.jpegQuality, tiff.jpegQuality);
  assignIfSet(patch.palette, tiff.palette);
}

void applyExportFormatsPatch(const QStringList& formatsList, ProcessingOptions::Formats& formats) {
  formats.pdf = false;
  formats.txt = false;
  formats.hocr = false;
  formats.alto = false;
  for (const QString& f : formatsList) {
    if (f == QLatin1String("pdf")) {
      formats.pdf = true;
    } else if (f == QLatin1String("txt")) {
      formats.txt = true;
    } else if (f == QLatin1String("hocr")) {
      formats.hocr = true;
    } else if (f == QLatin1String("alto")) {
      formats.alto = true;
    }
  }
}

void applyProjectToProcessingOptions(const ProjectEditApplier::ProjectPatch& patch, ProcessingOptions& opts) {
  assignIfSet(patch.ocrLanguages, opts.ocr.languages);
  assignIfSet(patch.ocrPageLayout, opts.ocr.pageLayout);
  if (patch.exportFormats) {
    applyExportFormatsPatch(*patch.exportFormats, opts.formats);
  }
  if (patch.pdf) {
    applyPdfPatch(*patch.pdf, opts.pdf);
  }
  if (patch.tiffCompression) {
    applyTiffCompressionPatch(*patch.tiffCompression, opts.tiffCompression);
  }
  assignIfSet(patch.blackOnWhiteDetection, opts.blackOnWhiteDetection);
  assignIfSet(patch.blackOnWhiteAtOutput, opts.blackOnWhiteAtOutput);
}

double mmToUnits(const double mm, const Units targetUnits) {
  if ((targetUnits == MILLIMETRES) || (targetUnits == PIXELS)) {
    return mm;
  }
  double h = mm;
  double v = mm;
  UnitsConverter((Dpi())).convert(h, v, MILLIMETRES, targetUnits);
  return h;
}

QSizeF sizeMMToUnits(const QSizeF& sizeMM, const Units targetUnits) {
  if (!sizeMM.isValid() || (targetUnits == MILLIMETRES) || (targetUnits == PIXELS)) {
    return sizeMM;
  }
  if ((sizeMM.width() <= 0.0) && (sizeMM.height() <= 0.0)) {
    return QSizeF(0.0, 0.0);
  }
  return QSizeF(mmToUnits(sizeMM.width(), targetUnits), mmToUnits(sizeMM.height(), targetUnits));
}

page_layout::OutputSizeOptions mergeOutputSizeOptions(page_layout::OutputSizeOptions base,
                                                      const ProjectEditApplier::OutputSizeOptionsPatch& patch,
                                                      const Units targetUnits) {
  if (patch.ownTargetSize) {
    base.setOwnTargetSize(*patch.ownTargetSize);
  }
  if (patch.targetSizeMM) {
    base.setTargetSizeMM(sizeMMToUnits(*patch.targetSizeMM, targetUnits));
  }
  if (patch.maxEnlargePercent) {
    base.setMaxEnlargePercent(*patch.maxEnlargePercent);
  }
  if (patch.minReducePercent) {
    base.setMinReducePercent(*patch.minReducePercent);
  }
  return base;
}

void applyPageDetectionToDefaultParams(const ProjectEditApplier::PageDetectionPatch& patch, DefaultParams& target) {
  DefaultParams::SelectContentParams sc = target.getSelectContentParams();
  if (patch.boxMM) {
    sc.setPageDetectionBox(sizeMMToUnits(*patch.boxMM, target.getUnits()));
  }
  if (patch.tolerance) {
    sc.setPageDetectionTolerance(*patch.tolerance);
  }
  target.setSelectContentParams(sc);
}

void applyProjectToSession(const ProjectEditApplier::ProjectPatch& project,
                           ProjectSession& session,
                           const bool renameOutputFiles) {
  if (project.layoutDirection) {
    session.pages->setLayoutDirection(*project.layoutDirection);
    if (renameOutputFiles && (*project.layoutDirection != session.outFileNameGen.layoutDirection())) {
      std::vector<ImageId> images;
      for (const PageInfo& pageInfo : session.pages->toPageSequence(IMAGE_VIEW)) {
        images.push_back(pageInfo.imageId());
      }
      session.outFileNameGen.setLayoutDirectionRenamingFiles(
          *project.layoutDirection, images, output::Utils::outputFileDirs(session.outFileNameGen.outDir()));
    } else {
      session.outFileNameGen.setLayoutDirection(*project.layoutDirection);
    }
  }
  StageSequence& stages = *session.stages;
  if (project.outputSizeOptions) {
    const auto plSettings = stages.pageLayoutFilter()->settings();
    plSettings->setOutputSizeOptions(
        mergeOutputSizeOptions(plSettings->outputSizeOptions(), *project.outputSizeOptions, MILLIMETRES));
    DefaultParams::PageLayoutParams pl = stages.defaultParams()->getPageLayoutParams();
    pl.setOutputSizeOptions(mergeOutputSizeOptions(pl.getOutputSizeOptions(), *project.outputSizeOptions,
                                                   stages.defaultParams()->getUnits()));
    stages.defaultParams()->setPageLayoutParams(pl);
  }
  if (project.pageDetection) {
    const auto scSettings = stages.selectContentFilter()->settings();
    if (project.pageDetection->boxMM) {
      scSettings->setPageDetectionBox(*project.pageDetection->boxMM);
    }
    if (project.pageDetection->tolerance) {
      scSettings->setPageDetectionTolerance(*project.pageDetection->tolerance);
    }
    applyPageDetectionToDefaultParams(*project.pageDetection, *stages.defaultParams());
  }
}

OrthogonalRotation rotationFromDegrees(const int deg) {
  OrthogonalRotation rot;
  for (int i = 0; i < (deg / 90); ++i) {
    rot.nextClockwiseDirection();
  }
  return rot;
}

void applyDefaultMargins(const ProjectEditApplier::MarginsPatch& margins, DefaultParams& target) {
  DefaultParams::PageLayoutParams pl = target.getPageLayoutParams();
  Margins m = pl.getHardMargins();
  const Units targetUnits = target.getUnits();
  if (margins.top) {
    m.setTop(mmToUnits(*margins.top, targetUnits));
  }
  if (margins.bottom) {
    m.setBottom(mmToUnits(*margins.bottom, targetUnits));
  }
  if (margins.left) {
    m.setLeft(mmToUnits(*margins.left, targetUnits));
  }
  if (margins.right) {
    m.setRight(mmToUnits(*margins.right, targetUnits));
  }
  pl.setHardMargins(m);
  if (margins.autoMargins) {
    pl.setAutoMargins(*margins.autoMargins);
  }
  if (margins.alignment) {
    pl.setAlignment(mergeAlignment(pl.getAlignment(), *margins.alignment));
  }
  target.setPageLayoutParams(pl);
}

void applyDefaultOutput(const output::Filter::PageSettingsPatch& patch, DefaultParams& target) {
  DefaultParams::OutputParams op = target.getOutputParams();
  if (patch.dpi || patch.dpiY) {
    const int x = patch.dpi ? *patch.dpi : op.getDpi().horizontal();
    const int y = patch.dpiY ? *patch.dpiY : (patch.dpi ? *patch.dpi : op.getDpi().vertical());
    op.setDpi(Dpi(x, y));
  }
  output::ColorParams cp = op.getColorParams();
  if (patch.colorMode) {
    cp.setColorMode(*patch.colorMode);
  }
  output::Filter::applyBlackWhitePatch(patch, cp);
  output::Filter::applyColorCommonPatch(patch, cp);
  if (patch.photoAdjustments) {
    output::PhotoAdjustments pa = cp.photoAdjustments();
    output::Filter::applyPhotoAdjustmentsPatch(*patch.photoAdjustments, pa);
    cp.setPhotoAdjustments(pa);
  }
  op.setColorParams(cp);

  if (patch.pictureShape) {
    output::PictureShapeOptions ps = op.getPictureShapeOptions();
    output::Filter::applyPictureShapePatch(*patch.pictureShape, ps);
    op.setPictureShapeOptions(ps);
  }
  if (patch.splitting) {
    output::SplittingOptions sp = op.getSplittingOptions();
    output::Filter::applySplittingPatch(*patch.splitting, sp);
    op.setSplittingOptions(sp);
  }

  if (patch.despeckleLevel) {
    op.setDespeckleLevel(*patch.despeckleLevel);
  }
  if (patch.dewarpingMode || patch.dewarpingPostDeskew || patch.dewarpingEvenOutLetterWidths) {
    output::DewarpingOptions dewarp = op.getDewarpingOptions();
    if (patch.dewarpingMode) {
      dewarp.setDewarpingMode(*patch.dewarpingMode);
    }
    if (patch.dewarpingPostDeskew) {
      dewarp.setPostDeskew(*patch.dewarpingPostDeskew);
    }
    if (patch.dewarpingEvenOutLetterWidths) {
      dewarp.setEvenOutLetterWidths(*patch.dewarpingEvenOutLetterWidths);
    }
    op.setDewarpingOptions(dewarp);
  }
  if (patch.depthPerception) {
    op.setDepthPerception(output::DepthPerception(*patch.depthPerception));
  }
  target.setOutputParams(op);
}

void applyDefaultSelectContent(const ProjectEditApplier::SelectContentPatch& patch, DefaultParams& target) {
  DefaultParams::SelectContentParams sc = target.getSelectContentParams();
  if (patch.mode) {
    sc.setContentDetectEnabled(*patch.mode == MODE_AUTO);
  }
  if (patch.pageDetectionMode) {
    sc.setPageDetectMode(*patch.pageDetectionMode);
  }
  if (patch.pageRectSizeMM) {
    sc.setPageRectSize(sizeMMToUnits(*patch.pageRectSizeMM, target.getUnits()));
  }
  if (patch.fineTuneCorners) {
    sc.setFineTuneCorners(*patch.fineTuneCorners);
  }
  if (patch.detectionOptions) {
    select_content::DetectionOptions detOpts = sc.getDetectionOptions();
    if (patch.detectionOptions->fillFactor) {
      detOpts.setFillFactor(*patch.detectionOptions->fillFactor);
    }
    if (patch.detectionOptions->borderTolerance) {
      detOpts.setBorderTolerance(*patch.detectionOptions->borderTolerance);
    }
    if (patch.detectionOptions->ignorePageBox) {
      detOpts.setIgnorePageBox(*patch.detectionOptions->ignorePageBox);
    }
    sc.setDetectionOptions(detOpts);
  }
  target.setSelectContentParams(sc);
}

void applyDefaultsToDefaultParams(const ProjectEditApplier::StepPatches& defaults, DefaultParams& target) {
  if (defaults.fixOrientation && defaults.fixOrientation->rotationDeg) {
    DefaultParams::FixOrientationParams fo = target.getFixOrientationParams();
    fo.setImageRotation(rotationFromDegrees(*defaults.fixOrientation->rotationDeg));
    target.setFixOrientationParams(fo);
  }
  if (defaults.pageSplit && (defaults.pageSplit->layoutType || defaults.pageSplit->detectionMethod)) {
    DefaultParams::PageSplitParams ps = target.getPageSplitParams();
    if (defaults.pageSplit->layoutType) {
      ps.setLayoutType(*defaults.pageSplit->layoutType);
    }
    if (defaults.pageSplit->detectionMethod) {
      ps.setDetectionMethod(*defaults.pageSplit->detectionMethod);
    }
    target.setPageSplitParams(ps);
  }
  if (defaults.deskew) {
    DefaultParams::DeskewParams dk = target.getDeskewParams();
    if (defaults.deskew->angleDegGui) {
      dk.setDeskewAngleDeg(deskew::spinBoxToDegrees(*defaults.deskew->angleDegGui));
      dk.setMode(defaults.deskew->mode.value_or(MODE_MANUAL));
    } else if (defaults.deskew->mode) {
      dk.setMode(*defaults.deskew->mode);
    }
    if (defaults.deskew->obliqueMode) {
      dk.setAutoOblique(*defaults.deskew->obliqueMode == MODE_AUTO);
    }
    if (defaults.deskew->detection) {
      dk.setDetection(*defaults.deskew->detection);
    }
    target.setDeskewParams(dk);
  }
  if (defaults.selectContent) {
    applyDefaultSelectContent(*defaults.selectContent, target);
  }
  if (defaults.margins) {
    applyDefaultMargins(*defaults.margins, target);
  }
  if (defaults.output) {
    applyDefaultOutput(*defaults.output, target);
  }
}

bool parseImageDpi(const QJsonValue& val, const QString& ctx, Dpi* out, QString* error) {
  const QString dpiCtx = ctx + QStringLiteral(".dpi");
  if (val.isDouble()) {
    int dpi = 0;
    if (!parseDpiAxisValue(val, dpiCtx, &dpi, error)) {
      return false;
    }
    *out = Dpi(dpi, dpi);
    return true;
  }
  if (!val.isObject()) {
    *error = QStringLiteral("%1 must be an integer >= 72 or {horizontal, vertical}.").arg(dpiCtx);
    return false;
  }
  const QJsonObject dpiObj = val.toObject();
  if (!checkAllowedKeys(dpiObj, dpiCtx, {QStringLiteral("horizontal"), QStringLiteral("vertical")}, error)) {
    return false;
  }
  if (!dpiObj.contains(QStringLiteral("horizontal")) || !dpiObj.contains(QStringLiteral("vertical"))) {
    *error = QStringLiteral("%1 requires both \"horizontal\" and \"vertical\".").arg(dpiCtx);
    return false;
  }
  int h = 0;
  int v = 0;
  if (!parseDpiAxisValue(dpiObj["horizontal"], dpiCtx + QStringLiteral(".horizontal"), &h, error)
      || !parseDpiAxisValue(dpiObj["vertical"], dpiCtx + QStringLiteral(".vertical"), &v, error)) {
    return false;
  }
  *out = Dpi(h, v);
  return true;
}

bool parseImageEditEntry(const QJsonValue& val, int index, ProjectEditApplier::ImageEditEntry* out, QString* error) {
  const QString ctx = QStringLiteral("imageEdits[%1]").arg(index);
  if (!val.isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(ctx);
    return false;
  }
  const QJsonObject entryObj = val.toObject();
  if (!entryObj.contains(QStringLiteral("images"))) {
    *error = QStringLiteral("%1 is missing required \"images\" field.").arg(ctx);
    return false;
  }
  if (!checkAllowedKeys(
          entryObj, ctx,
          {QStringLiteral("images"), QStringLiteral("dpi"), QStringLiteral("leftHalfRemoved"),
           QStringLiteral("rightHalfRemoved"), QStringLiteral("fixOrientation"), QStringLiteral("pageSplit")},
          error)) {
    return false;
  }
  if (!parseImageSelector(entryObj["images"], ctx, &out->images, error)) {
    return false;
  }
  if (entryObj.contains(QStringLiteral("dpi"))) {
    Dpi dpi;
    if (!parseImageDpi(entryObj["dpi"], ctx, &dpi, error)) {
      return false;
    }
    out->patches.dpi = dpi;
  }
  if (!parseOptionalBool(entryObj, ctx, QStringLiteral("leftHalfRemoved"), &out->patches.leftHalfRemoved, error)
      || !parseOptionalBool(entryObj, ctx, QStringLiteral("rightHalfRemoved"), &out->patches.rightHalfRemoved, error)) {
    return false;
  }
  if (out->patches.leftHalfRemoved && *out->patches.leftHalfRemoved && out->patches.rightHalfRemoved
      && *out->patches.rightHalfRemoved) {
    *error = QStringLiteral("Contradiction in %1: leftHalfRemoved and rightHalfRemoved cannot both be true.").arg(ctx);
    return false;
  }
  if (!parseFixOrientationPatch(entryObj, ctx, false, &out->patches.fixOrientation, error)
      || !parsePageSplitPatch(entryObj, ctx, false, &out->patches.pageSplit, error)) {
    return false;
  }
  if (out->patches.empty()) {
    *error = QStringLiteral("%1 specifies no settings to change.").arg(ctx);
    return false;
  }
  return true;
}

bool parseImageEditsArray(const QJsonValue& val, std::vector<ProjectEditApplier::ImageEditEntry>* out, QString* error) {
  if (!val.isArray()) {
    *error = QStringLiteral("imageEdits must be an array.");
    return false;
  }
  const QJsonArray arr = val.toArray();
  for (int i = 0; i < arr.size(); ++i) {
    ProjectEditApplier::ImageEditEntry entry;
    if (!parseImageEditEntry(arr[i], i, &entry, error)) {
      return false;
    }
    out->push_back(std::move(entry));
  }
  return true;
}

bool parseEditEntry(const QJsonValue& val, int index, ProjectEditApplier::EditEntry* out, QString* error) {
  const QString ctx = QStringLiteral("edits[%1]").arg(index);
  if (!val.isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(ctx);
    return false;
  }
  const QJsonObject entryObj = val.toObject();
  if (!entryObj.contains(QStringLiteral("pages"))) {
    *error = QStringLiteral("%1 is missing required \"pages\" field.").arg(ctx);
    return false;
  }
  if (!parseStepPatches(entryObj, ctx, false, &out->patches, error)) {
    return false;
  }
  if (!parsePageSelector(entryObj["pages"], ctx, &out->pages, error)) {
    return false;
  }
  if (out->patches.empty()) {
    *error = QStringLiteral("%1 specifies no settings to change.").arg(ctx);
    return false;
  }
  return true;
}

bool parseEditsArray(const QJsonValue& editsVal, std::vector<ProjectEditApplier::EditEntry>* out, QString* error) {
  if (!editsVal.isArray()) {
    *error = QStringLiteral("edits must be an array.");
    return false;
  }
  const QJsonArray arr = editsVal.toArray();
  for (int i = 0; i < arr.size(); ++i) {
    ProjectEditApplier::EditEntry entry;
    if (!parseEditEntry(arr[i], i, &entry, error)) {
      return false;
    }
    out->push_back(std::move(entry));
  }
  return true;
}

struct ResolvedImageEdit {
  std::vector<ImageId> images;
  const ProjectEditApplier::ImagePatches* patches = nullptr;
};

struct ResolvedEdit {
  std::vector<PageId> pages;
  const ProjectEditApplier::StepPatches* patches = nullptr;
};

page_split::LayoutType effectiveSplitLayoutType(const ProjectEditApplier::PageSplitPatch& ps,
                                                const page_split::LayoutType fallback) {
  if (ps.layoutType) {
    return *ps.layoutType;
  }
  if (ps.splitLines.size() == 2) {
    return page_split::PAGE_PLUS_OFFCUT;
  }
  if (ps.splitLines.size() == 1) {
    return (fallback == page_split::PAGE_PLUS_OFFCUT) ? page_split::PAGE_PLUS_OFFCUT : page_split::TWO_PAGES;
  }
  return fallback;
}

PageInfo findImageInfo(const ProjectPages& pages, const ImageId& imageId) {
  const PageSequence allImages = pages.toPageSequence(IMAGE_VIEW);
  for (const PageInfo& img : allImages) {
    if (img.imageId() == imageId) {
      return img;
    }
  }
  return PageInfo();
}

bool applySingleHalfRemoval(ProjectPages& pages,
                            const ImageId& imageId,
                            const PageId::SubPage side,
                            const bool remove,
                            QString* error) {
  const PageInfo info = findImageInfo(pages, imageId);
  const bool currentlyRemoved = (side == PageId::LEFT_PAGE) ? info.leftHalfRemoved() : info.rightHalfRemoved();
  if (!remove) {
    if (currentlyRemoved) {
      pages.unremovePage(PageId(imageId, side));
    }
    return true;
  }
  if (currentlyRemoved) {
    return true;
  }
  if (info.imageSubPages() < 2) {
    if (error) {
      *error = QStringLiteral("cannot remove half of single-page image \"%1\".").arg(imageId.filePath());
    }
    return false;
  }
  pages.removePages({PageId(imageId, side)});
  return true;
}

bool applyHalfRemoval(ProjectPages& pages,
                      const ImageId& imageId,
                      const std::optional<bool> leftHalfRemoved,
                      const std::optional<bool> rightHalfRemoved,
                      QString* error) {
  if (leftHalfRemoved && !*leftHalfRemoved) {
    applySingleHalfRemoval(pages, imageId, PageId::LEFT_PAGE, false, error);
  }
  if (rightHalfRemoved && !*rightHalfRemoved) {
    applySingleHalfRemoval(pages, imageId, PageId::RIGHT_PAGE, false, error);
  }
  if (leftHalfRemoved && *leftHalfRemoved && !applySingleHalfRemoval(pages, imageId, PageId::LEFT_PAGE, true, error)) {
    return false;
  }
  if (rightHalfRemoved && *rightHalfRemoved
      && !applySingleHalfRemoval(pages, imageId, PageId::RIGHT_PAGE, true, error)) {
    return false;
  }
  return true;
}

bool simulateSingleImageLayout(const ProjectEditApplier::ImagePatches& p,
                               const ProjectEditApplier::Document& doc,
                               const ImageId& imageId,
                               ProjectPages& simPages,
                               std::map<ImageId, OrthogonalRotation>& simRotations,
                               std::map<ImageId, page_split::LayoutType>& simLayouts,
                               QString* error) {
  if (p.dpi) {
    const PageInfo simInfo = findImageInfo(simPages, imageId);
    simPages.updateImageMetadata(imageId, ImageMetadata(simInfo.metadata().size(), *p.dpi));
  }
  if (p.fixOrientation && p.fixOrientation->rotationDeg) {
    simRotations[imageId] = rotationFromDegrees(*p.fixOrientation->rotationDeg);
  }
  page_split::LayoutType fallback = simLayouts[imageId];
  if ((fallback == page_split::AUTO_LAYOUT_TYPE) && doc.defaults && doc.defaults->pageSplit
      && doc.defaults->pageSplit->layoutType) {
    fallback = *doc.defaults->pageSplit->layoutType;
  }
  if (p.pageSplit) {
    const page_split::LayoutType lt = effectiveSplitLayoutType(*p.pageSplit, fallback);
    simLayouts[imageId] = lt;
    if (lt == page_split::TWO_PAGES) {
      simPages.setLayoutTypeFor(imageId, ProjectPages::TWO_PAGE_LAYOUT);
    } else if ((lt == page_split::SINGLE_PAGE_UNCUT) || (lt == page_split::PAGE_PLUS_OFFCUT)) {
      simPages.setLayoutTypeFor(imageId, ProjectPages::ONE_PAGE_LAYOUT);
    } else {
      simPages.autoSetLayoutTypeFor(imageId, simRotations[imageId]);
    }
  } else if (p.fixOrientation && p.fixOrientation->rotationDeg && (fallback == page_split::AUTO_LAYOUT_TYPE)) {
    simPages.autoSetLayoutTypeFor(imageId, simRotations[imageId]);
  }
  return applyHalfRemoval(simPages, imageId, p.leftHalfRemoved, p.rightHalfRemoved, error);
}

bool simulateImageEditLayout(const ResolvedImageEdit& edit,
                             const ProjectEditApplier::Document& doc,
                             ProjectPages& simPages,
                             std::map<ImageId, OrthogonalRotation>& simRotations,
                             std::map<ImageId, page_split::LayoutType>& simLayouts,
                             QString* error) {
  const ProjectEditApplier::ImagePatches& p = *edit.patches;
  for (const ImageId& imageId : edit.images) {
    if (!simulateSingleImageLayout(p, doc, imageId, simPages, simRotations, simLayouts, error)) {
      return false;
    }
  }
  return true;
}

bool resolveImageEdits(const std::vector<ProjectEditApplier::ImageEditEntry>& imageEdits,
                       const PageSequence& allImages,
                       std::vector<ResolvedImageEdit>* resolvedImageEdits,
                       QString* error) {
  resolvedImageEdits->reserve(imageEdits.size());
  for (size_t i = 0; i < imageEdits.size(); ++i) {
    const ProjectEditApplier::ImageEditEntry& entry = imageEdits[i];
    const QString ctx = QStringLiteral("imageEdits[%1]").arg(i);
    ResolvedImageEdit resolved;
    resolved.patches = &entry.patches;
    if (!resolveEditImages(entry.images, allImages, ctx, &resolved.images, error)) {
      return false;
    }
    resolvedImageEdits->push_back(std::move(resolved));
  }
  return true;
}

bool resolveEdits(const std::vector<ProjectEditApplier::EditEntry>& edits,
                  const PageSequence& allPages,
                  std::vector<ResolvedEdit>* resolvedEdits,
                  QString* error) {
  resolvedEdits->reserve(edits.size());
  for (size_t i = 0; i < edits.size(); ++i) {
    const ProjectEditApplier::EditEntry& entry = edits[i];
    const QString ctx = QStringLiteral("edits[%1]").arg(i);
    ResolvedEdit resolved;
    resolved.patches = &entry.patches;
    if (!resolveEditPages(entry.pages, allPages, ctx, &resolved.pages, error)) {
      return false;
    }
    resolvedEdits->push_back(std::move(resolved));
  }
  return true;
}

bool isPageShadowedByDefaults(const ProjectEditApplier::StepPatches& defaults,
                              const PageId& pid,
                              StageSequence& stages) {
  if (defaults.fixOrientation && !stages.fixOrientationFilter()->settings()->isRotationNull(pid.imageId())) {
    return true;
  }
  if (defaults.pageSplit && (stages.pageSplitFilter()->settings()->getPageRecord(pid.imageId()).params() != nullptr)) {
    return true;
  }
  if (defaults.deskew && !stages.deskewFilter()->settings()->isParamsNull(pid)) {
    return true;
  }
  if (defaults.selectContent && !stages.selectContentFilter()->settings()->isParamsNull(pid)) {
    return true;
  }
  if (defaults.margins && (stages.pageLayoutFilter()->settings()->getPageParams(pid) != nullptr)) {
    return true;
  }
  if (defaults.output && stages.outputFilter()->hasOutputParams(pid)) {
    return true;
  }
  return false;
}

void countDefaultsShadowedPages(const ProjectEditApplier::StepPatches& defaults,
                                const PageSequence& allPages,
                                StageSequence& stages,
                                ProjectEditApplier::ApplyReport* report) {
  for (const PageInfo& page : allPages) {
    const PageId& pid = page.id();
    if (isPageShadowedByDefaults(defaults, pid, stages)) {
      report->defaultsShadowedPages.insert(pid);
    }
  }
}

void applyFixOrientationPatch(const ProjectEditApplier::FixOrientationPatch& fo,
                              const ImageId& imageId,
                              StageSequence& stages,
                              ProjectEditApplier::ApplyReport* report) {
  if (fo.rotationDeg) {
    const OrthogonalRotation rot = rotationFromDegrees(*fo.rotationDeg);
    stages.fixOrientationFilter()->settings()->applyRotation(imageId, rot);
    if (report) {
      report->explicitOrientationImages.insert(imageId);
    }
  }
  if (fo.trim) {
    fix_orientation::ImageTrim trim = stages.fixOrientationFilter()->settings()->getTrim(imageId);
    if (fo.trim->enabled) {
      trim.enabled = *fo.trim->enabled;
    }
    if (fo.trim->left) {
      trim.left = *fo.trim->left;
    }
    if (fo.trim->top) {
      trim.top = *fo.trim->top;
    }
    if (fo.trim->right) {
      trim.right = *fo.trim->right;
    }
    if (fo.trim->bottom) {
      trim.bottom = *fo.trim->bottom;
    }
    stages.fixOrientationFilter()->settings()->setTrim(imageId, trim);
  }
}

QLineF lineSpecToQLineF(const QRectF& fullRect, const ProjectEditApplier::SplitLineSpec& spec) {
  return QLineF(
      QPointF(fullRect.left() + spec.p1.x() * fullRect.width(), fullRect.top() + spec.p1.y() * fullRect.height()),
      QPointF(fullRect.left() + spec.p2.x() * fullRect.width(), fullRect.top() + spec.p2.y() * fullRect.height()));
}

page_split::PageLayout buildPageLayoutFromSplitLines(const QRectF& fullRect,
                                                     const page_split::LayoutType layoutType,
                                                     const std::vector<ProjectEditApplier::SplitLineSpec>& splitLines) {
  const QLineF cutter1 = lineSpecToQLineF(fullRect, splitLines[0]);
  if (layoutType == page_split::PAGE_PLUS_OFFCUT) {
    if (splitLines.size() == 2) {
      return page_split::PageLayout(fullRect, cutter1, lineSpecToQLineF(fullRect, splitLines[1]));
    }
    const double midX = 0.5 * (splitLines[0].p1.x() + splitLines[0].p2.x());
    if (midX < 0.5) {
      return page_split::PageLayout(fullRect, cutter1, QLineF(fullRect.topRight(), fullRect.bottomRight()));
    }
    return page_split::PageLayout(fullRect, QLineF(fullRect.topLeft(), fullRect.bottomLeft()), cutter1);
  }
  return page_split::PageLayout(fullRect, cutter1);
}

void updatePagesLayoutFromPatch(const ProjectEditApplier::PageSplitPatch& ps,
                                const ImageId& imageId,
                                ProjectPages& pages,
                                StageSequence& stages) {
  const page_split::LayoutType lt
      = ps.layoutType.value_or(stages.pageSplitFilter()->settings()->getPageRecord(imageId).combinedLayoutType());
  if (lt == page_split::TWO_PAGES) {
    pages.setLayoutTypeFor(imageId, ProjectPages::TWO_PAGE_LAYOUT);
  } else if ((lt == page_split::SINGLE_PAGE_UNCUT) || (lt == page_split::PAGE_PLUS_OFFCUT)) {
    pages.setLayoutTypeFor(imageId, ProjectPages::ONE_PAGE_LAYOUT);
  } else {
    const OrthogonalRotation rot = stages.fixOrientationFilter()->settings()->getRotationFor(imageId);
    pages.autoSetLayoutTypeFor(imageId, rot);
  }
}

void applyPageSplitPatch(const ProjectEditApplier::PageSplitPatch& ps,
                         const PageInfo& info,
                         ProjectPages& pages,
                         StageSequence& stages) {
  const ImageId& imageId = info.imageId();
  const auto splitSettings = stages.pageSplitFilter()->settings();
  if (ps.detectionMethod) {
    splitSettings->setDetectionMethod(imageId, *ps.detectionMethod);
  }
  const page_split::Settings::Record existingRecord = splitSettings->getPageRecord(imageId);
  page_split::Settings::UpdateAction action;
  if (ps.layoutType) {
    action.setLayoutType(*ps.layoutType);
  }
  const auto foSettings = stages.fixOrientationFilter()->settings();
  if (!ps.splitLines.empty()) {
    ImageTransformation xform(QRectF(QPointF(0.0, 0.0), info.metadata().size()), info.metadata().dpi());
    fix_orientation::Utils::applyRotationAndTrim(xform, foSettings->getRotationFor(imageId),
                                                 foSettings->getTrim(imageId));
    const QRectF fullRect = xform.resultingRect();
    const page_split::LayoutType effectiveLayout = effectiveSplitLayoutType(ps, existingRecord.combinedLayoutType());
    const page_split::PageLayout layout = buildPageLayoutFromSplitLines(fullRect, effectiveLayout, ps.splitLines);
    const page_split::Dependencies deps(info.metadata().size(), xform.preRotation(), xform.origPreCropArea(),
                                        effectiveLayout);
    action.setParams(page_split::Params(layout, deps, ps.mode.value_or(MODE_MANUAL)));
    if (!ps.layoutType) {
      action.setLayoutType(effectiveLayout);
    }
    splitSettings->updatePage(imageId, action);
    pages.setLayoutTypeFor(imageId, page_split::Utils::toPageLayoutType(layout));
    return;
  }
  if (ps.mode && (*ps.mode == MODE_AUTO)) {
    action.clearParams();
  } else if (ps.mode && (*ps.mode == MODE_MANUAL)) {
    const page_split::LayoutType effectiveLayout = ps.layoutType.value_or(existingRecord.combinedLayoutType());
    if (effectiveLayout == page_split::SINGLE_PAGE_UNCUT) {
      ImageTransformation xform(QRectF(QPointF(0.0, 0.0), info.metadata().size()), info.metadata().dpi());
      fix_orientation::Utils::applyRotationAndTrim(xform, foSettings->getRotationFor(imageId),
                                                   foSettings->getTrim(imageId));
      const page_split::PageLayout layout(xform.resultingRect());
      const page_split::Dependencies deps(info.metadata().size(), xform.preRotation(), xform.origPreCropArea(),
                                          effectiveLayout);
      action.setParams(page_split::Params(layout, deps, MODE_MANUAL));
    } else if (existingRecord.params()) {
      const page_split::Params* existing = existingRecord.params();
      action.setParams(page_split::Params(existing->pageLayout(), existing->dependencies(), MODE_MANUAL));
    }
  }
  splitSettings->updatePage(imageId, action);
  updatePagesLayoutFromPatch(ps, imageId, pages, stages);
}

void applyDeskewPatch(const ProjectEditApplier::DeskewPatch& dk, const PageId& pid, StageSequence& stages) {
  const auto dkSettings = stages.deskewFilter()->settings();
  const std::unique_ptr<deskew::Params> existing = dkSettings->getPageParams(pid);
  const deskew::Dependencies deps = existing ? existing->dependencies() : deskew::Dependencies();
  const deskew::SkewDetection det = dk.detection.value_or(existing ? existing->detection() : deskew::DETECT_CONTENT);

  double internalDeg = existing ? existing->deskewAngle() : 0.0;
  AutoManualMode mode = existing ? existing->mode() : MODE_AUTO;
  if (dk.angleDegGui) {
    internalDeg = deskew::spinBoxToDegrees(*dk.angleDegGui);
    mode = dk.mode.value_or(MODE_MANUAL);
  } else if (dk.mode) {
    mode = *dk.mode;
  }

  double oblique = existing ? existing->obliqueAngle() : 0.0;
  AutoManualMode obliqueMode = existing ? existing->obliqueMode() : MODE_AUTO;
  if (dk.obliqueDeg) {
    oblique = *dk.obliqueDeg;
    obliqueMode = dk.obliqueMode.value_or(MODE_MANUAL);
  } else if (dk.obliqueMode) {
    obliqueMode = *dk.obliqueMode;
  }

  dkSettings->setPageParams(pid, deskew::Params(internalDeg, oblique, deps, mode, obliqueMode, det));
}

ImageTransformation buildSelectContentTransform(const PageInfo& info, StageSequence& stages) {
  const PageId& pid = info.id();
  ImageTransformation xform(QRectF(QPointF(0.0, 0.0), info.metadata().size()), info.metadata().dpi());
  const auto foSettings = stages.fixOrientationFilter()->settings();
  fix_orientation::Utils::applyRotationAndTrim(xform, foSettings->getRotationFor(pid.imageId()),
                                               foSettings->getTrim(pid.imageId()));
  const page_split::Settings::Record rec = stages.pageSplitFilter()->settings()->getPageRecord(pid.imageId());
  if (rec.params() && !rec.params()->pageLayout().isNull()) {
    xform.setPreCropArea(page_split::Utils::pageArea(rec.params()->pageLayout(), pid.subPage(), xform.preCropArea()));
  }
  if (const std::unique_ptr<deskew::Params> dkParams = stages.deskewFilter()->settings()->getPageParams(pid)) {
    xform.setPostRotation(dkParams->deskewAngle());
    if (dkParams->obliqueAngle() != 0.0) {
      xform.setPostOblique(dkParams->obliqueAngle());
    }
  }
  return xform;
}

void applySelectContentOptions(const ProjectEditApplier::SelectContentPatch& sc,
                               const StageSequence& stages,
                               select_content::Params& updated) {
  if (sc.pageDetectionMode) {
    updated.setPageDetectionMode(*sc.pageDetectionMode);
  }
  if (sc.fineTuneCorners) {
    updated.setFineTuneCornersEnabled(*sc.fineTuneCorners);
  }
  if (sc.detectionOptions) {
    select_content::DetectionOptions detOpts
        = updated.detectionOptions().value_or(stages.defaultParams()->getSelectContentParams().getDetectionOptions());
    if (sc.detectionOptions->fillFactor) {
      detOpts.setFillFactor(*sc.detectionOptions->fillFactor);
    }
    if (sc.detectionOptions->borderTolerance) {
      detOpts.setBorderTolerance(*sc.detectionOptions->borderTolerance);
    }
    if (sc.detectionOptions->ignorePageBox) {
      detOpts.setIgnorePageBox(*sc.detectionOptions->ignorePageBox);
    }
    updated.setDetectionOptions(detOpts);
  }
}

QRectF scaleNormalizedRect(const QRectF& refRect, const QRectF& relRect) {
  return QRectF(refRect.left() + relRect.x() * refRect.width(), refRect.top() + relRect.y() * refRect.height(),
                relRect.width() * refRect.width(), relRect.height() * refRect.height());
}

select_content::Dependencies buildSelectContentDeps(const ProjectEditApplier::SelectContentPatch& sc,
                                                    const select_content::Params* existing,
                                                    const select_content::Params& updated,
                                                    const ImageTransformation& xform) {
  const bool forceOutline = sc.pageRectRel.has_value() || sc.contentBoxRel.has_value();
  const QPolygonF outline = forceOutline ? xform.resultingPreCropArea()
                                         : (existing ? existing->dependencies().rotatedPageOutline() : QPolygonF());
  AutoManualMode depsPageMode = updated.pageDetectionMode();
  if (!sc.pageRectRel && sc.pageDetectionMode && (*sc.pageDetectionMode != MODE_MANUAL)) {
    depsPageMode = MODE_MANUAL;
  }
  const bool depsFineTune = (!sc.pageRectRel && sc.fineTuneCorners && existing) ? existing->isFineTuningEnabled()
                                                                                : updated.isFineTuningEnabled();
  if (sc.contentBoxRel) {
    return select_content::Dependencies(outline, updated.contentDetectionMode(), depsPageMode, depsFineTune,
                                        updated.detectionOptions());
  }
  const bool forceContentUpdate
      = (sc.mode && (*sc.mode != MODE_MANUAL)) || (sc.pageRectRel && (updated.contentDetectionMode() != MODE_MANUAL));
  const AutoManualMode depsContentMode
      = forceContentUpdate ? ((updated.contentDetectionMode() == MODE_AUTO) ? MODE_DISABLED : MODE_AUTO)
                           : (existing ? existing->contentDetectionMode() : updated.contentDetectionMode());
  const std::optional<select_content::DetectionOptions> depsDetOpts
      = existing ? existing->detectionOptions() : std::nullopt;
  select_content::Dependencies deps(outline, depsContentMode, depsPageMode, depsFineTune, depsDetOpts);
  if (sc.detectionOptions) {
    deps.assumeDefaultDetectionOptionsIfUnknown();
  }
  return deps;
}

void applySelectContentPatch(const ProjectEditApplier::SelectContentPatch& sc,
                             const PageInfo& info,
                             StageSequence& stages) {
  const PageId& pid = info.id();
  const auto scSettings = stages.selectContentFilter()->settings();
  const std::unique_ptr<select_content::Params> existing = scSettings->getPageParams(pid);
  select_content::Params updated = existing ? *existing : select_content::Params(select_content::Dependencies());
  applySelectContentOptions(sc, stages, updated);

  const ImageTransformation xform = buildSelectContentTransform(info, stages);
  if (sc.pageRectRel) {
    updated.setPageRect(scaleNormalizedRect(xform.resultingRect(), *sc.pageRectRel));
    if (!sc.pageDetectionMode) {
      updated.setPageDetectionMode(MODE_MANUAL);
    }
  }
  if (sc.contentBoxRel) {
    const bool hasMeasuredPageRect
        = sc.pageRectRel.has_value()
          || (existing && !existing->pageRect().isEmpty() && !existing->dependencies().rotatedPageOutline().isEmpty());
    const QRectF refRect
        = sc.pageRectRel ? updated.pageRect() : (hasMeasuredPageRect ? existing->pageRect() : xform.resultingRect());
    const QRectF contentRect = scaleNormalizedRect(refRect, *sc.contentBoxRel);
    const QSizeF contentSizeMM = page_layout::Utils::calcRectSizeMM(xform, contentRect);
    updated.setPageRect(refRect);
    updated.setContentRect(contentRect);
    updated.setContentSizeMM(contentSizeMM);
    updated.setContentDetectionMode(sc.mode.value_or(MODE_MANUAL));
    stages.pageLayoutFilter()->settings()->setContentSizeMM(pid, contentSizeMM);
  } else if (sc.mode) {
    updated.setContentDetectionMode(*sc.mode);
    if ((*sc.mode == MODE_AUTO) || (*sc.mode == MODE_DISABLED)) {
      updated.setContentRect(QRectF());
      updated.setContentSizeMM(QSizeF());
    }
  }
  updated.setDependencies(buildSelectContentDeps(sc, existing.get(), updated, xform));
  scSettings->setPageParams(pid, updated);
}

void applyMarginsPatch(const ProjectEditApplier::MarginsPatch& mg, const PageId& pid, StageSequence& stages) {
  const auto plSettings = stages.pageLayoutFilter()->settings();
  if (mg.top || mg.bottom || mg.left || mg.right) {
    Margins m = plSettings->getHardMarginsMM(pid);
    if (mg.top) {
      m.setTop(*mg.top);
    }
    if (mg.bottom) {
      m.setBottom(*mg.bottom);
    }
    if (mg.left) {
      m.setLeft(*mg.left);
    }
    if (mg.right) {
      m.setRight(*mg.right);
    }
    plSettings->setHardMarginsMM(pid, m);
  }
  if (mg.autoMargins) {
    plSettings->setPageAutoMarginsEnabled(pid, *mg.autoMargins);
  }
  if (mg.alignment) {
    const page_layout::Alignment merged = mergeAlignment(plSettings->getPageAlignment(pid), *mg.alignment);
    plSettings->setPageAlignment(pid, merged);
  }
}

void applyOutputPatch(const output::Filter::PageSettingsPatch& op,
                      const PageId& pid,
                      StageSequence& stages,
                      ProjectEditApplier::ApplyReport* report) {
  stages.outputFilter()->applyPageSettings(pid, op);
  if (op.colorMode && report) {
    report->explicitColorModePages.insert(pid);
  }
}

void applyImageEdit(const ResolvedImageEdit& edit,
                    std::map<ImageId, PageInfo>& imageInfoById,
                    ProjectPages& pages,
                    StageSequence& stages,
                    ProjectEditApplier::ApplyReport* report) {
  const ProjectEditApplier::ImagePatches& p = *edit.patches;
  for (const ImageId& imageId : edit.images) {
    PageInfo& info = imageInfoById.at(imageId);
    if (p.dpi) {
      const ImageMetadata updatedMeta(info.metadata().size(), *p.dpi);
      pages.updateImageMetadata(imageId, updatedMeta);
      info = findImageInfo(pages, imageId);
      if (report) {
        report->explicitDpiImages.insert(imageId);
      }
    }
    stages.fixOrientationFilter()->loadDefaultSettings(info, stages.defaultParams()->getFixOrientationParams());
    stages.pageSplitFilter()->loadDefaultSettings(info, stages.defaultParams()->getPageSplitParams());

    if (p.fixOrientation) {
      applyFixOrientationPatch(*p.fixOrientation, imageId, stages, report);
    }
    if (p.pageSplit) {
      applyPageSplitPatch(*p.pageSplit, info, pages, stages);
    } else if (p.fixOrientation && p.fixOrientation->rotationDeg) {
      stages.pageSplitFilter()->pageOrientationUpdate(imageId, rotationFromDegrees(*p.fixOrientation->rotationDeg));
    }
    if (p.leftHalfRemoved || p.rightHalfRemoved) {
      applyHalfRemoval(pages, imageId, p.leftHalfRemoved, p.rightHalfRemoved, nullptr);
    }
    info = findImageInfo(pages, imageId);
  }
}

void applyEditToPages(const ResolvedEdit& edit,
                      const std::map<PageId, PageInfo>& pageInfoById,
                      StageSequence& stages,
                      ProjectEditApplier::ApplyReport* report) {
  const ProjectEditApplier::StepPatches& p = *edit.patches;
  for (const PageId& pid : edit.pages) {
    const PageInfo& info = pageInfoById.at(pid);
    // Ensure uninitialized pages inherit project/profile defaults before applying partial edits.
    stages.loadDefaultSettings(info);

    if (p.deskew) {
      applyDeskewPatch(*p.deskew, pid, stages);
    }
    if (p.selectContent) {
      applySelectContentPatch(*p.selectContent, info, stages);
    }
    if (p.margins) {
      applyMarginsPatch(*p.margins, pid, stages);
    }
    if (p.output) {
      applyOutputPatch(*p.output, pid, stages, report);
    }
  }
}
}  // namespace

bool ProjectEditApplier::parse(const QByteArray& jsonBytes, Document* doc, QString* error) {
  QJsonParseError parseError;
  const QJsonDocument jdoc = QJsonDocument::fromJson(jsonBytes, &parseError);
  if ((parseError.error != QJsonParseError::NoError) || !jdoc.isObject()) {
    *error = QStringLiteral("Invalid JSON in --apply: %1").arg(parseError.errorString());
    return false;
  }
  const QJsonObject root = jdoc.object();
  if (!checkAllowedKeys(root, QStringLiteral("root"),
                        {QStringLiteral("schemaVersion"), QStringLiteral("project"), QStringLiteral("defaults"),
                         QStringLiteral("imageEdits"), QStringLiteral("edits")},
                        error)) {
    return false;
  }
  if (!root.contains(QStringLiteral("schemaVersion")) || !root["schemaVersion"].isDouble()
      || (root["schemaVersion"].toInt(-1) != 1)) {
    *error = QStringLiteral("Unsupported or missing schemaVersion in --apply (expected 1).");
    return false;
  }

  Document parsed;
  parsed.schemaVersion = 1;

  if (root.contains(QStringLiteral("project"))) {
    if (!root["project"].isObject()) {
      *error = QStringLiteral("project must be an object.");
      return false;
    }
    ProjectPatch pp;
    if (!parseProjectPatch(root["project"].toObject(), &pp, error)) {
      return false;
    }
    parsed.project = std::move(pp);
  }

  if (root.contains(QStringLiteral("defaults"))) {
    if (!root["defaults"].isObject()) {
      *error = QStringLiteral("defaults must be an object.");
      return false;
    }
    StepPatches def;
    if (!parseStepPatches(root["defaults"].toObject(), QStringLiteral("defaults"), true, &def, error)) {
      return false;
    }
    parsed.defaults = def;
  }

  if (root.contains(QStringLiteral("imageEdits"))
      && !parseImageEditsArray(root["imageEdits"], &parsed.imageEdits, error)) {
    return false;
  }

  if (root.contains(QStringLiteral("edits")) && !parseEditsArray(root["edits"], &parsed.edits, error)) {
    return false;
  }

  *doc = std::move(parsed);
  return true;
}

void ProjectEditApplier::applyToStartValues(const Document& doc, DefaultParams& startValues) {
  if (doc.project) {
    ProcessingOptions opts = startValues.getProcessingOptions();
    applyProjectToProcessingOptions(*doc.project, opts);
    startValues.setProcessingOptions(opts);
    if (doc.project->layoutDirection) {
      DefaultParams::PageSplitParams ps = startValues.getPageSplitParams();
      ps.setPageOrder(*doc.project->layoutDirection);
      startValues.setPageSplitParams(ps);
    }
    if (doc.project->outputSizeOptions) {
      DefaultParams::PageLayoutParams pl = startValues.getPageLayoutParams();
      pl.setOutputSizeOptions(
          mergeOutputSizeOptions(pl.getOutputSizeOptions(), *doc.project->outputSizeOptions, startValues.getUnits()));
      startValues.setPageLayoutParams(pl);
    }
    if (doc.project->pageDetection) {
      applyPageDetectionToDefaultParams(*doc.project->pageDetection, startValues);
    }
  }
  if (doc.defaults) {
    applyDefaultsToDefaultParams(*doc.defaults, startValues);
  }
}

bool ProjectEditApplier::applyImageDpisToFiles(const Document& doc,
                                               std::vector<ImageFileInfo>* files,
                                               QString* error,
                                               std::set<ImageId>* dpiAppliedImages) {
  if (!files) {
    return true;
  }
  const bool hasDpiEdit = std::any_of(doc.imageEdits.begin(), doc.imageEdits.end(),
                                      [](const ImageEditEntry& entry) { return entry.patches.dpi.has_value(); });
  if (!hasDpiEdit) {
    return true;
  }

  PageSequence allImages;
  std::map<ImageId, std::pair<size_t, size_t>> indexById;
  for (size_t fileIdx = 0; fileIdx < files->size(); ++fileIdx) {
    const ImageFileInfo& file = (*files)[fileIdx];
    const QString absPath = file.fileInfo().absoluteFilePath();
    const int numImages = static_cast<int>(file.imageInfo().size());
    for (int imgIdx = 0; imgIdx < numImages; ++imgIdx) {
      const ImageId id = (static_cast<size_t>(imgIdx) < file.pageNumbers().size())
                             ? ImageId(absPath, file.pageNumbers()[static_cast<size_t>(imgIdx)])
                             : ImageId::ofImageInFile(absPath, numImages, imgIdx);
      allImages.append(
          PageInfo(PageId(id, PageId::SINGLE_PAGE), file.imageInfo()[static_cast<size_t>(imgIdx)], 1, false, false));
      indexById.emplace(id, std::pair(fileIdx, static_cast<size_t>(imgIdx)));
    }
  }

  struct PendingDpiUpdate {
    std::vector<ImageId> images;
    Dpi dpi;
  };
  std::vector<PendingDpiUpdate> updates;
  for (size_t i = 0; i < doc.imageEdits.size(); ++i) {
    const ImageEditEntry& entry = doc.imageEdits[i];
    if (!entry.patches.dpi) {
      continue;
    }
    const QString ctx = QStringLiteral("imageEdits[%1]").arg(i);
    std::vector<ImageId> matched;
    if (!resolveEditImages(entry.images, allImages, ctx, &matched, error)) {
      return false;
    }
    updates.push_back({std::move(matched), *entry.patches.dpi});
  }

  for (const PendingDpiUpdate& upd : updates) {
    for (const ImageId& id : upd.images) {
      const auto [fileIdx, imgIdx] = indexById.at(id);
      (*files)[fileIdx].imageInfo()[imgIdx].setDpi(upd.dpi);
      if (dpiAppliedImages) {
        dpiAppliedImages->insert(id);
      }
    }
  }
  return true;
}

bool ProjectEditApplier::applyToSession(const Document& doc,
                                        ProjectSession& session,
                                        const bool existingProject,
                                        ApplyReport* report,
                                        QString* error,
                                        const bool renameOutputFiles) {
  StageSequence& stages = *session.stages;
  const PageSequence allImages = session.pages->toPageSequence(IMAGE_VIEW);
  const PageSequence initialPages = session.pages->toPageSequence(PAGE_VIEW);

  std::vector<ImageInfo> simImages;
  simImages.reserve(allImages.numPages());
  std::map<ImageId, PageInfo> imageInfoById;
  std::map<ImageId, OrthogonalRotation> simRotations;
  std::map<ImageId, page_split::LayoutType> simLayouts;
  for (const PageInfo& img : allImages) {
    imageInfoById.emplace(img.imageId(), img);
    simRotations.emplace(img.imageId(), stages.fixOrientationFilter()->settings()->getRotationFor(img.imageId()));
    simLayouts.emplace(img.imageId(),
                       stages.pageSplitFilter()->settings()->getPageRecord(img.imageId()).combinedLayoutType());
    simImages.emplace_back(img.imageId(), img.metadata(), img.imageSubPages(), img.leftHalfRemoved(),
                           img.rightHalfRemoved());
  }
  const Qt::LayoutDirection effectiveDir = (doc.project && doc.project->layoutDirection)
                                               ? *doc.project->layoutDirection
                                               : session.pages->layoutDirection();
  ProjectPages simPages(simImages, effectiveDir);

  // Phase 1: resolve all imageEdits and edits (accounting for imageEdits layout changes) before mutating anything.
  std::vector<ResolvedImageEdit> resolvedImageEdits;
  if (!resolveImageEdits(doc.imageEdits, allImages, &resolvedImageEdits, error)) {
    return false;
  }
  for (const ResolvedImageEdit& imgEdit : resolvedImageEdits) {
    if (!simulateImageEditLayout(imgEdit, doc, simPages, simRotations, simLayouts, error)) {
      return false;
    }
  }

  std::vector<ResolvedEdit> resolvedEdits;
  if (!resolveEdits(doc.edits, simPages.toPageSequence(PAGE_VIEW), &resolvedEdits, error)) {
    return false;
  }

  // Phase 2: apply project, defaults, imageEdits, and edits.
  if (doc.project) {
    applyProjectToProcessingOptions(*doc.project, *stages.processingOptions());
    applyProjectToSession(*doc.project, session, renameOutputFiles);
  }

  if (doc.defaults) {
    applyDefaultsToDefaultParams(*doc.defaults, *stages.defaultParams());
    if (existingProject && report) {
      countDefaultsShadowedPages(*doc.defaults, initialPages, stages, report);
    }
  }

  for (const ResolvedImageEdit& imgEdit : resolvedImageEdits) {
    applyImageEdit(imgEdit, imageInfoById, *session.pages, stages, report);
  }

  const PageSequence updatedPages = session.pages->toPageSequence(PAGE_VIEW);
  std::map<PageId, PageInfo> pageInfoById;
  for (const PageInfo& info : updatedPages) {
    pageInfoById.emplace(info.id(), info);
  }
  for (const ResolvedEdit& edit : resolvedEdits) {
    applyEditToPages(edit, pageInfoById, stages, report);
  }

  return true;
}
