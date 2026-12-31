// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_OUTPUT_OUTPUTIMAGECACHE_H_
#define SCANTAILOR_OUTPUT_OUTPUTIMAGECACHE_H_

#include <BinaryImage.h>

#include <QDateTime>
#include <QFileInfo>
#include <QImage>
#include <QString>
#include <cstddef>
#include <cstdint>
#include <list>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include "OutputFileParams.h"
#include "OutputImageParams.h"
#include "OutputRenderPlan.h"
#include "OutputZoneOps.h"
#include "PageId.h"
#include "ZoneSet.h"

namespace output {
namespace detail {
template <typename List, typename Map, typename KeyT, typename EntryT>
void insertCacheEntry(List& lru,
                      Map& index,
                      std::size_t& currentBytes,
                      const KeyT& key,
                      EntryT&& entry,
                      const std::size_t bytes) {
  lru.push_front(std::forward<EntryT>(entry));
  // Roll back via scope guard instead of catch (...)/throw; — avoids a clang-cl ASan
  // Windows x64 SEH crash on bare rethrow when stack-use-after-return instrumentation is active.
  struct RollbackGuard {
    List* lru;
    bool active = true;
    ~RollbackGuard() {
      if (active) {
        lru->pop_front();
      }
    }
  } guard{&lru};
  index.emplace(key, lru.begin());
  guard.active = false;
  currentBytes += bytes;
}
}  // namespace detail

/**
 * Project-scoped, byte-bounded LRU cache for interactive Output stage images.
 *
 * Stores only immutable output artifacts (outputImage, downscaledOutputImage,
 * automask, speckles) keyed by PageId and validated against OutputImageParams,
 * picture/fill zones, and exact file size + modification timestamps. Never
 * caches original full scans, DespeckleState, QPixmap, or widgets.
 */
class OutputImageCache {
 public:
  static constexpr std::size_t kDefaultMaxBytes = std::size_t{512} * 1024 * 1024;

  struct FileStamp {
    QString path;
    qint64 size = -1;
    qint64 mtimeMs = -1;

    bool operator==(const FileStamp&) const = default;

    static std::optional<FileStamp> fromPath(const QString& filePath) {
      const QFileInfo info(filePath);
      if (!info.exists() || !info.isFile()) {
        return std::nullopt;
      }
      return FileStamp{info.filePath(), info.size(), fileModificationTime(info).toMSecsSinceEpoch()};
    }
  };

  struct Key {
    OutputImageParams imageParams;
    ZoneSet pictureZones;
    ZoneSet fillZones;
    std::vector<FileStamp> files;
    bool valid = false;

    static Key build(const OutputRenderPlan& plan) {
      Key key{plan.imageParams, plan.pictureZones, plan.fillZones, {}, false};
      auto addFile = [&](const QString& path) -> bool {
        auto stamp = FileStamp::fromPath(path);
        if (!stamp) {
          return false;
        }
        key.files.push_back(std::move(*stamp));
        return true;
      };

      if (!addFile(plan.source.filePath())) {
        return key;
      }
      // OutputFiles::load() always tries mainFile first even with splitOutput, falling back to
      // composing split layers only when mainFile is missing or unreadable. Requiring mainFile
      // in the RAM key keeps the cache consistent with that load priority without making
      // mainFile mandatory for split output itself (a missing mainFile simply falls back to disk).
      if (!addFile(plan.paths.mainFile)) {
        return key;
      }
      if (plan.render.splitOutput()) {
        if (!addFile(plan.paths.foreground) || !addFile(plan.paths.background)) {
          return key;
        }
        if (plan.render.originalBackground() && !addFile(plan.paths.originalBackground)) {
          return key;
        }
      }
      if (plan.render.mixedOutput() && !addFile(plan.paths.automask)) {
        return key;
      }
      if (plan.writeSpeckles && !addFile(plan.paths.speckles)) {
        return key;
      }

      key.valid = true;
      return key;
    }

