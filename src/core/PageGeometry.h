// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PAGEGEOMETRY_H_
#define SCANTAILOR_CORE_PAGEGEOMETRY_H_

#include "ImageTransformation.h"
#include "StageSequence.h"
#include "filters/deskew/Settings.h"
#include "filters/fix_orientation/Settings.h"
#include "filters/fix_orientation/Utils.h"
#include "filters/page_split/Params.h"
#include "filters/page_split/Utils.h"

namespace page_geometry {

/** Use the actual scan size when rendering, project metadata when working without pixels. */
inline ImageTransformation orientedImage(const StageSequence& stages, const PageInfo& page, const QSize& size) {
  ImageTransformation xform(QRectF(QPointF(), size), page.metadata().dpi());
  const auto& settings = stages.fixOrientationFilter()->settings();
  fix_orientation::Utils::applyRotationAndTrim(xform, settings->getRotationFor(page.imageId()),
                                               settings->getTrim(page.imageId()));
  return xform;
}

/** Previews and edits use whatever is stored. The cache validates each step before applying it. */
inline void applyStoredSplitAndDeskew(ImageTransformation& xform,
                                      const StageSequence& stages,
                                      const PageId& page,
                                      const page_split::Params* split) {
  if (split && !split->pageLayout().isNull()) {
    page_split::Utils::applyPageSplit(xform, split->pageLayout(), page.subPage());
  }
  if (const auto params = stages.deskewFilter()->settings()->getPageParams(page)) {
    xform.setDeskew(params->deskewAngle(), params->obliqueAngle());
  }
}

}  // namespace page_geometry

#endif  // SCANTAILOR_CORE_PAGEGEOMETRY_H_
