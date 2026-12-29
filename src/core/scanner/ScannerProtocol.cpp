// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ScannerProtocol.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace scanner_protocol {
bool takeLine(QByteArray& buffer, QByteArray& line) {
  const qsizetype nl = buffer.indexOf('\n');
  if (nl < 0) {
    return false;
  }
  line = buffer.left(nl);
  buffer.remove(0, nl + 1);
  if (line.endsWith('\r')) {
    line.chop(1);
  }
  return true;
}

namespace {

QByteArray serializeCompactLine(const QJsonObject& obj) {
  QByteArray line = QJsonDocument(obj).toJson(QJsonDocument::Compact);
  line.append('\n');
  return line;
}

}  // namespace

QString colorModeToWire(ScanColorMode mode) {
  switch (mode) {
    case ScanColorMode::BlackAndWhite:
      return QStringLiteral("bw");
    case ScanColorMode::Grayscale:
      return QStringLiteral("gray");
    case ScanColorMode::Color:
      return QStringLiteral("rgb");
  }
  return QStringLiteral("rgb");
}

std::optional<ScanColorMode> colorModeFromWire(const QString& wire) {
  if (wire == QLatin1String("bw")) {
    return ScanColorMode::BlackAndWhite;
  }
  if (wire == QLatin1String("gray")) {
    return ScanColorMode::Grayscale;
  }
  if (wire == QLatin1String("rgb")) {
    return ScanColorMode::Color;
  }
  return std::nullopt;
}

QString archToWire(ScannerArch arch) {
  switch (arch) {
    case ScannerArch::X64:
      return QStringLiteral("x64");
    case ScannerArch::X86:
      return QStringLiteral("x86");
  }
  return QStringLiteral("x64");
}

std::optional<ScannerArch> archFromWire(const QString& wire) {
  if (wire == QLatin1String("x64")) {
    return ScannerArch::X64;
  }
  if (wire == QLatin1String("x86")) {
    return ScannerArch::X86;
  }
  return std::nullopt;
}

QByteArray makeListRequest(qint64 id) {
  QJsonObject obj;
  obj.insert(QStringLiteral("id"), id);
  obj.insert(QStringLiteral("cmd"), QStringLiteral("list"));
  return serializeCompactLine(obj);
}

QByteArray makeOpenRequest(qint64 id, const QString& sourceName) {
  QJsonObject obj;
  obj.insert(QStringLiteral("id"), id);
  obj.insert(QStringLiteral("cmd"), QStringLiteral("open"));
  obj.insert(QStringLiteral("source"), sourceName);
  return serializeCompactLine(obj);
}

QByteArray makePreviewRequest(qint64 id, const QString& outputPath, int dpi) {
  QJsonObject obj;
  obj.insert(QStringLiteral("id"), id);
  obj.insert(QStringLiteral("cmd"), QStringLiteral("preview"));
  obj.insert(QStringLiteral("output"), outputPath);
  obj.insert(QStringLiteral("dpi"), dpi > 0 ? dpi : 100);
  return serializeCompactLine(obj);
}

QByteArray makeScanRequest(qint64 id, const ScanRequest& request) {
  QJsonObject obj;
  obj.insert(QStringLiteral("id"), id);
  obj.insert(QStringLiteral("cmd"), QStringLiteral("scan"));
  obj.insert(QStringLiteral("output"), request.outputPath);
  obj.insert(QStringLiteral("dpi"), request.dpi > 0 ? request.dpi : 300);
  obj.insert(QStringLiteral("color"), colorModeToWire(request.color));
  obj.insert(QStringLiteral("showUI"), request.showUI);
  if (request.areaMm.isValid()) {
    QJsonArray area;
    area.append(request.areaMm.left);
    area.append(request.areaMm.top);
    area.append(request.areaMm.right);
    area.append(request.areaMm.bottom);
    obj.insert(QStringLiteral("areaMm"), area);
  }
  return serializeCompactLine(obj);
}

