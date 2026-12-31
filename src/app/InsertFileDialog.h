// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_APP_INSERTFILEDIALOG_H_
#define SCANTAILOR_APP_INSERTFILEDIALOG_H_

#include <QFileDialog>
#include <memory>

class ProjectPages;

namespace insert_file_dialog {
std::unique_ptr<QFileDialog> create(QWidget* parent, const QString& directory, const ProjectPages& pages);
QStringList newFilesInOrder(const QStringList& selection, const ProjectPages& pages);
}  // namespace insert_file_dialog

#endif
