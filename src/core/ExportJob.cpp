// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ExportJob.h"

#include <QDir>
#include <QFileInfo>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <stdexcept>
#include <thread>

#include "AtomicFilePublish.h"
#include "OcrEngine.h"
#include "OcrTextOutputs.h"
#include "ProcessingOptions.h"
#include "ThreadBudget.h"

namespace {
QString describeFileFailure(const QString& format, const QString& filePath, const QString& detail) {
  QString text = format.arg(QDir::toNativeSeparators(filePath));
  if (!detail.isEmpty()) {
    text += ' ' + detail;
  }
  return text;
}

/** The message for the exception being handled, as the user sees it. Call only in a catch block. */
QString currentExceptionMessage() {
  try {
    throw;
  } catch (const std::bad_alloc&) {
    return ExportJob::tr("Out of memory.");
  } catch (const std::exception& e) {
    return QString::fromLocal8Bit(e.what());
  } catch (...) {
    return ExportJob::tr("Unknown error.");
  }
}

struct PreparedItem {
  bool ok = false;
  PdfWriter::Page page;
  OcrPageTexts texts;
  QStringList errors;

  qint64 bytes() const {
    qint64 sum = texts.bytes();
    for (const PdfWriter::Image& image : page.images) {
      sum += image.data.size();
    }
    return sum;
  }
};

bool hasCancelRequest(const std::atomic<bool>& internalCancel, const std::atomic<bool>* externalCancel) {
  return internalCancel.load() || ((externalCancel != nullptr) && externalCancel->load());
}

// Workers prepare pages in parallel, the writer thread writes them in order.
// To limit memory usage, workers don't run too far ahead of the writer,
// neither in pages nor in bytes: uncompressed pages can be dozens of MB.
struct PreparePipeline {
  const std::vector<ExportPage>& pages;
  const ExportOptions& options;
  const std::atomic<bool>& internalCancel;
  const std::atomic<bool>* externalCancel;
  const int pageCount;
  const int maxAhead;
  const qint64 maxPreparedBytes = qint64(512) * 1024 * 1024;

  std::mutex mutex;
  std::condition_variable condition;
  std::map<int, PreparedItem> prepared;
  qint64 preparedBytes = 0;
  int nextToPrepare = 0;
  int nextToWrite = 0;
  bool stop = false;

  PreparePipeline(const std::vector<ExportPage>& pagesIn,
                  const ExportOptions& optionsIn,
                  const std::atomic<bool>& internalCancelIn,
                  const std::atomic<bool>* externalCancelIn,
                  const int pageCountIn,
                  const int maxAheadIn)
      : pages(pagesIn),
        options(optionsIn),
        internalCancel(internalCancelIn),
        externalCancel(externalCancelIn),
        pageCount(pageCountIn),
        maxAhead(maxAheadIn) {}

  bool isCancelRequested() const { return hasCancelRequest(internalCancel, externalCancel); }

  bool canWakeWorkerLocked() const {
    return stop
           || ((nextToPrepare < std::min(pageCount, nextToWrite + maxAhead))
               && ((preparedBytes < maxPreparedBytes) || prepared.empty()));
  }

  bool claimNextPage(int* index) {
    std::unique_lock<std::mutex> lock(mutex);
    // The page the writer waits for is always being prepared already, so waiting
    // for memory to be freed can't block the writer.
    condition.wait(lock, [this] { return canWakeWorkerLocked(); });
    if (stop || (nextToPrepare >= pageCount)) {
      return false;
    }
    *index = nextToPrepare++;
    return true;
  }

