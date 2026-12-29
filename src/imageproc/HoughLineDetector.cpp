// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "HoughLineDetector.h"

#include <QPainter>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <stdexcept>

#include "BadAllocIfNull.h"
#include "BinaryImage.h"
#include "ConnCompEraser.h"
#include "Constants.h"
#include "Grayscale.h"
#include "LocalPeaks.h"

namespace imageproc {
class HoughLineDetector::GreaterQualityFirst {
 public:
  bool operator()(const HoughLine& lhs, const HoughLine& rhs) const { return lhs.quality() > rhs.quality(); }
};


HoughLineDetector::HoughLineDetector(const QSize& inputDimensions,
                                     const double distanceResolution,
                                     const double startAngle,
                                     const double angleDelta,
                                     const int numAngles)
    : m_distanceResolution(distanceResolution), m_recipDistanceResolution(1.0 / distanceResolution) {
  if (inputDimensions.isEmpty()) {
    throw std::invalid_argument("HoughLineDetector: empty inputDimensions");
  }
  if (!std::isfinite(distanceResolution) || !(distanceResolution > 0.0)) {
    throw std::invalid_argument("HoughLineDetector: invalid distanceResolution");
  }
  if (!std::isfinite(startAngle) || !std::isfinite(angleDelta)) {
    throw std::invalid_argument("HoughLineDetector: non-finite angle");
  }
  if (numAngles <= 0) {
    throw std::invalid_argument("HoughLineDetector: numAngles must be positive");
  }

  const int maxX = inputDimensions.width() - 1;
  const int maxY = inputDimensions.height() - 1;

  QPoint checkpoints[3];
  checkpoints[0] = QPoint(maxX, maxY);
  checkpoints[1] = QPoint(maxX, 0);
  checkpoints[2] = QPoint(0, maxY);

  double maxDistance = 0.0;
  double minDistance = 0.0;

  m_angleUnitVectors.reserve(numAngles);
  for (int i = 0; i < numAngles; ++i) {
    double angle = startAngle + angleDelta * i;
    angle *= constants::DEG2RAD;

    const QPointF uv(std::cos(angle), std::sin(angle));
    for (const QPoint& p : checkpoints) {
      const double distance = uv.x() * p.x() + uv.y() * p.y();
      maxDistance = std::max(maxDistance, distance);
      minDistance = std::min(minDistance, distance);
    }

    m_angleUnitVectors.push_back(uv);
  }
  // We bias distances to make them non-negative.
  m_distanceBias = -minDistance;

  const double maxBiasedDistance = maxDistance + m_distanceBias;
  const double maxBinReal = maxBiasedDistance * m_recipDistanceResolution + 0.5;
  if (!std::isfinite(maxBinReal) || (maxBinReal < 0.0)
      || (maxBinReal >= static_cast<double>(std::numeric_limits<int>::max()))) {
    throw std::invalid_argument("HoughLineDetector: histogram width overflow");
  }
  const int maxBin = static_cast<int>(maxBinReal);

  m_histWidth = maxBin + 1;
  m_histHeight = numAngles;
  m_histogram.resize(static_cast<size_t>(m_histWidth) * static_cast<size_t>(m_histHeight), 0);
}

void HoughLineDetector::process(int x, int y, unsigned weight) {
  unsigned* histLine = &m_histogram[0];

  for (const QPointF& uv : m_angleUnitVectors) {
    const double distance = uv.x() * x + uv.y() * y;
    const double biasedDistance = distance + m_distanceBias;

    const double binPos = biasedDistance * m_recipDistanceResolution + 0.5;
    if (std::isfinite(binPos) && (binPos >= 0.0) && (binPos < static_cast<double>(m_histWidth))) {
      histLine[static_cast<int>(binPos)] += weight;
    }

    histLine += m_histWidth;
  }
}

QImage HoughLineDetector::visualizeHoughSpace(const unsigned lowerBound) const {
  QImage intensity(m_histWidth, m_histHeight, QImage::Format_Indexed8);
  intensity.setColorTable(createGrayscalePalette());
  if ((m_histWidth > 0) && (m_histHeight > 0) && intensity.isNull()) {
    throw std::bad_alloc();
  }

  unsigned maxValue = 0;
  const unsigned* histLine = &m_histogram[0];
  for (int y = 0; y < m_histHeight; ++y) {
    for (int x = 0; x < m_histWidth; ++x) {
      maxValue = std::max(maxValue, histLine[x]);
    }
    histLine += m_histWidth;
  }

  if (maxValue == 0) {
    intensity.fill(0);
    return intensity;
  }

  unsigned char* intensityLine = intensity.bits();
  const qsizetype intensityBpl = intensity.bytesPerLine();
  histLine = &m_histogram[0];
  for (int y = 0; y < m_histHeight; ++y) {
    for (int x = 0; x < m_histWidth; ++x) {
      const auto level = (unsigned) std::floor(histLine[x] * 255.0 / maxValue + 0.5);
      intensityLine[x] = (unsigned char) level;
    }
    intensityLine += intensityBpl;
    histLine += m_histWidth;
  }

  const BinaryImage peaks(findHistogramPeaks(m_histogram, m_histWidth, m_histHeight, lowerBound));

  QImage peaksVisual(intensity.size(), QImage::Format_ARGB32_Premultiplied);
  peaksVisual.fill(qRgb(0xff, 0x00, 0x00));
  QImage alphaChannel(peaks.toQImage());
  if (qGray(alphaChannel.color(0)) < qGray(alphaChannel.color(1))) {
    alphaChannel.setColor(0, qRgb(0x80, 0x80, 0x80));
    alphaChannel.setColor(1, 0);
  } else {
    alphaChannel.setColor(0, 0);
    alphaChannel.setColor(1, qRgb(0x80, 0x80, 0x80));
  }
  peaksVisual.setAlphaChannel(alphaChannel);

  QImage visual(badAllocIfNull(intensity.convertToFormat(QImage::Format_ARGB32_Premultiplied)));

  {
    QPainter painter(&visual);
    painter.drawImage(QPoint(0, 0), peaksVisual);
  }
  return visual;
}  // HoughLineDetector::visualizeHoughSpace

std::vector<HoughLine> HoughLineDetector::findLines(const unsigned qualityLowerBound) const {
  BinaryImage peaks(findHistogramPeaks(m_histogram, m_histWidth, m_histHeight, qualityLowerBound));

  std::vector<HoughLine> lines;

  ConnCompEraser eraser(peaks.release(), CONN8);
  ConnComp cc;
  while (!(cc = eraser.nextConnComp()).isNull()) {
    const unsigned level = m_histogram[cc.seed().y() * m_histWidth + cc.seed().x()];

    const QPoint center(cc.rect().center());
    const QPointF normUv(m_angleUnitVectors[center.y()]);
    // process() rounds to the nearest bin, so bin b is centered at b * m_distanceResolution.
    const double distance = center.x() * m_distanceResolution - m_distanceBias;
    lines.emplace_back(normUv, distance, level);
  }

  std::sort(lines.begin(), lines.end(), GreaterQualityFirst());
  return lines;
}

BinaryImage HoughLineDetector::findHistogramPeaks(const std::vector<unsigned>& hist,
                                                  const int width,
                                                  const int height,
                                                  const unsigned lowerBound) {
  std::vector<unsigned> work(hist);
  return detail::findLocalPeaks<unsigned>(work.data(), width, height, 0, 2, lowerBound);
}

/*=============================== HoughLine ================================*/

// pointAtY() divides by the x of the normal: like the slope of a line, the result is inf for a
// line parallel to the axis. VertLineFinder, the only caller, asks pointAtY() of near-vertical lines only.
QPointF HoughLine::pointAtY(const double y) const {
  double x = (m_distance - y * m_normUnitVector.y()) / m_normUnitVector.x();
  return QPointF(x, y);
}
}  // namespace imageproc
