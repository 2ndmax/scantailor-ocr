// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_OUTPUTFILES_H_
#define SCANTAILOR_OUTPUT_OUTPUTFILES_H_

#include "OutputImage.h"

class OutputFileNameGenerator;
class PageId;
class ThumbnailPixmapCache;
struct TiffCompression;

namespace output {
struct OutputRenderPlan;
class OutputParams;

// The main image and editor masks, whether loaded from disk or freshly rendered.
struct OutputFiles {
  QImage image;
  imageproc::BinaryImage automask;
  imageproc::BinaryImage speckles;

  bool load(const OutputRenderPlan& plan);

  // Attempt all files even after a partial failure. Only complete results can be cached.
  bool write(const OutputRenderPlan& plan,
             OutputImage outputImage,
             const PageId& pageId,
             const OutputFileNameGenerator& names,
             const TiffCompression& compression,
             ThumbnailPixmapCache* thumbnails,
             bool batch);

  static OutputParams fileParams(const OutputRenderPlan& plan);
};
}  // namespace output
#endif
