// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DespeckleVisualization.h"

#include <BinaryImage.h>
#include <SEDM.h>

#include <QPainter>

#include "DownscaledImage.h"
#include "Dpi.h"

using namespace imageproc;

namespace output {
DespeckleVisualization::DespeckleVisualization(const QImage& output,
                                               const imageproc::BinaryImage& speckles,
                                               const Dpi& dpi) {
  if (output.isNull()) {
    // This can happen in batch processing mode.
    return;
  }

  m_image = output.convertToFormat(QImage::Format_RGB32);

  if (!speckles.isNull()) {
    colorizeSpeckles(m_image, speckles, dpi);
  }

  m_downscaledImage = createDownscaledImage(m_image);
}

void DespeckleVisualization::colorizeSpeckles(QImage& image, const imageproc::BinaryImage& speckles, const Dpi& dpi) {
  if (speckles.isNull() || (speckles.size() != image.size())) {
    return;
  }

  const float radius = static_cast<float>(45.0 * std::max(dpi.horizontal(), dpi.vertical()) / 600);
  const float sqRadius = radius * radius;
  if (sqRadius <= 0.0f) {
    return;
  }

  const int w = image.width();
  const int h = image.height();
  auto* imageLine = (uint32_t*) image.bits();
  const qsizetype imageStride = image.bytesPerLine() / 4;

  const SEDM sedm(speckles, SEDM::DIST_TO_BLACK, SEDM::DIST_TO_NO_BORDERS);
  const uint32_t* sedmLine = sedm.data();
  const int sedmStride = sedm.stride();

  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const uint32_t sqDist = sedmLine[x];
      if (sqDist == 0) {
        // Speckle pixel.
        imageLine[x] = 0xffff0000;  // opaque red
        continue;
      } else if ((imageLine[x] & 0x00ffffff) == 0x0) {
        // Non-speckle black pixel.
        continue;
      }

      const float alphaUpperBound = 0.7f;
      const float noSpecklesOverlayAlpha = 0.3f;
      const float scale = alphaUpperBound / sqRadius;
      const float alpha
          = (sqDist == SEDM::INF_DIST) ? noSpecklesOverlayAlpha : alphaUpperBound - scale * static_cast<float>(sqDist);
      if (alpha > 0) {
        const float alpha2 = 1.0f - alpha;
        const float overlayR = 255;
        const float overlayG = 0;
        const float overlayB = 0;
        const float r = overlayR * alpha + static_cast<float>(qRed(imageLine[x])) * alpha2;
        const float g = overlayG * alpha + static_cast<float>(qGreen(imageLine[x])) * alpha2;
        const float b = overlayB * alpha + static_cast<float>(qBlue(imageLine[x])) * alpha2;
        imageLine[x] = qRgb(int(r), int(g), int(b));
      }
    }
    sedmLine += sedmStride;
    imageLine += imageStride;
  }
}

bool DespeckleVisualization::isNull() const {
  return m_image.isNull();
}
}  // namespace output
