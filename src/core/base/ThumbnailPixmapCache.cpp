// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ThumbnailPixmapCache.h"

#include <GrayImage.h>
#include <Scale.h>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStringList>
#include <QThread>
#include <algorithm>
#include <list>
#include <unordered_map>

#include "ImageId.h"
#include "ImageLoader.h"
#include "NonCopyable.h"
#include "OutOfMemoryHandler.h"
#include "RelinkablePath.h"

using namespace imageproc;

class ThumbnailPixmapCache::Item {
 public:
  enum Status {
    /**
     * The background threaed hasn't touched it yet.
     */
    QUEUED,

    /**
     * The image is currently being loaded by a background
     * thread, or it has been loaded, but the main thread
     * hasn't yet received the loaded image, or it's currently
     * converting it to a pixmap.
     */
    IN_PROGRESS,

    /**
     * The image was loaded and then converted to a pixmap
     * by the main thread.
     */
    LOADED,

    /**
     * The image could not be loaded.
     */
    LOAD_FAILED
  };

  ImageId imageId;

  mutable QPixmap pixmap;

  /**< Guaranteed to be set if status is LOADED */

  mutable std::vector<std::weak_ptr<CompletionHandler>> completionHandlers;

  /**
   * The total image loading attempts (of any images) by
   * ThumbnailPixmapCache at the time of the creation of this item.
   * This information is used for request expiration.
   * \see ThumbnailLoadResult::REQUEST_EXPIRED
   */
  int precedingLoadAttempts;

  mutable Status status;

  std::list<Item*>::iterator loadIter;
  std::list<Item*>::iterator removeIter;

  Item(const ImageId& imageId, int precedingLoadAttempts, Status st);

  Item(const Item& other) = default;

 private:
  Item& operator=(const Item& other) = delete;  // Assignment is forbidden.
};


class ThumbnailPixmapCache::Impl : public QThread {
 public:
  Impl(const QString& thumbDir, const QSize& maxThumbSize, int maxCachedPixmaps, int expirationThreshold);

  ~Impl() override;

  void setThumbDir(const QString& thumbDir);

  const QSize& getMaxThumbSize() const;

  void setMaxThumbSize(const QSize& maxSize);

  Status request(const ImageId& imageId, QPixmap& pixmap, const std::weak_ptr<CompletionHandler>& completionHandler);

  void ensureThumbnailExists(const ImageId& imageId, const QImage& image);

  void recreateThumbnail(const ImageId& imageId, const QImage& image);

  void renameThumbnails(const ImageId& from, const ImageId& to);

  void removeThumbnails(const ImageId& imageId);

 protected:
  void run() override;

  void customEvent(QEvent* e) override;

 private:
  class LoadResultEvent;

  using ItemMap = std::unordered_map<ImageId, Item>;
  using ItemQueue = std::list<Item*>;

  class BackgroundLoader : public QObject {
   public:
    explicit BackgroundLoader(Impl& owner);

   protected:
    void customEvent(QEvent* e) override;

   private:
    Impl& m_owner;
  };


  void backgroundProcessing();

  static QImage loadSaveThumbnail(const ImageId& imageId, const QString& thumbDir, const QSize& maxThumbSize);

  static QString getThumbFilePath(const ImageId& imageId, const QString& thumbDir, const QSize& maxThumbSize);

  static QString getPathHash(const ImageId& imageId);

  /** The thumbnail file name without the size and the extension. */
  static QString getThumbFileNamePrefix(const ImageId& imageId);

  /** The names of the thumbnail files of \p imageId in \p thumbDir, in all sizes. */
  static QStringList findThumbFileNames(const ImageId& imageId, const QString& thumbDir);

  static QImage makeThumbnail(const QImage& image, const QSize& maxThumbSize);

  /**
   * Writes \p thumbnail as PNG to \p thumbFilePath, replacing an existing file atomically.
   * Returns false if it couldn't be written; any existing file is then left untouched.
   */
  static bool writeThumbnailFile(const QImage& thumbnail, const QString& thumbFilePath);

