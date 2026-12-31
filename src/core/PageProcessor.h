// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PAGEPROCESSOR_H_
#define SCANTAILOR_CORE_PAGEPROCESSOR_H_

#include <memory>
#include <optional>

#include "FilterResult.h"
#include "ImageSettings.h"
#include "ImageTransformation.h"
#include "PageInfo.h"
#include "filters/deskew/Task.h"
#include "filters/output/Task.h"
#include "filters/page_split/PageLayout.h"
#include "filters/select_content/DetectionOptions.h"

class AbstractFilter;
class FilterData;
class ImageId;
class ImageMetadata;
class ProjectPages;
class TaskStatus;
class ThumbnailPixmapCache;

namespace deskew {
class Settings;
}

namespace fix_orientation {
class Settings;
}

namespace page_layout {
class Settings;
}

namespace page_split {
class Settings;
}

namespace select_content {
class Settings;
}

struct PageJob {
  PageInfo page;
  int lastFilterIdx = 0;
  bool batch = false;
  bool debug = false;
  std::shared_ptr<ThumbnailPixmapCache> thumbnailCache;
  std::shared_ptr<ProjectPages> loadPages;
  std::shared_ptr<AbstractFilter> targetFilter;
  std::shared_ptr<fix_orientation::Settings> fixOrientationSettings;
  std::shared_ptr<ImageSettings> fixOrientationImageSettings;
  std::shared_ptr<page_split::Settings> pageSplitSettings;
  std::shared_ptr<ProjectPages> pageSplitPages;
  std::shared_ptr<deskew::Settings> deskewSettings;
  std::shared_ptr<ImageSettings> deskewImageSettings;
  deskew::Options deskew;
  std::shared_ptr<select_content::Settings> selectContentSettings;
  select_content::DetectionOptions selectContentDetection;
  std::shared_ptr<page_layout::Settings> pageLayoutSettings;
  std::optional<output::Options> output;
};

FilterResultPtr processPage(const TaskStatus& status, const PageJob& job, FilterData data);

/** Runs the per-page steps after Split Pages (Deskew through Output) on an already-split FilterData. */
FilterResultPtr processFromDeskew(const TaskStatus& status, const PageJob& job, FilterData data);

/**
 * Checks whether \p imageId's file header can be read and matches \p expected dimensions.
 * Suppresses error capture so callers can safely fall back to full decoding for error reporting.
 */
bool verifySourceHeaderMatchesMetadata(const ImageId& imageId, const ImageMetadata& expected);

struct CachedSplitResult {
  FilterResultPtr result;
  page_split::PageLayout layout;
  ImageTransformation orientedXform;
  ImageSettings::PageParams fixOrientParams;
};

/** Evaluates Orientation + Split Pages for a batch job from stored params without decoding pixels. */
std::optional<CachedSplitResult> tryProcessSplitCached(const TaskStatus& status, const PageJob& job);

/** Evaluates Deskew through \c job.lastFilterIdx for a batch job from stored params without decoding pixels. */
std::optional<FilterResultPtr> tryProcessFromDeskewCached(const TaskStatus& status,
                                                          const PageJob& job,
                                                          ImageTransformation xform);

/** Evaluates the entire batch job up to \c job.lastFilterIdx from stored params without decoding pixels. */
std::optional<FilterResultPtr> tryProcessPageCached(const TaskStatus& status, const PageJob& job);

#endif  // SCANTAILOR_CORE_PAGEPROCESSOR_H_
