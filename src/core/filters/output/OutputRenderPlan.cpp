// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputRenderPlan.h"

#include "Settings.h"

namespace output {
OutputRenderPlan::OutputRenderPlan(const Settings& settings,
                                   const PageId& pageId,
                                   const Params& params,
                                   const ImageTransformation& scaledXform,
                                   const QPolygonF& contentRectPhys,
                                   const OutputFileNameGenerator& names)
    : render(params.colorParams(), params.splittingOptions()),
      writeSpeckles(params.despeckleLevel() != 0 && render.needBinarization()),
      source(pageId.imageId().filePath()),
      paths(names.pathsFor(pageId)),
      generator(scaledXform, contentRectPhys),
      imageParams(generator.outputImageSize(), generator.outputContentRect(), scaledXform, params,
                  settings.getOutputProcessingParams(pageId)),
      pictureZones(settings.pictureZonesForPage(pageId)),
      fillZones(settings.fillZonesForPage(pageId)) {}

bool OutputRenderPlan::isUpToDate(const OutputParams& stored, bool interactive) const {
  return stored.isUpToDate(imageParams, pictureZones, fillZones, source, paths, render,
                           interactive && render.mixedOutput(), interactive && writeSpeckles);
}
}  // namespace output