  void queuedToInProgress(Item* item);

  void postLoadResult(Item* item, const QImage& image, ThumbnailLoadResult::Status status);

  void processLoadResult(LoadResultEvent* result);

  void removeExcessLocked();

  void removeItemLocked(Item* item);

  void removeLoadedItemsLocked();

  /** Drops the pixmap of \p imageId from memory, unless it's still being loaded. */
  void forgetItemLocked(const ImageId& imageId);

  mutable QMutex m_mutex;
  BackgroundLoader m_backgroundLoader;
  ItemMap m_items; /**< ImageId => Item mapping (node-based: Item* remains stable) */

  /**
   * QUEUED items in the order they are going to be loaded. Actually the list
   * contains all kinds of items, but all QUEUED ones precede any others.
   * New QUEUED items are added to the front of this list for request expiration.
   * \see ThumbnailLoadResult::REQUEST_EXPIRED
   */
  ItemQueue m_loadQueue;

  /**
   * LOADED items in the order they are going to be removed. Actually the list
   * contains all kinds of items, but all LOADED ones precede any others.
   * New LOADED items are added after the last LOADED item already present.
   */
  ItemQueue m_removeQueue;

  /**
   * An iterator of m_removeQueue that marks the end of LOADED items.
   * All items before it must be LOADED, as removeExcessLocked() takes the
   * front item. New LOADED items are inserted right before it. Once all
   * LOADED items are gone, it has to go back to the front.
   */
  ItemQueue::iterator m_endOfLoadedItems;

  QString m_thumbDir;
  QSize m_maxThumbSize;
  int m_maxCachedPixmaps;

  /**
   * \see ThumbnailPixmapCache::ThumbnailPixmapCache()
   */
  int m_expirationThreshold;

  int m_numQueuedItems;
  int m_numLoadedItems;

  /**
   * Total image loading attempts so far. Used for request expiration.
   * \see ThumbnailLoadResult::REQUEST_EXPIRED
   */
  int m_totalLoadAttempts;

  bool m_threadStarted;
  bool m_shuttingDown;
};


class ThumbnailPixmapCache::Impl::LoadResultEvent : public QEvent {
  DECLARE_NON_COPYABLE(LoadResultEvent)

 public:
  LoadResultEvent(Item* item, const QImage& image, ThumbnailLoadResult::Status status);

  ~LoadResultEvent() override;

  Item* item() const { return m_item; }

  const QImage& image() const { return m_image; }

  void releaseImage() { m_image = QImage(); }

  ThumbnailLoadResult::Status status() const { return m_status; }

 private:
  Item* m_item;
  QImage m_image;
  ThumbnailLoadResult::Status m_status;
};


/*========================== ThumbnailPixmapCache ===========================*/

ThumbnailPixmapCache::ThumbnailPixmapCache(const QString& thumbDir,
                                           const QSize& maxThumbSize,
                                           const int maxCachedPixmaps,
                                           const int expirationThreshold)
    : m_impl(std::make_unique<Impl>(RelinkablePath::normalize(thumbDir),
                                    maxThumbSize,
                                    maxCachedPixmaps,
                                    expirationThreshold)) {}

ThumbnailPixmapCache::~ThumbnailPixmapCache() = default;

void ThumbnailPixmapCache::setThumbDir(const QString& thumbDir) {
  m_impl->setThumbDir(RelinkablePath::normalize(thumbDir));
}

ThumbnailPixmapCache::Status ThumbnailPixmapCache::loadRequest(
    const ImageId& imageId,
    QPixmap& pixmap,
    const std::weak_ptr<CompletionHandler>& completionHandler) {
  return m_impl->request(imageId, pixmap, completionHandler);
}

void ThumbnailPixmapCache::ensureThumbnailExists(const ImageId& imageId, const QImage& image) {
  m_impl->ensureThumbnailExists(imageId, image);
}

