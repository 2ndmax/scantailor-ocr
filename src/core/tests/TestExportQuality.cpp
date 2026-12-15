// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <ExportPage.h>
#include <ExportQuality.h>
#include <TiffWriter.h>
#include <tiff.h>

#include <QColor>
#include <QImage>
#include <QTemporaryDir>
#include <boost/test/unit_test.hpp>

#include "TestHelpers.h"

namespace {

QImage makeMono(const int w, const int h) {
  return Tests::whiteMonoImage(w, h);
}

QImage makeRgb(const int w, const int h) {
  QImage image(w, h, QImage::Format_RGB32);
  image.fill(QColor(180, 120, 60));
  return image;
}

QImage makeIndexed(const int w, const int h) {
  QImage image(w, h, QImage::Format_Indexed8);
  image.setColorCount(3);
  image.setColor(0, qRgb(255, 255, 255));
  image.setColor(1, qRgb(0, 0, 0));
  image.setColor(2, qRgb(190, 40, 40));
  image.fill(0);
  return image;
}

}  // namespace

BOOST_AUTO_TEST_SUITE(ExportQualityTestSuite)

BOOST_AUTO_TEST_CASE(test_analyze_and_warnings) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());

  const QString bwFile = dir.filePath("bw.tif");
  const QString jpegColorFile = dir.filePath("color_jpeg.tif");
  const QString paletteFile = dir.filePath("palette.tif");
  const QString mixedSingleFile = dir.filePath("mixed_single.tif");

  BOOST_REQUIRE(TiffWriter::writeImage(bwFile, makeMono(32, 32), {COMPRESSION_LZW, COMPRESSION_LZW, 85}));
  BOOST_REQUIRE(TiffWriter::writeImage(jpegColorFile, makeRgb(32, 32), {COMPRESSION_LZW, COMPRESSION_JPEG, 85}));
  BOOST_REQUIRE(TiffWriter::writeImage(paletteFile, makeIndexed(32, 32),
                                       {COMPRESSION_LZW, COMPRESSION_LZW, 85, COMPRESSION_LZW}));
  BOOST_REQUIRE(TiffWriter::writeImage(mixedSingleFile, makeRgb(32, 32), {COMPRESSION_LZW, COMPRESSION_LZW, 85}));

  ExportPage missing(dir.filePath("missing.tif"), QString(), QString(), false);
  missing.analyze();

  ExportPage bw(bwFile, QString(), QString(), false);
  bw.analyze();
  BOOST_REQUIRE_EQUAL(bw.kind(), ExportPage::BITONAL);

  ExportPage jpegColor(jpegColorFile, QString(), QString(), false);
  jpegColor.analyze();
  BOOST_REQUIRE_EQUAL(jpegColor.kind(), ExportPage::IMAGE);

  ExportPage palette(paletteFile, QString(), QString(), false);
  palette.analyze();
  BOOST_REQUIRE_EQUAL(palette.kind(), ExportPage::PALETTE);

  ExportPage mixedSingle(mixedSingleFile, QString(), QString(), true);
  mixedSingle.analyze();
  BOOST_REQUIRE_EQUAL(mixedSingle.kind(), ExportPage::IMAGE);
  BOOST_REQUIRE(mixedSingle.isWithoutSplitOutput());

  ProcessingOptions::Pdf pdf;
  pdf.colorCompression = PdfCompression::JPEG;
  pdf.colorQuality = 80;
  pdf.paletteCompression = PdfCompression::DEFLATE;
  pdf.bitonalCompression = PdfCompression::JBIG2;

  // Missing page: no warnings or notes
  const auto qMissing = ExportQuality::analyzePage(missing, pdf);
  BOOST_CHECK(!qMissing.hasWarnings());
  BOOST_CHECK(!qMissing.hasNotes());

  // Bitonal LZW -> lossless in TIFF and PDF
  const auto qBw = ExportQuality::analyzePage(bw, pdf);
  BOOST_CHECK_EQUAL(qBw.part, 2);
  BOOST_CHECK(!qBw.tiffPictureLossy);
  BOOST_CHECK(!qBw.pdfLossy);
  BOOST_CHECK(!qBw.hasWarnings());

  // Color JPEG -> JPEG PDF => twice lossy
  const auto qJpeg = ExportQuality::analyzePage(jpegColor, pdf);
  BOOST_CHECK_EQUAL(qJpeg.part, 0);
  BOOST_CHECK(qJpeg.tiffPictureLossy);
  BOOST_CHECK(qJpeg.pdfLossy);
  BOOST_CHECK(qJpeg.hasWarnings());
  BOOST_CHECK(!ExportQuality::pageWarnings(jpegColor, qJpeg, pdf).isEmpty());

  // Palette with Deflate -> no posterized-as-JPEG warning
  const auto qPaletteDeflate = ExportQuality::analyzePage(palette, pdf);
  BOOST_CHECK_EQUAL(qPaletteDeflate.part, 1);
  BOOST_CHECK(!qPaletteDeflate.posterizedAsJpeg);
  BOOST_CHECK(!qPaletteDeflate.hasWarnings());

  // Mixed without split output + lossy JPEG PDF -> warning; with Deflate -> note only
  const auto qMixedLossy = ExportQuality::analyzePage(mixedSingle, pdf);
  BOOST_CHECK(qMixedLossy.withoutSplitOutput);
  BOOST_CHECK(qMixedLossy.pdfLossy);
  BOOST_CHECK(qMixedLossy.hasWarnings());
  BOOST_CHECK(!qMixedLossy.hasNotes());

  ProcessingOptions::Pdf losslessPdf = pdf;
  losslessPdf.colorCompression = PdfCompression::DEFLATE;
  losslessPdf.paletteCompression = PdfCompression::JPEG;
  const auto qMixedLossless = ExportQuality::analyzePage(mixedSingle, losslessPdf);
  BOOST_CHECK(!qMixedLossless.hasWarnings());
  BOOST_CHECK(qMixedLossless.hasNotes());
  BOOST_CHECK(!ExportQuality::pageNotes(qMixedLossless).isEmpty());

  const auto qPaletteJpeg = ExportQuality::analyzePage(palette, losslessPdf);
  BOOST_CHECK(qPaletteJpeg.posterizedAsJpeg);
  BOOST_CHECK(qPaletteJpeg.hasWarnings());

  // Summarize across pages with default PDF (JPEG color, Deflate palette)
  const auto summary = ExportQuality::summarize({&bw, &jpegColor, &palette, &mixedSingle}, pdf);
  BOOST_CHECK_EQUAL(summary.pages, 4);
  BOOST_CHECK_EQUAL(summary.pdfCounts[0], 2);
  BOOST_CHECK_EQUAL(summary.pdfCounts[1], 1);
  BOOST_CHECK_EQUAL(summary.pdfCounts[2], 1);
  BOOST_CHECK_EQUAL(summary.tiffLossyPages, 1);
  BOOST_CHECK_EQUAL(summary.twiceLossyPages, 1);
  BOOST_CHECK_EQUAL(summary.posterizedAsJpegPages, 0);

  BOOST_CHECK(ExportQuality::usesQuality(PdfCompression::JPEG));
  BOOST_CHECK(ExportQuality::usesQuality(PdfCompression::JPEG2000));
  BOOST_CHECK(!ExportQuality::usesQuality(PdfCompression::DEFLATE));
  BOOST_CHECK_EQUAL(ExportQuality::pdfMethodName(PdfCompression::JPEG2000).toStdString(), "JPEG 2000");
}

BOOST_AUTO_TEST_SUITE_END()
