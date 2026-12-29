// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_TESTS_PDFWRITERTESTHELPERS_H_
#define SCANTAILOR_CORE_TESTS_PDFWRITERTESTHELPERS_H_

#include <ExportJob.h>
#include <ExportPage.h>
#include <GlyphLessFont.h>
#include <Jp2Reader.h>
#include <PdfImageEncoder.h>
#include <PdfWriter.h>
#include <TiffReader.h>
#include <TiffWriter.h>
#include <tiffio.h>

#include <QBuffer>
#include <QDateTime>
#include <QFile>
#include <QImage>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <set>
#include <string>
#include <vector>

#include "TestHelpers.h"
#include "TestTiffFile.h"

namespace pdf_writer_test {

inline constexpr double kMetersPerInch = 0.0254;

QImage makeBitonal(int width, int height, int dpi);

QImage makeGray(int width, int height, int dpi);

bool writeG4Tiff(const QString& path, const QByteArray& g4, int width, int height);

bool writeTiffWithWidth(const QString& path, uint32_t width);

void checkStructure(const QByteArray& pdf, int expectedPages);

QImage makePalette(int width, int height, int dpi);

bool writeLosslessTiff(const QString& path, const QImage& image);

QByteArray inflate(const QByteArray& zlib, int size);

QByteArray unpredict(const QByteArray& filtered, int bytesPerRow, int bytesPerPixel, int height);

QByteArray inflateStream(const QByteArray& pdf, qsizetype from);

QByteArray firstPageContent(const QByteArray& pdf);

boost::test_tools::assertion_result hasVerapdf(boost::unit_test::test_unit_id id);

}  // namespace pdf_writer_test

#endif  // ifndef SCANTAILOR_CORE_TESTS_PDFWRITERTESTHELPERS_H_