QByteArray makeCloseRequest(qint64 id) {
  QJsonObject obj;
  obj.insert(QStringLiteral("id"), id);
  obj.insert(QStringLiteral("cmd"), QStringLiteral("close"));
  return serializeCompactLine(obj);
}

QByteArray makeQuitRequest(qint64 id) {
  QJsonObject obj;
  obj.insert(QStringLiteral("id"), id);
  obj.insert(QStringLiteral("cmd"), QStringLiteral("quit"));
  return serializeCompactLine(obj);
}

HelperMessage parseMessageLine(const QByteArray& utf8Line) {
  HelperMessage msg;
  const QByteArray trimmed = utf8Line.trimmed();
  if (trimmed.isEmpty()) {
    return msg;
  }

  QJsonParseError err{};
  const QJsonDocument doc = QJsonDocument::fromJson(trimmed, &err);
  if (err.error != QJsonParseError::NoError || !doc.isObject()) {
    return msg;
  }

  const QJsonObject obj = doc.object();
  msg.payload = obj;
  msg.id = obj.value(QStringLiteral("id")).toInteger(-1);

  if (obj.value(QStringLiteral("event")).toString() == QLatin1String("progress")) {
    msg.kind = HelperMessage::Kind::Progress;
    msg.stage = obj.value(QStringLiteral("stage")).toString();
    return msg;
  }

  if (obj.contains(QStringLiteral("ok"))) {
    msg.kind = HelperMessage::Kind::Response;
    msg.ok = obj.value(QStringLiteral("ok")).toBool(false);
    if (!msg.ok) {
      msg.error = obj.value(QStringLiteral("error")).toString();
      msg.errorCode = obj.value(QStringLiteral("code")).toInt(0);
    }
    return msg;
  }

  return msg;
}

QList<ScannerInfo> parseListSources(const QJsonObject& obj, ScannerArch fallbackArch) {
  const ScannerArch arch = archFromWire(obj.value(QStringLiteral("arch")).toString()).value_or(fallbackArch);
  QList<ScannerInfo> result;
  const QJsonArray arr = obj.value(QStringLiteral("sources")).toArray();
  result.reserve(arr.size());
  for (const auto& v : arr) {
    if (!v.isObject()) {
      continue;
    }
    const QJsonObject item = v.toObject();
    ScannerInfo info;
    info.name = item.value(QStringLiteral("name")).toString();
    info.manufacturer = item.value(QStringLiteral("manufacturer")).toString();
    info.arch = arch;
    if (info.isValid()) {
      result.append(info);
    }
  }
  return result;
}

ScannerCapabilities parseCapabilities(const QJsonObject& obj) {
  ScannerCapabilities caps;
  const double physW = obj.value(QStringLiteral("physicalWidthMm")).toDouble(0.0);
  const double physH = obj.value(QStringLiteral("physicalHeightMm")).toDouble(0.0);
  if (physW > 0.0 && physH > 0.0) {
    caps.physicalWidthMm = physW;
    caps.physicalHeightMm = physH;
  }
  caps.uiControllable = obj.value(QStringLiteral("uiControllable")).toBool(false);
  caps.feeder = obj.value(QStringLiteral("feeder")).toBool(false);
  caps.duplex = obj.value(QStringLiteral("duplex")).toBool(false);

  const QJsonArray ptArr = obj.value(QStringLiteral("pixelTypes")).toArray();
  for (const auto& v : ptArr) {
    if (const auto mode = colorModeFromWire(v.toString())) {
      if (!caps.pixelTypes.contains(*mode)) {
        caps.pixelTypes.append(*mode);
      }
    }
  }
  if (caps.pixelTypes.isEmpty()) {
    caps.pixelTypes = {ScanColorMode::BlackAndWhite, ScanColorMode::Grayscale, ScanColorMode::Color};
  }

  const QJsonArray dpiArr = obj.value(QStringLiteral("dpiList")).toArray();
  for (const auto& v : dpiArr) {
    const int dpi = v.toInt(0);
    if (dpi > 0 && !caps.dpiList.contains(dpi)) {
      caps.dpiList.append(dpi);
    }
  }
  std::sort(caps.dpiList.begin(), caps.dpiList.end());

  const int dpiMin = obj.value(QStringLiteral("dpiMin")).toInt(0);
  const int dpiMax = obj.value(QStringLiteral("dpiMax")).toInt(0);
  const int dpiStep = obj.value(QStringLiteral("dpiStep")).toInt(0);

  if (dpiMin > 0 && dpiMax >= dpiMin) {
    caps.dpiMin = dpiMin;
    caps.dpiMax = dpiMax;
  } else if (!caps.dpiList.isEmpty()) {
    caps.dpiMin = caps.dpiList.first();
    caps.dpiMax = caps.dpiList.last();
  }
  caps.dpiStep = (dpiStep > 0) ? dpiStep : 1;

  return caps;
}

