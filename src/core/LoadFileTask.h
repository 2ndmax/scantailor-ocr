// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_LOADFILETASK_H_
#define SCANTAILOR_CORE_LOADFILETASK_H_

#include <QImage>
#include <QString>
#include <QStringList>
#include <Qt>
#include <functional>

#include "BackgroundTask.h"
#include "FilterResult.h"
#include "ImageMetadata.h"
#include "NonCopyable.h"
#include "PageProcessor.h"

class ImageId;

class LoadFileTask : public BackgroundTask {
  DECLARE_NON_COPYABLE(LoadFileTask)

 public:
  LoadFileTask(Type type, PageJob job);

  ~LoadFileTask() override;

  /** Why a page couldn't be shown or output. */
  enum class Failure {
    /** The image file couldn't be loaded. */
    LOAD,
    /** The file was loaded, but processing it failed with an unexpected error. */
    PROCESSING,
    /** The output page would exceed ImageSizeLimit with the current settings. */
    OUTPUT_TOO_LARGE
  };

  FilterResultPtr operator()() override;

  /**
   * Whether \p result is that of a page that couldn't be loaded or processed. If so, \p reasons
   * gets why, and \p failure what went wrong.
   */
  static bool isFailure(const FilterResultPtr& result, QStringList* reasons, Failure* failure);

  /**
   * Whether \p result is that of a page that couldn't be loaded or processed. If so, \p message
   * gets what to show in place of the page, in \p format.
   */
  static bool errorMessage(const FilterResult& result, QString* message, Qt::TextFormat* format);

  /** Outcome of loading and preparing one source image for page processing. */
  struct LoadedImage {
    QImage image;
    FilterResultPtr error;
  };

  /**
   * Loads \p imageId once, normalizes its format and DPI, updates metadata when dimensions changed,
   * and populates its thumbnail cache entry if provided. Returns a null image and null error when
   * cancelled, or a non-null error result on load/processing failure. Rethrows std::bad_alloc.
   */
  static LoadedImage loadImage(const TaskStatus& status,
                               const ImageId& imageId,
                               ImageMetadata imageMetadata,
                               ProjectPages* loadPages,
                               ThumbnailPixmapCache* thumbnailCache);

  /**
   * Executes \p fn and translates cancellation, OutputTooLargeError, and unexpected exceptions
   * into the standard LoadFileTask result/error format while rethrowing std::bad_alloc.
   */
  static FilterResultPtr runWithErrorHandling(const ImageId& imageId, const std::function<FilterResultPtr()>& fn);

  /**
   * Frames an internal exception detail inside a localized message safe to display to users.
   */
  static QString unexpectedErrorReason(const QString& detail);

 private:
  class ErrorResult;

  static void updateImageSizeIfChanged(const ImageId& imageId,
                                       const QImage& image,
                                       ImageMetadata& imageMetadata,
                                       ProjectPages* loadPages);

  static void overrideDpi(QImage& image, const ImageMetadata& imageMetadata);

  static void convertToSupportedFormat(QImage& image);

  /**
   * Reports a processing error (Failure::PROCESSING or Failure::OUTPUT_TOO_LARGE) and returns a
   * result showing it in place of the page.
   */
  static FilterResultPtr reportProcessingFailure(const ImageId& imageId,
                                                 const QString& reason,
                                                 Failure failure = Failure::PROCESSING);

  PageJob m_job;
};


#endif  // ifndef SCANTAILOR_CORE_LOADFILETASK_H_
