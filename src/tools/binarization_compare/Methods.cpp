// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "Methods.h"

#include "Binarize.h"
#include "BinaryImage.h"

namespace binarization_compare {
namespace {
using imageproc::BinaryImage;
using imageproc::GrayImage;

QImage bw(const BinaryImage& image) {
  return image.toQImage();
}

std::vector<Method> createMethods() {
  const QSize window(200, 200);
  return {
      {"st_otsu", "Otsu", "ours", "global",
       [](const GrayImage& g) { return bw(imageproc::binarizeOtsu(g.toQImage())); }},
      {"st_sauvola", "Sauvola", "ours", "window 200, k 0.34",
       [=](const GrayImage& g) { return bw(imageproc::binarizeSauvola(g.toQImage(), window, 0.34)); }},
      {"st_wolf", "Wolf", "ours", "window 200, k 0.3, bounds 1-254",
       [=](const GrayImage& g) { return bw(imageproc::binarizeWolf(g.toQImage(), window, 1, 254, 0.3)); }},
      {"st_edgediv", "EdgeDiv", "ours", "window 200, k 0.34 / 0.34",
       [=](const GrayImage& g) { return bw(imageproc::binarizeEdgeDiv(g.toQImage(), window, 0.34, 0.34)); }},
  };
}
}  // namespace

const std::vector<Method>& methods() {
  static const std::vector<Method> list = createMethods();
  return list;
}
}  // namespace binarization_compare
