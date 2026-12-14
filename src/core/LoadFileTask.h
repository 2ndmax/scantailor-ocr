// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_LOADFILETASK_H_
#define SCANTAILOR_CORE_LOADFILETASK_H_

#include <QString>
#include <QStringList>
#include <Qt>

#include "BackgroundTask.h"
#include "FilterResult.h"
#include "NonCopyable.h"
#include "PageProcessor.h"

class ImageMetadata;
class QImage;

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

  /**
   * Frames an internal exception detail inside a localized message safe to display to users.
   */
  static QString unexpectedErrorReason(const QString& detail);

 private:
  class ErrorResult;

  void updateImageSizeIfChanged(const QImage& image, ImageMetadata& imageMetadata) const;

  static void overrideDpi(QImage& image, const ImageMetadata& imageMetadata);

  void convertToSupportedFormat(QImage& image) const;

  /**
   * Reports a processing error (Failure::PROCESSING or Failure::OUTPUT_TOO_LARGE) and returns a
   * result showing it in place of the page.
   */
  FilterResultPtr processingFailed(const QString& reason, Failure failure = Failure::PROCESSING) const;

  PageJob m_job;
};


#endif  // ifndef SCANTAILOR_CORE_LOADFILETASK_H_
