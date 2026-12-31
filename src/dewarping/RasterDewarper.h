// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_DEWARPING_RASTERDEWARPER_H_
#define SCANTAILOR_DEWARPING_RASTERDEWARPER_H_

#include <BWColor.h>

class QImage;
class QSize;
class QRectF;
class QColor;

namespace imageproc {
class BinaryImage;
}

namespace dewarping {
class CylindricalSurfaceDewarper;

class RasterDewarper {
 public:
  static QImage dewarp(const QImage& src,
                       const QSize& dstSize,
                       const CylindricalSurfaceDewarper& distortionModel,
                       const QRectF& modelDomain,
                       const QColor& backgroundColor);

  static imageproc::BinaryImage dewarp(const imageproc::BinaryImage& src,
                                       const QSize& dstSize,
                                       const CylindricalSurfaceDewarper& distortionModel,
                                       const QRectF& modelDomain,
                                       imageproc::BWColor backgroundColor);

  /**
   * Returns a dstSize image in the same output format that dewarp() produces
   * for src, filled with backgroundColor.
   */
  static QImage makeBackgroundImage(const QImage& src, const QSize& dstSize, const QColor& backgroundColor);
};
}  // namespace dewarping
#endif