  void publishPrepared(const int index, PreparedItem item) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      preparedBytes += item.bytes();
      prepared[index] = std::move(item);
    }
    condition.notify_all();
  }

  bool takeNextPrepared(PreparedItem* item, bool* cancelled) {
    {
      std::unique_lock<std::mutex> lock(mutex);
      // Wake up regularly to notice a cancellation request.
      while (!isCancelRequested() && (prepared.find(nextToWrite) == prepared.end())) {
        condition.wait_for(lock, std::chrono::milliseconds(100));
      }
      if (isCancelRequested()) {
        *cancelled = true;
        return false;
      }
      auto it = prepared.find(nextToWrite);
      *item = std::move(it->second);
      prepared.erase(it);
      preparedBytes -= item->bytes();
      ++nextToWrite;
    }
    condition.notify_all();
    return true;
  }

  void requestStop() {
    {
      std::lock_guard<std::mutex> lock(mutex);
      stop = true;
    }
    condition.notify_all();
  }
};

bool ensureWorkerOcrEngine(const ExportOptions& options, std::unique_ptr<OcrEngine>* ocrEngine, QString* ocrInitError) {
  if (!options.runsTextRecognition() || *ocrEngine || !ocrInitError->isEmpty()) {
    return ocrInitError->isEmpty();
  }
  auto newEngine = std::make_unique<OcrEngine>();
  if (newEngine->init(options.ocrDataDir, options.ocrLanguages, ocrInitError)) {
    *ocrEngine = std::move(newEngine);
    return true;
  }
  if (ocrInitError->isEmpty()) {
    *ocrInitError = ExportJob::tr("Text recognition could not be started.");
  }
  return false;
}

PreparedItem prepareSingleItem(const PreparePipeline& pipeline,
                               const int index,
                               std::unique_ptr<OcrEngine>* ocrEngine,
                               QString* ocrInitError) {
  PreparedItem item;
  if (pipeline.isCancelRequested()) {
    return item;
  }
  try {
    if (!ensureWorkerOcrEngine(pipeline.options, ocrEngine, ocrInitError)) {
      item.ok = false;
      item.errors.push_back(*ocrInitError);
    } else {
      item.ok
          = ExportJob::preparePage(pipeline.pages[index], pipeline.options, &item.page, &item.errors, ocrEngine->get(),
                                   &pipeline.internalCancel, index + 1, &item.texts, pipeline.externalCancel);
    }
  } catch (...) {
    // An exception escaping a std::thread would terminate the program.
    item.ok = false;
    item.errors.push_back(currentExceptionMessage());
  }
  return item;
}

void runWorker(PreparePipeline* pipeline) {
  // The pages prepared side by side share the threads of the image filters and decoders.
  const ThreadBudget::TaskScope taskScope;
  // Each thread has its own recognizer, created when it prepares its first page.
  std::unique_ptr<OcrEngine> ocrEngine;
  QString ocrInitError;

  int index = 0;
  while (pipeline->claimNextPage(&index)) {
    PreparedItem item = prepareSingleItem(*pipeline, index, &ocrEngine, &ocrInitError);
    pipeline->publishPrepared(index, std::move(item));
  }
}

bool validateRunInputs(const std::vector<ExportPage>& pages, const ExportOptions& options, QStringList* errors) {
  if (pages.empty()) {
    errors->push_back(ExportJob::tr("No pages are selected."));
    return false;
  }
  if (!options.formats.any()) {
    errors->push_back(ExportJob::tr("No format is selected."));
    return false;
  }
  if (options.formats.hasTextFormat() && !options.ocr) {
    errors->push_back(ExportJob::tr("Text recognition isn't initialized."));
    return false;
  }
  return true;
}

bool openPdfWriter(const ExportPaths& paths,
                   const ExportOptions& options,
                   std::unique_ptr<atomic_publish::StagedFile>* file,
                   std::unique_ptr<PdfWriter>* writer,
                   QStringList* errors,
                   bool* writerOk) {
  if (!options.formats.pdf) {
    return true;
  }
  if (!options.allowOverwrite) {
    const QFileInfo existing(paths.pdf);
    if (existing.exists() || existing.isSymLink()) {
      errors->push_back(ExportJob::tr("The target already exists: %1").arg(QDir::toNativeSeparators(paths.pdf)));
      return false;
    }
  }
  *file = std::make_unique<atomic_publish::StagedFile>(paths.pdf, options.allowOverwrite);
  if (!(*file)->open()) {
    errors->push_back(describeFileFailure(ExportJob::tr("Could not create %1."), paths.pdf, (*file)->errorString()));
    return false;
  }
  *writer = std::make_unique<PdfWriter>(*(*file)->device());
  (*writer)->setProducer(QStringLiteral("ScanTailor OCR"));
  (*writer)->setPdfA(options.pdf.pdfA);
  *writerOk = (*writer)->begin();
  return true;
}

