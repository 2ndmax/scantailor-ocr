// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ImageTrim.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>

namespace fix_orientation {

namespace {

// Clamped, because a damaged project file may hold edges as large as an int holds.
int scaledEdge(const int edge, const double factor) {
  return static_cast<int>(std::clamp(std::round(edge * factor), 0.0, static_cast<double>(INT_MAX)));
}

// Takes \p excess off the two (non-negative) edges, half from each where possible. What one
// edge can't give up is taken from the other one; neither edge drops below zero.
void redistributeExcess(int& leading, int& trailing, const int64_t excess) {
  if (excess <= 0) {
    return;
  }
  const int64_t fromLeading = std::min<int64_t>(leading, (excess + 1) / 2);
  const int64_t fromTrailing = std::min<int64_t>(trailing, excess - fromLeading);
  const int64_t restFromLeading = std::min<int64_t>(leading - fromLeading, excess - fromLeading - fromTrailing);
  leading = static_cast<int>(leading - fromLeading - restFromLeading);
  trailing = static_cast<int>(trailing - fromTrailing);
}

// A quarter turn clockwise moves the left edge to the top, the top edge to the right and so on.
ImageTrim rotatedClockwise(const ImageTrim& trim, const int quarterTurns) {
  ImageTrim result(trim);
  for (int i = 0; i < quarterTurns; ++i) {
    const ImageTrim prev(result);
    result.top = prev.left;
    result.right = prev.top;
    result.bottom = prev.right;
    result.left = prev.bottom;
  }
  return result;
}

}  // namespace

ImageTrim ImageTrim::rotated(const OrthogonalRotation& rotation) const {
  return rotatedClockwise(*this, rotation.toDegrees() / 90);
}

ImageTrim ImageTrim::unrotated(const OrthogonalRotation& rotation) const {
  return rotatedClockwise(*this, (4 - rotation.toDegrees() / 90) % 4);
}

ImageTrim ImageTrim::rescaled(const Dpi& from, const Dpi& to) const {
  if (from.isNull() || to.isNull()) {
    return *this;
  }
  const double horizontalFactor = static_cast<double>(to.horizontal()) / from.horizontal();
  const double verticalFactor = static_cast<double>(to.vertical()) / from.vertical();
  ImageTrim result(*this);
  result.left = scaledEdge(left, horizontalFactor);
  result.right = scaledEdge(right, horizontalFactor);
  result.top = scaledEdge(top, verticalFactor);
  result.bottom = scaledEdge(bottom, verticalFactor);
  return result;
}

QRect ImageTrim::toInnerRect(const QSize& imageSize) const {
  if (!enabled || imageSize.width() <= 0 || imageSize.height() <= 0) {
    return QRect(0, 0, imageSize.width(), imageSize.height());
  }

  // An edge beyond the image trims no more than the whole image; compute sums in 64-bit so
  // huge image sizes from a damaged project file cannot overflow signed 32-bit int.
  int l = std::clamp(left, 0, imageSize.width());
  int t = std::clamp(top, 0, imageSize.height());
  int r = std::clamp(right, 0, imageSize.width());
  int b = std::clamp(bottom, 0, imageSize.height());

  const int64_t horSum = static_cast<int64_t>(l) + r + kMinTrimInnerSide;
  if (horSum > imageSize.width()) {
    redistributeExcess(l, r, horSum - imageSize.width());
  }
  const int64_t verSum = static_cast<int64_t>(t) + b + kMinTrimInnerSide;
  if (verSum > imageSize.height()) {
    redistributeExcess(t, b, verSum - imageSize.height());
  }

  // An image smaller than the minimum side keeps its own size. After the redistribution above,
  // the rectangle always lies inside the image.
  const int w = static_cast<int>(std::min<int64_t>(
      imageSize.width(), std::max<int64_t>(kMinTrimInnerSide, static_cast<int64_t>(imageSize.width()) - l - r)));
  const int h = static_cast<int>(std::min<int64_t>(
      imageSize.height(), std::max<int64_t>(kMinTrimInnerSide, static_cast<int64_t>(imageSize.height()) - t - b)));

  return QRect(l, t, w, h);
}

}  // namespace fix_orientation
