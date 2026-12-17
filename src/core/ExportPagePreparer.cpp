// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ExportJob.h"

#include <imageproc/BadAllocIfNull.h>

#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <algorithm>
#include <cmath>

#include "ImageLoadErrors.h"
#include "ImageLoader.h"
#include "OcrEngine.h"
#include "OcrTextOutputs.h"
#include "PdfImageEncoder.h"

namespace {
QString describeFailure(const QString& format, const QString& filePath, const QStringList& messages) {
  QString text = format.arg(QDir::toNativeSeparators(filePath));
  if (!messages.isEmpty()) {
    text += ' ' + messages.join(' ');
  }
  return text;
}

QImage loadImage(const QString& filePath, QStringList* errors) {
  ImageLoadErrorCapture capture;
  QImage image = ImageLoader::load(filePath);
  if (image.isNull()) {
    errors->push_back(describeFailure(ExportJob::tr("Could not load %1."), filePath, capture.messages()));
  }
  return image;
}

/** Resolution in pixels per point (1/72 inch). Falls back to 300 dpi if the image has none. */
QSizeF pixelsPerPoint(const QImage& image) {
  auto perPoint = [](const int dotsPerMeter) {
    double dpi = dotsPerMeter * 0.0254;
    if (dpi < 10.0) {
      dpi = 300.0;
    }
    return dpi / 72.0;
  };
  return QSizeF(perPoint(image.dotsPerMeterX()), perPoint(image.dotsPerMeterY()));
}

QRectF toPoints(const QRectF& pixelRect, const QSizeF& perPoint) {
  return QRectF(pixelRect.x() / perPoint.width(), pixelRect.y() / perPoint.height(),
                pixelRect.width() / perPoint.width(), pixelRect.height() / perPoint.height());
}

/** Sets the size and place of the compressed image. Reports an error if the compression produced no data. */
bool finishImage(const QImage& image,
                 const QString& filePath,
                 const QRectF& rect,
                 const ImageLoadErrorCapture& capture,
                 PdfWriter::Image* result,
                 QStringList* errors) {
  result->width = image.width();
  result->height = image.height();
  result->rect = rect;
  if (result->data.isEmpty()) {
    errors->push_back(describeFailure(ExportJob::tr("Could not compress %1."), filePath, capture.messages()));
    return false;
  }
  return true;
}

/** Stores \p image uncompressed or with Deflate, keeping a palette. 1 bit images become masks if \p isMask. */
bool makeLosslessImage(const QImage& image,
                       const QString& filePath,
                       const PdfCompression compression,
                       const bool isMask,
                       const QRectF& rect,
                       PdfWriter::Image* result,
                       QStringList* errors) {
  ImageLoadErrorCapture capture;
  QByteArray samples
      = PdfImageEncoder::rawSamples(image, &result->components, &result->bitsPerComponent, &result->palette);
  if (compression == PdfCompression::DEFLATE) {
    // The predictors help with photos, not with few colours or black and white.
    const bool predictors = result->palette.isEmpty() && (result->bitsPerComponent == 8);
    result->encoding = PdfWriter::Image::Encoding::FLATE;
    result->pngPredictors = predictors;
    result->data = samples.isEmpty()
                       ? QByteArray()
                       : PdfImageEncoder::deflate(samples, image.width(), image.height(), result->components,
                                                  result->bitsPerComponent, predictors);
  } else {
    result->encoding = PdfWriter::Image::Encoding::RAW;
    result->data = std::move(samples);
  }
  result->isMask = isMask && (result->bitsPerComponent == 1) && result->palette.isEmpty();
  return finishImage(image, filePath, rect, capture, result, errors);
}

bool makeBitonalImage(const QImage& image,
                      const QString& filePath,
                      const bool isMask,
                      const PdfCompression compression,
                      const QRectF& rect,
                      PdfWriter::Image* result,
                      QStringList* errors) {
  if ((compression == PdfCompression::NONE) || (compression == PdfCompression::DEFLATE)) {
    // The image is converted to 1 bit like for the other methods.
    QImage mono = image;
    if (!PdfImageEncoder::isBitonal(mono)) {
      mono = mono.convertToFormat(QImage::Format_Mono, Qt::ThresholdDither);
    }
    return makeLosslessImage(mono, filePath, compression, isMask, rect, result, errors);
  }
  ImageLoadErrorCapture capture;
  if (compression == PdfCompression::CCITT_G4) {
    result->encoding = PdfWriter::Image::Encoding::CCITT_G4;
    result->data = PdfImageEncoder::encodeG4(image);
  } else {
    result->encoding = PdfWriter::Image::Encoding::JBIG2;
    result->data = PdfImageEncoder::encodeJbig2(image);
  }
  result->isMask = isMask;
  return finishImage(image, filePath, rect, capture, result, errors);
}

bool makeJpegImage(const QImage& image,
                   const QString& filePath,
                   const int quality,
                   const QRectF& rect,
                   PdfWriter::Image* result,
                   QStringList* errors) {
  ImageLoadErrorCapture capture;
  result->encoding = PdfWriter::Image::Encoding::JPEG;
  result->data = PdfImageEncoder::encodeJpeg(image, quality, &result->components);
  return finishImage(image, filePath, rect, capture, result, errors);
}

bool makeJpeg2000Image(const QImage& image,
                       const QString& filePath,
                       const int quality,
                       const QRectF& rect,
                       PdfWriter::Image* result,
                       QStringList* errors) {
  ImageLoadErrorCapture capture;
  result->encoding = PdfWriter::Image::Encoding::JPX;
  result->data = PdfImageEncoder::encodeJpeg2000(image, quality, &result->components);
  return finishImage(image, filePath, rect, capture, result, errors);
}

/** Grayscale, colour and palette images. */
bool makeColorImage(const QImage& image,
                    const QString& filePath,
                    const PdfCompression compression,
                    const int quality,
                    const QRectF& rect,
                    PdfWriter::Image* result,
                    QStringList* errors) {
  if ((compression == PdfCompression::NONE) || (compression == PdfCompression::DEFLATE)) {
    return makeLosslessImage(image, filePath, compression, false, rect, result, errors);
  }
  // A palette image is converted to full colour for JPEG and JPEG 2000.
  if (compression == PdfCompression::JPEG2000) {
    return makeJpeg2000Image(image, filePath, quality, rect, result, errors);
  }
  return makeJpegImage(image, filePath, quality, rect, result, errors);
}

/** Scales a palette image without smoothing, so no colours are added. */
QImage scalePaletteImage(const QImage& image, const int width, const int height) {
  QImage scaled = imageproc::badAllocIfNull(QImage(width, height, QImage::Format_Indexed8));
  scaled.setColorTable(image.colorTable());
  for (int y = 0; y < height; ++y) {
    const uchar* src = image.constScanLine(static_cast<int>(static_cast<qint64>(y) * image.height() / height));
    uchar* dst = scaled.scanLine(y);
    for (int x = 0; x < width; ++x) {
      dst[x] = src[static_cast<qint64>(x) * image.width() / width];
    }
  }
  return scaled;
}

/**
 * Recognizes the text of \p image, if a format needs it: the words go into the page as invisible
 * text, the texts of the text formats into \p texts. \p page names the image, also if \p image is
 * the foreground of split output, which has the same size and name as the output file.
 */
bool recognizeText(const QImage& image,
                   const QString& filePath,
                   const ExportPage& page,
                   const int position,
                   const QSizeF& perPoint,
                   const ExportOptions& options,
                   OcrEngine* ocrEngine,
                   const std::atomic<bool>* cancel,
                   const std::atomic<bool>* secondaryCancel,
                   PdfWriter::Page* result,
                   OcrPageTexts* texts,
                   QStringList* errors) {
  if (!options.runsTextRecognition()) {
    return true;
  }
  if (!ocrEngine) {
    errors->push_back(ExportJob::tr("Text recognition isn't initialized."));
    return false;
  }
  OcrRequest request;
  request.words = options.addsTextLayer();
  request.text = options.formats.txt;
  request.hocr = options.formats.hocr;
  request.alto = options.formats.alto;
  request.imageName = QFileInfo(page.mainFile()).fileName();
  request.position = position;
  OcrPageResult recognized;
  QString error;
  if (!ocrEngine->recognize(image, static_cast<OcrEngine::PageLayout>(options.ocrPageLayout), request, cancel,
                            &recognized, &error, secondaryCancel)) {
    errors->push_back(describeFailure(ExportJob::tr("Text recognition failed for %1."), filePath, QStringList(error)));
    return false;
  }
  if (texts) {
    *texts = std::move(recognized.texts);
  }
  for (const OcrWord& ocrWord : recognized.words) {
    PdfWriter::Word word;
    // The space makes viewers separate the words when copying text.
    word.text = ocrWord.lastInLine ? ocrWord.text : ocrWord.text + ' ';
    word.origin = QPointF(ocrWord.box.left() / perPoint.width(), ocrWord.baselineY / perPoint.height());
    word.width = ocrWord.box.width() / perPoint.width();
    // The selection then reaches from the baseline to the top of the line.
    const int heightPx
        = (ocrWord.baselineY > ocrWord.lineTop) ? (ocrWord.baselineY - ocrWord.lineTop) : ocrWord.box.height();
    word.fontSize = std::max(1, heightPx) / perPoint.height();
    result->words.push_back(std::move(word));
  }
  return true;
}

bool prepareSingleImagePage(const ExportPage& page,
                            const ExportOptions& options,
                            PdfWriter::Page* result,
                            QStringList* errors,
                            OcrEngine* ocrEngine,
                            const std::atomic<bool>* cancel,
                            const std::atomic<bool>* secondaryCancel,
                            const int position,
                            OcrPageTexts* texts) {
  const QImage image = loadImage(page.mainFile(), errors);
  if (image.isNull()) {
    return false;
  }
  const QSizeF perPoint = pixelsPerPoint(image);
  result->size = QSizeF(image.width() / perPoint.width(), image.height() / perPoint.height());
  const QRectF rect(QPointF(0, 0), result->size);

  if (options.formats.pdf) {
    PdfWriter::Image pdfImage;
    // The kind was determined from the file header; decide by the actual image to be safe.
    bool ok;
    if (PdfImageEncoder::isBitonal(image)) {
      ok = makeBitonalImage(image, page.mainFile(), false, options.pdf.bitonalCompression, rect, &pdfImage, errors);
    } else if (PdfImageEncoder::isPalette(image)) {
      ok = makeColorImage(image, page.mainFile(), options.pdf.paletteCompression, options.pdf.paletteQuality, rect,
                          &pdfImage, errors);
    } else {
      ok = makeColorImage(image, page.mainFile(), options.pdf.colorCompression, options.pdf.colorQuality, rect,
                          &pdfImage, errors);
    }
    if (!ok) {
      return false;
    }
    result->images.push_back(std::move(pdfImage));
  }
  return recognizeText(image, page.mainFile(), page, position, perPoint, options, ocrEngine, cancel, secondaryCancel,
                       result, texts, errors);
}

bool addMrcBackground(QImage background,
                      const ExportPage& page,
                      const QSizeF& perPoint,
                      const ExportOptions& options,
                      PdfWriter::Page* result,
                      QStringList* errors) {
  // Only the part with pictures is stored, the rest of the background is white.
  const QRect content = PdfImageEncoder::contentRect(background);
  if (content.isEmpty()) {
    return true;
  }
  QImage part = background.copy(content);
  background = QImage();
  // Posterized pictures keep their palette.
  const bool palette = PdfImageEncoder::isPalette(part);
  if (!palette) {
    part = part.convertToFormat(part.isGrayscale() ? QImage::Format_Grayscale8 : QImage::Format_RGB32);
  }
  const int scale = std::max(1, options.pdf.backgroundScale);
  if (scale > 1) {
    const int width = std::max(1, static_cast<int>(std::ceil(part.width() / static_cast<double>(scale))));
    const int height = std::max(1, static_cast<int>(std::ceil(part.height() / static_cast<double>(scale))));
    part = palette
               ? scalePaletteImage(part, width, height)
               : imageproc::badAllocIfNull(part.scaled(width, height, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
  }
  PdfWriter::Image pdfImage;
  const PdfCompression compression = palette ? options.pdf.paletteCompression : options.pdf.colorCompression;
  const int quality = palette ? options.pdf.paletteQuality : options.pdf.colorQuality;
  if (!makeColorImage(part, page.backgroundFile(), compression, quality, toPoints(QRectF(content), perPoint), &pdfImage,
                      errors)) {
    return false;
  }
  result->images.push_back(std::move(pdfImage));
  return true;
}

bool addMrcPdfImages(const ExportPage& page,
                     const QImage& foreground,
                     const QSizeF& perPoint,
                     const ExportOptions& options,
                     PdfWriter::Page* result,
                     QStringList* errors) {
  QImage background = loadImage(page.backgroundFile(), errors);
  if (background.isNull()) {
    return false;
  }
  // The page was checked when the dialog opened, but the files may have been written again since.
  if (background.size() != foreground.size()) {
    errors->push_back(
        describeFailure(ExportJob::tr("The split output files of %1 differ in size. Process the page again."),
                        page.mainFile(), QStringList()));
    return false;
  }
  if (!addMrcBackground(std::move(background), page, perPoint, options, result, errors)) {
    return false;
  }
  background = QImage();  // Pages are large; it isn't needed while the mask is compressed.

  PdfWriter::Image mask;
  if (!makeBitonalImage(foreground, page.foregroundFile(), true, options.pdf.bitonalCompression,
                        QRectF(QPointF(0, 0), result->size), &mask, errors)) {
    return false;
  }
  result->images.push_back(std::move(mask));
  return true;
}

bool prepareMrcPage(const ExportPage& page,
                    const ExportOptions& options,
                    PdfWriter::Page* result,
                    QStringList* errors,
                    OcrEngine* ocrEngine,
                    const std::atomic<bool>* cancel,
                    const std::atomic<bool>* secondaryCancel,
                    const int position,
                    OcrPageTexts* texts) {
  const QImage foreground = loadImage(page.foregroundFile(), errors);
  if (foreground.isNull()) {
    return false;
  }
  const QSizeF perPoint = pixelsPerPoint(foreground);
  result->size = QSizeF(foreground.width() / perPoint.width(), foreground.height() / perPoint.height());

  if (!options.formats.pdf) {
    // Without a PDF the background isn't loaded, and so isn't compared below. The text formats
    // name the output file for the coordinates of the foreground, so it must have the same size.
    QSize mainSize;
    if (!PdfImageEncoder::readTiffInfo(page.mainFile(), &mainSize, nullptr, nullptr, nullptr)
        || (mainSize != foreground.size())) {
      errors->push_back(
          describeFailure(ExportJob::tr("The split output files of %1 differ in size. Process the page again."),
                          page.mainFile(), QStringList()));
      return false;
    }
  } else if (!addMrcPdfImages(page, foreground, perPoint, options, result, errors)) {
    return false;
  }
  // The foreground holds only the text, without the pictures, which helps recognition. So
  // hOCR and ALTO have no picture areas for these pages, unlike for pages stored as one image.
  return recognizeText(foreground, page.foregroundFile(), page, position, perPoint, options, ocrEngine, cancel,
                       secondaryCancel, result, texts, errors);
}
}  // namespace

bool ExportJob::preparePage(const ExportPage& page,
                            const ExportOptions& options,
                            PdfWriter::Page* result,
                            QStringList* errors,
                            OcrEngine* ocrEngine,
                            const std::atomic<bool>* cancel,
                            const int position,
                            OcrPageTexts* texts,
                            const std::atomic<bool>* secondaryCancel) {
  result->images.clear();
  result->words.clear();

  switch (page.kind()) {
    case ExportPage::MISSING: {
      errors->push_back(describeFailure(tr("The output file %1 doesn't exist."), page.mainFile(), QStringList()));
      return false;
    }
    case ExportPage::BITONAL:
    case ExportPage::PALETTE:
    case ExportPage::IMAGE:
      return prepareSingleImagePage(page, options, result, errors, ocrEngine, cancel, secondaryCancel, position, texts);
    case ExportPage::MRC:
      return prepareMrcPage(page, options, result, errors, ocrEngine, cancel, secondaryCancel, position, texts);
  }
  return false;
}  // ExportJob::preparePage
