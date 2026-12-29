// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_TOOLS_TOOLTEXTFILE_H_
#define SCANTAILOR_TOOLS_TOOLTEXTFILE_H_

#include <QByteArray>
#include <QFile>
#include <QIODevice>
#include <QString>
#include <iostream>

namespace tools {

inline bool writeTextFile(const QString& path,
                          const QString& content,
                          QString* error = nullptr,
                          const QIODevice::OpenMode mode = QIODevice::WriteOnly | QIODevice::Truncate) {
  QFile file(path);
  const QByteArray bytes = content.toUtf8();
  if (!file.open(mode) || (file.write(bytes) != bytes.size()) || !file.flush()
      || (file.error() != QFileDevice::NoError)) {
    if (error) {
      *error = QStringLiteral("Cannot write %1: %2").arg(path, file.errorString());
    } else {
      std::cerr << "Cannot write " << file.fileName().toStdString() << ": " << file.errorString().toStdString()
                << std::endl;
    }
    return false;
  }
  return true;
}

}  // namespace tools

#endif  // SCANTAILOR_TOOLS_TOOLTEXTFILE_H_
