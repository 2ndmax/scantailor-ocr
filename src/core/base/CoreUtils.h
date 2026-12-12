// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_COREUTILS_H_
#define SCANTAILOR_CORE_COREUTILS_H_

#include <QString>
#include <map>
#include <memory>
#include <unordered_map>

class ThumbnailPixmapCache;

namespace core {
class CoreUtils {
 public:
  template <typename Map>
  static auto mapSetValue(Map& map, const typename Map::key_type& key, const typename Map::mapped_type& value) {
    return map.insert_or_assign(key, value).first;
  }

  // Reads must not create entries: a missing page can still inherit project defaults.
  template <typename Map>
  static typename Map::mapped_type valueOrDefault(const Map& map, const typename Map::key_type& key) {
    const auto it = map.find(key);
    return it == map.end() ? typename Map::mapped_type() : it->second;
  }

  template <typename Map>
  static std::unique_ptr<typename Map::mapped_type> copyOrNull(const Map& map, const typename Map::key_type& key) {
    const auto it = map.find(key);
    return it == map.end() ? nullptr : std::make_unique<typename Map::mapped_type>(it->second);
  }

  /**
   * \brief If \p outputDir exists, creates a "cache" subdirectory under it.
   *
   * The idea is to prevent creating a bogus directory structure when loading
   * a project created on another machine.
   */
  static void maybeCreateCacheDir(const QString& outputDir);

  static QString outputDirToThumbDir(const QString& outputDir);

  static std::shared_ptr<ThumbnailPixmapCache> createThumbnailCache(const QString& outputDir);

  /**
   * Unlike QFile::rename(), this one overwrites existing files.
   * On Windows, it also works with paths longer than 260 characters.
   */
  static bool overwritingRename(const QString& from, const QString& to);

  /// A resolution as shown in the lists of resolutions, e.g. "300 dpi".
  static QString dpiText(int dpi);

  /// Reads a resolution typed into such a list, with or without "dpi".
  static int dpiFromText(const QString& text, bool* ok);

  CoreUtils() = delete;
};
}  // namespace core

#endif  // ifndef SCANTAILOR_CORE_COREUTILS_H_
