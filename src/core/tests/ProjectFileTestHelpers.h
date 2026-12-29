// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_TESTS_PROJECTFILETESTHELPERS_H_
#define SCANTAILOR_CORE_TESTS_PROJECTFILETESTHELPERS_H_

#include <DefaultParamsProfileManager.h>
#include <FileNameDisambiguator.h>
#include <ImageFileInfo.h>
#include <ImageInfo.h>
#include <ImageSettings.h>
#include <OrthogonalRotation.h>
#include <OutputFileNameGenerator.h>
#include <PageInfo.h>
#include <PageSequence.h>
#include <ProjectPages.h>
#include <ProjectProfile.h>
#include <ProjectReader.h>
#include <ProjectWriter.h>
#include <StageSequence.h>
#include <filters/deskew/Params.h>
#include <filters/output/DewarpingOptions.h>
#include <filters/output/Filter.h>
#include <filters/output/Params.h>
#include <filters/output/Settings.h>
#include <filters/select_content/Filter.h>
#include <filters/select_content/Settings.h>
#include <version.h>

#include <QBuffer>
#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QTemporaryDir>
#include <algorithm>
#include <boost/test/unit_test.hpp>
#include <cmath>
#include <limits>
#include <list>
#include <memory>
#include <utility>
#include <vector>

namespace project_file_test {

inline QDomDocument readDocument(const QString& filePath) {
  QDomDocument doc;
  QFile file(filePath);
  if (file.open(QIODevice::ReadOnly)) {
    doc.setContent(&file);
  }
  return doc;
}

inline QDomDocument parse(const QString& xml) {
  QDomDocument doc;
  doc.setContent(xml);
  return doc;
}

}  // namespace project_file_test

#endif  // ifndef SCANTAILOR_CORE_TESTS_PROJECTFILETESTHELPERS_H_
