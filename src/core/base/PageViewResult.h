// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PAGEVIEWRESULT_H_
#define SCANTAILOR_CORE_PAGEVIEWRESULT_H_

#include "DebugImages.h"
#include "DownscaledImage.h"
#include "ImageTransformation.h"
#include "PageResult.h"

class PageViewResult : public PageResult {
 public:
  DebugImages* dbg() const { return m_dbg.get(); }
  const QImage& image() const { return m_image; }
  const QImage& downscaledImage() const { return m_downscaledImage; }
  const ImageTransformation& xform() const { return m_xform; }

 protected:
  PageViewResult(std::shared_ptr<AbstractFilter> filter,
                 const PageId& pageId,
                 std::unique_ptr<DebugImages> dbg,
                 const QImage& image,
                 const ImageTransformation& xform,
                 Thumbnails thumbnails = PAGE_THUMBNAIL,
                 const bool createDownscaled = true)
      : PageResult(std::move(filter), pageId, thumbnails),
        m_dbg(std::move(dbg)),
        m_image(image),
        m_downscaledImage(createDownscaled ? createDownscaledImage(image) : QImage()),
        m_xform(xform) {}

 private:
  std::unique_ptr<DebugImages> m_dbg;
  QImage m_image;
  QImage m_downscaledImage;
  ImageTransformation m_xform;
};

#endif  // SCANTAILOR_CORE_PAGEVIEWRESULT_H_
