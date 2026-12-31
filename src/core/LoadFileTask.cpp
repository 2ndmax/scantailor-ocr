// Copyright (C) 2019  Joseph Artsimovich <joseph.artsimovich@gmail.com>, 4lex4 <4lex49@zoho.com>
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "LoadFileTask.h"

#include <imageproc/BadAllocIfNull.h>
#include <imageproc/Grayscale.h>

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QStringList>
#include <QTextDocument>
#include <exception>
#include <new>
#include <utility>

#include "AbstractFilter.h"
#include "Dpm.h"
#include "FilterData.h"
#include "ImageLoadErrors.h"
#include "ImageLoader.h"
#include "ImageSizeLimit.h"
#include "ProjectPages.h"
#include "ThumbnailPixmapCache.h"

using namespace imageproc;

class LoadFileTask::ErrorResult : public FilterResult {
  Q_DECLARE_TR_FUNCTIONS(LoadFileTask)
 public:
  ErrorResult(const QString& filePath, const QStringList& reasons, Failure failure = Failure::LOAD);

  // Nothing to update without widgets; FilterUiSequence shows message().
  void updateUI(FilterUiInterface* /*ui*/) override {}

  /** What to show in place of the page, in \p format. */
  QString message(Qt::TextFormat* format) const;

  std::shared_ptr<AbstractFilter> filter() override { return nullptr; }

  const QStringList& reasons() const { return m_reasons; }

  Failure failure() const { return m_failure; }

 private:
  QString m_filePath;
  QStringList m_reasons;
  bool m_fileExists;
  Failure m_failure;
};


LoadFileTask::LoadFileTask(Type type, PageJob job) : BackgroundTask(type), m_job(std::move(job)) {}

LoadFileTask::~LoadFileTask() = default;

LoadFileTask::LoadedImage LoadFileTask::loadImage(const TaskStatus& status,
                                                  const ImageId& imageId,
                                                  ImageMetadata imageMetadata,
                                                  ProjectPages* const loadPages,
                                                  ThumbnailPixmapCache* const thumbnailCache) {
  LoadedImage loaded;
  loaded.error = runWithErrorHandling(imageId, [&]() -> FilterResultPtr {
    QStringList loadErrors;
    QImage image = ImageLoader::load(imageId, &loadErrors);
    status.throwIfCancelled();

    if (image.isNull()) {
      return std::make_shared<ErrorResult>(imageId.filePath(), loadErrors);
    }
    convertToSupportedFormat(image);
    updateImageSizeIfChanged(imageId, image, imageMetadata, loadPages);
    overrideDpi(image, imageMetadata);
    if (thumbnailCache) {
      thumbnailCache->ensureThumbnailExists(imageId, image);
    }
    loaded.image = std::move(image);
    return nullptr;
  });
  return loaded;
}

FilterResultPtr LoadFileTask::runWithErrorHandling(const ImageId& imageId, const std::function<FilterResultPtr()>& fn) {
  std::exception_ptr allocationFailure;
  try {
    return fn();
  } catch (const CancelledException&) {
    return nullptr;
  } catch (const std::bad_alloc&) {
    allocationFailure = std::current_exception();
  } catch (const OutputTooLargeError& e) {
    // The settings make the output page too large: the user can change them.
    return reportProcessingFailure(imageId, QString::fromUtf8(e.what()), Failure::OUTPUT_TOO_LARGE);
  } catch (const std::exception& e) {
    // An unexpected error in one of the filters. Report it and show it in place of
    // the page, instead of letting it terminate the whole program.
    const QString detail = QString::fromUtf8(e.what());
    qCritical().noquote() << "Unexpected error while processing page" << imageId.filePath() << ":" << detail;
    return reportProcessingFailure(imageId, unexpectedErrorReason(detail));
  } catch (...) {
    qCritical().noquote() << "Unexpected error while processing page" << imageId.filePath();
    return reportProcessingFailure(imageId, QCoreApplication::translate("LoadFileTask", "Unknown error."));
  }
  // Keep the allocation failure for the caller's OOM handler. A bare rethrow can fail
  // during exception unwinding under clang-cl with AddressSanitizer on Windows.
  std::rethrow_exception(allocationFailure);
}

FilterResultPtr LoadFileTask::operator()() {
  const ImageId imageId = m_job.page.imageId();
  if (m_job.batch && verifySourceHeaderMatchesMetadata(imageId, m_job.page.metadata())) {
    std::optional<FilterResultPtr> cached;
    const FilterResultPtr error = runWithErrorHandling(imageId, [&]() -> FilterResultPtr {
      cached = tryProcessPageCached(*this, m_job);
      return nullptr;
    });
    if (error) {
      return error;
    }
    if (isCancelled()) {
      return nullptr;
    }
    if (cached) {
      return *cached;
    }
  }
  LoadedImage loaded
      = loadImage(*this, imageId, m_job.page.metadata(), m_job.loadPages.get(), m_job.thumbnailCache.get());
  if (loaded.error || loaded.image.isNull()) {
    return loaded.error;
  }
  return runWithErrorHandling(imageId, [&] { return processPage(*this, m_job, FilterData(loaded.image)); });
}

bool LoadFileTask::isFailure(const FilterResultPtr& result, QStringList* reasons, Failure* failure) {
  const auto* error = dynamic_cast<const ErrorResult*>(result.get());
  if (!error) {
    return false;
  }
  *reasons = error->reasons();
  *failure = error->failure();
  return true;
}

