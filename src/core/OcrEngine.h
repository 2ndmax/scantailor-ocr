// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_OCRENGINE_H_
#define SCANTAILOR_CORE_OCRENGINE_H_

#include <QRect>
#include <QString>
#include <atomic>
#include <memory>
#include <vector>

#include "NonCopyable.h"
#include "OcrTextOutputs.h"

class QImage;

namespace tesseract {
class TessBaseAPI;
}

/** A recognized word, in pixels of the recognized image. */
struct OcrWord {
  QString text;
  QRect box;
  /** The y coordinate of the baseline of the line, at the word. */
  int baselineY = 0;
  /** The top of the line the word belongs to. */
  int lineTop = 0;
  bool lastInLine = false;
};

/** What OcrEngine::recognize() is to deliver for a page. */
struct OcrRequest {
  /** The words with their places, for the text layer of the PDF. */
  bool words = false;
  bool text = false;
  bool hocr = false;
  bool alto = false;
  /** The name of the image, as hOCR names it. */
  QString imageName;
  /** The place of the page in the export, from 1. */
  int position = 1;
};

/** The result of OcrEngine::recognize(). Only the requested parts are filled. */
struct OcrPageResult {
  std::vector<OcrWord> words;
  OcrPageTexts texts;
};


/**
 * \brief Text recognition with Tesseract.
 *
 * An instance must only be used by one thread at a time. For parallel recognition,
 * each thread uses its own instance.
 */
class OcrEngine {
  DECLARE_NON_COPYABLE(OcrEngine)

 public:
  /** Corresponds to Tesseract's page segmentation modes 3, 4 and 6. */
  enum PageLayout { AUTOMATIC_LAYOUT = 0, SINGLE_COLUMN = 1, SINGLE_BLOCK = 2 };

  OcrEngine();

  ~OcrEngine();

  /**
   * \brief Loads the language files. Takes a moment with the "best" models.
   *
   * \param tessdataDir The folder holding the *.traineddata files.
   * \param languages Language codes joined with '+', e.g. "deu+eng".
   */
  bool init(const QString& tessdataDir, const QString& languages, QString* error);

  /**
   * \brief Recognizes the text of an image, once, however many forms of it are requested.
   *
   * The resolution of the image (dots per meter) is passed on to Tesseract.
   *
   * \param cancel If not null, recognition stops as soon as it becomes true.
   * \param secondaryCancel Optional second cancellation flag (e.g. internal pipeline abort).
   */
  bool recognize(const QImage& image,
                 PageLayout layout,
                 const OcrRequest& request,
                 const std::atomic<bool>* cancel,
                 OcrPageResult* result,
                 QString* error,
                 const std::atomic<bool>* secondaryCancel = nullptr);

  /** The version of Tesseract. */
  static QString tesseractVersion();

  /**
   * Keeps Tesseract from starting threads of its own, as the export recognizes several pages in
   * parallel already. Call it first in main(), before any thread runs: on Linux and macOS, setting
   * an environment variable races with threads reading it. libomp reads it when it starts;
   * libgomp, used by Linux distributions, already reads it when the library is loaded.
   */
  static void limitThreads();

  /**
   * \brief Reads a language file for Tesseract (its FileReader).
   *
   * Tesseract would open the files itself in the ANSI code page, which fails for folders with
   * other characters (e.g. a Cyrillic user name on a German Windows). So init() hands the folder
   * to Tesseract in UTF-8 and the files are read here.
   *
   * \param utf8FileName The path of the file, in UTF-8.
   */
  static bool readDataFile(const char* utf8FileName, std::vector<char>* data);

 private:
  std::unique_ptr<tesseract::TessBaseAPI> m_api;
};


#endif  // SCANTAILOR_CORE_OCRENGINE_H_
