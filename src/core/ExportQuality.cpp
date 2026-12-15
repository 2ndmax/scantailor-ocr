// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ExportQuality.h"

#include "ExportPage.h"

bool ExportQuality::usesQuality(const PdfCompression compression) {
  return (compression == PdfCompression::JPEG) || (compression == PdfCompression::JPEG2000);
}

QString ExportQuality::pdfMethodName(const PdfCompression compression) {
  switch (compression) {
    case PdfCompression::NONE:
      return tr("uncompressed");
    case PdfCompression::DEFLATE:
      return QStringLiteral("Deflate");
    case PdfCompression::JPEG:
      return QStringLiteral("JPEG");
    case PdfCompression::JPEG2000:
      return QStringLiteral("JPEG 2000");
    case PdfCompression::CCITT_G4:
      return QStringLiteral("CCITT G4");
    case PdfCompression::JBIG2:
      return QStringLiteral("JBIG2");
  }
  return QStringLiteral("Deflate");
}

PdfCompression ExportQuality::pictureCompression(const ExportPage& page, const ProcessingOptions::Pdf& pdf) {
  switch (page.kind()) {
    case ExportPage::BITONAL:
      return pdf.bitonalCompression;
    case ExportPage::PALETTE:
      return pdf.paletteCompression;
    case ExportPage::MRC:
      return page.hasPalettePicture() ? pdf.paletteCompression : pdf.colorCompression;
    default:
      return pdf.colorCompression;
  }
}

int ExportQuality::pictureQuality(const ExportPage& page, const ProcessingOptions::Pdf& pdf) {
  const bool paletteBucket
      = (page.kind() == ExportPage::PALETTE) || ((page.kind() == ExportPage::MRC) && page.hasPalettePicture());
  return paletteBucket ? pdf.paletteQuality : pdf.colorQuality;
}

ExportQuality::PageQuality ExportQuality::analyzePage(const ExportPage& page, const ProcessingOptions::Pdf& pdf) {
  PageQuality quality;
  if (page.kind() == ExportPage::MISSING) {
    return quality;
  }
  if (page.kind() == ExportPage::BITONAL) {
    quality.part = 2;
  } else if ((page.kind() == ExportPage::PALETTE) || ((page.kind() == ExportPage::MRC) && page.hasPalettePicture())) {
    quality.part = 1;
  } else {
    quality.part = 0;
  }
  quality.fileProblem = !page.warning().isEmpty();
  quality.tiffPictureLossy = ExportPage::isLossyTiffCompression(page.pictureCompression());
  quality.tiffTextLossy
      = (page.kind() == ExportPage::MRC) && ExportPage::isLossyTiffCompression(page.textCompression());
  // The black and white methods of the PDF are all lossless.
  if (page.kind() != ExportPage::BITONAL) {
    quality.pdfLossy = isLossyPdfCompression(pictureCompression(page, pdf), pictureQuality(page, pdf));
  }
  quality.posterizedAsJpeg = (quality.part == 1) && usesQuality(pdf.paletteCompression);
  quality.withoutSplitOutput = page.isWithoutSplitOutput();
  return quality;
}

ExportQuality::QualitySummary ExportQuality::summarize(const std::vector<const ExportPage*>& pages,
                                                       const ProcessingOptions::Pdf& pdf) {
  QualitySummary summary;
  for (const ExportPage* page : pages) {
    if (!page) {
      continue;
    }
    const PageQuality quality = analyzePage(*page, pdf);
    ++summary.tiffCounts[quality.part][page->pictureCompression()];
    ++summary.pdfCounts[quality.part];
    if (page->kind() == ExportPage::MRC) {
      ++summary.tiffCounts[2][page->textCompression()];
      ++summary.pdfCounts[2];
    }
    ++summary.pages;
    if (quality.tiffPictureLossy || quality.tiffTextLossy) {
      ++summary.tiffLossyPages;
    }
    if (quality.tiffPictureLossy && quality.pdfLossy) {
      ++summary.twiceLossyPages;
    }
    if (quality.posterizedAsJpeg) {
      ++summary.posterizedAsJpegPages;
    }
  }
  return summary;
}

QStringList ExportQuality::pageWarnings(const ExportPage& page,
                                        const PageQuality& quality,
                                        const ProcessingOptions::Pdf& pdf) {
  QStringList warnings;
  if (quality.fileProblem) {
    warnings.push_back(page.warning());
  }
  // Losses in the PDF alone are chosen in the PDF Compression panel and aren't warned about.
  if (quality.tiffPictureLossy) {
    const QString tiffMethod = ExportPage::tiffCompressionName(page.pictureCompression());
    const QString pdfMethod = pdfMethodName(pictureCompression(page, pdf));
    const QString stored
        = (page.kind() == ExportPage::MRC)
              ? tr("In the output folder, the picture of this page is stored with lossy compression (%1).")
                    .arg(tiffMethod)
              : tr("In the output folder, this page is stored with lossy compression (%1).").arg(tiffMethod);
    const QString inPdf
        = quality.pdfLossy
              ? tr("The PDF compresses it with loss a second time (%1), so the losses add up.").arg(pdfMethod)
              : tr("The PDF stores it losslessly (%1), which keeps the losses and makes the file larger than "
                   "necessary.")
                    .arg(pdfMethod);
    warnings.push_back(stored + ' ' + inPdf);
  }
  if (quality.tiffTextLossy) {
    warnings.push_back(tr("In the output folder, the text of this page is stored with lossy compression (%1). The "
                          "PDF can't undo these losses.")
                           .arg(ExportPage::tiffCompressionName(page.textCompression())));
  }
  if (quality.posterizedAsJpeg) {
    warnings.push_back(tr("%1 converts the posterized picture of this page to full color, which blurs the color "
                          "areas and often makes the file larger. Deflate keeps the colors exactly.")
                           .arg(pdfMethodName(pdf.paletteCompression)));
  }
  if (quality.withoutSplitOutput && quality.pdfLossy) {
    warnings.push_back(tr("Mixed page without split output. It is stored as a single image, so with %1 the text is "
                          "less sharp and the PDF is larger. Enable \"Split output\" in the Output step and process "
                          "the page again.")
                           .arg(pdfMethodName(pictureCompression(page, pdf))));
  }
  return warnings;
}

QStringList ExportQuality::pageNotes(const PageQuality& quality) {
  QStringList notes;
  // Without losses, only the size of the PDF is at stake.
  if (quality.withoutSplitOutput && !quality.pdfLossy) {
    notes.push_back(
        tr("Mixed page without split output. It is stored losslessly as a single image. With split output, the "
           "PDF is usually much smaller."));
  }
  return notes;
}