bool LoadFileTask::errorMessage(const FilterResult& result, QString* message, Qt::TextFormat* format) {
  const auto* error = dynamic_cast<const ErrorResult*>(&result);
  if (!error) {
    return false;
  }
  *message = error->message(format);
  return true;
}

QString LoadFileTask::unexpectedErrorReason(const QString& detail) {
  const QString trimmed = detail.trimmed();
  if (trimmed.isEmpty()) {
    return QCoreApplication::translate("LoadFileTask", "Internal processing error.");
  }
  return QCoreApplication::translate("LoadFileTask", "Internal processing error (technical detail: %1).").arg(trimmed);
}

FilterResultPtr LoadFileTask::reportProcessingFailure(const ImageId& imageId,
                                                      const QString& reason,
                                                      const Failure failure) {
  const QStringList reasons(reason);
  ImageLoadErrorReporter& reporter = ImageLoadErrorReporter::instance();
  if (failure == Failure::OUTPUT_TOO_LARGE) {
    reporter.reportOutputTooLarge(imageId.filePath(), imageId.page(), reasons);
  } else {
    reporter.reportProcessingFailure(imageId.filePath(), imageId.page(), reasons);
  }
  return std::make_shared<ErrorResult>(imageId.filePath(), reasons, failure);
}

void LoadFileTask::updateImageSizeIfChanged(const ImageId& imageId,
                                            const QImage& image,
                                            ImageMetadata& imageMetadata,
                                            ProjectPages* const loadPages) {
  // The user might just replace a file with another one.
  // In that case, we update its size that we store.
  // A changed size is the only sign of a replaced file, so only then the resolution of the new
  // file is taken as well, and only if it's plausible. Otherwise the stored resolution stays,
  // as it may have been corrected by hand. An image without a resolution gets Qt's default
  // of 96 dpi, which is not plausible either.
  if (image.size() != imageMetadata.size()) {
    imageMetadata.setSize(image.size());
    const ImageMetadata fromFile(image.size(), Dpi(Dpm(image)));
    if ((fromFile.horizontalDpiStatus() == ImageMetadata::DPI_OK)
        && (fromFile.verticalDpiStatus() == ImageMetadata::DPI_OK)) {
      imageMetadata.setDpi(fromFile.dpi());
    }
    if (loadPages) {
      loadPages->updateImageMetadata(imageId, imageMetadata);
    }
  }
}

void LoadFileTask::overrideDpi(QImage& image, const ImageMetadata& imageMetadata) {
  // Beware: QImage will have a default DPI when loading
  // an image that doesn't specify one.
  const Dpm dpm(imageMetadata.dpi());
  image.setDotsPerMeterX(dpm.horizontal());
  image.setDotsPerMeterY(dpm.vertical());
}

void LoadFileTask::convertToSupportedFormat(QImage& image) {
  if (((image.format() == QImage::Format_Indexed8) && !image.isGrayscale()) || (image.depth() > 8)) {
    const QImage::Format fmt = image.hasAlphaChannel() ? QImage::Format_ARGB32 : QImage::Format_RGB32;
    image = badAllocIfNull(image.convertToFormat(fmt));
  } else {
    image = badAllocIfNull(toGrayscale(image));
  }
}

/*======================= LoadFileTask::ErrorResult ======================*/

LoadFileTask::ErrorResult::ErrorResult(const QString& filePath, const QStringList& reasons, const Failure failure)
    : m_filePath(QDir::toNativeSeparators(filePath)),
      m_reasons(reasons),
      m_fileExists(QFile::exists(filePath)),
      m_failure(failure) {}

QString LoadFileTask::ErrorResult::message(Qt::TextFormat* format) const {
  QString errMsg;
  Qt::TextFormat fmt = Qt::AutoText;
  if (m_failure == Failure::OUTPUT_TOO_LARGE) {
    // The reason says which setting to change; no request to report a program error.
    errMsg = tr("This page cannot be processed with the current settings:\n%1").arg(m_filePath);
    errMsg += QLatin1String("\n\n") + tr("Reason:") + QLatin1Char('\n') + m_reasons.join(QLatin1Char('\n'));
    fmt = Qt::PlainText;
  } else if (m_failure == Failure::PROCESSING) {
    errMsg = tr("This page could not be processed because of an unexpected error:\n%1").arg(m_filePath);
    if (!m_reasons.isEmpty()) {
      errMsg += QLatin1String("\n\n") + tr("Reason:") + QLatin1Char('\n') + m_reasons.join(QLatin1Char('\n'));
    }
    errMsg += QLatin1String("\n\n")
              + tr(
                  "Changing the settings of this page or of a previous step may help. "
                  "Please report this error together with the steps that led to it.");
    fmt = Qt::PlainText;
  } else if (m_fileExists) {
    errMsg = tr("The following file could not be loaded:\n%1").arg(m_filePath);
    if (!m_reasons.isEmpty()) {
      errMsg += QLatin1String("\n\n") + tr("Reason:") + QLatin1Char('\n') + m_reasons.join(QLatin1Char('\n'));
    }
    fmt = Qt::PlainText;
  } else {
    errMsg = tr("The following file doesn't exist:<br>%1<br>"
                "<br>"
                "Use <a href=\"#relink\">Relink</a> to locate it.")
                 .arg(m_filePath.toHtmlEscaped());
    fmt = Qt::RichText;
  }
  *format = fmt;
  return errMsg;
}  // LoadFileTask::ErrorResult::message