void ThumbnailPixmapCache::recreateThumbnail(const ImageId& imageId, const QImage& image) {
  m_impl->recreateThumbnail(imageId, image);
}

void ThumbnailPixmapCache::renameThumbnails(const ImageId& from, const ImageId& to) {
  m_impl->renameThumbnails(from, to);
}

void ThumbnailPixmapCache::removeThumbnails(const ImageId& imageId) {
  m_impl->removeThumbnails(imageId);
}

void ThumbnailPixmapCache::setMaxThumbSize(const QSize& maxSize) {
  m_impl->setMaxThumbSize(maxSize);
}

const QSize& ThumbnailPixmapCache::getMaxThumbSize() const {
  return m_impl->getMaxThumbSize();
}

/*======================= ThumbnailPixmapCache::Impl ========================*/

ThumbnailPixmapCache::Impl::Impl(const QString& thumbDir,
                                 const QSize& maxThumbSize,
                                 const int maxCachedPixmaps,
                                 const int expirationThreshold)
    : m_backgroundLoader(*this),
      m_endOfLoadedItems(m_removeQueue.end()),
      m_thumbDir(thumbDir),
      m_maxThumbSize(maxThumbSize),
      m_maxCachedPixmaps(std::max(1, maxCachedPixmaps)),
      m_expirationThreshold(expirationThreshold),
      m_numQueuedItems(0),
      m_numLoadedItems(0),
      m_totalLoadAttempts(0),
      m_threadStarted(false),
      m_shuttingDown(false) {
  // Note that QDir::mkdir() will fail if the parent directory,
  // that is $OUT/cache doesn't exist. We want that behaviour,
  // as otherwise when loading a project from a different machine,
  // a whole bunch of bogus directories would be created.
  QDir().mkdir(m_thumbDir);

  m_backgroundLoader.moveToThread(this);
}

ThumbnailPixmapCache::Impl::~Impl() {
  {
    const QMutexLocker locker(&m_mutex);

    if (!m_threadStarted) {
      return;
    }

    m_shuttingDown = true;
  }

  quit();
  wait();
}

void ThumbnailPixmapCache::Impl::setThumbDir(const QString& thumbDir) {
  QMutexLocker locker(&m_mutex);

  if (thumbDir == m_thumbDir) {
    return;
  }

  m_thumbDir = thumbDir;
  // Same as in the constructor: only created if the parent ($OUT/cache) exists.
  QDir().mkdir(m_thumbDir);

  for (const Item* item : m_loadQueue) {
    // This trick will make all queued tasks to expire.
    m_totalLoadAttempts = std::max(m_totalLoadAttempts, item->precedingLoadAttempts + m_expirationThreshold + 1);
  }
}

