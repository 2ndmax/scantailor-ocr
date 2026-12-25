// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_TASKRESULT_H_
#define SCANTAILOR_OUTPUT_TASKRESULT_H_

#include <BinaryImage.h>
#include <QImage>
#include <QRect>
#include <memory>

#include "DespeckleState.h"
#include "DespeckleVisualization.h"
#include "PageViewResult.h"
#include "Params.h"

namespace output {
class Settings;

/**
 * A page processed by this step, for FilterUi to show.
 */
class TaskResult : public PageViewResult {
 public:
  TaskResult(std::shared_ptr<AbstractFilter> filter,
             std::shared_ptr<Settings> settings,
             std::unique_ptr<DebugImages> dbgImg,
             const Params& params,
             const ImageTransformation& xform,
             const QRect& virtContentRect,
             const PageId& pageId,
             const QImage& origImage,
             const QImage& outputImage,
             const imageproc::BinaryImage& pictureMask,
             const imageproc::BinaryImage& specklesImage,
             const DespeckleState& despeckleState,
             const DespeckleVisualization& despeckleVisualization,
             bool buildDownscaledOrig,
             bool debug,
             const QImage& downscaledOutputImage = QImage());

  const std::shared_ptr<Settings>& settings() const { return m_settings; }
  const Params& params() const { return m_params; }
  const QRect& virtContentRect() const { return m_virtContentRect; }
  const QImage& origImage() const { return image(); }
  const QImage& downscaledOrigImage() const { return downscaledImage(); }
  const QImage& outputImage() const { return m_outputImage; }
  const QImage& downscaledOutputImage() const { return m_downscaledOutputImage; }
  const imageproc::BinaryImage& pictureMask() const { return m_pictureMask; }
  const imageproc::BinaryImage& specklesImage() const { return m_specklesImage; }
  const DespeckleState& despeckleState() const { return m_despeckleState; }
  const DespeckleVisualization& despeckleVisualization() const { return m_despeckleVisualization; }
  bool debug() const { return m_debug; }

 private:
  std::shared_ptr<Settings> m_settings;
  Params m_params;
  QRect m_virtContentRect;
  QImage m_outputImage;
  QImage m_downscaledOutputImage;
  imageproc::BinaryImage m_pictureMask;
  imageproc::BinaryImage m_specklesImage;
  DespeckleState m_despeckleState;
  DespeckleVisualization m_despeckleVisualization;
  bool m_debug;
};
}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_TASKRESULT_H_