OcrTextOutputs::Settings makeTextOutputSettings(const ExportPaths& paths,
                                                const ExportOptions& options,
                                                const int pageCount) {
  OcrTextOutputs::Settings textSettings;
  textSettings.txtFile = options.formats.txt ? paths.txt : QString();
  textSettings.hocrFile = options.formats.hocr ? paths.hocr : QString();
  textSettings.altoDir = options.formats.alto ? paths.altoDir : QString();
  textSettings.pageCount = pageCount;
  textSettings.tesseractVersion = OcrEngine::tesseractVersion();
  textSettings.allowOverwrite = options.allowOverwrite;
  return textSettings;
}

bool writePreparedPage(const PreparedItem& item,
                       const QString& pageFileName,
                       PdfWriter* writer,
                       OcrTextOutputs* textOutputs,
                       QStringList* errors) {
  if (!item.ok) {
    errors->append(item.errors);
    return false;
  }
  if (writer && !writer->addPage(item.page)) {
    return false;
  }
  QString textError;
  if (!textOutputs->addPage(pageFileName, item.texts, &textError)) {
    errors->push_back(textError);
    return false;
  }
  return true;
}

void stopAndJoinWorkers(PreparePipeline* pipeline, std::vector<std::thread>* threads) {
  pipeline->requestStop();
  for (std::thread& thread : *threads) {
    thread.join();
  }
}

bool finishOutputs(PdfWriter* writer, OcrTextOutputs* textOutputs, QStringList* errors) {
  try {
    if (writer && !writer->finish()) {
      return false;
    }
    QString textError;
    if (!textOutputs->finish(&textError)) {
      errors->push_back(textError);
      return false;
    }
    return true;
  } catch (...) {
    errors->push_back(currentExceptionMessage());
    return false;
  }
}

bool commitOutputs(atomic_publish::StagedFile* file,
                   const QString& pdfPath,
                   const bool allowOverwrite,
                   OcrTextOutputs* textOutputs,
                   QStringList* publishedOutputs,
                   QStringList* errors) {
  publishedOutputs->clear();
  if (file) {
    QString commitError;
    if (!file->commit(&commitError)) {
      errors->push_back(commitError.isEmpty()
                            ? describeFileFailure(ExportJob::tr("Could not write %1."), pdfPath, file->errorString())
                            : commitError);
      textOutputs->cancel();
      return false;
    }
    publishedOutputs->push_back(QDir::toNativeSeparators(pdfPath));
  }
  QString textError;
  if (textOutputs->commit(publishedOutputs, &textError)) {
    return true;
  }
  errors->push_back(textError);
  if (!publishedOutputs->isEmpty()) {
    const QString list = publishedOutputs->join(QStringLiteral(", "));
    errors->push_back(allowOverwrite ? ExportJob::tr("These were already replaced: %1").arg(list)
                                     : ExportJob::tr("These were already created: %1").arg(list));
  }
  textOutputs->cancel();
  return false;
}

void cancelOutputs(atomic_publish::StagedFile* file,
                   const QString& pdfPath,
                   OcrTextOutputs* textOutputs,
                   const bool cancelled,
                   QStringList* errors) {
  textOutputs->cancel();
  if (file) {
    file->cancel();
    if (!cancelled && errors->isEmpty()) {
      errors->push_back(describeFileFailure(ExportJob::tr("Could not write %1."), pdfPath, file->errorString()));
    }
  }
}

