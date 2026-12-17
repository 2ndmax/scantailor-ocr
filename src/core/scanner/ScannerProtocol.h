// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_SCANNER_SCANNERPROTOCOL_H_
#define SCANTAILOR_CORE_SCANNER_SCANNERPROTOCOL_H_

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <optional>

#include "ScannerTypes.h"

namespace scanner_protocol {

// Consume a complete JSON line, retaining an incomplete final line for the next read.
bool takeLine(QByteArray& buffer, QByteArray& line);

struct HelperMessage {
  enum class Kind {
    Invalid,
    Progress,
    Response,
  };

  Kind kind = Kind::Invalid;
  qint64 id = -1;
  bool ok = false;
  QString stage;
  QString error;
  int errorCode = 0;
  QJsonObject payload;
};

QString colorModeToWire(ScanColorMode mode);
std::optional<ScanColorMode> colorModeFromWire(const QString& wire);

QString archToWire(ScannerArch arch);
std::optional<ScannerArch> archFromWire(const QString& wire);

QByteArray makeListRequest(qint64 id);
QByteArray makeOpenRequest(qint64 id, const QString& sourceName);
QByteArray makePreviewRequest(qint64 id, const QString& outputPath, int dpi);
QByteArray makeScanRequest(qint64 id, const ScanRequest& request);
QByteArray makeCloseRequest(qint64 id);
QByteArray makeQuitRequest(qint64 id);

HelperMessage parseMessageLine(const QByteArray& utf8Line);
QList<ScannerInfo> parseListSources(const QJsonObject& obj, ScannerArch fallbackArch);
ScannerCapabilities parseCapabilities(const QJsonObject& obj);
bool parsePreviewResult(const QJsonObject& obj, QString* path, int* widthPx, int* heightPx);
bool parseScanResult(const QJsonObject& obj, QString* path, ScanAreaMm* acceptedAreaMm);

/** Prefers x64 entries over x86 when both report the same source name. */
QList<ScannerInfo> deduplicateSources(const QList<ScannerInfo>& x64Sources, const QList<ScannerInfo>& x86Sources);

/** Clamps \p area to [0, maxWidthMm] x [0, maxHeightMm] with at least minSizeMm extent. */
ScanAreaMm clampScanAreaMm(const ScanAreaMm& area, double maxWidthMm, double maxHeightMm, double minSizeMm = 5.0);

/** Adjusts X/Y/W/H from spinbox edits so changing W or H shifts X/Y if needed before clamping. */
ScanAreaMm adjustScanAreaMm(double x,
                            double y,
                            double w,
                            double h,
                            bool widthEdited,
                            bool heightEdited,
                            double maxWidthMm,
                            double maxHeightMm,
                            double minSizeMm = 5.0);

/** Presets that fit within maxWidthMm x maxHeightMm (always includes FullBed and Custom). */
QList<ScanAreaPreset> availableAreaPresets(double maxWidthMm, double maxHeightMm);

/** Returns the mm rectangle for \p preset clamped to bed dimensions. */
ScanAreaMm areaForPreset(ScanAreaPreset preset, double maxWidthMm, double maxHeightMm);

/** Identifies whether \p area matches a standard preset within 0.25 mm tolerance, else Custom. */
ScanAreaPreset matchAreaPreset(const ScanAreaMm& area, double maxWidthMm, double maxHeightMm);

}  // namespace scanner_protocol

#endif  // SCANTAILOR_CORE_SCANNER_SCANNERPROTOCOL_H_
