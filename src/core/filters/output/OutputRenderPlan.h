// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_OUTPUTRENDERPLAN_H_
#define SCANTAILOR_OUTPUT_OUTPUTRENDERPLAN_H_

#include <QFileInfo>
#include <memory>

#include "OutputFileNameGenerator.h"
#include "OutputGenerator.h"
#include "OutputParams.h"
#include "RenderParams.h"

namespace output {
class Settings;

OutputGenerator::Page pageForRendering(const std::shared_ptr<Settings>& settings,
                                       const PageId& pageId,
                                       bool takeOverBlackOnWhite);

// Shared by read-only status queries and rendering. Only rendering updates the zones and image parameters.
struct OutputRenderPlan {
  OutputRenderPlan(const Settings& settings,
                   const PageId& pageId,
                   const Params& params,
                   const ImageTransformation& scaledXform,
                   const QPolygonF& contentRectPhys,
                   const OutputFileNameGenerator& names);

  bool isUpToDate(const OutputParams& stored, bool interactive = false) const;

  const RenderParams render;
  const bool writeSpeckles;
  const QFileInfo source;
  const OutputPaths paths;
  const OutputGenerator generator;
  OutputImageParams imageParams;
  ZoneSet pictureZones;
  const ZoneSet fillZones;
};
}  // namespace output
#endif