void finalizeOutputs(PdfWriter* writer,
                     atomic_publish::StagedFile* file,
                     const QString& pdfPath,
                     const bool allowOverwrite,
                     OcrTextOutputs* textOutputs,
                     const std::atomic<bool>& internalCancel,
                     const std::atomic<bool>* externalCancel,
                     bool ok,
                     bool* cancelled,
                     bool* succeeded,
                     QStringList* publishedOutputs,
                     QStringList* errors) {
  // A cancel request can arrive after the last page left the queue: while that page is written, from its
  // progress signal (the command line tool passes Ctrl+C on there), or during finish(). No file has been
  // replaced yet, so it is still honored.
  if (ok && hasCancelRequest(internalCancel, externalCancel)) {
    *cancelled = true;
  }

  // Everything is written completely before the first existing file is replaced.
  if (ok && !*cancelled) {
    ok = finishOutputs(writer, textOutputs, errors);
  }
  if (ok && hasCancelRequest(internalCancel, externalCancel)) {
    *cancelled = true;
  }
  if (ok && !*cancelled) {
    *succeeded = commitOutputs(file, pdfPath, allowOverwrite, textOutputs, publishedOutputs, errors);
    return;
  }

  cancelOutputs(file, pdfPath, textOutputs, *cancelled, errors);
}
}  // namespace

ExportJob::ExportJob(std::vector<ExportPage> pages, const ExportPaths& paths, const ExportOptions& options)
    : m_pages(std::move(pages)), m_paths(paths), m_options(options) {}

int ExportJob::defaultThreadCount() {
  return ThreadBudget::maxThreads();
}

void ExportJob::run() {
  m_succeeded = false;
  m_cancelled = false;
  m_errors.clear();
  m_publishedOutputs.clear();

  if (!validateRunInputs(m_pages, m_options, &m_errors)) {
    return;
  }

  const int pageCount = static_cast<int>(m_pages.size());
  std::unique_ptr<atomic_publish::StagedFile> file;
  std::unique_ptr<PdfWriter> writer;
  bool ok = true;
  if (!openPdfWriter(m_paths, m_options, &file, &writer, &m_errors, &ok)) {
    return;
  }

  OcrTextOutputs textOutputs(makeTextOutputSettings(m_paths, m_options, pageCount));
  QString textError;
  if (!textOutputs.begin(&textError)) {
    m_errors.push_back(textError);
    return;
  }

  const int threadCount = std::clamp(m_options.threadCount, 1, pageCount);
  PreparePipeline pipeline{m_pages, m_options, m_cancelRequested, m_externalCancel, pageCount, threadCount * 2};

  std::vector<std::thread> threads;
  // Writing can throw too (e.g. std::bad_alloc). The workers are stopped and joined in any case:
  // destroying a std::thread that still runs would end the program.
  try {
    threads.reserve(threadCount);
    for (int i = 0; i < threadCount; ++i) {
      threads.emplace_back(runWorker, &pipeline);
    }

    while (ok && (pipeline.nextToWrite < pageCount)) {
      PreparedItem item;
      if (!pipeline.takeNextPrepared(&item, &m_cancelled)) {
        break;
      }
      const QString pageFileName = QFileInfo(m_pages[pipeline.nextToWrite - 1].mainFile()).fileName();
      if (!writePreparedPage(item, pageFileName, writer.get(), &textOutputs, &m_errors)) {
        ok = false;
        break;
      }
      emit progress(pipeline.nextToWrite, pageCount);
    }
  } catch (...) {
    m_errors.push_back(currentExceptionMessage());
    ok = false;
  }

  stopAndJoinWorkers(&pipeline, &threads);
  finalizeOutputs(writer.get(), file.get(), m_paths.pdf, m_options.allowOverwrite, &textOutputs, m_cancelRequested,
                  m_externalCancel, ok, &m_cancelled, &m_succeeded, &m_publishedOutputs, &m_errors);
}  // ExportJob::run
