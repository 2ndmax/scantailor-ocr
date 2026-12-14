// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_DESKEW_TASK_H_
#define SCANTAILOR_DESKEW_TASK_H_

#include <memory>
#include <optional>

#include "FilterResult.h"
#include "SkewDetection.h"

class AbstractFilter;
class Dpi;
class FilterData;
class ImageSettings;
class PageId;
class TaskStatus;

namespace imageproc {
class BinaryImage;
class SkewFinder;
}  // namespace imageproc

namespace deskew {
class Settings;

struct Options {
  bool blackOnWhiteDetection = true;
  bool autoObliqueByDefault = false;
  SkewDetection defaultDetection = DETECT_CONTENT;
};

FilterResultPtr process(const TaskStatus& status,
                        FilterData& data,
                        const PageId& pageId,
                        const std::shared_ptr<Settings>& settings,
                        const std::shared_ptr<ImageSettings>& imageSettings,
                        const Options& options,
                        std::shared_ptr<AbstractFilter> filter,
                        StepMode mode,
                        bool debug);

// The automatic measurement of process(), public for the developer tool oblique_compare, so that
// it measures exactly what the program does.

/** \brief Removes horizontal shadows from \p img, which would disturb the measurement. */
void cleanup(const TaskStatus& status, imageproc::BinaryImage& img, const Dpi& dpi);

/**
 * \brief The automatic deskew angle of a cleaned-up page, or nothing if its lines are too unclear.
 */
std::optional<double> findDeskewAngle(imageproc::SkewFinder& skewFinder,
                                      const imageproc::BinaryImage& image,
                                      SkewDetection detection);

/**
 * \brief The automatic oblique angle of a cleaned-up page that is deskewed by \p deskewAngleDeg,
 *        from the straight edges of its text (see findObliqueFromTextEdges()), or nothing if
 *        they are too few or disagree. \p resolutionRatio is horizontal by vertical resolution;
 *        \p status cancels the search.
 */
std::optional<double> findObliqueAngle(const TaskStatus& status,
                                       const imageproc::BinaryImage& image,
                                       double deskewAngleDeg,
                                       double resolutionRatio);
}  // namespace deskew
#endif  // ifndef SCANTAILOR_DESKEW_TASK_H_
