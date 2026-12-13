// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "MorphGradientDetect.h"

#include "Grayscale.h"
#include "Morphology.h"
#include "RasterOpGeneric.h"

namespace imageproc {
GrayImage morphGradientDetectDarkSide(const GrayImage& image, const QSize& area) {
  GrayImage lighter(erodeGray(image, area, 0x00));
  rasterOpGeneric(lighter.data(), lighter.stride(), lighter.size(), image.data(), image.stride(),
                  [](uint8_t& dst, const uint8_t src) { dst = static_cast<uint8_t>(dst - src); });
  return lighter;
}

GrayImage morphGradientDetectLightSide(const GrayImage& image, const QSize& area) {
  GrayImage darker(dilateGray(image, area, 0xff));
  rasterOpGeneric(darker.data(), darker.stride(), darker.size(), image.data(), image.stride(),
                  [](uint8_t& dst, const uint8_t src) { dst = static_cast<uint8_t>(src - dst); });
  return darker;
}
}  // namespace imageproc
