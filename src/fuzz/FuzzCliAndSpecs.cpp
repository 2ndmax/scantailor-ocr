// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

// Fuzzes CLI specification parsers (CommandLineRun::parseFormats, validatePageSpec,
// resolvePageSpec), PageSpec against a multi-page PageSequence, and TessdataDownloader::gitBlobSha1.

#include <CommandLineRun.h>
#include <ImageId.h>
#include <ImageInfo.h>
#include <ImageMetadata.h>
#include <PageSequence.h>
#include <ProjectPages.h>
#include <TessdataDownloader.h>

#include <QByteArray>
#include <QString>
#include <cstdint>
#include <cstdlib>
#include <set>

#include "FuzzSetup.h"

namespace {

const PageSequence& samplePages() {
  static const PageSequence seq = [] {
    const ImageMetadata meta(QSize(1200, 1800), Dpi(300, 300));
    ProjectPages pages({ImageInfo(ImageId("/scans/page_001.tif"), meta, 1, false, false),
                        ImageInfo(ImageId("/scans/spread_002.tif"), meta, 2, false, false),
                        ImageInfo(ImageId("/scans/ümlaut_003.png"), meta, 1, false, false),
                        ImageInfo(ImageId("/scans/multi.tif", 1), meta, 1, false, false),
                        ImageInfo(ImageId("/scans/multi.tif", 2), meta, 1, false, false)},
                       Qt::LeftToRight);
    return pages.toPageSequence(PAGE_VIEW);
  }();
  return seq;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, const size_t size) {
  if (size == 0) {
    return 0;
  }
  const QByteArray raw = fuzz::bytes(data, size);
  const QString text = QString::fromUtf8(raw);

  // 1. Export format list parser.
  ProcessingOptions::Formats formats;
  (void) CommandLineRun::parseFormats(text, &formats);

  // 2. Page spec validator + resolver (invariant: invalid syntax must never resolve to true).
  QString valErr;
  const bool validSyntax = CommandLineRun::validatePageSpec(text, &valErr);
  std::set<PageId> selected;
  QString resErr;
  const bool resolved = CommandLineRun::resolvePageSpec(text, samplePages(), &selected, &resErr);
  if (!validSyntax && resolved) {
    std::abort();
  }

  // 3. Git blob SHA-1 helper (always 40 lowercase hex chars).
  const QByteArray sha = TessdataDownloader::gitBlobSha1(raw);
  if (sha.size() != 40) {
    std::abort();
  }

  return 0;
}