ThumbnailPixmapCache::Status ThumbnailPixmapCache::Impl::request(
    const ImageId& imageId,
    QPixmap& pixmap,
    const std::weak_ptr<CompletionHandler>& completionHandler) {
  assert(QCoreApplication::instance()->thread() == QThread::currentThread());

  QMutexLocker locker(&m_mutex);

  if (m_shuttingDown) {
    return LOAD_FAILED;
  }

  const ItemMap::iterator kIt(m_items.find(imageId));
  if (kIt != m_items.end()) {
    Item& item = kIt->second;
    if (item.status == Item::LOADED) {
      pixmap = item.pixmap;

      // Move it after all other candidates for removal.
      m_removeQueue.splice(m_endOfLoadedItems, m_removeQueue, item.removeIter);
      return LOADED;
    } else if (item.status == Item::LOAD_FAILED) {
      pixmap = item.pixmap;
      return LOAD_FAILED;
    }

    assert(item.status == Item::QUEUED || item.status == Item::IN_PROGRESS);
    item.completionHandlers.push_back(completionHandler);

    if (item.status == Item::QUEUED) {
      // Because we've got a new request for this item,
      // we move it to the beginning of the load queue.
      // Note that we don't do it for IN_PROGRESS items,
      // because all QUEUED items must precede any other
      // items in the load queue.
      m_loadQueue.splice(m_loadQueue.begin(), m_loadQueue, item.loadIter);
    }
    return QUEUED;
  }

  // Create a new item.
  const auto inserted = m_items.emplace(std::piecewise_construct, std::forward_as_tuple(imageId),
                                        std::forward_as_tuple(imageId, m_totalLoadAttempts, Item::QUEUED));
  Item& item = inserted.first->second;
  m_loadQueue.push_front(&item);
  item.loadIter = m_loadQueue.begin();
  m_removeQueue.push_back(&item);
  item.removeIter = std::prev(m_removeQueue.end());
  // Now our new item is at the beginning of the load queue and at the
  // end of the remove queue.

  assert(item.status == Item::QUEUED);
  assert(item.completionHandlers.empty());

  if (m_endOfLoadedItems == m_removeQueue.end()) {
    m_endOfLoadedItems = item.removeIter;
  }
  item.completionHandlers.push_back(completionHandler);

  if (m_numQueuedItems++ == 0) {
    if (m_threadStarted) {
      // Wake the background thread up.
      QCoreApplication::postEvent(&m_backgroundLoader, new QEvent(QEvent::User));
    } else {
      // Start the background thread.
      start();
      m_threadStarted = true;
    }
  }
  return QUEUED;
}  // ThumbnailPixmapCache::Impl::request

void ThumbnailPixmapCache::Impl::ensureThumbnailExists(const ImageId& imageId, const QImage& image) {
  if (image.isNull()) {
    return;
  }

  QMutexLocker locker(&m_mutex);
  if (m_shuttingDown) {
    return;
  }
  const QString thumbDir(m_thumbDir);
  const QSize maxThumbSize(m_maxThumbSize);
  locker.unlock();

  const QString thumbFilePath(getThumbFilePath(imageId, thumbDir, maxThumbSize));
  if (QFile::exists(thumbFilePath)) {
    return;
  }

  writeThumbnailFile(makeThumbnail(image, maxThumbSize), thumbFilePath);
}

void ThumbnailPixmapCache::Impl::recreateThumbnail(const ImageId& imageId, const QImage& image) {
  if (image.isNull()) {
    return;
  }

  QMutexLocker locker(&m_mutex);
  if (m_shuttingDown) {
    return;
  }
  const QString thumbDir(m_thumbDir);
  const QSize maxThumbSize(m_maxThumbSize);
  locker.unlock();

  const QString thumbFilePath(getThumbFilePath(imageId, thumbDir, maxThumbSize));
  // Note that we may be called from multiple threads at the same time.
  if (!writeThumbnailFile(makeThumbnail(image, maxThumbSize), thumbFilePath)) {
    return;
  }

  // Thumbnails in other sizes (another thumbnail quality) show the old image now.
  // They would be loaded unchecked once the user switches back to that size.
  const QDir dir(thumbDir);
  const QString thumbFileName(QFileInfo(thumbFilePath).fileName());
  const auto thumbnailNames = findThumbFileNames(imageId, thumbDir);
  for (const QString& name : thumbnailNames) {
    if (name != thumbFileName) {
      QFile::remove(dir.absoluteFilePath(name));
    }
  }

  const QMutexLocker locker2(&m_mutex);

  const ItemMap::iterator kIt(m_items.find(imageId));
  if (kIt == m_items.end()) {
    return;
  }

  switch (kIt->second.status) {
    case Item::LOADED:
    case Item::LOAD_FAILED:
      removeItemLocked(&kIt->second);
      break;
    case Item::QUEUED:
    case Item::IN_PROGRESS:
      // For IN_PROGRESS we have a small race condition: we don't know if the other thread
      // has already loaded the thumbnail or not, or whether it loaded the old or new version.
      // Let's just pretend the thumbnail was loaded (or failed to load) before we wrote the new version.
      break;
  }
}  // ThumbnailPixmapCache::Impl::recreateThumbnail