    bool matches(const Key& other) const {
      return valid && other.valid && imageParams.matches(other.imageParams)
             && PictureZoneComparator::equal(pictureZones, other.pictureZones)
             && FillZoneComparator::equal(fillZones, other.fillZones) && (files == other.files);
    }
  };

  struct Value {
    QImage outputImage;
    QImage downscaledOutputImage;
    imageproc::BinaryImage automask;
    imageproc::BinaryImage speckles;

    std::size_t byteSize() const {
      const auto imgBytes = [](const QImage& img) -> std::size_t {
        return img.isNull() ? 0 : static_cast<std::size_t>(img.sizeInBytes());
      };
      const auto binBytes = [](const imageproc::BinaryImage& bin) -> std::size_t {
        return bin.isNull() ? 0
                            : (static_cast<std::size_t>(bin.wordsPerLine()) * sizeof(uint32_t)
                               * static_cast<std::size_t>(bin.height()));
      };
      return imgBytes(outputImage) + imgBytes(downscaledOutputImage) + binBytes(automask) + binBytes(speckles);
    }
  };

  explicit OutputImageCache(const std::size_t maxBytes = kDefaultMaxBytes) : m_maxBytes(maxBytes) {}

  bool find(const PageId& pageId, const Key& expectedKey, Value& out) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_index.find(pageId);
    if (it == m_index.end()) {
      return false;
    }
    if (!expectedKey.valid || !it->second->key.matches(expectedKey)) {
      eraseLocked(it);
      return false;
    }
    m_lru.splice(m_lru.begin(), m_lru, it->second);
    out = it->second->value;
    return true;
  }

  void store(const PageId& pageId, const Key& key, Value value) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (const auto existing = m_index.find(pageId); existing != m_index.end()) {
      eraseLocked(existing);
    }
    if (!key.valid || value.outputImage.isNull() || value.downscaledOutputImage.isNull()) {
      return;
    }
    const std::size_t bytes = value.byteSize();
    if ((bytes == 0) || (bytes > m_maxBytes)) {
      return;
    }
    while (!m_lru.empty() && (m_currentBytes > m_maxBytes - bytes)) {
      const auto victimIt = m_index.find(m_lru.back().pageId);
      if (victimIt != m_index.end()) {
        eraseLocked(victimIt);
      } else {
        m_lru.pop_back();
      }
    }
    detail::insertCacheEntry(m_lru, m_index, m_currentBytes, pageId, Entry{pageId, key, std::move(value), bytes},
                             bytes);
  }

  void invalidate(const PageId& pageId) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (const auto it = m_index.find(pageId); it != m_index.end()) {
      eraseLocked(it);
    }
  }

  void clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_index.clear();
    m_lru.clear();
    m_currentBytes = 0;
  }

  std::size_t currentBytes() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_currentBytes;
  }

  std::size_t maxBytes() const { return m_maxBytes; }

  std::size_t entryCount() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_index.size();
  }

 private:
  struct Entry {
    PageId pageId;
    Key key;
    Value value;
    std::size_t bytes = 0;
  };

  struct PageIdHash {
    std::size_t operator()(const PageId& id) const noexcept {
      std::size_t h = qHash(id.imageId().filePath());
      h ^= static_cast<std::size_t>(id.imageId().page()) + 0x9e3779b9u + (h << 6) + (h >> 2);
      h ^= static_cast<std::size_t>(id.subPage()) + 0x9e3779b9u + (h << 6) + (h >> 2);
      return h;
    }
  };

  using EntryList = std::list<Entry>;
  using IndexMap = std::unordered_map<PageId, EntryList::iterator, PageIdHash>;

  void eraseLocked(const IndexMap::iterator it) {
    m_currentBytes -= it->second->bytes;
    m_lru.erase(it->second);
    m_index.erase(it);
  }

  mutable std::mutex m_mutex;
  EntryList m_lru;
  IndexMap m_index;
  std::size_t m_maxBytes = kDefaultMaxBytes;
  std::size_t m_currentBytes = 0;
};
}  // namespace output
#endif  // ifndef SCANTAILOR_OUTPUT_OUTPUTIMAGECACHE_H_