bool parsePreviewResult(const QJsonObject& obj, QString* path, int* widthPx, int* heightPx) {
  if (!obj.value(QStringLiteral("ok")).toBool(false)) {
    return false;
  }
  if (path) {
    *path = obj.value(QStringLiteral("path")).toString();
  }
  if (widthPx) {
    *widthPx = obj.value(QStringLiteral("widthPx")).toInt(0);
  }
  if (heightPx) {
    *heightPx = obj.value(QStringLiteral("heightPx")).toInt(0);
  }
  return !obj.value(QStringLiteral("path")).toString().isEmpty();
}

bool parseScanResult(const QJsonObject& obj, QString* path, ScanAreaMm* acceptedAreaMm) {
  if (!obj.value(QStringLiteral("ok")).toBool(false)) {
    return false;
  }
  const QString p = obj.value(QStringLiteral("path")).toString();
  if (p.isEmpty()) {
    return false;
  }
  if (path) {
    *path = p;
  }
  if (acceptedAreaMm) {
    const QJsonArray arr = obj.value(QStringLiteral("acceptedAreaMm")).toArray();
    if (arr.size() == 4) {
      acceptedAreaMm->left = arr.at(0).toDouble(0.0);
      acceptedAreaMm->top = arr.at(1).toDouble(0.0);
      acceptedAreaMm->right = arr.at(2).toDouble(0.0);
      acceptedAreaMm->bottom = arr.at(3).toDouble(0.0);
    } else {
      *acceptedAreaMm = ScanAreaMm{};
    }
  }
  return true;
}

QList<ScannerInfo> deduplicateSources(const QList<ScannerInfo>& x64Sources, const QList<ScannerInfo>& x86Sources) {
  QList<ScannerInfo> merged;
  QSet<QString> seenNames;

  for (const ScannerInfo& src : x64Sources) {
    if (!src.isValid() || seenNames.contains(src.name)) {
      continue;
    }
    seenNames.insert(src.name);
    merged.append(src);
  }
  for (const ScannerInfo& src : x86Sources) {
    if (!src.isValid() || seenNames.contains(src.name)) {
      continue;
    }
    seenNames.insert(src.name);
    merged.append(src);
  }
  return merged;
}

ScanAreaMm clampScanAreaMm(const ScanAreaMm& area, double maxWidthMm, double maxHeightMm, double minSizeMm) {
  if (maxWidthMm <= 0.0 || maxHeightMm <= 0.0) {
    return {};
  }

  auto san = [](double v) { return std::isfinite(v) ? v : 0.0; };
  double left = san(area.left);
  double top = san(area.top);
  double right = san(area.right);
  double bottom = san(area.bottom);

  if (right <= left || bottom <= top) {
    return {0.0, 0.0, maxWidthMm, maxHeightMm};
  }

  const double effMinW = std::min(std::max(0.1, minSizeMm), maxWidthMm);
  const double effMinH = std::min(std::max(0.1, minSizeMm), maxHeightMm);

  left = std::clamp(left, 0.0, maxWidthMm - effMinW);
  top = std::clamp(top, 0.0, maxHeightMm - effMinH);
  right = std::clamp(right, left + effMinW, maxWidthMm);
  bottom = std::clamp(bottom, top + effMinH, maxHeightMm);

  return {left, top, right, bottom};
}

