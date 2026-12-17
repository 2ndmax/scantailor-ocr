// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_UTILS_H_
#define SCANTAILOR_OUTPUT_UTILS_H_

#include <set>

class OutputFileNameGenerator;
class PageId;
class ThumbnailPixmapCache;

class Dpi;
class QTransform;
class QRect;

namespace output {
class Utils {
 public:
  Utils() = default;

  /** Remove output variants of deleted pages, preserving any surviving half of a spread. */
  static void removePageFiles(const OutputFileNameGenerator& names,
                              const std::set<PageId>& pages,
                              ThumbnailPixmapCache* thumbnails = nullptr,
                              bool keepCurrentPage = false);

  static QTransform scaleFromToDpi(const Dpi& from, const Dpi& to);

  static QTransform rotate(double degrees, const QRect& imageRect);
};
}  // namespace output
#endif
