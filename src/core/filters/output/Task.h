// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_TASK_H_
#define SCANTAILOR_OUTPUT_TASK_H_

#include <memory>

#include "FilterResult.h"
#include "ImageViewTab.h"
#include "OutputFileNameGenerator.h"
#include "ProcessingOptions.h"

class AbstractFilter;
class FilterData;
class ImageTransformation;
class PageId;
class QPolygonF;
class TaskStatus;
class ThumbnailPixmapCache;

namespace output {
class OutputImageCache;
class Settings;

struct Options {
  std::shared_ptr<Settings> settings;
  OutputFileNameGenerator outFileNameGen;
  ImageViewTab lastTab = TAB_OUTPUT;
  ProcessingOptions processingOptions;
  std::shared_ptr<OutputImageCache> imageCache;
};

/** Returns whether stored output files for \p pageId already match current batch parameters. */
bool isUpToDate(const ImageTransformation& xform,
                const QPolygonF& contentRectPhys,
                const PageId& pageId,
                const Options& options);

FilterResultPtr process(const TaskStatus& status,
                        const FilterData& data,
                        const QPolygonF& contentRectPhys,
                        const PageId& pageId,
                        const Options& options,
                        const std::shared_ptr<ThumbnailPixmapCache>& thumbnailCache,
                        std::shared_ptr<AbstractFilter> filter,
                        bool batch,
                        bool debug);
}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_TASK_H_