void ThumbnailPixmapCache::Impl::run() {
  backgroundProcessing();
  exec();  // Wait for further processing requests (via custom events).
}

void ThumbnailPixmapCache::Impl::customEvent(QEvent* e) {
  processLoadResult(dynamic_cast<LoadResultEvent*>(e));
}

void ThumbnailPixmapCache::Impl::backgroundProcessing() {
  // This method is called from a background thread.
  assert(QCoreApplication::instance()->thread() != QThread::currentThread());

  while (true) {
    Item* item = nullptr;
    bool resultPending = false;
    try {
      // We are going to initialize these while holding the mutex.
      ImageId imageId;
      QString thumbDir;
      QSize maxThumbSize;

      {
        const QMutexLocker locker(&m_mutex);

        if (m_shuttingDown || m_loadQueue.empty()) {
          break;
        }

        item = m_loadQueue.front();
        imageId = item->imageId;

        if (item->status != Item::QUEUED) {
          // All QUEUED items precede any other items
          // in the load queue, so it means there are no
          // QUEUED items at all.
          assert(m_numQueuedItems == 0);
          break;
        }

        // By marking the item as IN_PROGRESS, we prevent it
        // from being processed again before the GUI thread
        // receives our LoadResultEvent.
        queuedToInProgress(item);
        resultPending = true;

        if (m_totalLoadAttempts - item->precedingLoadAttempts > m_expirationThreshold) {
          // Expire this request. The reasoning behind
          // request expiration is described in
          // ThumbnailLoadResult::REQUEST_EXPIRED
          // documentation.

          postLoadResult(item, QImage(), ThumbnailLoadResult::REQUEST_EXPIRED);
          continue;
        }

        // Expired requests don't count as load attempts.
        ++m_totalLoadAttempts;

        // Copy those while holding the mutex.
        thumbDir = m_thumbDir;
        maxThumbSize = m_maxThumbSize;
      }  // mutex scope
      const QImage image(loadSaveThumbnail(imageId, thumbDir, maxThumbSize));

      const ThumbnailLoadResult::Status status
          = image.isNull() ? ThumbnailLoadResult::LOAD_FAILED : ThumbnailLoadResult::LOADED;
      postLoadResult(item, image, status);
    } catch (const std::bad_alloc&) {
      OutOfMemoryHandler::instance().handleOutOfMemorySituation();
      if (resultPending) {
        // Otherwise the item would stay IN_PROGRESS for good.
        postLoadResult(item, QImage(), ThumbnailLoadResult::LOAD_FAILED);
      }
    }
  }
}  // ThumbnailPixmapCache::Impl::backgroundProcessing

QImage ThumbnailPixmapCache::Impl::loadSaveThumbnail(const ImageId& imageId,
                                                     const QString& thumbDir,
                                                     const QSize& maxThumbSize) {
  const QString thumbFilePath(getThumbFilePath(imageId, thumbDir, maxThumbSize));

  QImage image(ImageLoader::load(thumbFilePath, 0));
  if (!image.isNull()) {
    return image;
  }

  image = ImageLoader::loadForThumbnail(imageId, maxThumbSize);
  if (image.isNull()) {
    return QImage();
  }

  const QImage thumbnail(makeThumbnail(image, maxThumbSize));
  writeThumbnailFile(thumbnail, thumbFilePath);
  return thumbnail;
}

bool ThumbnailPixmapCache::Impl::writeThumbnailFile(const QImage& thumbnail, const QString& thumbFilePath) {
  // REVIEW-NOTE (2026-10): if the program dies between open() and commit(), the temporary file
  // stays next to the target. Not fixed because it only leaves clutter in the cache folder.
  QSaveFile file(thumbFilePath);
  // When left without commit(), QSaveFile removes the temporary file; commit() flushes the data and
  // reports a failure such as a full disk.
  return file.open(QIODevice::WriteOnly) && thumbnail.save(&file, "PNG") && file.commit();
}

