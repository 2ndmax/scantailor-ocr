// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

// F9: parsing and applying --apply JSON edit files (ProjectEditApplier) plus JSON roundtrip
// serialization via ProjectInfoWriter, entirely in memory without touching the disk.
// Seeds: corpus/edit_applier, dictionary: edit_applier.dict.

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSize>
#include <QString>
#include <QTextStream>
#include <cstdlib>
#include <memory>
#include <vector>

#include "Dpi.h"
#include "FuzzSetup.h"
#include "ImageFileInfo.h"
#include "ImageMetadata.h"
#include "ProjectEditApplier.h"
#include "ProjectInfoWriter.h"
#include "ProjectPages.h"
#include "ProjectProfile.h"
#include "ProjectSession.h"
#include "StageSequence.h"

namespace {

std::vector<ImageFileInfo> makeSampleFiles() {
  const QDir base(QDir::temp().filePath("fuzz_edit_applier"));
  std::vector<ImageFileInfo> files;
  files.emplace_back(QFileInfo(base.filePath("page1.tif")),
                     std::vector<ImageMetadata>{ImageMetadata(QSize(1000, 1500), Dpi(300, 300))});
  files.emplace_back(QFileInfo(base.filePath("spread.tif")),
                     std::vector<ImageMetadata>{ImageMetadata(QSize(2000, 1500), Dpi(300, 300))});
  return files;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, const size_t size) {
  ProjectEditApplier::Document doc;
  QString error;
  if (!ProjectEditApplier::parse(fuzz::bytes(data, size), &doc, &error)) {
    if (error.isEmpty()) {
      std::abort();
    }
    return 0;
  }

  ProjectProfile startValues;
  ProjectEditApplier::applyToStartValues(doc, startValues);

  std::vector<ImageFileInfo> files = makeSampleFiles();
  QString dpiError;
  (void) ProjectEditApplier::applyImageDpisToFiles(doc, &files, &dpiError);

  auto pages = std::make_shared<ProjectPages>(files, ProjectPages::AUTO_PAGES, Qt::LeftToRight);
  ProjectSession session
      = ProjectSession::createNew(pages, QString(), QString(), startValues,
                                  /*createThumbnails=*/false, ProjectSession::LoadMode::WithoutSideEffects);

  ProjectEditApplier::ApplyReport report;
  QString applyError;
  if (ProjectEditApplier::applyToSession(doc, session, /*existingProject=*/true, &report, &applyError,
                                         /*renameOutputFiles=*/false)) {
    QString jsonOut;
    QTextStream stream(&jsonOut);
    project_info::writeProjectInfo(QDir::temp().filePath("fuzz_edit_applier/project.ScanTailor"), session, nullptr,
                                   stream);
    stream.flush();

    QJsonParseError parseErr;
    const QJsonDocument roundtrip = QJsonDocument::fromJson(jsonOut.toUtf8(), &parseErr);
    if ((parseErr.error != QJsonParseError::NoError) || !roundtrip.isObject()) {
      std::abort();
    }
  } else if (applyError.isEmpty()) {
    std::abort();
  }

  return 0;
}
