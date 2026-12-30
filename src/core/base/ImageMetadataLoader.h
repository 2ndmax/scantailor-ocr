// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_IMAGEMETADATALOADER_H_
#define SCANTAILOR_CORE_IMAGEMETADATALOADER_H_

#include <functional>
#include <memory>
#include <vector>

#include "NonCopyable.h"

class QString;
class QIODevice;
class ImageMetadata;

class ImageMetadataLoader {
  DECLARE_NON_COPYABLE(ImageMetadataLoader)

 public:
  ImageMetadataLoader() = default;

  enum Status {
    LOADED,                /**< Loaded successfully */
    NO_IMAGES,             /**< File contained no images. */
    FORMAT_NOT_RECOGNIZED, /**< File format not recognized. */
    GENERIC_ERROR          /**< Some other error has occured. */
  };

  /**
   * \brief Registers a loader for a particular image format.
   *
   * This function may not be called before main() or after additional
   * threads have been created.
   */
  static void registerLoader(std::shared_ptr<ImageMetadataLoader> loader);

  using MetadataSink = std::function<void(const ImageMetadata&)>;

  static Status load(QIODevice& ioDevice, const MetadataSink& out);

  static Status load(const QString& filePath, const MetadataSink& out);

 protected:
  virtual ~ImageMetadataLoader() = default;

  virtual Status loadMetadata(QIODevice& ioDevice, const MetadataSink& out) = 0;

 private:
  using LoaderList = std::vector<std::shared_ptr<ImageMetadataLoader>>;

  static LoaderList m_sLoaders;

  static class StaticInit {
   public:
    StaticInit();
  } m_staticInit;
};

#endif  // ifndef SCANTAILOR_CORE_IMAGEMETADATALOADER_H_