ScanAreaMm adjustScanAreaMm(double x,
                            double y,
                            double w,
                            double h,
                            bool widthEdited,
                            bool heightEdited,
                            double maxWidthMm,
                            double maxHeightMm,
                            double minSizeMm) {
  const double effMinW = std::min(std::max(0.1, minSizeMm), maxWidthMm);
  const double effMinH = std::min(std::max(0.1, minSizeMm), maxHeightMm);

  if (widthEdited && x + w > maxWidthMm) {
    x = std::max(0.0, maxWidthMm - w);
  } else if (x + w > maxWidthMm) {
    w = std::max(effMinW, maxWidthMm - x);
  }

  if (heightEdited && y + h > maxHeightMm) {
    y = std::max(0.0, maxHeightMm - h);
  } else if (y + h > maxHeightMm) {
    h = std::max(effMinH, maxHeightMm - y);
  }

  return clampScanAreaMm(ScanAreaMm::fromXYWH(x, y, w, h), maxWidthMm, maxHeightMm, minSizeMm);
}

QList<ScanAreaPreset> availableAreaPresets(double maxWidthMm, double maxHeightMm) {
  QList<ScanAreaPreset> presets{ScanAreaPreset::FullBed};
  constexpr double kTol = 0.5;
  if (maxWidthMm + kTol >= 297.0 && maxHeightMm + kTol >= 420.0) {
    presets.append(ScanAreaPreset::A3);
  }
  if (maxWidthMm + kTol >= 210.0 && maxHeightMm + kTol >= 297.0) {
    presets.append(ScanAreaPreset::A4Portrait);
  }
  if (maxWidthMm + kTol >= 297.0 && maxHeightMm + kTol >= 210.0) {
    presets.append(ScanAreaPreset::A4Landscape);
  }
  if (maxWidthMm + kTol >= 148.0 && maxHeightMm + kTol >= 210.0) {
    presets.append(ScanAreaPreset::A5);
  }
  presets.append(ScanAreaPreset::Custom);
  return presets;
}

ScanAreaMm areaForPreset(ScanAreaPreset preset, double maxWidthMm, double maxHeightMm) {
  ScanAreaMm raw{0.0, 0.0, maxWidthMm, maxHeightMm};
  switch (preset) {
    case ScanAreaPreset::A3:
      raw = {0.0, 0.0, 297.0, 420.0};
      break;
    case ScanAreaPreset::A4Portrait:
      raw = {0.0, 0.0, 210.0, 297.0};
      break;
    case ScanAreaPreset::A4Landscape:
      raw = {0.0, 0.0, 297.0, 210.0};
      break;
    case ScanAreaPreset::A5:
      raw = {0.0, 0.0, 148.0, 210.0};
      break;
    case ScanAreaPreset::FullBed:
    case ScanAreaPreset::Custom:
      break;
  }
  return clampScanAreaMm(raw, maxWidthMm, maxHeightMm);
}

ScanAreaPreset matchAreaPreset(const ScanAreaMm& area, double maxWidthMm, double maxHeightMm) {
  auto approxEq = [](double a, double b) { return std::abs(a - b) <= 0.25; };
  auto matches = [&](ScanAreaPreset p) {
    const ScanAreaMm target = areaForPreset(p, maxWidthMm, maxHeightMm);
    return approxEq(area.left, target.left) && approxEq(area.top, target.top) && approxEq(area.right, target.right)
           && approxEq(area.bottom, target.bottom);
  };

  const auto presets = availableAreaPresets(maxWidthMm, maxHeightMm);
  for (ScanAreaPreset p : presets) {
    if (p != ScanAreaPreset::Custom && matches(p)) {
      return p;
    }
  }
  return ScanAreaPreset::Custom;
}

}  // namespace scanner_protocol
