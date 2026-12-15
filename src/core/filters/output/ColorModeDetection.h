// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_COLORMODEDETECTION_H_
#define SCANTAILOR_OUTPUT_COLORMODEDETECTION_H_

#include <QCoreApplication>
#include <QString>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "ColorModeDetector.h"
#include "ColorParams.h"
#include "OutputGeometry.h"
#include "PageId.h"
#include "PageInfo.h"

class TaskStatus;

namespace output {
class Filter;

/**
 * The color mode of the pages, detected through output::Filter::detectColorMode(). The geometry of
 * each page comes from the steps before the Output step, supplied by the caller's geometry provider,
 * so no image but the source is processed. The counts and the detected pages are the ones the app
 * reports; the command line tool reports them per page.
 */
class ColorModeDetection {
  Q_DECLARE_TR_FUNCTIONS(ColorModeDetection)

 public:
  /**
   * The outcome of one page: the detected mode, or that it was skipped (no geometry) or could not
   * be loaded.
   */
  struct PageResult {
    enum Status { DETECTED, SKIPPED, FAILED };
    Status status = DETECTED;
    ColorMode mode = COLOR_GRAYSCALE;  // valid when status == DETECTED
  };

  using PageResultCallback = std::function<void(const PageInfo& page, const PageResult& result)>;
  using GeometryProvider = std::function<std::optional<OutputGeometry>(const PageInfo&)>;

  struct Result {
    int blackAndWhite = 0;
    int colorGrayscale = 0;
    int mixed = 0;
    int skipped = 0;
    int failed = 0;
    /** The pages whose mode was detected, in the order of the pages. */
    std::vector<std::pair<PageId, ColorMode>> detected;
    /** The detection stopped before the last page. */
    bool cancelled = false;
  };

  /**
   * Detects the color mode of each page of \p pages.
   *
   * \param filter The output filter whose detectColorMode() sets the mode of each page.
   * \param pages The pages to look at.
   * \param geometryProvider Returns the geometry of a page from the steps before Output, or
   *        std::nullopt if earlier steps have not produced it yet (such a page is skipped).
   * \param options Color mode detection thresholds and picture-zone setting.
   * \param status Passed to detectColorMode().
   * \param progress Called before each page with the number of pages done so far, from 0; the run
   *        stops when it returns false.
   * \param pageResult Called after each page with the page and its outcome; optional.
   */
  static Result run(const std::shared_ptr<Filter>& filter,
                    const std::vector<PageInfo>& pages,
                    const GeometryProvider& geometryProvider,
                    const ColorModeDetector::Options& options,
                    const TaskStatus& status,
                    const std::function<bool(int)>& progress = {},
                    const PageResultCallback& pageResult = {});

  /** Builds the human-readable summary of a color mode detection run, shared by the app and the CLI. */
  static QString summary(const Result& result);
};
}  // namespace output

#endif  // SCANTAILOR_OUTPUT_COLORMODEDETECTION_H_
