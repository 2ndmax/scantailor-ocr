// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_UTILS_H_
#define SCANTAILOR_OUTPUT_UTILS_H_

#include <QStringList>
#include <set>

class OutputFileNameGenerator;
class PageId;
class ThumbnailPixmapCache;

namespace output {
class DefaultOutputParams;
}
class Dpi;
class QString;
class QTransform;
class QRect;

namespace output {
class Params;

class Utils {
 public:
  Utils() = default;

  static QString automaskDir(const QString& outDir);

  static QString specklesDir(const QString& outDir);

  static QString foregroundDir(const QString& outDir);

  static QString backgroundDir(const QString& outDir);

  static QString originalBackgroundDir(const QString& outDir);

  /**
   * \brief The output directory and its subdirectories, all holding files named after the page.
   */
  static QStringList outputFileDirs(const QString& outDir);

  /** Remove output variants of deleted pages, preserving any surviving half of a spread. */
  static void removePageFiles(const OutputFileNameGenerator& names,
                              const std::set<PageId>& pages,
                              ThumbnailPixmapCache* thumbnails = nullptr,
                              bool keepCurrentPage = false);

  static QTransform scaleFromToDpi(const Dpi& from, const Dpi& to);

  static QTransform rotate(double degrees, const QRect& imageRect);

  static Params buildDefaultParams(const DefaultOutputParams& defaultParams);
};
}  // namespace output
#endif