QString ThumbnailPixmapCache::Impl::getThumbFilePath(const ImageId& imageId,
                                                     const QString& thumbDir,
                                                     const QSize& maxThumbSize) {
  QString thumbFilePath(thumbDir);
  thumbFilePath += QChar('/');
  thumbFilePath += getThumbFileNamePrefix(imageId);
  thumbFilePath += QString::number(maxThumbSize.width());
  thumbFilePath += QString::fromLatin1(".png");
  return thumbFilePath;
}

QString ThumbnailPixmapCache::Impl::getPathHash(const ImageId& imageId) {
  // Because a project may have several files with the same name (from
  // different directories), we add a hash of the original image path
  // to the thumbnail file name.
  const QByteArray origPathHash = QCryptographicHash::hash(imageId.filePath().toUtf8(), QCryptographicHash::Md5)
                                      .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
  return QString::fromLatin1(origPathHash.data(), origPathHash.size());
}

QString ThumbnailPixmapCache::Impl::getThumbFileNamePrefix(const ImageId& imageId) {
  // REVIEW-NOTE (2026-10): the name contains the full base name plus hash -> deep output folders with long image
  // names can exceed MAX_PATH and the thumbnail is never saved. Not fixed because it then is only rebuilt from the
  // full image.
  const QFileInfo origImgPath(imageId.filePath());
  QString prefix(origImgPath.completeBaseName());
  prefix += QChar('_');
  prefix += QString::number(imageId.zeroBasedPage());
  prefix += QChar('_');
  prefix += getPathHash(imageId);
  prefix += QString::fromLatin1("_q");
  return prefix;
}

QStringList ThumbnailPixmapCache::Impl::findThumbFileNames(const ImageId& imageId, const QString& thumbDir) {
  // Only the hash goes into the filter: the image name may contain wildcard characters.
  const QString filter = QString::fromLatin1("*_") + getPathHash(imageId) + QString::fromLatin1("_q*.png");
  const QString prefix(getThumbFileNamePrefix(imageId));
  QStringList names;
  const auto matchingFiles = QDir(thumbDir).entryList({filter}, QDir::Files);
  for (const QString& name : matchingFiles) {
    if (name.startsWith(prefix)) {
      names.push_back(name);
    }
  }
  return names;
}

void ThumbnailPixmapCache::Impl::renameThumbnails(const ImageId& from, const ImageId& to) {
  QString thumbDir;
  {
    const QMutexLocker locker(&m_mutex);
    thumbDir = m_thumbDir;
    forgetItemLocked(from);
    forgetItemLocked(to);
  }

  const QDir dir(thumbDir);
  const QString fromPrefix(getThumbFileNamePrefix(from));
  const QString toPrefix(getThumbFileNamePrefix(to));
  if (toPrefix == fromPrefix) {
    // Removing the target first would delete the only files. Paths differing only in case
    // get different prefixes, because the hash of the path is case sensitive.
    return;
  }
  const auto oldNames = findThumbFileNames(from, thumbDir);
  for (const QString& oldName : oldNames) {
    // The rest of the name is the size and the extension.
    const QString newPath(dir.absoluteFilePath(toPrefix + oldName.mid(fromPrefix.size())));
    QFile::remove(newPath);
    QFile::rename(dir.absoluteFilePath(oldName), newPath);
  }
}

void ThumbnailPixmapCache::Impl::removeThumbnails(const ImageId& imageId) {
  QString thumbDir;
  {
    const QMutexLocker locker(&m_mutex);
    thumbDir = m_thumbDir;
    forgetItemLocked(imageId);
  }

  const QDir dir(thumbDir);
  const auto thumbnailNames = findThumbFileNames(imageId, thumbDir);
  for (const QString& name : thumbnailNames) {
    QFile::remove(dir.absoluteFilePath(name));
  }
}

