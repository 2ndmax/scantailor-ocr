// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <exception>
#include <iostream>
#include <stdexcept>

#include "Viewer.h"

namespace {

void require(const bool condition, const char* message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

void testWriteViewerPreservesDataOnReadOnlyIndex() {
  QTemporaryDir tmp;
  require(tmp.isValid(), "failed to create temporary directory");

  const QString dataPath = QDir(tmp.path()).filePath("data.js");
  const QString indexPath = QDir(tmp.path()).filePath("index.html");
  {
    QFile data(dataPath);
    require(data.open(QIODevice::WriteOnly | QIODevice::Truncate), "failed to seed data.js");
    require(data.write("ORIGINAL_DATA") == 13, "failed to write seed data.js");
  }
  {
    QFile index(indexPath);
    require(index.open(QIODevice::WriteOnly | QIODevice::Truncate), "failed to seed index.html");
    require(index.write("ORIGINAL_INDEX") == 14, "failed to write seed index.html");
  }

  require(QFile::setPermissions(indexPath, QFileDevice::ReadOwner | QFileDevice::ReadUser | QFileDevice::ReadGroup
                                               | QFileDevice::ReadOther),
          "failed to mark index.html read-only");

  require(!binarization_compare::writeViewer(QDir(tmp.path()), false, {}),
          "writeViewer unexpectedly succeeded with read-only index.html");

  {
    QFile data(dataPath);
    require(data.open(QIODevice::ReadOnly), "failed to reopen data.js");
    require(data.readAll() == "ORIGINAL_DATA", "writeViewer truncated data.js despite index.html failure");
  }

  require(QFile::setPermissions(indexPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadUser
                                               | QFileDevice::WriteUser),
          "failed to restore index.html write permissions");
  require(binarization_compare::writeViewer(QDir(tmp.path()), false, {}),
          "writeViewer failed after restoring index.html permissions");
}

void testViewerUsesCurrentMethodsForCachedPages() {
  QTemporaryDir tmp;
  const QDir out(tmp.path());
  require(tmp.isValid() && out.mkdir("page"), "failed to create page folder");
  QFile info(out.filePath("page/info.json"));
  const QByteArray cached = R"({"mode":"colors","results":[{"id":"keep","group":"old"},{"id":"retired"}]})";
  require(info.open(QIODevice::WriteOnly) && info.write(cached) == cached.size(), "failed to seed page");
  info.close();

  require(binarization_compare::writeViewer(out, true, {{"keep", "kmeans"}}), "failed to write viewer");
  QFile data(out.filePath("data.js"));
  require(data.open(QIODevice::ReadOnly), "failed to read viewer data");
  const auto content = data.readAll();
  require(content.contains("keep") && content.contains("kmeans"), "current method or group missing");
  require(!content.contains("retired") && !content.contains("old"), "obsolete method or group still shown");
  require(info.open(QIODevice::ReadOnly) && info.readAll() == cached, "viewer modified cached page");
}
}  // namespace

int main() {
  try {
    testWriteViewerPreservesDataOnReadOnlyIndex();
    testViewerUsesCurrentMethodsForCachedPages();
  } catch (const std::exception& e) {
    std::cerr << "Test failed: " << e.what() << '\n';
    return 1;
  } catch (...) {
    std::cerr << "Test failed with unknown exception\n";
    return 1;
  }
  return 0;
}
