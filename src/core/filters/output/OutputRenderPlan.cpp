// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "OutputRenderPlan.h"

#include "Settings.h"

namespace output {
OutputGenerator::Page pageForRendering(const std::shared_ptr<Settings>& settings,
                                       const PageId& pageId,
                                       bool takeOverBlackOnWhite) {
  OutputGenerator::Page page;
  page.options = settings->getParams(pageId).options();
  page.rightPage = pageId.subPage() == PageId::RIGHT_PAGE;
  page.autoZonesFound = settings->getOutputProcessingParams(pageId).isAutoZonesFound();
  // Resolve against the latest manual choice, and merge only the fields produced by each stage.
  page.resolveBlackOnWhite = [settings, pageId, takeOverBlackOnWhite](bool detected) {
    return takeOverBlackOnWhite ? settings->applyDetectedBlackOnWhite(pageId, detected)
                                : settings->getParams(pageId).isBlackOnWhite();
  };
  page.onAutoZones = [settings, pageId](const ZoneSet& zones, bool found) {
    settings->replaceAutoPictureZones(pageId, zones, found);
  };
  page.onDewarping = [settings, pageId](double angle, bool noModelFound) {
    settings->setDewarpingResult(pageId, angle, noModelFound);
  };
  return page;
}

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
      imageParams(generator.outputImageSize(),
                  generator.outputContentRect(),
                  scaledXform,
                  params,
                  settings.getOutputProcessingParams(pageId)),
      pictureZones(settings.pictureZonesForPage(pageId)),
      fillZones(settings.fillZonesForPage(pageId)) {}

bool OutputRenderPlan::isUpToDate(const OutputParams& stored, bool interactive) const {
  return stored.isUpToDate(imageParams, pictureZones, fillZones, source, paths, render,
                           interactive && render.mixedOutput(), interactive && writeSpeckles);
}
}  // namespace output
