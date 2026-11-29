// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectEditApplier.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "DefaultParams.h"
#include "ImageTransformation.h"
#include "Margins.h"
#include "OrthogonalRotation.h"
#include "PageSequence.h"
#include "PageSpec.h"
#include "ProjectPages.h"
#include "ProjectSession.h"
#include "StageSequence.h"
#include "filters/deskew/Dependencies.h"
#include "filters/deskew/Params.h"
#include "filters/deskew/Settings.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/output/DespeckleLevel.h"
#include "filters/page_layout/Params.h"
#include "filters/page_layout/Settings.h"
#include "filters/page_layout/Utils.h"
#include "filters/page_split/Dependencies.h"
#include "filters/page_split/PageLayout.h"
#include "filters/page_split/Params.h"
#include "filters/page_split/Settings.h"
#include "filters/select_content/Dependencies.h"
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

bool parseLayoutDirection(const QJsonValue& val, ProjectEditApplier::ProjectPatch* out, QString* error) {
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

bool parseOcrLanguages(const QJsonValue& ocrVal, ProjectEditApplier::ProjectPatch* out, QString* error) {
  if (!ocrVal.isObject()) {
    *error = QStringLiteral("project.ocr must be an object.");
    return false;
  }
  const QJsonObject ocrObj = ocrVal.toObject();
  if (!checkAllowedKeys(ocrObj, QStringLiteral("project.ocr"), {QStringLiteral("languages")}, error)) {
    return false;
  }
  if (!ocrObj.contains(QStringLiteral("languages"))) {
    return true;
  }
  if (!ocrObj["languages"].isArray()) {
    *error = QStringLiteral("project.ocr.languages must be an array of language codes.");
    return false;
  }
  QStringList langs;
  const QJsonArray langArr = ocrObj["languages"].toArray();
  for (const auto& v : langArr) {
    if (!v.isString() || v.toString().trimmed().isEmpty()) {
      *error = QStringLiteral("project.ocr.languages entries must be non-empty strings.");
      return false;
    }
    langs.append(v.toString().trimmed());
  }
  out->ocrLanguages = langs;
  return true;
}

bool parseExportFormats(const QJsonValue& fmtVal, ProjectEditApplier::ProjectPatch* out, QString* error) {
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

bool parseProjectPatch(const QJsonObject& obj, ProjectEditApplier::ProjectPatch* out, QString* error) {
  if (!checkAllowedKeys(obj, QStringLiteral("project"),
                        {QStringLiteral("layoutDirection"), QStringLiteral("ocr"), QStringLiteral("exportFormats")},
                        error)) {
    return false;
  }
  if (obj.contains(QStringLiteral("layoutDirection")) && !parseLayoutDirection(obj["layoutDirection"], out, error)) {
    return false;
  }
  if (obj.contains(QStringLiteral("ocr")) && !parseOcrLanguages(obj["ocr"], out, error)) {
    return false;
  }
  if (obj.contains(QStringLiteral("exportFormats")) && !parseExportFormats(obj["exportFormats"], out, error)) {
    return false;
  }
  return true;
}

bool parseFixOrientationPatch(const QJsonObject& obj,
                              const QString& context,
                              ProjectEditApplier::StepPatches* out,
                              QString* error) {
  if (!obj.contains(QStringLiteral("fixOrientation"))) {
    return true;
  }
  if (!obj["fixOrientation"].isObject()) {
    *error = QStringLiteral("%1.fixOrientation must be an object.").arg(context);
    return false;
  }
  const QJsonObject fo = obj["fixOrientation"].toObject();
  if (!checkAllowedKeys(fo, context + QStringLiteral(".fixOrientation"), {QStringLiteral("rotation")}, error)) {
    return false;
  }
  ProjectEditApplier::FixOrientationPatch patch;
  if (fo.contains(QStringLiteral("rotation"))) {
    if (!fo["rotation"].isDouble()) {
      *error = QStringLiteral("%1.fixOrientation.rotation must be 0, 90, 180 or 270.").arg(context);
      return false;
    }
    const double raw = fo["rotation"].toDouble();
    const int deg = static_cast<int>(std::lround(raw));
    if ((std::abs(raw - deg) > 1e-6) || ((deg != 0) && (deg != 90) && (deg != 180) && (deg != 270))) {
      *error = QStringLiteral("%1.fixOrientation.rotation must be 0, 90, 180 or 270.").arg(context);
      return false;
    }
    patch.rotationDeg = deg;
  }
  out->fixOrientation = patch;
  return true;
}

bool parseSplitLineSpec(const QJsonValue& sl,
                        const QString& context,
                        ProjectEditApplier::SplitLineSpec* out,
                        QString* error) {
  if (sl.isDouble()) {
    const double x = sl.toDouble();
    if (!std::isfinite(x) || (x <= 0.0) || (x >= 1.0)) {
      *error = QStringLiteral("%1.pageSplit.splitLine scalar x must be in (0, 1).").arg(context);
      return false;
    }
    out->p1 = QPointF(x, 0.0);
    out->p2 = QPointF(x, 1.0);
    return true;
  }
  if (sl.isObject()) {
    const QJsonObject slObj = sl.toObject();
    if (!checkAllowedKeys(slObj, context + QStringLiteral(".pageSplit.splitLine"),
                          {QStringLiteral("p1"), QStringLiteral("p2")}, error)) {
      return false;
    }
    if (!parsePoint01(slObj["p1"], context + QStringLiteral(".pageSplit.splitLine.p1"), &out->p1, error)
        || !parsePoint01(slObj["p2"], context + QStringLiteral(".pageSplit.splitLine.p2"), &out->p2, error)) {
      return false;
    }
    return true;
  }
  *error = QStringLiteral("%1.pageSplit.splitLine must be a number in (0,1) or {p1, p2}.").arg(context);
  return false;
}

bool parsePageSplitPatch(const QJsonObject& obj,
                         const QString& context,
                         const bool isDefaults,
                         ProjectEditApplier::StepPatches* out,
                         QString* error) {
  if (!obj.contains(QStringLiteral("pageSplit"))) {
    return true;
  }
  if (!obj["pageSplit"].isObject()) {
    *error = QStringLiteral("%1.pageSplit must be an object.").arg(context);
    return false;
  }
  const QJsonObject ps = obj["pageSplit"].toObject();
  std::set<QString> psKeys = {QStringLiteral("layoutType")};
  if (!isDefaults) {
    psKeys.insert(QStringLiteral("mode"));
    psKeys.insert(QStringLiteral("splitLine"));
  }
  if (!checkAllowedKeys(ps, context + QStringLiteral(".pageSplit"), psKeys, error)) {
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
  if (ps.contains(QStringLiteral("mode"))) {
    AutoManualMode m = MODE_AUTO;
    if (!parseAutoManualMode(ps["mode"], context + QStringLiteral(".pageSplit.mode"), &m, error)) {
      return false;
    }
    patch.mode = m;
  }
  if (ps.contains(QStringLiteral("splitLine"))) {
    ProjectEditApplier::SplitLineSpec spec;
    if (!parseSplitLineSpec(ps["splitLine"], context, &spec, error)) {
      return false;
    }
    patch.splitLine = spec;
  }
  // Intra-entry contradiction checks (D-18)
  if (patch.mode && (*patch.mode == MODE_AUTO) && patch.splitLine) {
    *error = QStringLiteral("Contradiction in %1.pageSplit: mode \"auto\" cannot be combined with splitLine.")
                 .arg(context);
    return false;
  }
  if (patch.layoutType && (*patch.layoutType == page_split::SINGLE_PAGE_UNCUT) && patch.splitLine) {
    *error = QStringLiteral(
                 "Contradiction in %1.pageSplit: layoutType \"single-uncut\" cannot be combined with splitLine.")
                 .arg(context);
    return false;
  }
  out->pageSplit = patch;
  return true;
}

bool parseDeskewPatch(const QJsonObject& obj,
                      const QString& context,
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
  if (!checkAllowedKeys(dk, context + QStringLiteral(".deskew"), {QStringLiteral("mode"), QStringLiteral("angleDeg")},
                        error)) {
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
  if (dk.contains(QStringLiteral("angleDeg"))) {
    if (!dk["angleDeg"].isDouble()) {
      *error = QStringLiteral("%1.deskew.angleDeg must be a number.").arg(context);
      return false;
    }
    const double angle = dk["angleDeg"].toDouble();
    if (!std::isfinite(angle) || (angle < -deskew::MAX_DESKEW_ANGLE_DEG) || (angle > deskew::MAX_DESKEW_ANGLE_DEG)) {
      *error = QStringLiteral("%1.deskew.angleDeg must be within [-45, 45].").arg(context);
      return false;
    }
    patch.angleDegGui = angle;
  }
  // Intra-entry contradiction check (D-18)
  if (patch.mode && (*patch.mode == MODE_AUTO) && patch.angleDegGui) {
    *error = QStringLiteral("Contradiction in %1.deskew: mode \"auto\" cannot be combined with angleDeg.").arg(context);
    return false;
  }
  out->deskew = patch;
  return true;
}

bool parseContentBox(const QJsonValue& val, const QString& context, QRectF* out, QString* error) {
  if (!val.isObject()) {
    *error = QStringLiteral("%1.selectContent.contentBox must be an object {x, y, w, h}.").arg(context);
    return false;
  }
  const QJsonObject box = val.toObject();
  if (!checkAllowedKeys(box, context + QStringLiteral(".selectContent.contentBox"),
                        {QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("w"), QStringLiteral("h")}, error)) {
    return false;
  }
  if (!box["x"].isDouble() || !box["y"].isDouble() || !box["w"].isDouble() || !box["h"].isDouble()) {
    *error = QStringLiteral("%1.selectContent.contentBox requires numeric x, y, w, h.").arg(context);
    return false;
  }
  const double x = box["x"].toDouble();
  const double y = box["y"].toDouble();
  const double w = box["w"].toDouble();
  const double h = box["h"].toDouble();
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) || !std::isfinite(h) || (x < 0.0) || (y < 0.0)
      || (w <= 0.0) || (h <= 0.0) || (x + w > 1.001) || (y + h > 1.001)) {
    *error = QStringLiteral("%1.selectContent.contentBox values must lie in [0, 1] with w > 0, h > 0.").arg(context);
    return false;
  }
  *out = QRectF(x, y, std::min(w, 1.0 - x), std::min(h, 1.0 - y));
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
  if (!obj["selectContent"].isObject()) {
    *error = QStringLiteral("%1.selectContent must be an object.").arg(context);
    return false;
  }
  const QJsonObject sc = obj["selectContent"].toObject();
  std::set<QString> scKeys = {QStringLiteral("mode")};
  if (!isDefaults) {
    scKeys.insert(QStringLiteral("contentBox"));
  }
  if (!checkAllowedKeys(sc, context + QStringLiteral(".selectContent"), scKeys, error)) {
    return false;
  }
  ProjectEditApplier::SelectContentPatch patch;
  if (sc.contains(QStringLiteral("mode"))) {
    AutoManualMode m = MODE_AUTO;
    if (!parseAutoManualMode(sc["mode"], context + QStringLiteral(".selectContent.mode"), &m, error)) {
      return false;
    }
    patch.mode = m;
  }
  if (sc.contains(QStringLiteral("contentBox"))) {
    QRectF rect;
    if (!parseContentBox(sc["contentBox"], context, &rect, error)) {
      return false;
    }
    patch.contentBoxRel = rect;
  }
  if (patch.mode && (*patch.mode == MODE_AUTO) && patch.contentBoxRel) {
    *error = QStringLiteral("Contradiction in %1.selectContent: mode \"auto\" cannot be combined with contentBox.")
                 .arg(context);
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

bool parseOutputDpi(const QJsonObject& op, const QString& context, std::optional<int>* dst, QString* error) {
  if (!op.contains(QStringLiteral("dpi"))) {
    return true;
  }
  if (!op["dpi"].isDouble()) {
    *error = QStringLiteral("%1.output.dpi must be an integer >= 72.").arg(context);
    return false;
  }
  const double raw = op["dpi"].toDouble();
  const int dpi = static_cast<int>(std::lround(raw));
  if ((std::abs(raw - dpi) > 1e-6) || (dpi < 72)) {
    *error = QStringLiteral("%1.output.dpi must be an integer >= 72.").arg(context);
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

bool parseOutputPatch(const QJsonObject& obj,
                      const QString& context,
                      ProjectEditApplier::StepPatches* out,
                      QString* error) {
  if (!obj.contains(QStringLiteral("output"))) {
    return true;
  }
  if (!obj["output"].isObject()) {
    *error = QStringLiteral("%1.output must be an object.").arg(context);
    return false;
  }
  const QJsonObject op = obj["output"].toObject();
  if (!checkAllowedKeys(
          op, context + QStringLiteral(".output"),
          {QStringLiteral("dpi"), QStringLiteral("colorMode"), QStringLiteral("binarizationMethod"),
           QStringLiteral("thresholdAdjustment"), QStringLiteral("despeckle"), QStringLiteral("despeckleLevel"),
           QStringLiteral("dewarping"), QStringLiteral("dewarpingMode")},
          error)) {
    return false;
  }
  if (op.contains(QStringLiteral("despeckle")) && op.contains(QStringLiteral("despeckleLevel"))) {
    *error = QStringLiteral("%1.output: use either despeckle or despeckleLevel, not both.").arg(context);
    return false;
  }
  if (op.contains(QStringLiteral("dewarping")) && op.contains(QStringLiteral("dewarpingMode"))) {
    *error = QStringLiteral("%1.output: use either dewarping or dewarpingMode, not both.").arg(context);
    return false;
  }
  output::Filter::PageSettingsPatch patch;
  if (!parseOutputDpi(op, context, &patch.dpi, error)) {
    return false;
  }
  if (op.contains(QStringLiteral("colorMode"))) {
    output::ColorMode cm = output::BLACK_AND_WHITE;
    if (!parseColorMode(op["colorMode"], context + QStringLiteral(".output.colorMode"), &cm, error)) {
      return false;
    }
    patch.colorMode = cm;
  }
  if (!parseOutputBinarization(op, context, &patch.binarizationMethod, error)
      || !parseOutputThreshold(op, context, &patch.thresholdAdjustment, error)) {
    return false;
  }
  const QString despeckleKey
      = op.contains(QStringLiteral("despeckle")) ? QStringLiteral("despeckle") : QStringLiteral("despeckleLevel");
  if (op.contains(despeckleKey)) {
    double level = 0.0;
    if (!parseDespeckle(op[despeckleKey], context + QStringLiteral(".output.") + despeckleKey, &level, error)) {
      return false;
    }
    patch.despeckleLevel = level;
  }
  const QString dewarpKey
      = op.contains(QStringLiteral("dewarping")) ? QStringLiteral("dewarping") : QStringLiteral("dewarpingMode");
  if (op.contains(dewarpKey)) {
    output::DewarpingMode dm = output::OFF;
    if (!parseDewarpingMode(op[dewarpKey], context + QStringLiteral(".output.") + dewarpKey, &dm, error)) {
      return false;
    }
    patch.dewarpingMode = dm;
  }
  out->output = patch;
  return true;
}

bool parseStepPatches(const QJsonObject& obj,
                      const QString& context,
                      const bool isDefaults,
                      ProjectEditApplier::StepPatches* out,
                      QString* error) {
  std::set<QString> allowed = {QStringLiteral("fixOrientation"), QStringLiteral("pageSplit"), QStringLiteral("deskew"),
                               QStringLiteral("selectContent"),  QStringLiteral("margins"),   QStringLiteral("output")};
  if (!isDefaults) {
    allowed.insert(QStringLiteral("pages"));
  }
  if (!checkAllowedKeys(obj, context, allowed, error)) {
    return false;
  }
  return parseFixOrientationPatch(obj, context, out, error) && parsePageSplitPatch(obj, context, isDefaults, out, error)
         && parseDeskewPatch(obj, context, out, error) && parseSelectContentPatch(obj, context, isDefaults, out, error)
         && parseMarginsPatch(obj, context, out, error) && parseOutputPatch(obj, context, out, error);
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
                               std::set<PageId>* explicitHalfPages,
                               QString* error) {
  QString specErr;
  if (!page_spec::resolve(specString, allPages, matched, &specErr)) {
    *error = QStringLiteral("%1: %2").arg(ctx, specErr);
    return false;
  }
  // Track explicit half selections when spec string names :L/:R.
  for (const PageId& id : *matched) {
    if (id.subPage() != PageId::SINGLE_PAGE) {
      const PageId other(id.imageId(), (id.subPage() == PageId::LEFT_PAGE) ? PageId::RIGHT_PAGE : PageId::LEFT_PAGE);
      if (matched->count(other) == 0) {
        explicitHalfPages->insert(id);
      }
    }
  }
  return true;
}

bool matchSingleFileTarget(const ProjectEditApplier::PageSelector::FileTarget& ft,
                           const PageSequence& allPages,
                           std::set<PageId>* matched,
                           std::set<PageId>* explicitHalfPages) {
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
    if (ft.side) {
      explicitHalfPages->insert(page.id());
    }
    anyForTarget = true;
  }
  return anyForTarget;
}

bool resolveFileTargetsSelector(const std::vector<ProjectEditApplier::PageSelector::FileTarget>& fileTargets,
                                const PageSequence& allPages,
                                const QString& ctx,
                                std::set<PageId>* matched,
                                std::set<PageId>* explicitHalfPages,
                                QString* error) {
  for (const ProjectEditApplier::PageSelector::FileTarget& ft : fileTargets) {
    if (!matchSingleFileTarget(ft, allPages, matched, explicitHalfPages)) {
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
                      std::set<PageId>* explicitHalfPages,
                      QString* error) {
  std::set<PageId> matched;
  if (selector.kind == ProjectEditApplier::PageSelector::ALL) {
    for (const PageInfo& p : allPages) {
      matched.insert(p.id());
    }
  } else if (selector.kind == ProjectEditApplier::PageSelector::SPEC_STRING) {
    if (!resolveSpecStringSelector(selector.specString, allPages, ctx, &matched, explicitHalfPages, error)) {
      return false;
    }
  } else {
    if (!resolveFileTargetsSelector(selector.fileTargets, allPages, ctx, &matched, explicitHalfPages, error)) {
      return false;
    }
  }
  outPages->assign(matched.begin(), matched.end());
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

void applyProjectToProcessingOptions(const ProjectEditApplier::ProjectPatch& patch, ProcessingOptions& opts) {
  if (patch.ocrLanguages) {
    opts.ocr.languages = *patch.ocrLanguages;
  }
  if (patch.exportFormats) {
    opts.formats.pdf = false;
    opts.formats.txt = false;
    opts.formats.hocr = false;
    opts.formats.alto = false;
    for (const QString& f : *patch.exportFormats) {
      if (f == QLatin1String("pdf")) {
        opts.formats.pdf = true;
      } else if (f == QLatin1String("txt")) {
        opts.formats.txt = true;
      } else if (f == QLatin1String("hocr")) {
        opts.formats.hocr = true;
      } else if (f == QLatin1String("alto")) {
        opts.formats.alto = true;
      }
    }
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
  if (margins.top) {
    m.setTop(*margins.top);
  }
  if (margins.bottom) {
    m.setBottom(*margins.bottom);
  }
  if (margins.left) {
    m.setLeft(*margins.left);
  }
  if (margins.right) {
    m.setRight(*margins.right);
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
  if (patch.dpi) {
    op.setDpi(Dpi(*patch.dpi, *patch.dpi));
  }
  if (patch.colorMode || patch.binarizationMethod || patch.thresholdAdjustment) {
    output::ColorParams cp = op.getColorParams();
    if (patch.colorMode) {
      cp.setColorMode(*patch.colorMode);
    }
    if (patch.binarizationMethod || patch.thresholdAdjustment) {
      output::BlackWhiteOptions bw = cp.blackWhiteOptions();
      if (patch.binarizationMethod) {
        bw.setBinarizationMethod(*patch.binarizationMethod);
      }
      if (patch.thresholdAdjustment) {
        output::BlackWhiteOptions::MethodValues vals = bw.values();
        vals.thresholdAdjustment = *patch.thresholdAdjustment;
        bw.setValues(bw.getBinarizationMethod(), vals);
      }
      cp.setBlackWhiteOptions(bw);
    }
    op.setColorParams(cp);
  }
  if (patch.despeckleLevel) {
    op.setDespeckleLevel(*patch.despeckleLevel);
  }
  if (patch.dewarpingMode) {
    output::DewarpingOptions dewarp = op.getDewarpingOptions();
    dewarp.setDewarpingMode(*patch.dewarpingMode);
    op.setDewarpingOptions(dewarp);
  }
  target.setOutputParams(op);
}

void applyDefaultsToDefaultParams(const ProjectEditApplier::StepPatches& defaults, DefaultParams& target) {
  if (defaults.fixOrientation && defaults.fixOrientation->rotationDeg) {
    DefaultParams::FixOrientationParams fo = target.getFixOrientationParams();
    fo.setImageRotation(rotationFromDegrees(*defaults.fixOrientation->rotationDeg));
    target.setFixOrientationParams(fo);
  }
  if (defaults.pageSplit && defaults.pageSplit->layoutType) {
    DefaultParams::PageSplitParams ps = target.getPageSplitParams();
    ps.setLayoutType(*defaults.pageSplit->layoutType);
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
    target.setDeskewParams(dk);
  }
  if (defaults.selectContent && defaults.selectContent->mode) {
    DefaultParams::SelectContentParams sc = target.getSelectContentParams();
    sc.setContentDetectEnabled(*defaults.selectContent->mode == MODE_AUTO);
    target.setSelectContentParams(sc);
  }
  if (defaults.margins) {
    applyDefaultMargins(*defaults.margins, target);
  }
  if (defaults.output) {
    applyDefaultOutput(*defaults.output, target);
  }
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
  if (!parsePageSelector(entryObj["pages"], ctx, &out->pages, error)) {
    return false;
  }
  if (!parseStepPatches(entryObj, ctx, false, &out->patches, error)) {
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

struct ResolvedEdit {
  std::vector<PageId> pages;
  const ProjectEditApplier::StepPatches* patches = nullptr;
};

struct HalfValue {
  PageId::SubPage side = PageId::SINGLE_PAGE;
  int rotationDeg = -1;
  std::optional<page_split::LayoutType> layoutType;
  bool hasSplitLine = false;
  QPointF p1;
  QPointF p2;
};

bool checkHalfPageOrientConflict(const PageId& pid,
                                 const ProjectEditApplier::StepPatches& patches,
                                 std::map<ImageId, HalfValue>& orientByHalf,
                                 QString* error) {
  if (!patches.fixOrientation || !patches.fixOrientation->rotationDeg) {
    return true;
  }
  const int deg = *patches.fixOrientation->rotationDeg;
  const auto it = orientByHalf.find(pid.imageId());
  if ((it != orientByHalf.end()) && (it->second.side != pid.subPage()) && (it->second.rotationDeg != deg)) {
    *error = QStringLiteral("Conflicting image-wide fixOrientation.rotation for left and right halves of \"%1\".")
                 .arg(QFileInfo(pid.imageId().filePath()).fileName());
    return false;
  }
  orientByHalf[pid.imageId()] = HalfValue{pid.subPage(), deg, std::nullopt, false, {}, {}};
  return true;
}

bool checkHalfPageSplitConflict(const PageId& pid,
                                const ProjectEditApplier::StepPatches& patches,
                                std::map<ImageId, HalfValue>& splitByHalf,
                                QString* error) {
  if (!patches.pageSplit) {
    return true;
  }
  const ProjectEditApplier::PageSplitPatch& ps = *patches.pageSplit;
  const auto it = splitByHalf.find(pid.imageId());
  if ((it != splitByHalf.end()) && (it->second.side != pid.subPage())) {
    const bool layoutDiff = ps.layoutType && it->second.layoutType && (*ps.layoutType != *it->second.layoutType);
    const bool lineDiff = ps.splitLine && it->second.hasSplitLine
                          && ((ps.splitLine->p1 != it->second.p1) || (ps.splitLine->p2 != it->second.p2));
    if (layoutDiff || lineDiff) {
      *error = QStringLiteral("Conflicting image-wide pageSplit settings for left and right halves of \"%1\".")
                   .arg(QFileInfo(pid.imageId().filePath()).fileName());
      return false;
    }
  }
  HalfValue hv;
  hv.side = pid.subPage();
  hv.layoutType = ps.layoutType;
  if (ps.splitLine) {
    hv.hasSplitLine = true;
    hv.p1 = ps.splitLine->p1;
    hv.p2 = ps.splitLine->p2;
  }
  splitByHalf[pid.imageId()] = hv;
  return true;
}

bool checkHalfPageConflicts(const std::set<PageId>& explicitHalfPages,
                            const ProjectEditApplier::StepPatches& patches,
                            std::map<ImageId, HalfValue>& orientByHalf,
                            std::map<ImageId, HalfValue>& splitByHalf,
                            QString* error) {
  for (const PageId& pid : explicitHalfPages) {
    if (!checkHalfPageOrientConflict(pid, patches, orientByHalf, error)
        || !checkHalfPageSplitConflict(pid, patches, splitByHalf, error)) {
      return false;
    }
  }
  return true;
}

bool resolveAndValidateEdits(const std::vector<ProjectEditApplier::EditEntry>& edits,
                             const PageSequence& allPages,
                             std::vector<ResolvedEdit>* resolvedEdits,
                             QString* error) {
  resolvedEdits->reserve(edits.size());
  std::map<ImageId, HalfValue> orientByHalf;
  std::map<ImageId, HalfValue> splitByHalf;

  for (size_t i = 0; i < edits.size(); ++i) {
    const ProjectEditApplier::EditEntry& entry = edits[i];
    const QString ctx = QStringLiteral("edits[%1]").arg(i);
    ResolvedEdit resolved;
    resolved.patches = &entry.patches;
    std::set<PageId> explicitHalfPages;
    if (!resolveEditPages(entry.pages, allPages, ctx, &resolved.pages, &explicitHalfPages, error)) {
      return false;
    }
    if (!checkHalfPageConflicts(explicitHalfPages, entry.patches, orientByHalf, splitByHalf, error)) {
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
                              const PageId& pid,
                              StageSequence& stages,
                              ProjectEditApplier::ApplyReport* report) {
  if (!fo.rotationDeg) {
    return;
  }
  const OrthogonalRotation rot = rotationFromDegrees(*fo.rotationDeg);
  stages.fixOrientationFilter()->settings()->applyRotation(pid.imageId(), rot);
  if (report) {
    report->explicitOrientationImages.insert(pid.imageId());
  }
}

void applyPageSplitPatch(const ProjectEditApplier::PageSplitPatch& ps, const PageInfo& info, StageSequence& stages) {
  const PageId& pid = info.id();
  const auto splitSettings = stages.pageSplitFilter()->settings();
  page_split::Settings::UpdateAction action;
  if (ps.layoutType) {
    action.setLayoutType(*ps.layoutType);
  }
  if (ps.splitLine) {
    ImageTransformation xform(QRectF(QPointF(0.0, 0.0), info.metadata().size()), info.metadata().dpi());
    xform.setPreRotation(stages.fixOrientationFilter()->settings()->getRotationFor(pid.imageId()));
    const QRectF fullRect = xform.resultingRect();
    const QLineF cutter(QPointF(fullRect.left() + ps.splitLine->p1.x() * fullRect.width(),
                                fullRect.top() + ps.splitLine->p1.y() * fullRect.height()),
                        QPointF(fullRect.left() + ps.splitLine->p2.x() * fullRect.width(),
                                fullRect.top() + ps.splitLine->p2.y() * fullRect.height()));
    const page_split::PageLayout layout(fullRect, cutter);
    const page_split::Dependencies deps(info.metadata().size(), xform.preRotation(), xform.origPreCropArea(),
                                        ps.layoutType.value_or(page_split::TWO_PAGES));
    action.setParams(page_split::Params(layout, deps, MODE_MANUAL));
    if (!ps.layoutType) {
      action.setLayoutType(page_split::TWO_PAGES);
    }
  } else if (ps.mode && (*ps.mode == MODE_AUTO)) {
    action.clearParams();
  }
  splitSettings->updatePage(pid.imageId(), action);
}

void applyDeskewPatch(const ProjectEditApplier::DeskewPatch& dk, const PageId& pid, StageSequence& stages) {
  const auto dkSettings = stages.deskewFilter()->settings();
  const std::unique_ptr<deskew::Params> existing = dkSettings->getPageParams(pid);
  const deskew::Dependencies deps = existing ? existing->dependencies() : deskew::Dependencies();
  const double oblique = existing ? existing->obliqueAngle() : 0.0;
  const AutoManualMode obliqueMode = existing ? existing->obliqueMode() : MODE_AUTO;
  const deskew::SkewDetection det = existing ? existing->detection() : deskew::DETECT_CONTENT;
  if (dk.angleDegGui) {
    const double internalDeg = deskew::spinBoxToDegrees(*dk.angleDegGui);
    const AutoManualMode mode = dk.mode.value_or(MODE_MANUAL);
    dkSettings->setPageParams(pid, deskew::Params(internalDeg, oblique, deps, mode, obliqueMode, det));
  } else if (dk.mode) {
    const double internalDeg = existing ? existing->deskewAngle() : 0.0;
    dkSettings->setPageParams(pid, deskew::Params(internalDeg, oblique, deps, *dk.mode, obliqueMode, det));
  }
}

ImageTransformation buildSelectContentTransform(const PageInfo& info, StageSequence& stages) {
  const PageId& pid = info.id();
  ImageTransformation xform(QRectF(QPointF(0.0, 0.0), info.metadata().size()), info.metadata().dpi());
  xform.setPreRotation(stages.fixOrientationFilter()->settings()->getRotationFor(pid.imageId()));
  const page_split::Settings::Record rec = stages.pageSplitFilter()->settings()->getPageRecord(pid.imageId());
  if (rec.params() && !rec.params()->pageLayout().isNull()) {
    xform.setPreCropArea(rec.params()->pageLayout().pageOutline(pid.subPage()));
  }
  if (const std::unique_ptr<deskew::Params> dkParams = stages.deskewFilter()->settings()->getPageParams(pid)) {
    xform.setPostRotation(dkParams->deskewAngle());
    if (dkParams->obliqueAngle() != 0.0) {
      xform.setPostOblique(dkParams->obliqueAngle());
    }
  }
  return xform;
}

void applySelectContentPatch(const ProjectEditApplier::SelectContentPatch& sc,
                             const PageInfo& info,
                             StageSequence& stages) {
  const PageId& pid = info.id();
  const auto scSettings = stages.selectContentFilter()->settings();
  const std::unique_ptr<select_content::Params> existing = scSettings->getPageParams(pid);
  if (sc.contentBoxRel) {
    const ImageTransformation xform = buildSelectContentTransform(info, stages);
    const QRectF refRect = (existing && !existing->pageRect().isEmpty()) ? existing->pageRect() : xform.resultingRect();
    const QRectF contentRect(refRect.left() + sc.contentBoxRel->x() * refRect.width(),
                             refRect.top() + sc.contentBoxRel->y() * refRect.height(),
                             sc.contentBoxRel->width() * refRect.width(),
                             sc.contentBoxRel->height() * refRect.height());
    const QSizeF contentSizeMM = page_layout::Utils::calcRectSizeMM(xform, contentRect);
    const select_content::Dependencies deps = existing ? existing->dependencies() : select_content::Dependencies();
    const AutoManualMode pageMode = existing ? existing->pageDetectionMode() : MODE_AUTO;
    const bool fineTune = existing ? existing->isFineTuningEnabled() : false;
    select_content::Params newParams(contentRect, contentSizeMM, refRect, deps, sc.mode.value_or(MODE_MANUAL), pageMode,
                                     fineTune);
    scSettings->setPageParams(pid, newParams);
    stages.pageLayoutFilter()->settings()->setContentSizeMM(pid, contentSizeMM);
  } else if (sc.mode && (*sc.mode == MODE_AUTO)) {
    scSettings->clearPageParams(pid);
  } else if (sc.mode && existing) {
    select_content::Params updated = *existing;
    updated.setContentDetectionMode(*sc.mode);
    scSettings->setPageParams(pid, updated);
  }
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

void applyEditToPages(const ResolvedEdit& edit,
                      const std::map<PageId, PageInfo>& pageInfoById,
                      StageSequence& stages,
                      ProjectEditApplier::ApplyReport* report) {
  const ProjectEditApplier::StepPatches& p = *edit.patches;
  std::set<ImageId> appliedImages;

  for (const PageId& pid : edit.pages) {
    const PageInfo& info = pageInfoById.at(pid);
    // Ensure uninitialized pages inherit project/profile defaults before applying partial edits.
    stages.loadDefaultSettings(info);

    const bool isNewImage = (appliedImages.count(pid.imageId()) == 0);
    if (isNewImage && p.fixOrientation) {
      applyFixOrientationPatch(*p.fixOrientation, pid, stages, report);
    }
    if (isNewImage && p.pageSplit) {
      applyPageSplitPatch(*p.pageSplit, info, stages);
    }
    appliedImages.insert(pid.imageId());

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
                         QStringLiteral("edits")},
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
  }
  if (doc.defaults) {
    applyDefaultsToDefaultParams(*doc.defaults, startValues);
  }
}

bool ProjectEditApplier::applyToSession(const Document& doc,
                                        ProjectSession& session,
                                        const bool existingProject,
                                        ApplyReport* report,
                                        QString* error) {
  const PageSequence allPages = session.pages->toPageSequence(PAGE_VIEW);
  std::map<PageId, PageInfo> pageInfoById;
  for (const PageInfo& info : allPages) {
    pageInfoById.emplace(info.id(), info);
  }

  // Phase 1: resolve all edit targets and check cross-half image conflicts (D-18 Option B) before mutating anything.
  std::vector<ResolvedEdit> resolvedEdits;
  if (!resolveAndValidateEdits(doc.edits, allPages, &resolvedEdits, error)) {
    return false;
  }

  // Phase 2: apply project, defaults, and edits.
  StageSequence& stages = *session.stages;

  if (doc.project) {
    applyProjectToProcessingOptions(*doc.project, *stages.processingOptions());
    if (doc.project->layoutDirection) {
      session.pages->setLayoutDirection(*doc.project->layoutDirection);
      session.outFileNameGen.setLayoutDirection(*doc.project->layoutDirection);
    }
  }

  if (doc.defaults) {
    applyDefaultsToDefaultParams(*doc.defaults, *stages.defaultParams());
    if (existingProject && report) {
      countDefaultsShadowedPages(*doc.defaults, allPages, stages, report);
    }
  }

  for (const ResolvedEdit& edit : resolvedEdits) {
    applyEditToPages(edit, pageInfoById, stages, report);
  }

  return true;
}
