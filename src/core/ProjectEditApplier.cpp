// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectEditApplier.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <map>
#include <set>
#include <type_traits>
#include <utility>

#include "DefaultParams.h"
#include "Dpi.h"
#include "ImageFileInfo.h"
#include "ImageInfo.h"
#include "ImageTransformation.h"
#include "Margins.h"
#include "OrthogonalRotation.h"
#include "PageSequence.h"
#include "PageSpec.h"
#include "PageView.h"
#include "ProjectJsonValues.h"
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
#include "filters/output/OutputOptions.h"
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
  if (const auto value = project_json::lookup(project_json::layouts, val.toString())) {
    *out = *value;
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
  if (const auto value = project_json::lookup(project_json::colors, val.toString())) {
    *out = *value;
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
                      const project_json::Choice<EnumT> (&entries)[N],
                      std::optional<EnumT>* out,
                      QString* error,
                      std::initializer_list<EnumT> allowed = {}) {
  if (!obj.contains(key)) {
    return true;
  }
  const QJsonValue val = obj[key];
  const QString fieldCtx = ctx + QLatin1Char('.') + key;
  if (!val.isString()) {
    *error = QStringLiteral("%1 must be a string.").arg(fieldCtx);
    return false;
  }
  const auto value = project_json::lookup(entries, val.toString());
  if (value && (!allowed.size() || std::find(allowed.begin(), allowed.end(), *value) != allowed.end())) {
    *out = value;
    return true;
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

// Enforce the range before rounding: a value just outside a limit is still invalid.
std::optional<int> integerInRange(const QJsonValue& value, int minimum, int maximum = std::numeric_limits<int>::max()) {
  const double raw = value.toDouble(std::numeric_limits<double>::quiet_NaN());
  if (!std::isfinite(raw) || raw < minimum || raw > maximum) {
    return std::nullopt;
  }
  const int rounded = static_cast<int>(std::lround(raw));
  if (std::abs(raw - rounded) > 1e-6) {
    return std::nullopt;
  }
  return rounded;
}

bool parseOptionalIntInRange(const QJsonObject& obj,
                             const QString& ctx,
                             const QString& key,
                             int minimum,
                             int maximum,
                             std::optional<int>* out,
                             QString* error) {
  const auto value = obj[key];
  if (value.isUndefined()) {
    return true;
  }
  if (const auto number = integerInRange(value, minimum, maximum)) {
    *out = number;
    return true;
  }
  *error = QStringLiteral("%1.%2 must be an integer in [%3, %4].").arg(ctx, key).arg(minimum).arg(maximum);
  return false;
}

bool parseOptionalIntAtLeast(const QJsonObject& obj,
                             const QString& ctx,
                             const QString& key,
                             int minimum,
                             std::optional<int>* out,
                             QString* error) {
  const auto value = obj[key];
  if (value.isUndefined()) {
    return true;
  }
  if (const auto number = integerInRange(value, minimum)) {
    *out = number;
    return true;
  }
  *error = QStringLiteral("%1.%2 must be an integer >= %3.").arg(ctx, key).arg(minimum);
  return false;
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
  const double v = val.toDouble(std::numeric_limits<double>::quiet_NaN());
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
  const double v = val.toDouble(std::numeric_limits<double>::quiet_NaN());
  if (!std::isfinite(v) || ((v != 0.0) && ((v < 0.01) || (v > 1.0)))) {
    *error = QStringLiteral("%1.%2 must be 0.0 or a number in [0.01, 1.0].").arg(ctx, key);
    return false;
  }
  *out = (v == 0.0) ? 0.0 : v;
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

// Each field declaration also marks the key as known. Unknown keys take precedence
// over invalid values, and value errors follow declaration order, as in --apply v1.
class PatchFields {
 public:
  PatchFields(const QJsonObject& obj, const QString& ctx) : m_obj(obj), m_ctx(ctx), m_unknown(obj.keys()) {}

  void flag(const QString& key, std::optional<bool>& dst) {
    if (take(key)) {
      parseOptionalBool(m_obj, m_ctx, key, &dst, &m_error);
    }
  }

  void integer(const QString& key, std::optional<int>& dst, int min, int max) {
    if (take(key)) {
      parseOptionalIntInRange(m_obj, m_ctx, key, min, max, &dst, &m_error);
    }
  }

  void atLeast(const QString& key, std::optional<int>& dst, int min) {
    if (take(key)) {
      parseOptionalIntAtLeast(m_obj, m_ctx, key, min, &dst, &m_error);
    }
  }

  void number(const QString& key, std::optional<double>& dst, double min, double max) {
    if (take(key)) {
      parseOptionalDoubleInRange(m_obj, m_ctx, key, min, max, &dst, &m_error);
    }
  }

  void sizeMM(const QString& key, std::optional<QSizeF>& dst) {
    if (take(key)) {
      parseOptionalSizeMM(m_obj, m_ctx, key, &dst, &m_error);
    }
  }

  void knnCoef(std::optional<double>& dst) {
    const QString key = QStringLiteral("coef");
    if (take(key)) {
      parseOptionalKnnCoef(m_obj, m_ctx, key, &dst, &m_error);
    }
  }

  template <typename T, size_t N>
  void choice(const QString& key,
              std::optional<T>& dst,
              const project_json::Choice<T> (&choices)[N],
              std::initializer_list<T> allowed = {}) {
    if (take(key)) {
      parseMappedField(m_obj, m_ctx, key, choices, &dst, &m_error, allowed);
    }
  }

  bool valid(QString* error) const {
    if (!m_unknown.isEmpty()) {
      *error = QStringLiteral("Unknown field \"%1\" in %2.").arg(m_unknown.first(), m_ctx);
      return false;
    }
    if (!m_error.isEmpty()) {
      *error = m_error;
      return false;
    }
    return true;
  }

 private:
  bool take(const QString& key) { return m_unknown.removeOne(key) && m_error.isEmpty(); }

  const QJsonObject& m_obj;
  const QString& m_ctx;
  QStringList m_unknown;
  QString m_error;
};

template <typename Patch, typename Read>
bool parseGroup(const QJsonObject& parent,
                const QString& path,
                const QString& key,
                std::optional<Patch>& target,
                QString* error,
                Read read) {
  const auto value = parent[key];
  if (value.isUndefined()) {
    return true;
  }
  const QString ctx = path + QLatin1Char('.') + key;
  if (!value.isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(ctx);
    return false;
  }
  const auto obj = value.toObject();
  PatchFields fields(obj, ctx);
  Patch patch;
  read(fields, patch);
  if (!fields.valid(error)) {
    return false;
  }
  target = std::move(patch);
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
  return parseMappedField(ocrObj, ctx, QStringLiteral("pageLayout"), project_json::ocrLayouts, &out->ocrPageLayout,
                          error);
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
  ProcessingOptions::Formats fmts;
  fmts.pdf = false;
  const QJsonArray fmtArr = fmtVal.toArray();
  for (const auto& v : fmtArr) {
    if (!v.isString()) {
      *error = QStringLiteral("project.exportFormats entries must be strings.");
      return false;
    }
    if (!project_json::enableFormat(fmts, v.toString())) {
      *error = QStringLiteral("Unknown export format \"%1\" in project.exportFormats.").arg(v.toString());
      return false;
    }
  }
  out->exportFormats = fmts;
  return true;
}

bool parseCompressionOptions(const QJsonObject& obj, ProjectEditApplier::ProjectPatch* out, QString* error) {
  using C = PdfCompression;
  using Tiff = TiffWriter::Compression;
  const QString ctx = QStringLiteral("project");
  if (!parseGroup(obj, ctx, "pdf", out->pdf, error, [](PatchFields& f, auto& p) {
        const auto color = {C::NONE, C::DEFLATE, C::JPEG, C::JPEG2000};
        const auto bitonal = {C::NONE, C::DEFLATE, C::CCITT_G4, C::JBIG2};
        f.choice("colorCompression", p.colorCompression, project_json::pdf, color);
        f.integer("colorQuality", p.colorQuality, 10, 100);
        f.integer("backgroundScale", p.backgroundScale, 1, 3);
        f.choice("paletteCompression", p.paletteCompression, project_json::pdf, color);
        f.integer("paletteQuality", p.paletteQuality, 10, 100);
        f.choice("bitonalCompression", p.bitonalCompression, project_json::pdf, bitonal);
        f.flag("pdfA", p.pdfA);
        f.flag("textLayer", p.textLayer);
      })) {
    return false;
  }
  return parseGroup(obj, ctx, "tiffCompression", out->tiffCompression, error, [](PatchFields& f, auto& p) {
    f.choice("bw", p.bw, project_json::tiff,
             {COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_DEFLATE, COMPRESSION_LZMA, COMPRESSION_CCITTFAX4});
    f.choice("color", p.color, project_json::tiff,
             {COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_DEFLATE, COMPRESSION_LZMA, COMPRESSION_JPEG});
    f.integer("jpegQuality", p.jpegQuality, Tiff::MIN_JPEG_QUALITY, Tiff::MAX_JPEG_QUALITY);
    f.choice("palette", p.palette, project_json::tiff,
             {COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_DEFLATE, COMPRESSION_LZMA});
  });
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
         && parseCompressionOptions(obj, out, error)
         && parseOptionalBool(obj, ctx, QStringLiteral("blackOnWhiteDetection"), &out->blackOnWhiteDetection, error)
         && parseOptionalBool(obj, ctx, QStringLiteral("blackOnWhiteAtOutput"), &out->blackOnWhiteAtOutput, error)
         && parseGroup(obj, ctx, "outputSizeOptions", out->outputSizeOptions, error,
                       [](PatchFields& f, auto& p) {
                         f.flag("ownTargetSize", p.ownTargetSize);
                         f.sizeMM("targetSizeMM", p.targetSizeMM);
                         f.integer("maxEnlargePercent", p.maxEnlargePercent, 100, 1000);
                         f.integer("minReducePercent", p.minReducePercent, 1, 100);
                       })
         && parseGroup(obj, ctx, "pageDetection", out->pageDetection, error, [](PatchFields& f, auto& p) {
              f.sizeMM("boxMM", p.boxMM);
              f.number("tolerance", p.tolerance, 0.0, 1.0);
            });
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
    const auto deg = integerInRange(fo["rotation"], 0, 270);
    if (!deg || *deg % 90 != 0) {
      *error = QStringLiteral("%1.fixOrientation.rotation must be 0, 90, 180 or 270.").arg(context);
      return false;
    }
    patch.rotationDeg = deg;
  }
  if (!parseGroup(fo, context + QStringLiteral(".fixOrientation"), "trim", patch.trim, error,
                  [](PatchFields& f, auto& p) {
                    f.flag("enabled", p.enabled);
                    f.atLeast("left", p.left, 0);
                    f.atLeast("top", p.top, 0);
                    f.atLeast("right", p.right, 0);
                    f.atLeast("bottom", p.bottom, 0);
                  })) {
    return false;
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
  using Options = select_content::DetectionOptions;
  return parseGroup(obj, context + QStringLiteral(".selectContent"), "detectionOptions", *out, error,
                    [](PatchFields& f, auto& p) {
                      f.integer("fillFactor", p.fillFactor, Options::MIN_FILL_FACTOR, Options::MAX_FILL_FACTOR);
                      f.integer("borderTolerance", p.borderTolerance, 0, Options::MAX_BORDER_TOLERANCE);
                      f.flag("ignorePageBox", p.ignorePageBox);
                    });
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
  return parseMappedField(sc, scCtx, QStringLiteral("mode"), project_json::modes, out, error);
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
  ProjectEditApplier::SelectContentPatch patch;
  const bool ok = parseSelectContentMode(sc, scCtx, isDefaults, &patch.mode, error)
                  && parseMappedField(sc, scCtx, QStringLiteral("pageDetectionMode"), project_json::modes,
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
  if (al.contains(QStringLiteral("vertical"))) {
    ap.vertical = project_json::lookup(project_json::vertical, al["vertical"].toString());
    if (!ap.vertical) {
      *error = QStringLiteral("Invalid vertical alignment \"%1\" in %2.").arg(al["vertical"].toString(), context);
      return false;
    }
  }
  if (al.contains(QStringLiteral("horizontal"))) {
    ap.horizontal = project_json::lookup(project_json::horizontal, al["horizontal"].toString());
    if (!ap.horizontal) {
      *error = QStringLiteral("Invalid horizontal alignment \"%1\" in %2.").arg(al["horizontal"].toString(), context);
      return false;
    }
  }
  const QString ctx = context + QStringLiteral(".margins.alignment");
  if (!parseOptionalBool(al, ctx, QStringLiteral("null"), &ap.isNull, error)
      || !parseOptionalBool(al, ctx, QStringLiteral("scaleToFit"), &ap.scaleToFit, error)) {
    return false;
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
  if (const auto dpi = integerInRange(val, output::OutputOptions::MIN_DPI)) {
    *out = *dpi;
    return true;
  }
  *error = QStringLiteral("%1 must be an integer >= 72.").arg(fieldCtx);
  return false;
}

bool parseOutputThreshold(const QJsonObject& op, const QString& context, std::optional<int>* dst, QString* error) {
  const QString key = QStringLiteral("thresholdAdjustment");
  if (op.contains(key) && !op[key].isDouble()) {
    *error = QStringLiteral("%1.output.thresholdAdjustment must be an integer.").arg(context);
    return false;
  }
  return parseOptionalIntInRange(op, context + QStringLiteral(".output"), key, -50, 50, dst, error);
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

template <typename Target>
class OutputGroupSetter {
 public:
  explicit OutputGroupSetter(PatchFields& fields) : m_fields(fields) {}

  template <typename Value, typename Setter, typename... Args>
  void bind(const QString& key,
            void (PatchFields::*reader)(const QString&, std::optional<Value>&, Args...),
            Setter setter,
            Args... args) {
    std::optional<Value> v;
    (m_fields.*reader)(key, v, args...);
    if (v) {
      m_ops.push_back([setter, val = *v](Target& target) {
        if constexpr (std::is_member_object_pointer_v<Setter>) {
          target.*setter = val;
        } else {
          (target.*setter)(val);
        }
      });
    }
  }

  template <typename Setter>
  void flag(const QString& key, Setter setter) {
    bind<bool>(key, &PatchFields::flag, setter);
  }
  template <typename Setter>
  void integer(const QString& key, Setter setter, int min, int max) {
    bind<int>(key, &PatchFields::integer, setter, min, max);
  }
  template <typename Setter>
  void number(const QString& key, Setter setter, double min, double max) {
    bind<double>(key, &PatchFields::number, setter, min, max);
  }
  template <typename Setter>
  void knnCoef(Setter setter) {
    std::optional<double> v;
    m_fields.knnCoef(v);
    if (v)
      m_ops.push_back([setter, val = *v](Target& target) { (target.*setter)(val); });
  }
  template <typename Setter, typename T, size_t N>
  void choice(const QString& key, Setter setter, const project_json::Choice<T> (&choices)[N]) {
    std::optional<T> v;
    m_fields.choice(key, v, choices);
    if (v)
      m_ops.push_back([setter, val = *v](Target& target) { (target.*setter)(val); });
  }

  std::vector<std::function<void(Target&)>> takeOps() { return std::move(m_ops); }

 private:
  PatchFields& m_fields;
  std::vector<std::function<void(Target&)>> m_ops;
};

template <typename Target, typename Access, typename Read>
bool parseOutputGroup(const QJsonObject& parent,
                      const QString& path,
                      const QString& key,
                      std::vector<std::function<void(output::OutputOptions&)>>& updates,
                      QString* error,
                      Access access,
                      Read read) {
  const auto value = parent[key];
  if (value.isUndefined())
    return true;
  const QString ctx = path + QLatin1Char('.') + key;
  if (!value.isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(ctx);
    return false;
  }
  const auto obj = value.toObject();
  PatchFields fields(obj, ctx);
  OutputGroupSetter<Target> setter(fields);
  read(setter);
  if (!fields.valid(error))
    return false;
  if (auto ops = setter.takeOps(); !ops.empty()) {
    updates.push_back([ops = std::move(ops), access](output::OutputOptions& options) {
      access(options, [&](Target& target) {
        for (const auto& fn : ops)
          fn(target);
      });
    });
  }
  return true;
}

template <typename Access, typename Fn>
void pushOptionUpdate(std::vector<std::function<void(output::OutputOptions&)>>& updates, Access access, Fn fn) {
  updates.push_back([access, fn](output::OutputOptions& o) { access(o, fn); });
}

void editColorCommon(output::OutputOptions& o, const std::function<void(output::ColorCommonOptions&)>& fn) {
  auto cc = o.colorParams.colorCommonOptions();
  fn(cc);
  o.colorParams.setColorCommonOptions(cc);
}

void editBlackWhite(output::OutputOptions& o, const std::function<void(output::BlackWhiteOptions&)>& fn) {
  auto bw = o.colorParams.blackWhiteOptions();
  fn(bw);
  o.colorParams.setBlackWhiteOptions(bw);
}

bool parseOutputColorAndFilling(const QJsonObject& op,
                                const QString& context,
                                output::Filter::PageSettingsPatch* patch,
                                QString* error) {
  const QString outCtx = context + QStringLiteral(".output");
  if (op.contains(QStringLiteral("colorMode"))) {
    output::ColorMode cm = output::BLACK_AND_WHITE;
    if (!parseColorMode(op["colorMode"], outCtx + QStringLiteral(".colorMode"), &cm, error))
      return false;
    patch->setsColorMode = true;
    patch->updates.push_back([cm](output::OutputOptions& o) { o.colorParams.setColorMode(cm); });
  }
  std::optional<output::BinarizationMethod> bm;
  std::optional<int> delta;
  if (!parseOutputBinarization(op, context, &bm, error) || !parseOutputThreshold(op, context, &delta, error)) {
    return false;
  }
  if (bm)
    pushOptionUpdate(patch->updates, editBlackWhite, [m = *bm](auto& bw) { bw.setBinarizationMethod(m); });
  if (delta) {
    pushOptionUpdate(patch->updates, editBlackWhite, [d = *delta](auto& bw) {
      auto vals = bw.values();
      vals.thresholdAdjustment = d;
      bw.setValues(bw.getBinarizationMethod(), vals);
    });
  }
  const auto ccFlag = [&](const QString& key, auto setter) {
    std::optional<bool> v;
    if (!parseOptionalBool(op, outCtx, key, &v, error))
      return false;
    if (v)
      pushOptionUpdate(patch->updates, editColorCommon, [val = *v, setter](auto& cc) { (cc.*setter)(val); });
    return true;
  };
  if (!ccFlag(QStringLiteral("fillOffcut"), &output::ColorCommonOptions::setFillOffcut)
      || !ccFlag(QStringLiteral("fillOutsidePageBox"), &output::ColorCommonOptions::setFillOutsidePageBox)
      || !ccFlag(QStringLiteral("fillMargins"), &output::ColorCommonOptions::setFillMargins)) {
    return false;
  }
  std::optional<output::FillingColor> fillingColor;
  if (!parseMappedField(op, outCtx, QStringLiteral("fillingColor"), project_json::fills, &fillingColor, error)) {
    return false;
  }
  if (fillingColor) {
    pushOptionUpdate(patch->updates, editColorCommon, [c = *fillingColor](auto& cc) { cc.setFillingColor(c); });
  }
  std::optional<bool> normBW;
  if (!parseOptionalBool(op, outCtx, QStringLiteral("normalizeIlluminationBW"), &normBW, error))
    return false;
  if (normBW) {
    pushOptionUpdate(patch->updates, editBlackWhite, [v = *normBW](auto& bw) { bw.setNormalizeIllumination(v); });
  }
  return ccFlag(QStringLiteral("normalizeIlluminationColor"), &output::ColorCommonOptions::setNormalizeIllumination)
         && ccFlag(QStringLiteral("grayscaleOutput"), &output::ColorCommonOptions::setGrayscaleOutput);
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
    if (!parseDewarpingMode(op[dewarpKey], outCtx + QLatin1Char('.') + dewarpKey, &dm, error))
      return false;
    patch->updates.push_back([dm](output::OutputOptions& o) { o.dewarpingOptions.setDewarpingMode(dm); });
  }
  const auto dewarpFlag = [&](const QString& key, auto setter) {
    std::optional<bool> v;
    if (!parseOptionalBool(op, outCtx, key, &v, error))
      return false;
    if (v)
      patch->updates.push_back([val = *v, setter](output::OutputOptions& o) { (o.dewarpingOptions.*setter)(val); });
    return true;
  };
  std::optional<double> depth;
  if (!dewarpFlag(QStringLiteral("dewarpingPostDeskew"), &output::DewarpingOptions::setPostDeskew)
      || !dewarpFlag(QStringLiteral("dewarpingEvenOutLetterWidths"), &output::DewarpingOptions::setEvenOutLetterWidths)
      || !parseOptionalDoubleInRange(op, outCtx, QStringLiteral("depthPerception"), output::DepthPerception::minValue(),
                                     output::DepthPerception::maxValue(), &depth, error)) {
    return false;
  }
  if (depth) {
    patch->updates.push_back(
        [v = *depth](output::OutputOptions& o) { o.depthPerception = output::DepthPerception(v); });
  }
  return true;
}

bool parseBlackWhiteDetailFields(const QJsonObject& op,
                                 const QString& outCtx,
                                 output::Filter::PageSettingsPatch* patch,
                                 QString* error) {
  const auto pushBW = [&](const auto& v, auto setter) {
    if (v)
      pushOptionUpdate(patch->updates, editBlackWhite, [val = *v, setter](auto& bw) { (bw.*setter)(val); });
  };
  const auto bwFlag = [&](const QString& key, auto setter) {
    std::optional<bool> v;
    if (!parseOptionalBool(op, outCtx, key, &v, error))
      return false;
    pushBW(v, setter);
    return true;
  };
  std::optional<double> methodCoef, coloredDimming;
  std::optional<int> methodWindowSize, lowerBound, upperBound;
  if (!bwFlag(QStringLiteral("savitzkyGolaySmoothing"), &output::BlackWhiteOptions::setSavitzkyGolaySmoothingEnabled)
      || !bwFlag(QStringLiteral("morphologicalSmoothing"), &output::BlackWhiteOptions::setMorphologicalSmoothingEnabled)
      || !parseOptionalDoubleInRange(op, outCtx, QStringLiteral("methodCoef"), -1000.0, 1000.0, &methodCoef, error)
      || !parseOptionalIntAtLeast(op, outCtx, QStringLiteral("methodWindowSize"),
                                  output::BlackWhiteOptions::MIN_WINDOW_SIZE, &methodWindowSize, error)
      || !parseOptionalIntInRange(op, outCtx, QStringLiteral("lowerBound"), 0, 255, &lowerBound, error)
      || !parseOptionalIntInRange(op, outCtx, QStringLiteral("upperBound"), 0, 255, &upperBound, error)
      || !parseOptionalDoubleInRange(op, outCtx, QStringLiteral("coloredDimming"),
                                     output::BlackWhiteOptions::MIN_COLORED_DIMMING,
                                     output::BlackWhiteOptions::MAX_COLORED_DIMMING, &coloredDimming, error)) {
    return false;
  }
  if (methodCoef || methodWindowSize) {
    pushOptionUpdate(patch->updates, editBlackWhite, [methodCoef, methodWindowSize](auto& bw) {
      auto vals = bw.values();
      vals.coef = methodCoef.value_or(vals.coef);
      vals.windowSize = methodWindowSize.value_or(vals.windowSize);
      bw.setValues(bw.getBinarizationMethod(), vals);
    });
  }
  pushBW(lowerBound, &output::BlackWhiteOptions::setLowerBound);
  pushBW(upperBound, &output::BlackWhiteOptions::setUpperBound);
  pushBW(coloredDimming, &output::BlackWhiteOptions::setColoredDimming);
  return true;
}

bool parseOutputDetails(const QJsonObject& op,
                        const QString& outCtx,
                        output::Filter::PageSettingsPatch* patch,
                        QString* error) {
  using Shape = output::PictureShapeOptions;
  using Split = output::SplittingOptions;
  using Photo = output::PhotoAdjustments;
  using CC = output::ColorCommonOptions;
  using Poster = CC::PosterizationOptions;
  using BW = output::BlackWhiteOptions;
  using Seg = BW::ColorSegmenterOptions;
  auto& updates = patch->updates;

  const auto editShape = [](output::OutputOptions& o, const auto& fn) { fn(o.pictureShapeOptions); };
  const auto editSplit = [](output::OutputOptions& o, const auto& fn) { fn(o.splittingOptions); };
  const auto editPhoto = [](output::OutputOptions& o, const auto& fn) {
    auto p = o.colorParams.photoAdjustments();
    fn(p);
    o.colorParams.setPhotoAdjustments(p);
  };
  const auto editPoster = [](output::OutputOptions& o, const auto& fn) {
    editColorCommon(o, [&](CC& cc) {
      auto p = cc.getPosterizationOptions();
      fn(p);
      cc.setPosterizationOptions(p);
    });
  };
  const auto editSeg
      = [](output::OutputOptions& o, const auto& fn) { editBlackWhite(o, [&](BW& bw) { fn(bw.segmenter()); }); };

  return parseOutputGroup<Shape>(op, outCtx, "pictureShape", updates, error, editShape,
                                 [](auto& f) {
                                   f.choice("shape", &Shape::setPictureShape, project_json::shapes);
                                   f.integer("sensitivity", &Shape::setSensitivity, 0, 100);
                                   f.flag("higherSearchSensitivity", &Shape::setHigherSearchSensitivity);
                                 })
         && parseOutputGroup<Split>(op, outCtx, "splitting", updates, error, editSplit,
                                    [](auto& f) {
                                      f.flag("splitOutput", &Split::setSplitOutput);
                                      f.choice("mode", &Split::setSplittingMode, project_json::splitting);
                                      f.flag("originalBackground", &Split::setOriginalBackgroundEnabled);
                                    })
         && parseOutputGroup<Photo>(
             op, outCtx, "photoAdjustments", updates, error, editPhoto,
             [](auto& f) {
               f.integer("temperature", &Photo::setTemperature, Photo::MIN_VALUE, Photo::MAX_VALUE);
               f.integer("tint", &Photo::setTint, Photo::MIN_VALUE, Photo::MAX_VALUE);
               f.integer("contrast", &Photo::setContrast, Photo::MIN_VALUE, Photo::MAX_VALUE);
               f.integer("highlights", &Photo::setHighlights, Photo::MIN_VALUE, Photo::MAX_VALUE);
               f.integer("shadows", &Photo::setShadows, Photo::MIN_VALUE, Photo::MAX_VALUE);
               f.integer("whites", &Photo::setWhites, Photo::MIN_VALUE, Photo::MAX_VALUE);
               f.integer("blacks", &Photo::setBlacks, Photo::MIN_VALUE, Photo::MAX_VALUE);
               f.number("exposure", &Photo::setExposure, Photo::MIN_EXPOSURE, Photo::MAX_EXPOSURE);
               f.flag("keepWhite", &Photo::setKeepWhite);
             })
         && parseOutputGroup<CC>(op, outCtx, "wiener", updates, error, editColorCommon,
                                 [](auto& f) {
                                   f.number("coef", &CC::setWienerCoef, 0.0, 1.0);
                                   f.integer("windowSize", &CC::setWienerWindowSize, 3, 99);
                                 })
         && parseOutputGroup<CC>(op, outCtx, "subtractBackground", updates, error, editColorCommon,
                                 [](auto& f) {
                                   f.number("coef", &CC::setSubtractBackgroundCoef, 0.0, 1.0);
                                   f.integer("radius", &CC::setSubtractBackgroundRadius, 1, 300);
                                   f.flag("white", &CC::setSubtractBackgroundWhite);
                                 })
         && parseOutputGroup<CC>(op, outCtx, "chromaDenoise", updates, error, editColorCommon,
                                 [](auto& f) {
                                   f.flag("enabled", &CC::setChromaDenoise);
                                   f.integer("radius", &CC::setChromaRadius, 1, 10);
                                   f.integer("grayLimit", &CC::setChromaGrayLimit, 0, 255);
                                 })
         && parseOutputGroup<CC>(op, outCtx, "knn", updates, error, editColorCommon,
                                 [](auto& f) {
                                   f.knnCoef(&CC::setKnnCoef);
                                   f.integer("radius", &CC::setKnnRadius, 1, 20);
                                 })
         && parseOutputGroup<CC>(op, outCtx, "sharpen", updates, error, editColorCommon,
                                 [](auto& f) {
                                   f.number("coef", &CC::setSharpenCoef, 0.0, 3.0);
                                   f.integer("radius", &CC::setSharpenRadius, 1, 10);
                                 })
         && parseOutputGroup<Poster>(op, outCtx, "posterization", updates, error, editPoster,
                                     [](auto& f) {
                                       f.flag("enabled", &Poster::setEnabled);
                                       f.integer("level", &Poster::setLevel, 2, 255);
                                       f.flag("normalizationEnabled", &Poster::setNormalizationEnabled);
                                       f.flag("forceBlackAndWhite", &Poster::setForceBlackAndWhite);
                                     })
         && parseBlackWhiteDetailFields(op, outCtx, patch, error)
         && parseOutputGroup<Seg>(op, outCtx, "colorSegmenter", updates, error, editSeg, [](auto& f) {
              project_json::colorSegmenterFields([&](const char* key, auto member, auto... bounds) {
                if constexpr (std::is_same_v<decltype(member), bool Seg::*>) {
                  f.flag(key, member);
                } else {
                  f.integer(key, member, bounds...);
                }
              });
            });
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
  std::optional<int> dpi, dpiY;
  if (!parseOptionalIntAtLeast(op, outCtx, QStringLiteral("dpi"), output::OutputOptions::MIN_DPI, &dpi, error)
      || !parseOptionalIntAtLeast(op, outCtx, QStringLiteral("dpiY"), output::OutputOptions::MIN_DPI, &dpiY, error)) {
    return false;
  }
  if (dpi || dpiY) {
    patch.updates.push_back([dpi, dpiY](output::OutputOptions& o) {
      o.dpi = Dpi(dpi.value_or(o.dpi.horizontal()), dpiY.value_or(dpi.value_or(o.dpi.vertical())));
    });
  }
  const QString despeckleKey
      = op.contains(QStringLiteral("despeckle")) ? QStringLiteral("despeckle") : QStringLiteral("despeckleLevel");
  if (op.contains(despeckleKey)) {
    double level = 0.0;
    if (!parseDespeckle(op[despeckleKey], outCtx + QLatin1Char('.') + despeckleKey, &level, error)) {
      return false;
    }
    patch.updates.push_back([level](output::OutputOptions& o) { o.despeckleLevel = level; });
  }
  if (!parseOutputColorAndFilling(op, context, &patch, error)
      || !parseOutputDewarpingAndDepth(op, context, &patch, error)
      || !parseOptionalBool(op, outCtx, QStringLiteral("blackOnWhite"), &patch.blackOnWhite, error)
      || !parseOutputDetails(op, outCtx, &patch, error)) {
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

using ImageSelector = ProjectEditApplier::ImageSelector;
using PageSelector = ProjectEditApplier::PageSelector;

bool parseTargetDetail(const QJsonObject& obj, const QString& ctx, ImageSelector::FileTarget& target, QString* error) {
  return parseOptionalIntAtLeast(obj, ctx, QStringLiteral("page"), 1, &target.page, error);
}

bool parseTargetDetail(const QJsonObject& obj, const QString& ctx, PageSelector::FileTarget& target, QString* error) {
  const auto value = obj["side"];
  if (value.isUndefined()) {
    return true;
  }
  if (!value.isString()) {
    *error = QStringLiteral("%1.side must be \"left\" or \"right\".").arg(ctx);
    return false;
  }
  const QString side = value.toString().trimmed().toLower();
  if (side == QLatin1String("left") || side == QLatin1String("l")) {
    target.side = PageId::LEFT_PAGE;
  } else if (side == QLatin1String("right") || side == QLatin1String("r")) {
    target.side = PageId::RIGHT_PAGE;
  } else {
    *error = QStringLiteral("Invalid side \"%1\" in %2 (expected \"left\" or \"right\").").arg(value.toString(), ctx);
    return false;
  }
  return true;
}

template <typename Selector>
bool parseSelector(const QJsonValue& val, const QString& ctx, Selector* out, QString* error) {
  constexpr bool images = std::is_same_v<Selector, ImageSelector>;
  if (val.isString()) {
    const QString spec = val.toString().trimmed();
    if (spec.compare(QStringLiteral("all"), Qt::CaseInsensitive) == 0) {
      out->kind = Selector::ALL;
      return true;
    }
    if constexpr (images) {
      if (!validateImageSpecString(spec, ctx, error)) {
        return false;
      }
    } else {
      QString detail;
      if (!page_spec::validate(spec, &detail)) {
        *error = QStringLiteral("Invalid pages selector in %1: %2").arg(ctx, detail);
        return false;
      }
    }
    out->kind = Selector::SPEC_STRING;
    out->specString = spec;
    return true;
  }

  if (!val.isArray()) {
    *error
        = images
              ? QStringLiteral("%1.images must be \"all\", an image spec string, or an array of {file, page?}.")
                    .arg(ctx)
              : QStringLiteral("%1.pages must be \"all\", a page spec string, or an array of {file, side?}.").arg(ctx);
    return false;
  }
  const QString path = ctx + (images ? QStringLiteral(".images") : QStringLiteral(".pages"));
  const QJsonArray targets = val.toArray();
  if (targets.isEmpty()) {
    *error = QStringLiteral("%1 array must not be empty.").arg(path);
    return false;
  }
  const QString detail = images ? QStringLiteral("page") : QStringLiteral("side");
  const std::set<QString> keys{QStringLiteral("file"), detail};
  out->kind = Selector::FILE_OBJECT_LIST;
  for (int i = 0; i < targets.size(); ++i) {
    const QString item = QStringLiteral("%1[%2]").arg(path).arg(i);
    if (!targets[i].isObject()) {
      *error = QStringLiteral("%1 must be an object {file, %2?}.").arg(item, detail);
      return false;
    }
    const auto obj = targets[i].toObject();
    if (!checkAllowedKeys(obj, item, keys, error)) {
      return false;
    }
    typename Selector::FileTarget target;
    target.file = obj["file"].toString().trimmed();
    if (target.file.isEmpty()) {
      *error = QStringLiteral("%1 requires a non-empty \"file\" string.").arg(item);
      return false;
    }
    if (!parseTargetDetail(obj, item, target, error)) {
      return false;
    }
    out->fileTargets.push_back(std::move(target));
  }
  return true;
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

  if (!page_spec::matchImages(allImages, part, std::nullopt, matched)) {
    *error = QStringLiteral("%1: no image in the project matches \"%2\".").arg(ctx, part);
    return false;
  }
  return true;
}

bool resolveSpecStringSelector(const QString& spec,
                               const PageSequence& images,
                               const QString& ctx,
                               std::set<ImageId>* matched,
                               QString* error) {
  static const QRegularExpression sep(QStringLiteral("[,;]"));
  for (const QString& part : spec.split(sep)) {
    if (!resolveImageSpecToken(part.trimmed(), images, ctx, matched, error)) {
      return false;
    }
  }
  return true;
}

template <typename Selector, typename Id>
bool resolveSelection(const Selector& selector,
                      const PageSequence& sequence,
                      const QString& ctx,
                      std::vector<Id>* result,
                      QString* error) {
  constexpr bool images = std::is_same_v<Selector, ImageSelector>;
  std::set<Id> matched;
  if (selector.kind == Selector::SPEC_STRING) {
    if (!resolveSpecStringSelector(selector.specString, sequence, ctx, &matched, error)) {
      return false;
    }
  } else if (selector.kind == Selector::FILE_OBJECT_LIST) {
    for (const auto& target : selector.fileTargets) {
      if constexpr (images) {
        if (!page_spec::matchImages(sequence, target.file, target.page, &matched)) {
          *error = QStringLiteral("%1: no image matches file \"%2\".").arg(ctx, target.file);
          return false;
        }
      } else if (!page_spec::matchPages(sequence, target.file, target.side, &matched)) {
        *error = QStringLiteral("%1: no page matches file \"%2\".").arg(ctx, target.file);
        return false;
      }
    }
  }
  // Apply edits in project order. "all" needs no intermediate set.
  for (const PageInfo& page : sequence) {
    if constexpr (images) {
      if (selector.kind == Selector::ALL || matched.count(page.imageId())) {
        result->push_back(page.imageId());
      }
    } else if (selector.kind == Selector::ALL || matched.count(page.id())) {
      result->push_back(page.id());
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

void applyProjectToProcessingOptions(const ProjectEditApplier::ProjectPatch& patch, ProcessingOptions& opts) {
  assignIfSet(patch.ocrLanguages, opts.ocr.languages);
  assignIfSet(patch.ocrPageLayout, opts.ocr.pageLayout);
  assignIfSet(patch.exportFormats, opts.formats);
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

template <typename Target>
void applyPageDetection(const ProjectEditApplier::PageDetectionPatch& patch, Target& target, Units units) {
  if (patch.boxMM) {
    target.setPageDetectionBox(sizeMMToUnits(*patch.boxMM, units));
  }
  if (patch.tolerance) {
    target.setPageDetectionTolerance(*patch.tolerance);
  }
}

void applyProjectDefaults(const ProjectEditApplier::ProjectPatch& project, DefaultParams& target) {
  if (project.outputSizeOptions) {
    auto layout = target.getPageLayoutParams();
    layout.setOutputSizeOptions(
        mergeOutputSizeOptions(layout.getOutputSizeOptions(), *project.outputSizeOptions, target.getUnits()));
    target.setPageLayoutParams(layout);
  }
  if (project.pageDetection) {
    auto content = target.getSelectContentParams();
    applyPageDetection(*project.pageDetection, content, target.getUnits());
    target.setSelectContentParams(content);
  }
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
  }
  if (project.pageDetection) {
    applyPageDetection(*project.pageDetection, *stages.selectContentFilter()->settings(), MILLIMETRES);
  }
  applyProjectDefaults(project, *stages.defaultParams());
}

OrthogonalRotation rotationFromDegrees(const int deg) {
  OrthogonalRotation rot;
  for (int i = 0; i < (deg / 90); ++i) {
    rot.nextClockwiseDirection();
  }
  return rot;
}

Margins mergeMargins(const ProjectEditApplier::MarginsPatch& patch, const Margins& base, Units units) {
  const auto merge
      = [units](const std::optional<double>& mm, double current) { return mm ? mmToUnits(*mm, units) : current; };
  return Margins(merge(patch.left, base.left()), merge(patch.top, base.top()), merge(patch.right, base.right()),
                 merge(patch.bottom, base.bottom()));
}

void applyDefaultMargins(const ProjectEditApplier::MarginsPatch& margins, DefaultParams& target) {
  auto pl = target.getPageLayoutParams();
  pl.setHardMargins(mergeMargins(margins, pl.getHardMargins(), target.getUnits()));
  if (margins.autoMargins) {
    pl.setAutoMargins(*margins.autoMargins);
  }
  if (margins.alignment) {
    pl.setAlignment(mergeAlignment(pl.getAlignment(), *margins.alignment));
  }
  target.setPageLayoutParams(pl);
}

void applyDefaultOutput(const output::Filter::PageSettingsPatch& patch, DefaultParams& target) {
  auto op = target.getOutputParams();
  patch.applyTo(op);
  target.setOutputParams(op);
}

select_content::DetectionOptions mergeDetectionOptions(select_content::DetectionOptions base,
                                                       const ProjectEditApplier::DetectionOptionsPatch& patch) {
  if (patch.fillFactor) {
    base.setFillFactor(*patch.fillFactor);
  }
  if (patch.borderTolerance) {
    base.setBorderTolerance(*patch.borderTolerance);
  }
  if (patch.ignorePageBox) {
    base.setIgnorePageBox(*patch.ignorePageBox);
  }
  return base;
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
    sc.setDetectionOptions(mergeDetectionOptions(sc.getDetectionOptions(), *patch.detectionOptions));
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
  if (!parseSelector(entryObj["images"], ctx, &out->images, error)) {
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
  if (!parseSelector(entryObj["pages"], ctx, &out->pages, error)) {
    return false;
  }
  if (out->patches.empty()) {
    *error = QStringLiteral("%1 specifies no settings to change.").arg(ctx);
    return false;
  }
  return true;
}

template <typename Entry>
bool parseEditsArray(const QJsonObject& root,
                     const QString& key,
                     std::vector<Entry>* out,
                     bool (*parseEntry)(const QJsonValue&, int, Entry*, QString*),
                     QString* error) {
  const auto value = root[key];
  if (value.isUndefined()) {
    return true;
  }
  if (!value.isArray()) {
    *error = QStringLiteral("%1 must be an array.").arg(key);
    return false;
  }
  const QJsonArray entries = value.toArray();
  for (int i = 0; i < entries.size(); ++i) {
    Entry entry;
    if (!parseEntry(entries[i], i, &entry, error)) {
      return false;
    }
    out->push_back(std::move(entry));
  }
  return true;
}

template <typename Id, typename Patch>
struct ResolvedEdit {
  std::vector<Id> targets;
  const Patch& patches;
};

using ResolvedImageEdit = ResolvedEdit<ImageId, ProjectEditApplier::ImagePatches>;
using ResolvedPageEdit = ResolvedEdit<PageId, ProjectEditApplier::StepPatches>;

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

bool applySingleHalfRemoval(ProjectPages& pages,
                            const ImageId& imageId,
                            const PageId::SubPage side,
                            const bool remove,
                            QString* error) {
  const PageInfo info = pages.findImageInfo(imageId);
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
    const PageInfo simInfo = simPages.findImageInfo(imageId);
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
  const ProjectEditApplier::ImagePatches& p = edit.patches;
  for (const ImageId& imageId : edit.targets) {
    if (!simulateSingleImageLayout(p, doc, imageId, simPages, simRotations, simLayouts, error)) {
      return false;
    }
  }
  return true;
}

template <typename Entry, typename Id, typename Patch, typename Select>
bool resolveEdits(const std::vector<Entry>& edits,
                  const PageSequence& sequence,
                  const QString& key,
                  std::vector<ResolvedEdit<Id, Patch>>& result,
                  QString* error,
                  Select select) {
  result.reserve(edits.size());
  for (size_t i = 0; i < edits.size(); ++i) {
    const auto* selector = select(edits[i]);
    if (!selector) {
      continue;
    }
    const QString ctx = QStringLiteral("%1[%2]").arg(key).arg(i);
    std::vector<Id> targets;
    if (!resolveSelection(*selector, sequence, ctx, &targets, error)) {
      return false;
    }
    result.push_back({std::move(targets), edits[i].patches});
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
    const auto base
        = updated.detectionOptions().value_or(stages.defaultParams()->getSelectContentParams().getDetectionOptions());
    updated.setDetectionOptions(mergeDetectionOptions(base, *sc.detectionOptions));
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
    plSettings->setHardMarginsMM(pid, mergeMargins(mg, plSettings->getHardMarginsMM(pid), MILLIMETRES));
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
  if (op.setsColorMode && report) {
    report->explicitColorModePages.insert(pid);
  }
}

void applyImageEdit(const ResolvedImageEdit& edit,
                    ProjectPages& pages,
                    StageSequence& stages,
                    ProjectEditApplier::ApplyReport* report) {
  const ProjectEditApplier::ImagePatches& p = edit.patches;
  for (const ImageId& imageId : edit.targets) {
    PageInfo info = pages.findImageInfo(imageId);
    if (p.dpi) {
      const ImageMetadata updatedMeta(info.metadata().size(), *p.dpi);
      pages.updateImageMetadata(imageId, updatedMeta);
      info = pages.findImageInfo(imageId);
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
  }
}

void applyEditToPages(const ResolvedPageEdit& edit,
                      const std::map<PageId, PageInfo>& pageInfoById,
                      StageSequence& stages,
                      ProjectEditApplier::ApplyReport* report) {
  const ProjectEditApplier::StepPatches& p = edit.patches;
  for (const PageId& pid : edit.targets) {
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

  if (!parseEditsArray(root, QStringLiteral("imageEdits"), &parsed.imageEdits, parseImageEditEntry, error)
      || !parseEditsArray(root, QStringLiteral("edits"), &parsed.edits, parseEditEntry, error)) {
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
    applyProjectDefaults(*doc.project, startValues);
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

  std::vector<ResolvedImageEdit> updates;
  if (!resolveEdits(doc.imageEdits, allImages, QStringLiteral("imageEdits"), updates, error,
                    [](const auto& entry) { return entry.patches.dpi ? &entry.images : nullptr; })) {
    return false;
  }
  for (const auto& upd : updates) {
    for (const ImageId& id : upd.targets) {
      const auto [fileIdx, imgIdx] = indexById.at(id);
      (*files)[fileIdx].imageInfo()[imgIdx].setDpi(*upd.patches.dpi);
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
  std::map<ImageId, OrthogonalRotation> simRotations;
  std::map<ImageId, page_split::LayoutType> simLayouts;
  for (const PageInfo& img : allImages) {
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
  if (!resolveEdits(doc.imageEdits, allImages, QStringLiteral("imageEdits"), resolvedImageEdits, error,
                    [](const auto& entry) { return &entry.images; })) {
    return false;
  }
  for (const ResolvedImageEdit& imgEdit : resolvedImageEdits) {
    if (!simulateImageEditLayout(imgEdit, doc, simPages, simRotations, simLayouts, error)) {
      return false;
    }
  }

  std::vector<ResolvedPageEdit> resolvedEdits;
  if (!resolveEdits(doc.edits, simPages.toPageSequence(PAGE_VIEW), QStringLiteral("edits"), resolvedEdits, error,
                    [](const auto& entry) { return &entry.pages; })) {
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
    applyImageEdit(imgEdit, *session.pages, stages, report);
  }

  const PageSequence updatedPages = session.pages->toPageSequence(PAGE_VIEW);
  std::map<PageId, PageInfo> pageInfoById;
  for (const PageInfo& info : updatedPages) {
    pageInfoById.emplace(info.id(), info);
  }
  for (const ResolvedPageEdit& edit : resolvedEdits) {
    applyEditToPages(edit, pageInfoById, stages, report);
  }

  return true;
}
