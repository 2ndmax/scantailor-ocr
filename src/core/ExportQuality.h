// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_EXPORTQUALITY_H_
#define SCANTAILOR_CORE_EXPORTQUALITY_H_

#include <QCoreApplication>
#include <QString>
#include <QStringList>
#include <map>
#include <vector>

#include "PdfCompression.h"
#include "ProcessingOptions.h"

class ExportPage;

/**
 * Widget-free quality and compression analysis for PDF export pages.
 */
class ExportQuality {
  Q_DECLARE_TR_FUNCTIONS(ExportQuality)

 public:
  /** How a page loses quality with the chosen PDF compression settings. */
  struct PageQuality {
    /** The compression bucket of the picture: 0 color / grayscale, 1 posterized, 2 black and white. */
    int part = 0;
    /** Its files have a problem, see ExportPage::warning(). */
    bool fileProblem = false;
    /** The output folder stores the picture with lossy compression. */
    bool tiffPictureLossy = false;
    /** Split output: the output folder stores the text with lossy compression. */
    bool tiffTextLossy = false;
    /** The PDF compresses the picture with loss. */
    bool pdfLossy = false;
    /** JPEG or JPEG 2000 converts a posterized picture to full color. */
    bool posterizedAsJpeg = false;
    /** A mixed page without split output files. */
    bool withoutSplitOutput = false;

    /** Whether pageWarnings() has something to say. */
    bool hasWarnings() const {
      return fileProblem || tiffPictureLossy || tiffTextLossy || posterizedAsJpeg || (withoutSplitOutput && pdfLossy);
    }

    /** Whether pageNotes() has something to say. */
    bool hasNotes() const { return withoutSplitOutput && !pdfLossy; }
  };

  struct QualitySummary {
    std::map<int, int> tiffCounts[3] = {};
    int pdfCounts[3] = {};
    int pages = 0;
    int tiffLossyPages = 0;
    int twiceLossyPages = 0;
    int posterizedAsJpegPages = 0;
  };

  /** Whether a PDF compression method uses a quality slider (JPEG or JPEG 2000). */
  static bool usesQuality(PdfCompression compression);

  /** Human-readable name for a PDF compression method. */
  static QString pdfMethodName(PdfCompression compression);

  /** PDF compression method applied to \p page's picture layer under \p pdf. */
  static PdfCompression pictureCompression(const ExportPage& page, const ProcessingOptions::Pdf& pdf);

  /** PDF quality value applied to \p page's picture layer under \p pdf. */
  static int pictureQuality(const ExportPage& page, const ProcessingOptions::Pdf& pdf);

  /** Analyzes quality/loss characteristics for a single page. */
  static PageQuality analyzePage(const ExportPage& page, const ProcessingOptions::Pdf& pdf);

  /** Aggregates compression counts and warning counts across \p pages. */
  static QualitySummary summarize(const std::vector<const ExportPage*>& pages, const ProcessingOptions::Pdf& pdf);

  /** Warnings for \p page under \p quality and \p pdf. */
  static QStringList pageWarnings(const ExportPage& page,
                                  const PageQuality& quality,
                                  const ProcessingOptions::Pdf& pdf);

  /** Non-problem informational notes for \p quality. */
  static QStringList pageNotes(const PageQuality& quality);
};

#endif  // SCANTAILOR_CORE_EXPORTQUALITY_H_
