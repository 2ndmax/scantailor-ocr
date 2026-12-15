// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <algorithm>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <limits>
#include <type_traits>
#include <utility>

#include "AutoManualMode.h"
#include "Dpi.h"
#include "ProjectEditApplier.h"
#include "ProjectEditSelectors.h"
#include "ProjectJsonValues.h"
#include "filters/deskew/Params.h"
#include "filters/deskew/SkewDetection.h"
#include "filters/output/OutputOptions.h"
#include "filters/page_layout/OutputSizeOptions.h"
#include "filters/select_content/DetectionOptions.h"

namespace {

template <typename EnumT, size_t N>
bool parseChoiceValue(const QJsonValue& val,
                      const QString& fieldCtx,
                      const project_json::Choice<EnumT> (&entries)[N],
                      const QString& invalidLabel,
                      EnumT* out,
                      QString* error,
                      std::initializer_list<EnumT> allowed = {}) {
  if (!val.isString()) {
    *error = QStringLiteral("%1 must be a string.").arg(fieldCtx);
    return false;
  }
  const auto value = project_json::lookup(entries, val.toString());
  if (value && (!allowed.size() || std::find(allowed.begin(), allowed.end(), *value) != allowed.end())) {
    *out = *value;
    return true;
  }
  *error = QStringLiteral("Unknown %1 \"%2\" in %3.").arg(invalidLabel, val.toString(), fieldCtx);
  return false;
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
  EnumT value{};
  if (!parseChoiceValue(obj[key], ctx + QLatin1Char('.') + key, entries, QStringLiteral("value"), &value, error,
                        allowed)) {
    return false;
  }
  *out = value;
  return true;
}

bool parseAutoManualMode(const QJsonValue& val, const QString& ctx, AutoManualMode* out, QString* error) {
  if (!val.isString()) {
    *error = QStringLiteral("%1 must be \"auto\" or \"manual\".").arg(ctx);
    return false;
  }
  static constexpr project_json::Choice<AutoManualMode> kChoices[] = {
      {"auto", MODE_AUTO},
      {"manual", MODE_MANUAL},
  };
  if (const auto value = project_json::lookup(kChoices, val.toString())) {
    *out = *value;
    return true;
  }
  *error = QStringLiteral("Invalid mode \"%1\" in %2 (expected \"auto\" or \"manual\").").arg(val.toString(), ctx);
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
    static constexpr project_json::Choice<double> kNames[] = {
        {"off", 0.0},
        {"cautious", 1.0},
        {"normal", 2.0},
        {"aggressive", 3.0},
    };
    if (const auto level = project_json::lookup(kNames, val.toString())) {
      *out = *level;
      return true;
    }
  }
  *error = QStringLiteral("Invalid despeckle value in %1 (use off/cautious/normal/aggressive or 0..3).").arg(ctx);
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
  const double v = obj[key].toDouble(std::numeric_limits<double>::quiet_NaN());
  if (!std::isfinite(v) || ((v != 0.0) && ((v < 0.01) || (v > 1.0)))) {
    *error = QStringLiteral("%1.%2 must be 0.0 or a number in [0.01, 1.0].").arg(ctx, key);
    return false;
  }
  *out = (v == 0.0) ? 0.0 : v;
  return true;
}

bool parseNonNegativeDouble(const QJsonObject& obj,
                            const QString& ctx,
                            const QString& key,
                            std::optional<double>* out,
                            QString* error) {
  if (!obj.contains(key)) {
    return true;
  }
  if (!obj[key].isDouble()) {
    *error = QStringLiteral("%1.%2 must be a non-negative number.").arg(ctx, key);
    return false;
  }
  const double v = obj[key].toDouble();
  if (!std::isfinite(v) || (v < 0.0)) {
    *error = QStringLiteral("%1.%2 must be >= 0.").arg(ctx, key);
    return false;
  }
  *out = v;
  return true;
}

class PatchFields;

bool parsePoint01(const QJsonValue& val, const QString& ctx, QPointF* out, QString* error);
bool parseNormalizedRect01(const QJsonValue& val, const QString& fieldCtx, QRectF* out, QString* error);
bool parseOptionalSizeMM(const QJsonObject& obj,
                         const QString& ctx,
                         const QString& key,
                         std::optional<QSizeF>* out,
                         QString* error,
                         bool allowZero = true);

// Each field declaration also marks the key as known. Unknown keys take precedence
// over invalid values, and value errors follow declaration order, as in --apply v1.
class PatchFields {
 public:
  PatchFields(const QJsonObject& obj, const QString& ctx) : m_obj(obj), m_ctx(ctx), m_unknown(obj.keys()) {}

  void allow(const QString& key) { m_unknown.removeOne(key); }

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

  void nonNegative(const QString& key, std::optional<double>& dst) {
    if (take(key)) {
      parseNonNegativeDouble(m_obj, m_ctx, key, &dst, &m_error);
    }
  }

  void sizeMM(const QString& key, std::optional<QSizeF>& dst, bool allowZero = true) {
    if (take(key)) {
      parseOptionalSizeMM(m_obj, m_ctx, key, &dst, &m_error, allowZero);
    }
  }