QImage ThumbnailPixmapCache::Impl::makeThumbnail(const QImage& image, const QSize& maxThumbSize) {
  if ((image.width() < maxThumbSize.width()) && (image.height() < maxThumbSize.height())) {
    return image;
  }

  QSize toSize(image.size());
  toSize.scale(maxThumbSize, Qt::KeepAspectRatio);
  toSize.setWidth(std::max(1, toSize.width()));
  toSize.setHeight(std::max(1, toSize.height()));

  if ((image.format() == QImage::Format_Indexed8) && image.isGrayscale()) {
    // This will be faster than QImage::scale().
    return scaleToGray(GrayImage(image), toSize);
  }
  return image.scaled(toSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

void ThumbnailPixmapCache::Impl::queuedToInProgress(Item* item) {
  assert(item->status == Item::QUEUED);
  item->status = Item::IN_PROGRESS;

  assert(m_numQueuedItems > 0);
  --m_numQueuedItems;

  // Move the item to the end of load queue.
  // The point is to keep QUEUED items before any others.
  m_loadQueue.splice(m_loadQueue.end(), m_loadQueue, item->loadIter);

  // Going from QUEUED to IN_PROGRESS doesn't require
  // moving it in the remove queue, as we only remove
  // LOADED items.
}

void ThumbnailPixmapCache::Impl::postLoadResult(Item* item,
                                                const QImage& image,
                                                const ThumbnailLoadResult::Status status) {
  auto* e = new LoadResultEvent(item, image, status);
  QCoreApplication::postEvent(this, e);
}

void ThumbnailPixmapCache::Impl::processLoadResult(LoadResultEvent* result) {
  assert(QCoreApplication::instance()->thread() == QThread::currentThread());

  QPixmap pixmap(QPixmap::fromImage(result->image()));
  result->releaseImage();

  std::vector<std::weak_ptr<CompletionHandler>> completionHandlers;

  {
    const QMutexLocker locker(&m_mutex);

    if (m_shuttingDown) {
      return;
    }

    Item* item = result->item();

    item->pixmap = pixmap;
    item->completionHandlers.swap(completionHandlers);

    if (result->status() == ThumbnailLoadResult::LOADED) {
      // Maybe remove an older item.
      removeExcessLocked();

      item->status = Item::LOADED;
      ++m_numLoadedItems;

      // Move this item after all other LOADED items in
      // the remove queue.
      if (item->removeIter == m_endOfLoadedItems) {
        ++m_endOfLoadedItems;
      } else {
        m_removeQueue.splice(m_endOfLoadedItems, m_removeQueue, item->removeIter);
      }

      // Move to the end of load queue.
      m_loadQueue.splice(m_loadQueue.end(), m_loadQueue, item->loadIter);
    } else if (result->status() == ThumbnailLoadResult::LOAD_FAILED) {
      // We keep items that failed to load, as they are cheap
      // to keep and helps us avoid trying to load them
      // again and again.
      // REVIEW-NOTE (2026-10): failed items are kept and never retried -> a file that was briefly unreadable keeps
      // an empty thumbnail for the session. Not fixed because a retry needs a time limit; reopening the project helps.

      item->status = Item::LOAD_FAILED;

      // Move to the end of load queue.
      m_loadQueue.splice(m_loadQueue.end(), m_loadQueue, item->loadIter);
    } else {
      assert(result->status() == ThumbnailLoadResult::REQUEST_EXPIRED);

      // Just remove it.
      removeItemLocked(item);
    }
  }  // mutex scope
  // Notify listeners.
  const ThumbnailLoadResult loadResult(result->status(), pixmap);
  using WeakHandler = std::weak_ptr<CompletionHandler>;
  for (const WeakHandler& wh : completionHandlers) {
    const std::shared_ptr<CompletionHandler> sh(wh.lock());
    if (sh) {
      (*sh)(loadResult);
    }
  }
}  // ThumbnailPixmapCache::Impl::processLoadResult

void ThumbnailPixmapCache::Impl::removeExcessLocked() {
  if (m_numLoadedItems >= m_maxCachedPixmaps) {
    assert(m_numLoadedItems > 0);
    assert(!m_removeQueue.empty());
    assert(m_removeQueue.front()->status == Item::LOADED);
    removeItemLocked(m_removeQueue.front());
  }
}

void ThumbnailPixmapCache::Impl::removeItemLocked(Item* item) {
  switch (item->status) {
    case Item::QUEUED:
      assert(m_numQueuedItems > 0);
      --m_numQueuedItems;
      break;
    case Item::LOADED:
      assert(m_numLoadedItems > 0);
      --m_numLoadedItems;
      break;
    default:;
  }

  if (m_endOfLoadedItems == item->removeIter) {
    ++m_endOfLoadedItems;
  }

  m_loadQueue.erase(item->loadIter);
  m_removeQueue.erase(item->removeIter);
  m_items.erase(item->imageId);
}

void ThumbnailPixmapCache::Impl::removeLoadedItemsLocked() {
  if (m_numLoadedItems == 0) {
    return;
  }

  for (auto it = m_removeQueue.begin(); it != m_removeQueue.end();) {
    if ((*it)->status == Item::LOADED) {
      Item* item = *it;
      it = m_removeQueue.erase(it);
      m_loadQueue.erase(item->loadIter);
      m_items.erase(item->imageId);
    } else {
      ++it;
    }
  }

  m_numLoadedItems = 0;
  // The items left are all not LOADED, so the LOADED range is empty and starts at the front.
  m_endOfLoadedItems = m_removeQueue.begin();
}

void ThumbnailPixmapCache::Impl::forgetItemLocked(const ImageId& imageId) {
  const ItemMap::iterator kIt(m_items.find(imageId));
  if (kIt == m_items.end()) {
    return;
  }
  // As in recreateThumbnail(): an item being loaded is left alone.
  if ((kIt->second.status == Item::LOADED) || (kIt->second.status == Item::LOAD_FAILED)) {
    removeItemLocked(&kIt->second);
  }
}

const QSize& ThumbnailPixmapCache::Impl::getMaxThumbSize() const {
  return m_maxThumbSize;
}

void ThumbnailPixmapCache::Impl::setMaxThumbSize(const QSize& maxSize) {
  const QMutexLocker locker(&m_mutex);

  // REVIEW-NOTE (2026-10): items IN_PROGRESS are not discarded here -> a thumbnail loading during a size change is
  // stored in the old size. Not fixed because it only affects sharpness until the item is evicted.
  removeLoadedItemsLocked();
  m_maxThumbSize = maxSize;
}

/*====================== ThumbnailPixmapCache::Item =========================*/

ThumbnailPixmapCache::Item::Item(const ImageId& imageId, const int precedingLoadAttempts, const Status st)
    : imageId(imageId), precedingLoadAttempts(precedingLoadAttempts), status(st) {}

/*=============== ThumbnailPixmapCache::Impl::LoadResultEvent ===============*/

ThumbnailPixmapCache::Impl::LoadResultEvent::LoadResultEvent(Item* item,
                                                             const QImage& image,
                                                             const ThumbnailLoadResult::Status status)
    : QEvent(QEvent::User), m_item(item), m_image(image), m_status(status) {}

ThumbnailPixmapCache::Impl::LoadResultEvent::~LoadResultEvent() = default;

/*================== ThumbnailPixmapCache::BackgroundLoader =================*/

ThumbnailPixmapCache::Impl::BackgroundLoader::BackgroundLoader(Impl& owner) : m_owner(owner) {}

void ThumbnailPixmapCache::Impl::BackgroundLoader::customEvent(QEvent* /*event*/) {
  m_owner.backgroundProcessing();
}
