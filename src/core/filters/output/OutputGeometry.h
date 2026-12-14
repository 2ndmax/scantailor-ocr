// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_OUTPUTGEOMETRY_H_
#define SCANTAILOR_OUTPUT_OUTPUTGEOMETRY_H_

#include <QPolygonF>

#include "ImageTransformation.h"

namespace output {
/**
 * The geometry of a page as the Output step receives it from the earlier steps (before scaling to
 * the output DPI): the transformation and the physical content area.
 */
struct OutputGeometry {
  ImageTransformation xform;
  QPolygonF contentRectPhys;
};
}  // namespace output

#endif  // SCANTAILOR_OUTPUT_OUTPUTGEOMETRY_H_
