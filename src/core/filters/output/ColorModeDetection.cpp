// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ColorModeDetection.h"

#include "Filter.h"
#include "TaskStatus.h"

namespace output {

ColorModeDetection::Result ColorModeDetection::run(const std::shared_ptr<Filter>& filter,
                                                   const std::vector<PageInfo>& pages,
                                                   const GeometryProvider& geometryProvider,
                                                   const ColorModeDetector::Options& options,
                                                   const TaskStatus& status,
                                                   const std::function<bool(int)>& progress,
                                                   const PageResultCallback& pageResult) {
  Result result;
  const int total = static_cast<int>(pages.size());
  for (int i = 0; i < total; ++i) {
    if (progress && !progress(i)) {
      result.cancelled = true;
      break;
    }
    const std::optional<OutputGeometry> geometry = geometryProvider ? geometryProvider(pages[i]) : std::nullopt;
    if (!geometry) {
      ++result.skipped;
      if (pageResult) {
        PageResult pr;
        pr.status = PageResult::SKIPPED;
        pageResult(pages[i], pr);
      }
      continue;
    }
    ColorMode mode = COLOR_GRAYSCALE;
    if (!filter->detectColorMode(pages[i], *geometry, options, status, &mode)) {
      ++result.failed;
      if (pageResult) {
        PageResult pr;
        pr.status = PageResult::FAILED;
        pageResult(pages[i], pr);
      }
      continue;
    }
    switch (mode) {
      case BLACK_AND_WHITE:
        ++result.blackAndWhite;
        break;
      case COLOR_GRAYSCALE:
        ++result.colorGrayscale;
        break;
      case MIXED:
        ++result.mixed;
        break;
    }
    result.detected.emplace_back(pages[i].id(), mode);
    if (pageResult) {
      PageResult pr;
      pr.status = PageResult::DETECTED;
      pr.mode = mode;
      pageResult(pages[i], pr);
    }
  }
  return result;
}

QString ColorModeDetection::summary(const Result& result) {
  QString text = tr("Color mode detected for %n page(s): %1 black and white, %2 color / grayscale, %3 mixed.",
                    nullptr, result.blackAndWhite + result.colorGrayscale + result.mixed)
                     .arg(result.blackAndWhite)
                     .arg(result.colorGrayscale)
                     .arg(result.mixed);
  if (result.skipped > 0) {
    text += QStringLiteral("\n\n")
            + tr("%n page(s) skipped because the steps before Output have not been done yet.", nullptr,
                 result.skipped);
  }
  if (result.failed > 0) {
    text += QStringLiteral("\n\n") + tr("%n page(s) could not be loaded.", nullptr, result.failed);
  }
  if (result.cancelled) {
    text += QStringLiteral("\n\n") + tr("The detection was canceled.");
  }
  return text;
}

}  // namespace output
