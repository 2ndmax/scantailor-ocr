// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "TaskResult.h"

#include <utility>

#include "DownscaledImage.h"
#include "Settings.h"

namespace output {
TaskResult::TaskResult(std::shared_ptr<AbstractFilter> filter,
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
                       const bool buildDownscaledOrig,
                       const bool debug,
                       const QImage& downscaledOutputImage)
    : PageViewResult(std::move(filter),
                     pageId,
                     std::move(dbgImg),
                     origImage,
                     xform,
                     PAGE_THUMBNAIL,
                     buildDownscaledOrig),
      m_settings(std::move(settings)),
      m_params(params),
      m_virtContentRect(virtContentRect),
      m_outputImage(outputImage),
      m_downscaledOutputImage(downscaledOutputImage.isNull() ? createDownscaledImage(outputImage)
                                                             : downscaledOutputImage),
      m_pictureMask(pictureMask),
      m_specklesImage(specklesImage),
      m_despeckleState(despeckleState),
      m_despeckleVisualization(despeckleVisualization),
      m_debug(debug) {}

}  // namespace output
