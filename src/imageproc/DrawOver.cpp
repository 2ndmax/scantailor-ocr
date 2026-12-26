// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "DrawOver.h"

#include <QImage>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>

#include "BadAllocIfNull.h"
#include "BinaryImage.h"
#include "RasterOp.h"

namespace imageproc {
void drawOver(QImage& dst, const QRect& dstRect, const QImage& src, const QRect& srcRect) {
  if (srcRect.size() != dstRect.size()) {
    throw std::invalid_argument("drawOver: source and destination areas have different sizes");
  }
  if (dst.format() != src.format()) {
    throw std::invalid_argument("drawOver: source and destination have different formats");
  }
  if (dstRect.intersected(dst.rect()) != dstRect) {
    throw std::invalid_argument("drawOver: destination area exceeds the image");
  }
  if (srcRect.intersected(src.rect()) != srcRect) {
    throw std::invalid_argument("drawOver: source area exceeds the image");
  }

  const int depth = src.depth();
  assert(dst.depth() == depth);

  if (depth == 1) {
    // Slow but simple.
    BinaryImage dstBin(dst);
    BinaryImage srcBin(src);
    rasterOp<RopSrc>(dstBin, dstRect, srcBin, srcRect.topLeft());
    dst = badAllocIfNull(dstBin.toQImage().convertToFormat(dst.format()));
    return;
  }

  const int height = srcRect.height();
  // Widen before multiplying by depth so column offsets and row lengths never overflow int.
  const qsizetype stripeBytes = static_cast<qsizetype>(srcRect.width()) * depth / 8;
  if (height <= 0 || stripeBytes <= 0) {
    return;
  }

  const qsizetype dstLeftBytes = static_cast<qsizetype>(dstRect.left()) * depth / 8;
  const qsizetype srcLeftBytes = static_cast<qsizetype>(srcRect.left()) * depth / 8;
  const int dstTop = dstRect.top();
  const int srcTop = srcRect.top();

  // Compute row addresses via scanLine()/constScanLine() only for copied rows so a positive
  // left margin on the bottom row never forms a pointer past one-past-the-end of the buffer,
  // and bytesPerLine() is never narrowed to int.
  // Sequence dst.scanLine() before src.constScanLine() so shared dst detaches before reading src.
  // REVIEW-NOTE (2026-10): no regression test exercises 64-bit byte offsets -> a return to
  // narrower offsets would go unnoticed. Not fixed because a test needs an image over 2 GB
  // (more than 2^29 32-bit pixels), too much for a unit test.
  for (int y = 0; y < height; ++y) {
    uint8_t* dstRow = dst.scanLine(dstTop + y);
    const uint8_t* srcRow = src.constScanLine(srcTop + y);
    std::memcpy(dstRow + dstLeftBytes, srcRow + srcLeftBytes, static_cast<std::size_t>(stripeBytes));
  }
}  // drawOver
}  // namespace imageproc
