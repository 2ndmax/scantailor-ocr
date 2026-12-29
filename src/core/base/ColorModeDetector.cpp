// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ColorModeDetector.h"

#include <BinaryImage.h>
#include <ConnectivityMap.h>
#include <GrayImage.h>
#include <Scale.h>

#include <QImage>
#include <algorithm>
#include <cmath>
#include <vector>

#include "PictureDetection.h"
#include "TaskStatus.h"

using namespace imageproc;

namespace {
// Measured on a grayscale-scanned book with photos and on a color atlas (2026-10-11).
const double MIN_COLOR_IN_PICTURES = 0.005;  // Colored share of the page inside picture areas.
const double MAX_PICTURE = 0.95;             // Above this, the "picture" is the empty page itself.
// A picture zone has to look like a picture: mostly dark, or evenly gray (a light photo). Dense text
// taken for a picture zone has about 15-30 % dark pixels and a high spread.
const double MIN_PICTURE_DARK = 0.4;
const double MAX_EVEN_STDDEV = 45;
const double MIN_DARK = 0.01;   // Pages with less dark content count as empty.
const int TEXT_GRAY = 110;      // Darker pixels count as text (or picture).
const double MIN_TEXT = 0.002;  // Share of text pixels beside pictures for a caption.
const double MAX_TEXT = 0.4;    // More is a dark page, not text.

// A pixel counts as colored when its channels differ clearly (not gray) and it is not nearly black.
bool isColored(const QRgb rgb) {
  const int r = qRed(rgb);
  const int g = qGreen(rgb);
  const int b = qBlue(rgb);
  const int mx = std::max({r, g, b});
  const int mn = std::min({r, g, b});
  return (mx - mn >= 40) && (mx >= 60);
}

uint32_t findLargestPictureLabel(const ConnectivityMap& cmap, const double total, double& largestPicture) {
  std::vector<int> areas(cmap.maxLabel() + 1, 0);
  const uint32_t* line = cmap.data();
  for (int y = 0; y < cmap.size().height(); ++y, line += cmap.stride()) {
    for (int x = 0; x < cmap.size().width(); ++x) {
      ++areas[line[x]];
    }
  }
  uint32_t largestLabel = 0;
  for (size_t label = 1; label < areas.size(); ++label) {
    if (areas[label] / total > largestPicture) {
      largestPicture = areas[label] / total;
      largestLabel = static_cast<uint32_t>(label);
    }
  }
  return largestLabel;
}

// Brightness and its spread inside the largest picture area: pictures have dark parts and
// structure, while empty paper taken for a picture is light and even.
void measureLargestPictureTone(const GrayImage& gray300,
                               const ConnectivityMap& cmap,
                               const uint32_t largestLabel,
                               ColorModeDetector::Evidence& ev) {
  if (largestLabel == 0) {
    return;
  }
  double sum = 0;
  double sumSq = 0;
  long dark = 0;
  long count = 0;
  const uint32_t* labelLine = cmap.data();
  for (int y = 0; y < gray300.height(); ++y, labelLine += cmap.stride()) {
    const uint8_t* grayLine = gray300.data() + y * gray300.stride();
    for (int x = 0; x < gray300.width(); ++x) {
      if (labelLine[x] == largestLabel) {
        const int v = grayLine[x];
        sum += v;
        sumSq += double(v) * v;
        dark += (v < 128) ? 1 : 0;
        ++count;
      }
    }
  }
  if (count > 0) {
    const double pixelCount = static_cast<double>(count);
    ev.largestPictureMean = sum / pixelCount;
    ev.largestPictureStdDev
        = std::sqrt(std::max(0.0, sumSq / pixelCount - ev.largestPictureMean * ev.largestPictureMean));
    ev.largestPictureDark = static_cast<double>(dark) / pixelCount;
  }
}

// Dark pixels outside the pictures: text such as captions.
double measureTextOutsidePictures(const GrayImage& gray300, const BinaryImage& pictureMask, const double total) {
  long text = 0;
  const uint32_t* maskLine = pictureMask.data();
  const int maskWpl = pictureMask.wordsPerLine();
  const uint32_t msb = uint32_t(1) << 31;
  for (int y = 0; y < gray300.height(); ++y, maskLine += maskWpl) {
    const uint8_t* grayLine = gray300.data() + y * gray300.stride();
    for (int x = 0; x < gray300.width(); ++x) {
      if ((grayLine[x] < TEXT_GRAY) && !(maskLine[x >> 5] & (msb >> (x & 31)))) {
        ++text;
      }
    }
  }
  return static_cast<double>(text) / total;
}

void measureColorInPictures(const QImage& content,
                            const QSize& size300,
                            const BinaryImage& pictureMask,
                            const double total,
                            ColorModeDetector::Evidence& ev) {
  if (content.allGray()) {
    return;
  }
  const QImage color300
      = content.scaled(size300, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
  long inPictures = 0;
  long outside = 0;
  const uint32_t* maskLine = pictureMask.data();
  const int maskWpl = pictureMask.wordsPerLine();
  const uint32_t msb = uint32_t(1) << 31;
  for (int y = 0; y < color300.height(); ++y, maskLine += maskWpl) {
    const auto* colorLine = reinterpret_cast<const QRgb*>(color300.constScanLine(y));
    for (int x = 0; x < color300.width(); ++x) {
      if (isColored(colorLine[x])) {
        ++((maskLine[x >> 5] & (msb >> (x & 31))) ? inPictures : outside);
      }
    }
  }
  ev.colorInPictures = static_cast<double>(inPictures) / total;
  ev.colorOutside = static_cast<double>(outside) / total;
}

// Sets the values of ev that belong to the picture areas.
void measurePictures(const QImage& content, const TaskStatus& status, ColorModeDetector::Evidence& ev) {
  if (content.isNull() || content.size().isEmpty()) {
    return;
  }
  // detectPictures() and the thresholds above expect 300 dpi, so lower resolutions are scaled up
  // as well (otherwise its morphology spans twice the distance at 150 dpi and dense text merges
  // into "pictures"). Each axis on its own, for scans with unequal resolutions. The upscaling is
  // limited, so that bogus resolutions in the metadata can't blow up the memory.
  const double dotsPerMeter300 = 300 / 0.0254;
  const double maxUpscale = 4.0;
  const auto scaleTo300 = [&](const int dotsPerMeter) {
    return (dotsPerMeter > 0) ? std::min(maxUpscale, dotsPerMeter300 / dotsPerMeter) : 1.0;
  };
  const double scaleX = scaleTo300(content.dotsPerMeterX());
  const double scaleY = scaleTo300((content.dotsPerMeterY() > 0) ? content.dotsPerMeterY() : content.dotsPerMeterX());
  const QSize size300(std::max(1, qRound(content.width() * scaleX)), std::max(1, qRound(content.height() * scaleY)));

  const GrayImage gray300(scaleToGray(GrayImage(content), size300));
  // Light areas are pictures; BinaryImage stores them as WHITE, so invert to count them as black.
  const BinaryImage pictureMask
      = BinaryImage(detectPictures(gray300, false, status).toQImage(), BinaryThreshold(48)).inverted();
  status.throwIfCancelled();

  const double total = double(pictureMask.width()) * pictureMask.height();
  if (total <= 0.0) {
    return;
  }
  ev.pictureShare = pictureMask.countBlackPixels() / total;

  const ConnectivityMap cmap(pictureMask, CONN8);
  const uint32_t largestLabel = findLargestPictureLabel(cmap, total, ev.largestPicture);
  measureLargestPictureTone(gray300, cmap, largestLabel, ev);
  ev.textOutside = measureTextOutsidePictures(gray300, pictureMask, total);
  measureColorInPictures(content, size300, pictureMask, total, ev);
  ev.picturesMeasured = true;
}

ColorModeDetector::Mode toMode(const LeptonicaDetector::ColorType type) {
  switch (type) {
    case LeptonicaDetector::ColorType::BlackWhite:
      return ColorModeDetector::Mode::BlackWhite;
    case LeptonicaDetector::ColorType::Grayscale:
      return ColorModeDetector::Mode::Grayscale;
    case LeptonicaDetector::ColorType::Mixed:
      return ColorModeDetector::Mode::Mixed;
    case LeptonicaDetector::ColorType::Color:
      return ColorModeDetector::Mode::Color;
  }
  return ColorModeDetector::Mode::BlackWhite;
}
}  // namespace

ColorModeDetector::Mode ColorModeDetector::detect(const QImage& content,
                                                  const Options& options,
                                                  const TaskStatus& status,
                                                  Evidence* evidence) {
  Evidence localEvidence;
  Evidence& ev = evidence ? *evidence : localEvidence;
  ev = Evidence();
  if (content.isNull() || content.size().isEmpty()) {
    ev.reason = QStringLiteral("empty_image");
    return Mode::BlackWhite;
  }

  const LeptonicaDetector::ColorType spectreVerdict = LeptonicaDetector::detectWithCastCompensation(
      content, &ev.spectre, LeptonicaDetector::AnalysisScalePolicy::productionDefault(), &status);
  ev.spectreVerdict = spectreVerdict;
  Mode mode = toMode(spectreVerdict);
  float darkRatio = ev.spectre.darkRatio;
  ev.reason = QStringLiteral("spectre");

  auto ensurePictures = [&]() {
    if (!ev.picturesMeasured) {
      measurePictures(content, status, ev);
    }
  };

  if (mode == Mode::Color) {
    ensurePictures();
    if (ev.colorOutside < options.minColorShare) {
      if (ev.colorInPictures >= MIN_COLOR_IN_PICTURES) {
        mode = Mode::Mixed;
        ev.reason = QStringLiteral("color_only_in_pictures");
      } else {
        // Too little color for a color page: judge the page again without color.
        LeptonicaDetector::DetectionEvidence grayEvidence;
        mode = toMode(LeptonicaDetector::detect(content.convertToFormat(QImage::Format_Grayscale8), &grayEvidence,
                                                LeptonicaDetector::AnalysisScalePolicy::productionDefault(), &status));
        darkRatio = grayEvidence.darkRatio;
        ev.reason = QStringLiteral("too_little_color");
      }
    }
  }

  if (mode == Mode::Grayscale) {
    // A picture with text beside it, such as a caption: the text should be black and white.
    ensurePictures();
    if ((ev.textOutside >= MIN_TEXT) && (ev.textOutside < MAX_TEXT)) {
      mode = Mode::Mixed;
      ev.reason += QStringLiteral("+text_beside_picture");
    }
  }

  if (options.usePictureZones && (mode == Mode::BlackWhite)) {
    ensurePictures();
    const bool pictureLike = (ev.largestPictureDark >= MIN_PICTURE_DARK) || (ev.largestPictureStdDev < MAX_EVEN_STDDEV);
    if ((ev.largestPicture >= options.minPictureShare) && (ev.largestPicture < MAX_PICTURE) && pictureLike
        && (darkRatio >= MIN_DARK)) {
      mode = Mode::Mixed;
      ev.reason += QStringLiteral("+picture_zone");
    }
  }
  return mode;
}

const char* ColorModeDetector::modeToString(const Mode mode) {
  switch (mode) {
    case Mode::BlackWhite:
      return "bw";
    case Mode::Grayscale:
      return "grayscale";
    case Mode::Mixed:
      return "mixed";
    case Mode::Color:
      return "color";
  }
  return "";
}
