// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

// F11: OCR text output helpers (OcrTextOutputs XML/ALTO escaping & file writer), ProjectRelinker
// prefix rewriting and collision checks, and SmartFilenameOrdering strict weak ordering.
// Input layout:
//   byte 0     mode (0: OcrTextOutputs, 1: ProjectRelinker + SmartFilenameOrdering)
//   the rest   UTF-8 text split on '\n' into fields/paths
//
// Seeds: corpus/text_and_relink.

#include <QByteArray>
#include <QDir>
#include <QDomDocument>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <algorithm>
#include <cstdlib>
#include <vector>

#include "AbstractRelinker.h"
#include "FuzzSetup.h"
#include "OcrTextOutputs.h"
#include "ProjectRelinker.h"
#include "RelinkablePath.h"
#include "SmartFilenameOrdering.h"

namespace {

void fuzzOcrTextOutputs(const QByteArray& raw) {
  const QString text = QString::fromUtf8(raw);

  // xmlText() must always produce XML-safe content that parses cleanly inside an element.
  const QByteArray escaped = OcrTextOutputs::xmlText(text);
  QByteArray xmlDoc;
  xmlDoc.reserve(escaped.size() + 16);
  xmlDoc.append("<r>");
  xmlDoc.append(escaped);
  xmlDoc.append("</r>");
  QDomDocument doc;
  if (!doc.setContent(xmlDoc)) {
    std::abort();
  }

  (void) OcrTextOutputs::xmlCharacters(text);

  const QStringList lines = text.split('\n');
  const QString imageName = lines.isEmpty() ? QString() : lines[0];
  (void) OcrTextOutputs::altoFileName(1, std::max<int>(1, static_cast<int>(lines.size())), imageName);

  static QTemporaryDir tmpDir;
  if (!tmpDir.isValid()) {
    return;
  }

  OcrTextOutputs::Settings settings;
  settings.txtFile = tmpDir.filePath("out.txt");
  settings.hocrFile = tmpDir.filePath("out.hocr");
  settings.altoDir = tmpDir.filePath("alto");
  settings.tesseractVersion = (lines.size() > 1) ? lines[1].left(64) : QStringLiteral("5.0.0");
  settings.pageCount = 1;

  OcrTextOutputs outputs(settings);
  QString error;
  if (outputs.begin(&error)) {
    OcrPageTexts pageTexts;
    pageTexts.text = raw;
    pageTexts.hocr = raw;
    pageTexts.alto = raw;
    if (outputs.addPage(imageName.isEmpty() ? QStringLiteral("page.tif") : imageName.left(80), pageTexts, &error)) {
      (void) outputs.finish(&error);
    }
    outputs.cancel();
  }
}

void fuzzRelinkerAndOrdering(const QByteArray& raw) {
  const QString text = QString::fromUtf8(raw);
  const QStringList lines = text.split('\n');
  if (lines.size() < 3) {
    return;
  }

  const QString oldPrefix = lines[0];
  const QString newPrefix = lines[1];

  ProjectRelinker relinker;
  relinker.addPath(RelinkablePath(lines[2], RelinkablePath::Dir));

  std::vector<QString> paths;
  const int limit = std::min<int>(static_cast<int>(lines.size()), 32);
  for (int i = 2; i < limit; ++i) {
    paths.push_back(lines[i]);
    relinker.addPath(RelinkablePath(lines[i], RelinkablePath::File));
  }

  ProjectRelinker::Merge merge;
  (void) relinker.replacePrefix(oldPrefix, newPrefix, &merge);
  if (!newPrefix.isEmpty()) {
    relinker.setOutputDir(newPrefix);
  }

  const std::shared_ptr<AbstractRelinker> built = relinker.buildRelinker();
  if (built) {
    for (const QString& p : paths) {
      (void) built->substitutionPathFor(RelinkablePath(p, RelinkablePath::File));
    }
    (void) built->substitutionPathFor(RelinkablePath(lines[2], RelinkablePath::Dir));
  }

  // Verify irreflexivity and asymmetry of SmartFilenameOrdering on the first few paths.
  const SmartFilenameOrdering cmp;
  const size_t n = std::min<size_t>(paths.size(), 12);
  for (size_t i = 0; i < n; ++i) {
    if (cmp(paths[i], paths[i])) {
      std::abort();
    }
    for (size_t j = i + 1; j < n; ++j) {
      if (cmp(paths[i], paths[j]) && cmp(paths[j], paths[i])) {
        std::abort();
      }
    }
  }
  std::sort(paths.begin(), paths.end(), cmp);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, const size_t size) {
  if (size < 2) {
    return 0;
  }
  const QByteArray payload = fuzz::bytes(data + 1, size - 1);
  if ((data[0] & 1) == 0) {
    fuzzOcrTextOutputs(payload);
  } else {
    fuzzRelinkerAndOrdering(payload);
  }
  return 0;
}