  void rect01(const QString& key, std::optional<QRectF>& dst) {
    if (take(key)) {
      QRectF rect;
      if (parseNormalizedRect01(m_obj[key], m_ctx + QLatin1Char('.') + key, &rect, &m_error)) {
        dst = rect;
      }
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

  template <typename Fn>
  void custom(const QString& key, Fn&& fn) {
    if (take(key)) {
      fn(m_obj[key], m_ctx + QLatin1Char('.') + key, &m_error);
    }
  }

  template <typename Patch, typename Read>
  void group(const QString& key, std::optional<Patch>& target, Read&& read) {
    custom(key, [&](const QJsonValue& value, const QString& subCtx, QString* error) {
      if (!value.isObject()) {
        *error = QStringLiteral("%1 must be an object.").arg(subCtx);
        return;
      }
      PatchFields subFields(value.toObject(), subCtx);
      Patch patch;
      read(subFields, patch);
      if (subFields.valid(error)) {
        target = std::move(patch);
      }
    });
  }

  bool checkUnknown(QString* error) const {
    if (!m_unknown.isEmpty()) {
      *error = QStringLiteral("Unknown field \"%1\" in %2.").arg(m_unknown.first(), m_ctx);
      return false;
    }
    return true;
  }

  bool valid(QString* error) const {
    if (!checkUnknown(error)) {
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

  QJsonObject m_obj;
  QString m_ctx;
  QStringList m_unknown;
  QString m_error;
};

bool parseOptionalSizeMM(const QJsonObject& obj,
                         const QString& ctx,
                         const QString& key,
                         std::optional<QSizeF>* out,
                         QString* error,
                         const bool allowZero) {
  if (!obj.contains(key)) {
    return true;
  }
  const QString fieldCtx = ctx + QLatin1Char('.') + key;
  if (!obj[key].isObject()) {
    *error = QStringLiteral("%1 must be an object with width and height.").arg(fieldCtx);
    return false;
  }
  const QJsonObject sz = obj[key].toObject();
  PatchFields fields(sz, fieldCtx);
  fields.allow(QStringLiteral("width"));
  fields.allow(QStringLiteral("height"));
  if (!fields.checkUnknown(error)) {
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

bool parsePoint01(const QJsonValue& val, const QString& ctx, QPointF* out, QString* error) {
  if (!val.isObject()) {
    *error = QStringLiteral("%1 must be an object with x and y.").arg(ctx);
    return false;
  }
  const QJsonObject obj = val.toObject();
  PatchFields fields(obj, ctx);
  fields.allow(QStringLiteral("x"));
  fields.allow(QStringLiteral("y"));
  if (!fields.checkUnknown(error)) {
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

bool parseNormalizedRect01(const QJsonValue& val, const QString& fieldCtx, QRectF* out, QString* error) {
  if (!val.isObject()) {
    *error = QStringLiteral("%1 must be an object {x, y, w, h}.").arg(fieldCtx);
    return false;
  }
  const QJsonObject box = val.toObject();
  PatchFields fields(box, fieldCtx);
  fields.allow(QStringLiteral("x"));
  fields.allow(QStringLiteral("y"));
  fields.allow(QStringLiteral("w"));
  fields.allow(QStringLiteral("h"));
  if (!fields.checkUnknown(error)) {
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

bool parseLayoutDirectionValue(const QJsonValue& val, std::optional<Qt::LayoutDirection>* out, QString* error) {
  if (!val.isString()) {
    *error = QStringLiteral("project.layoutDirection must be \"LTR\" or \"RTL\".");
    return false;
  }
  const QString dir = val.toString().trimmed().toUpper();
  if (dir == QLatin1String("LTR")) {
    *out = Qt::LeftToRight;
    return true;
  }
  if (dir == QLatin1String("RTL")) {
    *out = Qt::RightToLeft;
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

bool parseOcrObject(const QJsonValue& val, const QString& ctx, ProjectEditApplier::ProjectPatch* out, QString* error) {
  if (!val.isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(ctx);
    return false;
  }
  const QJsonObject ocrObj = val.toObject();
  PatchFields fields(ocrObj, ctx);
  fields.custom(QStringLiteral("languages"), [&](const QJsonValue& langsVal, const QString&, QString* err) {
    QStringList langs;
    if (parseOcrLanguagesList(langsVal, &langs, err)) {
      out->ocrLanguages = std::move(langs);
    }
  });
  fields.choice(QStringLiteral("pageLayout"), out->ocrPageLayout, project_json::ocrLayouts);
  return fields.valid(error);
}

bool parseExportFormatsValue(const QJsonValue& fmtVal, std::optional<ProcessingOptions::Formats>* out, QString* error) {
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
  *out = fmts;
  return true;
}

bool parseProjectPatch(const QJsonObject& obj, ProjectEditApplier::ProjectPatch* out, QString* error) {
  using C = PdfCompression;
  using Tiff = TiffWriter::Compression;
  const QString ctx = QStringLiteral("project");
  PatchFields fields(obj, ctx);
  fields.custom(QStringLiteral("layoutDirection"), [&](const QJsonValue& v, const QString&, QString* err) {
    parseLayoutDirectionValue(v, &out->layoutDirection, err);
  });
  fields.custom(QStringLiteral("ocr"),
                [&](const QJsonValue& v, const QString& c, QString* err) { parseOcrObject(v, c, out, err); });
  fields.custom(QStringLiteral("exportFormats"), [&](const QJsonValue& v, const QString&, QString* err) {
    parseExportFormatsValue(v, &out->exportFormats, err);
  });
  fields.group(QStringLiteral("pdf"), out->pdf, [](PatchFields& f, ProjectEditApplier::PdfPatch& p) {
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
  });
  fields.group(QStringLiteral("tiffCompression"), out->tiffCompression,
               [](PatchFields& f, ProjectEditApplier::TiffCompressionPatch& p) {
                 f.choice(
                     "bw", p.bw, project_json::tiff,
                     {COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_DEFLATE, COMPRESSION_LZMA, COMPRESSION_CCITTFAX4});
                 f.choice("color", p.color, project_json::tiff,
                          {COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_DEFLATE, COMPRESSION_LZMA, COMPRESSION_JPEG});
                 f.integer("jpegQuality", p.jpegQuality, Tiff::MIN_JPEG_QUALITY, Tiff::MAX_JPEG_QUALITY);
                 f.choice("palette", p.palette, project_json::tiff,
                          {COMPRESSION_NONE, COMPRESSION_LZW, COMPRESSION_DEFLATE, COMPRESSION_LZMA});
               });
  fields.flag(QStringLiteral("blackOnWhiteDetection"), out->blackOnWhiteDetection);
  fields.flag(QStringLiteral("blackOnWhiteAtOutput"), out->blackOnWhiteAtOutput);
  fields.group(QStringLiteral("outputSizeOptions"), out->outputSizeOptions,
               [](PatchFields& f, ProjectEditApplier::OutputSizeOptionsPatch& p) {
                 f.flag("ownTargetSize", p.ownTargetSize);
                 f.sizeMM("targetSizeMM", p.targetSizeMM);
                 f.integer("maxEnlargePercent", p.maxEnlargePercent, 100, 1000);
                 f.integer("minReducePercent", p.minReducePercent, 1, 100);
               });
  fields.group(QStringLiteral("pageDetection"), out->pageDetection,
               [](PatchFields& f, ProjectEditApplier::PageDetectionPatch& p) {
                 f.sizeMM("boxMM", p.boxMM);
                 f.number("tolerance", p.tolerance, 0.0, 1.0);
               });
  return fields.valid(error);
}

bool parseFixOrientationPatch(const QJsonObject& obj,
                              const QString& context,
                              const bool isDefaults,
                              std::optional<ProjectEditApplier::FixOrientationPatch>* out,
                              QString* error) {
  if (!obj.contains(QStringLiteral("fixOrientation"))) {
    return true;
  }
  const QString foCtx = context + QStringLiteral(".fixOrientation");
  if (!obj["fixOrientation"].isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(foCtx);
    return false;
  }
  const QJsonObject fo = obj["fixOrientation"].toObject();
  ProjectEditApplier::FixOrientationPatch patch;
  PatchFields fields(fo, foCtx);
  fields.custom(QStringLiteral("rotation"), [&](const QJsonValue& val, const QString& fieldCtx, QString* err) {
    const auto deg = integerInRange(val, 0, 270);
    if (!deg || (*deg % 90 != 0)) {
      *err = QStringLiteral("%1 must be 0, 90, 180 or 270.").arg(fieldCtx);
      return;
    }
    patch.rotationDeg = deg;
  });
  if (!isDefaults) {
    fields.group(QStringLiteral("trim"), patch.trim, [](PatchFields& f, ProjectEditApplier::ImageTrimPatch& p) {
      f.flag("enabled", p.enabled);
      f.atLeast("left", p.left, 0);
      f.atLeast("top", p.top, 0);
      f.atLeast("right", p.right, 0);
      f.atLeast("bottom", p.bottom, 0);
    });
  }
  if (!fields.valid(error)) {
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
    PatchFields fields(slObj, context);
    fields.allow(QStringLiteral("p1"));
    fields.allow(QStringLiteral("p2"));
    if (!fields.checkUnknown(error)) {
      return false;
    }
    return parsePoint01(slObj["p1"], context + QStringLiteral(".p1"), &out->p1, error)
           && parsePoint01(slObj["p2"], context + QStringLiteral(".p2"), &out->p2, error);
  }
  *error = QStringLiteral("%1 must be a number in (0,1) or {p1, p2}.").arg(context);
  return false;
}

bool parseSplitLinesArray(const QJsonValue& val,
                          const QString& ctx,
                          std::vector<ProjectEditApplier::SplitLineSpec>* out,
                          QString* error) {
  if (!val.isArray()) {
    *error = QStringLiteral("%1 must be an array.").arg(ctx);
    return false;
  }
  const QJsonArray arr = val.toArray();
  if (arr.isEmpty() || (arr.size() > 2)) {
    *error = QStringLiteral("%1 must contain 1 or 2 split lines.").arg(ctx);
    return false;
  }
  for (int i = 0; i < arr.size(); ++i) {
    ProjectEditApplier::SplitLineSpec spec;
    if (!parseSplitLineSpec(arr[i], QStringLiteral("%1[%2]").arg(ctx).arg(i), &spec, error)) {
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
  const QString psCtx = context + QStringLiteral(".pageSplit");
  if (!obj["pageSplit"].isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(psCtx);
    return false;
  }
  const QJsonObject ps = obj["pageSplit"].toObject();
  ProjectEditApplier::PageSplitPatch patch;
  PatchFields fields(ps, psCtx);
  fields.custom(QStringLiteral("layoutType"), [&](const QJsonValue& val, const QString& fieldCtx, QString* err) {
    page_split::LayoutType lt = page_split::AUTO_LAYOUT_TYPE;
    if (parseChoiceValue(val, fieldCtx, project_json::layouts, QStringLiteral("layoutType"), &lt, err)) {
      patch.layoutType = lt;
    }
  });
  static constexpr project_json::Choice<page_split::SplitDetectionMethod> kDetectionMethodMap[] = {
      {"edges", page_split::EDGES_DETECTION},
      {"spine-line", page_split::SPINE_LINE_DETECTION},
  };
  fields.choice(QStringLiteral("detectionMethod"), patch.detectionMethod, kDetectionMethodMap);
  if (!isDefaults) {
    fields.custom(QStringLiteral("mode"), [&](const QJsonValue& val, const QString& fieldCtx, QString* err) {
      AutoManualMode m = MODE_AUTO;
      if (parseAutoManualMode(val, fieldCtx, &m, err)) {
        patch.mode = m;
      }
    });
    fields.custom(QStringLiteral("splitLine"), [&](const QJsonValue& val, const QString& fieldCtx, QString* err) {
      ProjectEditApplier::SplitLineSpec spec;
      if (parseSplitLineSpec(val, fieldCtx, &spec, err)) {
        patch.splitLines.push_back(spec);
      }
    });
    fields.custom(QStringLiteral("splitLines"), [&](const QJsonValue& val, const QString& fieldCtx, QString* err) {
      parseSplitLinesArray(val, fieldCtx, &patch.splitLines, err);
    });
  }
  if (!fields.checkUnknown(error)) {
    return false;
  }
  if (!isDefaults && ps.contains(QStringLiteral("splitLine")) && ps.contains(QStringLiteral("splitLines"))) {
    *error
        = QStringLiteral("Contradiction in %1.pageSplit: use either splitLine or splitLines, not both.").arg(context);
    return false;
  }
  if (!fields.valid(error) || !validatePageSplitPatch(patch, context, error)) {
    return false;
  }
  *out = std::move(patch);
  return true;
}

bool parseDeskewAngle(const QJsonValue& val,
                      const QString& fieldCtx,
                      const double maxAbs,
                      std::optional<double>* out,
                      QString* error) {
  if (!val.isDouble()) {
    *error = QStringLiteral("%1 must be a number.").arg(fieldCtx);
    return false;
  }
  const double angle = val.toDouble();
  if (!std::isfinite(angle) || (angle < -maxAbs) || (angle > maxAbs)) {
    *error = QStringLiteral("%1 must be within [-%2, %2].").arg(fieldCtx).arg(maxAbs);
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
  const QString dkCtx = context + QStringLiteral(".deskew");
  if (!obj["deskew"].isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(dkCtx);
    return false;
  }
  const QJsonObject dk = obj["deskew"].toObject();
  ProjectEditApplier::DeskewPatch patch;
  PatchFields fields(dk, dkCtx);
  fields.custom(QStringLiteral("mode"), [&](const QJsonValue& val, const QString& fieldCtx, QString* err) {
    AutoManualMode m = MODE_AUTO;
    if (parseAutoManualMode(val, fieldCtx, &m, err)) {
      patch.mode = m;
    }
  });
  fields.custom(QStringLiteral("angleDeg"), [&](const QJsonValue& val, const QString& fieldCtx, QString* err) {
    parseDeskewAngle(val, fieldCtx, deskew::MAX_DESKEW_ANGLE_DEG, &patch.angleDegGui, err);
  });
  fields.custom(QStringLiteral("obliqueMode"), [&](const QJsonValue& val, const QString& fieldCtx, QString* err) {
    AutoManualMode om = MODE_AUTO;
    if (parseAutoManualMode(val, fieldCtx, &om, err)) {
      patch.obliqueMode = om;
    }
  });
  if (!isDefaults) {
    fields.custom(QStringLiteral("obliqueDeg"), [&](const QJsonValue& val, const QString& fieldCtx, QString* err) {
      parseDeskewAngle(val, fieldCtx, deskew::MAX_OBLIQUE_ANGLE_DEG, &patch.obliqueDeg, err);
    });
  }
  static constexpr project_json::Choice<deskew::SkewDetection> kDeskewDetectionMap[] = {
      {"content", deskew::DETECT_CONTENT},
      {"top-edge", deskew::DETECT_TOP_EDGE},
  };
  fields.choice(QStringLiteral("detection"), patch.detection, kDeskewDetectionMap);
  if (!fields.valid(error)) {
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
  using Options = select_content::DetectionOptions;
  ProjectEditApplier::SelectContentPatch patch;
  PatchFields fields(sc, scCtx);
  if (isDefaults) {
    fields.custom(QStringLiteral("mode"), [&](const QJsonValue& val, const QString& fieldCtx, QString* err) {
      AutoManualMode m = MODE_AUTO;
      if (parseAutoManualMode(val, fieldCtx, &m, err)) {
        patch.mode = m;
      }
    });
    fields.sizeMM(QStringLiteral("pageRectSize"), patch.pageRectSizeMM, false);
  } else {
    fields.choice(QStringLiteral("mode"), patch.mode, project_json::modes);
    fields.rect01(QStringLiteral("contentBox"), patch.contentBoxRel);
    fields.rect01(QStringLiteral("pageRect"), patch.pageRectRel);
  }
  fields.choice(QStringLiteral("pageDetectionMode"), patch.pageDetectionMode, project_json::modes);
  fields.flag(QStringLiteral("fineTuneCorners"), patch.fineTuneCorners);
  fields.group(QStringLiteral("detectionOptions"), patch.detectionOptions,
               [](PatchFields& f, ProjectEditApplier::DetectionOptionsPatch& p) {
                 f.integer("fillFactor", p.fillFactor, Options::MIN_FILL_FACTOR, Options::MAX_FILL_FACTOR);
                 f.integer("borderTolerance", p.borderTolerance, 0, Options::MAX_BORDER_TOLERANCE);
                 f.flag("ignorePageBox", p.ignorePageBox);
               });
  if (!fields.valid(error) || !validateSelectContentPatch(patch, context, error)) {
    return false;
  }
  out->selectContent = patch;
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
  const QString ctx = context + QStringLiteral(".margins.alignment");
  ProjectEditApplier::AlignmentPatch ap;
  PatchFields fields(al, ctx);
  fields.custom(QStringLiteral("vertical"), [&](const QJsonValue& v, const QString&, QString* err) {
    ap.vertical = project_json::lookup(project_json::vertical, v.toString());
    if (!ap.vertical) {
      *err = QStringLiteral("Invalid vertical alignment \"%1\" in %2.").arg(v.toString(), context);
    }
  });
  fields.custom(QStringLiteral("horizontal"), [&](const QJsonValue& v, const QString&, QString* err) {
    ap.horizontal = project_json::lookup(project_json::horizontal, v.toString());
    if (!ap.horizontal) {
      *err = QStringLiteral("Invalid horizontal alignment \"%1\" in %2.").arg(v.toString(), context);
    }
  });
  fields.flag(QStringLiteral("null"), ap.isNull);
  fields.flag(QStringLiteral("scaleToFit"), ap.scaleToFit);
  if (!fields.valid(error)) {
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
  const QString mgCtx = context + QStringLiteral(".margins");
  if (!obj["margins"].isObject()) {
    *error = QStringLiteral("%1 must be an object.").arg(mgCtx);
    return false;
  }
  ProjectEditApplier::MarginsPatch patch;
  PatchFields fields(obj["margins"].toObject(), mgCtx);
  fields.nonNegative(QStringLiteral("top"), patch.top);
  fields.nonNegative(QStringLiteral("bottom"), patch.bottom);
  fields.nonNegative(QStringLiteral("left"), patch.left);
  fields.nonNegative(QStringLiteral("right"), patch.right);
  fields.flag(QStringLiteral("autoMargins"), patch.autoMargins);
  fields.custom(QStringLiteral("alignment"), [&](const QJsonValue& v, const QString&, QString* err) {
    ProjectEditApplier::AlignmentPatch ap;
    if (parseAlignmentPatch(v, context, &ap, err)) {
      patch.alignment = ap;
    }
  });
  if (!fields.valid(error)) {
    return false;
  }
  out->margins = patch;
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
    if (v) {
      m_ops.push_back([setter, val = *v](Target& target) { (target.*setter)(val); });
    }
  }
  template <typename Setter, typename T, size_t N>
  void choice(const QString& key, Setter setter, const project_json::Choice<T> (&choices)[N]) {
    std::optional<T> v;
    m_fields.choice(key, v, choices);
    if (v) {
      m_ops.push_back([setter, val = *v](Target& target) { (target.*setter)(val); });
    }
  }

  std::vector<std::function<void(Target&)>> takeOps() { return std::move(m_ops); }

 private:
  PatchFields& m_fields;
  std::vector<std::function<void(Target&)>> m_ops;
};

template <typename Target, typename Access, typename Read>
void registerOutputGroup(PatchFields& parentFields,
                         const QString& key,
                         std::vector<std::function<void(output::OutputOptions&)>>& updates,
                         Access access,
                         Read read) {
  parentFields.custom(key, [&](const QJsonValue& value, const QString& ctx, QString* error) {
    if (!value.isObject()) {
      *error = QStringLiteral("%1 must be an object.").arg(ctx);
      return;
    }
    PatchFields fields(value.toObject(), ctx);
    OutputGroupSetter<Target> setter(fields);
    read(setter);
    if (!fields.valid(error)) {
      return;
    }
    if (auto ops = setter.takeOps(); !ops.empty()) {
      updates.push_back([ops = std::move(ops), access](output::OutputOptions& options) {
        access(options, [&](Target& target) {
          for (const auto& fn : ops) {
            fn(target);
          }
        });
      });
    }
  });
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

void registerOutputColorAndFilling(PatchFields& fields, output::Filter::PageSettingsPatch* patch) {
  fields.custom(QStringLiteral("colorMode"), [&](const QJsonValue& val, const QString& fieldCtx, QString* err) {
    output::ColorMode cm = output::BLACK_AND_WHITE;
    if (parseChoiceValue(val, fieldCtx, project_json::colors, QStringLiteral("colorMode"), &cm, err)) {
      patch->setsColorMode = true;
      patch->updates.push_back([cm](output::OutputOptions& o) { o.colorParams.setColorMode(cm); });
    }
  });
  fields.custom(QStringLiteral("binarizationMethod"),
                [&](const QJsonValue& val, const QString& fieldCtx, QString* err) {
                  output::BinarizationMethod bm = output::T_OTSU;
                  if (!val.isString() || !output::Filter::parseBinarizationMethodName(val.toString(), &bm)) {
                    *err = QStringLiteral("Unknown binarizationMethod \"%1\" in %2.")
                               .arg(val.toString(), fieldCtx.chopped(QStringLiteral(".binarizationMethod").size()));
                    return;
                  }
                  pushOptionUpdate(patch->updates, editBlackWhite, [bm](auto& bw) { bw.setBinarizationMethod(bm); });
                });
  fields.custom(QStringLiteral("thresholdAdjustment"),
                [&](const QJsonValue& val, const QString& fieldCtx, QString* err) {
                  if (!val.isDouble()) {
                    *err = QStringLiteral("%1 must be an integer.").arg(fieldCtx);
                    return;
                  }
                  const auto d = integerInRange(val, -50, 50);
                  if (!d) {
                    *err = QStringLiteral("%1 must be an integer in [-50, 50].").arg(fieldCtx);
                    return;
                  }
                  pushOptionUpdate(patch->updates, editBlackWhite, [delta = *d](auto& bw) {
                    auto vals = bw.values();
                    vals.thresholdAdjustment = delta;
                    bw.setValues(bw.getBinarizationMethod(), vals);
                  });
                });

  const auto ccFlag = [&](const QString& key, auto setter) {
    std::optional<bool> v;
    fields.flag(key, v);
    if (v) {
      pushOptionUpdate(patch->updates, editColorCommon, [val = *v, setter](auto& cc) { (cc.*setter)(val); });
    }
  };
  ccFlag(QStringLiteral("fillOffcut"), &output::ColorCommonOptions::setFillOffcut);
  ccFlag(QStringLiteral("fillOutsidePageBox"), &output::ColorCommonOptions::setFillOutsidePageBox);
  ccFlag(QStringLiteral("fillMargins"), &output::ColorCommonOptions::setFillMargins);

  std::optional<output::FillingColor> fillingColor;
  fields.choice(QStringLiteral("fillingColor"), fillingColor, project_json::fills);
  if (fillingColor) {
    pushOptionUpdate(patch->updates, editColorCommon, [c = *fillingColor](auto& cc) { cc.setFillingColor(c); });
  }

  std::optional<bool> normBW;
  fields.flag(QStringLiteral("normalizeIlluminationBW"), normBW);
  if (normBW) {
    pushOptionUpdate(patch->updates, editBlackWhite, [v = *normBW](auto& bw) { bw.setNormalizeIllumination(v); });
  }
  ccFlag(QStringLiteral("normalizeIlluminationColor"), &output::ColorCommonOptions::setNormalizeIllumination);
  ccFlag(QStringLiteral("grayscaleOutput"), &output::ColorCommonOptions::setGrayscaleOutput);
}

void registerOutputDewarpingAndDepth(PatchFields& fields, output::Filter::PageSettingsPatch* patch) {
  static constexpr project_json::Choice<output::DewarpingMode> kDewarpingModes[] = {
      {"off", output::OFF},           {"auto", output::AUTO},           {"manual", output::MANUAL},
      {"marginal", output::MARGINAL}, {"trapezoid", output::TRAPEZOID},
  };
  const auto readDewarp = [&](const QJsonValue& val, const QString& fieldCtx, QString* err) {
    output::DewarpingMode dm = output::OFF;
    if (parseChoiceValue(val, fieldCtx, kDewarpingModes, QStringLiteral("dewarping mode"), &dm, err)) {
      patch->updates.push_back([dm](output::OutputOptions& o) { o.dewarpingOptions.setDewarpingMode(dm); });
    }
  };
  fields.custom(QStringLiteral("dewarping"), readDewarp);
  fields.custom(QStringLiteral("dewarpingMode"), readDewarp);

  const auto dewarpFlag = [&](const QString& key, auto setter) {
    std::optional<bool> v;
    fields.flag(key, v);
    if (v) {
      patch->updates.push_back([val = *v, setter](output::OutputOptions& o) { (o.dewarpingOptions.*setter)(val); });
    }
  };
  dewarpFlag(QStringLiteral("dewarpingPostDeskew"), &output::DewarpingOptions::setPostDeskew);
  dewarpFlag(QStringLiteral("dewarpingEvenOutLetterWidths"), &output::DewarpingOptions::setEvenOutLetterWidths);

  std::optional<double> depth;
  fields.number(QStringLiteral("depthPerception"), depth, output::DepthPerception::minValue(),
                output::DepthPerception::maxValue());
  if (depth) {
    patch->updates.push_back(
        [v = *depth](output::OutputOptions& o) { o.depthPerception = output::DepthPerception(v); });
  }
}

void registerBlackWhiteDetailFields(PatchFields& fields, output::Filter::PageSettingsPatch* patch) {
  const auto pushBW = [&](const auto& v, auto setter) {
    if (v) {
      pushOptionUpdate(patch->updates, editBlackWhite, [val = *v, setter](auto& bw) { (bw.*setter)(val); });
    }
  };
  const auto bwFlag = [&](const QString& key, auto setter) {
    std::optional<bool> v;
    fields.flag(key, v);
    pushBW(v, setter);
  };
  bwFlag(QStringLiteral("savitzkyGolaySmoothing"), &output::BlackWhiteOptions::setSavitzkyGolaySmoothingEnabled);
  bwFlag(QStringLiteral("morphologicalSmoothing"), &output::BlackWhiteOptions::setMorphologicalSmoothingEnabled);

  std::optional<double> methodCoef, coloredDimming;
  std::optional<int> methodWindowSize, lowerBound, upperBound;
  fields.number(QStringLiteral("methodCoef"), methodCoef, -1000.0, 1000.0);
  fields.atLeast(QStringLiteral("methodWindowSize"), methodWindowSize, output::BlackWhiteOptions::MIN_WINDOW_SIZE);
  fields.integer(QStringLiteral("lowerBound"), lowerBound, 0, 255);
  fields.integer(QStringLiteral("upperBound"), upperBound, 0, 255);
  fields.number(QStringLiteral("coloredDimming"), coloredDimming, output::BlackWhiteOptions::MIN_COLORED_DIMMING,
                output::BlackWhiteOptions::MAX_COLORED_DIMMING);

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
}

void registerOutputDetails(PatchFields& fields, output::Filter::PageSettingsPatch* patch) {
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

  registerOutputGroup<Shape>(fields, QStringLiteral("pictureShape"), updates, editShape, [](auto& f) {
    f.choice("shape", &Shape::setPictureShape, project_json::shapes);
    f.integer("sensitivity", &Shape::setSensitivity, 0, 100);
    f.flag("higherSearchSensitivity", &Shape::setHigherSearchSensitivity);
  });
  registerOutputGroup<Split>(fields, QStringLiteral("splitting"), updates, editSplit, [](auto& f) {
    f.flag("splitOutput", &Split::setSplitOutput);
    f.choice("mode", &Split::setSplittingMode, project_json::splitting);
    f.flag("originalBackground", &Split::setOriginalBackgroundEnabled);
  });
  registerOutputGroup<Photo>(fields, QStringLiteral("photoAdjustments"), updates, editPhoto, [](auto& f) {
    f.integer("temperature", &Photo::setTemperature, Photo::MIN_VALUE, Photo::MAX_VALUE);
    f.integer("tint", &Photo::setTint, Photo::MIN_VALUE, Photo::MAX_VALUE);
    f.integer("contrast", &Photo::setContrast, Photo::MIN_VALUE, Photo::MAX_VALUE);
    f.integer("highlights", &Photo::setHighlights, Photo::MIN_VALUE, Photo::MAX_VALUE);
    f.integer("shadows", &Photo::setShadows, Photo::MIN_VALUE, Photo::MAX_VALUE);
    f.integer("whites", &Photo::setWhites, Photo::MIN_VALUE, Photo::MAX_VALUE);
    f.integer("blacks", &Photo::setBlacks, Photo::MIN_VALUE, Photo::MAX_VALUE);
    f.number("exposure", &Photo::setExposure, Photo::MIN_EXPOSURE, Photo::MAX_EXPOSURE);
    f.flag("keepWhite", &Photo::setKeepWhite);
  });
  registerOutputGroup<CC>(fields, QStringLiteral("wiener"), updates, editColorCommon, [](auto& f) {
    f.number("coef", &CC::setWienerCoef, 0.0, 1.0);
    f.integer("windowSize", &CC::setWienerWindowSize, 3, 99);
  });
  registerOutputGroup<CC>(fields, QStringLiteral("subtractBackground"), updates, editColorCommon, [](auto& f) {
    f.number("coef", &CC::setSubtractBackgroundCoef, 0.0, 1.0);
    f.integer("radius", &CC::setSubtractBackgroundRadius, 1, 300);
    f.flag("white", &CC::setSubtractBackgroundWhite);
  });
  registerOutputGroup<CC>(fields, QStringLiteral("chromaDenoise"), updates, editColorCommon, [](auto& f) {
    f.flag("enabled", &CC::setChromaDenoise);
    f.integer("radius", &CC::setChromaRadius, 1, 10);
    f.integer("grayLimit", &CC::setChromaGrayLimit, 0, 255);
  });
  registerOutputGroup<CC>(fields, QStringLiteral("knn"), updates, editColorCommon, [](auto& f) {
    f.knnCoef(&CC::setKnnCoef);
    f.integer("radius", &CC::setKnnRadius, 1, 20);
  });
  registerOutputGroup<CC>(fields, QStringLiteral("sharpen"), updates, editColorCommon, [](auto& f) {
    f.number("coef", &CC::setSharpenCoef, 0.0, 3.0);
    f.integer("radius", &CC::setSharpenRadius, 1, 10);
  });
  registerOutputGroup<Poster>(fields, QStringLiteral("posterization"), updates, editPoster, [](auto& f) {
    f.flag("enabled", &Poster::setEnabled);
    f.integer("level", &Poster::setLevel, 2, 255);
    f.flag("normalizationEnabled", &Poster::setNormalizationEnabled);
    f.flag("forceBlackAndWhite", &Poster::setForceBlackAndWhite);
  });
  registerBlackWhiteDetailFields(fields, patch);
  registerOutputGroup<Seg>(fields, QStringLiteral("colorSegmenter"), updates, editSeg, [](auto& f) {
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
  output::Filter::PageSettingsPatch patch;
  PatchFields fields(op, outCtx);

  std::optional<int> dpi, dpiY;
  fields.atLeast(QStringLiteral("dpi"), dpi, output::OutputOptions::MIN_DPI);
  fields.atLeast(QStringLiteral("dpiY"), dpiY, output::OutputOptions::MIN_DPI);
  if (dpi || dpiY) {
    patch.updates.push_back([dpi, dpiY](output::OutputOptions& o) {
      o.dpi = Dpi(dpi.value_or(o.dpi.horizontal()), dpiY.value_or(dpi.value_or(o.dpi.vertical())));
    });
  }

  const auto readDespeckle = [&](const QJsonValue& val, const QString&, QString* err) {
    double level = 0.0;
    if (parseDespeckle(val, outCtx, &level, err)) {
      patch.updates.push_back([level](output::OutputOptions& o) { o.despeckleLevel = level; });
    }
  };
  fields.custom(QStringLiteral("despeckle"), readDespeckle);
  fields.custom(QStringLiteral("despeckleLevel"), readDespeckle);

  registerOutputColorAndFilling(fields, &patch);
  registerOutputDewarpingAndDepth(fields, &patch);
  if (!isDefaults) {
    fields.flag(QStringLiteral("blackOnWhite"), patch.blackOnWhite);
  }
  registerOutputDetails(fields, &patch);

  if (!fields.checkUnknown(error)) {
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
  if (!fields.valid(error)) {
    return false;
  }
  out->output = std::move(patch);
  return true;
}

bool parseStepPatches(const QJsonObject& obj,
                      const QString& context,
                      const bool isDefaults,
                      ProjectEditApplier::StepPatches* out,
                      QString* error) {
  if (!isDefaults) {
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
  PatchFields fields(obj, context);
  if (isDefaults) {
    fields.allow(QStringLiteral("fixOrientation"));
    fields.allow(QStringLiteral("pageSplit"));
  } else {
    fields.allow(QStringLiteral("pages"));
  }
  fields.allow(QStringLiteral("deskew"));
  fields.allow(QStringLiteral("selectContent"));
  fields.allow(QStringLiteral("margins"));
  fields.allow(QStringLiteral("output"));
  if (!fields.checkUnknown(error)) {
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

bool parseDpiAxisValue(const QJsonValue& val, const QString& fieldCtx, int* out, QString* error) {
  if (const auto dpi = integerInRange(val, output::OutputOptions::MIN_DPI)) {
    *out = *dpi;
    return true;
  }
  *error = QStringLiteral("%1 must be an integer >= 72.").arg(fieldCtx);
  return false;
}

bool parseImageDpi(const QJsonValue& val, const QString& dpiCtx, Dpi* out, QString* error) {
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
  PatchFields fields(dpiObj, dpiCtx);
  fields.allow(QStringLiteral("horizontal"));
  fields.allow(QStringLiteral("vertical"));
  if (!fields.checkUnknown(error)) {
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
  PatchFields fields(entryObj, ctx);
  fields.custom(QStringLiteral("images"), [&](const QJsonValue& v, const QString&, QString* err) {
    project_edit_detail::parseImageSelector(v, ctx, &out->images, err);
  });
  fields.custom(QStringLiteral("dpi"), [&](const QJsonValue& v, const QString& fieldCtx, QString* err) {
    Dpi dpi;
    if (parseImageDpi(v, fieldCtx, &dpi, err)) {
      out->patches.dpi = dpi;
    }
  });
  fields.flag(QStringLiteral("leftHalfRemoved"), out->patches.leftHalfRemoved);
  fields.flag(QStringLiteral("rightHalfRemoved"), out->patches.rightHalfRemoved);
  fields.allow(QStringLiteral("fixOrientation"));
  fields.allow(QStringLiteral("pageSplit"));
  if (!fields.valid(error)) {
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
  if (!project_edit_detail::parsePageSelector(entryObj["pages"], ctx, &out->pages, error)) {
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

}  // namespace

bool ProjectEditApplier::parse(const QByteArray& jsonBytes, Document* doc, QString* error) {
  QJsonParseError parseError;
  const QJsonDocument jdoc = QJsonDocument::fromJson(jsonBytes, &parseError);
  if ((parseError.error != QJsonParseError::NoError) || !jdoc.isObject()) {
    *error = QStringLiteral("Invalid JSON in --apply: %1").arg(parseError.errorString());
    return false;
  }
  const QJsonObject root = jdoc.object();
  PatchFields rootFields(root, QStringLiteral("root"));
  rootFields.allow(QStringLiteral("schemaVersion"));
  rootFields.allow(QStringLiteral("project"));
  rootFields.allow(QStringLiteral("defaults"));
  rootFields.allow(QStringLiteral("imageEdits"));
  rootFields.allow(QStringLiteral("edits"));
  if (!rootFields.checkUnknown(error)) {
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
