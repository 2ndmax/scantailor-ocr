// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_SCANNER_SCANNERTYPES_H_
#define SCANTAILOR_CORE_SCANNER_SCANNERTYPES_H_

#include <QList>
#include <QMetaType>
#include <QString>

enum class ScannerArch {
  X64,
  X86,
};

enum class ScanColorMode {
  BlackAndWhite,
  Grayscale,
  Color,
};

enum class ScanAreaPreset {
  FullBed,
  A3,
  A4Portrait,
  A4Landscape,
  A5,
  Custom,
};

struct ScannerInfo {
  QString name;
  QString manufacturer;
  ScannerArch arch = ScannerArch::X64;

  bool isValid() const { return !name.isEmpty(); }

  bool operator==(const ScannerInfo& other) const {
    return name == other.name && manufacturer == other.manufacturer && arch == other.arch;
  }

  bool operator!=(const ScannerInfo& other) const { return !(*this == other); }
};

struct ScanAreaMm {
  double left = 0.0;
  double top = 0.0;
  double right = 0.0;
  double bottom = 0.0;

  static ScanAreaMm fromXYWH(double x, double y, double w, double h) { return {x, y, x + w, y + h}; }

  double width() const { return right - left; }

  double height() const { return bottom - top; }

  bool isValid() const { return left >= 0.0 && top >= 0.0 && right > left && bottom > top; }

  bool operator==(const ScanAreaMm& other) const {
    return left == other.left && top == other.top && right == other.right && bottom == other.bottom;
  }

  bool operator!=(const ScanAreaMm& other) const { return !(*this == other); }
};

struct ScannerCapabilities {
  double physicalWidthMm = 210.0;
  double physicalHeightMm = 297.0;
  bool uiControllable = false;
  bool feeder = false;
  bool duplex = false;
  QList<ScanColorMode> pixelTypes;
  int dpiMin = 100;
  int dpiMax = 600;
  int dpiStep = 1;
  QList<int> dpiList;

  bool isValid() const { return physicalWidthMm > 0.0 && physicalHeightMm > 0.0; }
};

struct ScanRequest {
  QString outputPath;
  int dpi = 300;
  ScanColorMode color = ScanColorMode::Color;
  ScanAreaMm areaMm;
  bool showUI = false;
};

Q_DECLARE_METATYPE(ScannerArch)
Q_DECLARE_METATYPE(ScanColorMode)
Q_DECLARE_METATYPE(ScannerInfo)
Q_DECLARE_METATYPE(ScanAreaMm)
Q_DECLARE_METATYPE(ScannerCapabilities)
Q_DECLARE_METATYPE(ScanRequest)

#endif  // SCANTAILOR_CORE_SCANNER_SCANNERTYPES_H_
