// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_ATOMICFILEPUBLISH_H_
#define SCANTAILOR_CORE_ATOMICFILEPUBLISH_H_

#include <QString>
#include <memory>

#include "NonCopyable.h"

class QIODevice;
class QSaveFile;
class QTemporaryFile;

namespace atomic_publish {

enum class PublishStatus {
  OK,
  ALREADY_EXISTS,
  UNSUPPORTED,
  FAILED,
};

struct PublishResult {
  PublishStatus status = PublishStatus::FAILED;
  QString detail;
};

/**
 * Atomically publishes an existing temporary file \p sourcePath at \p targetPath only if
 * \p targetPath does not already exist (file, directory, or symlink). Never overwrites
 * \p targetPath and fails with UNSUPPORTED if the OS/filesystem cannot guarantee atomic
 * no-replace semantics.
 */
PublishResult publishFileNoOverwrite(const QString& sourcePath, const QString& targetPath);

/**
 * Atomically publishes an existing temporary directory \p sourceDir at \p targetDir only if
 * \p targetDir does not already exist (file, directory, empty directory, or symlink). Never
 * overwrites \p targetDir and fails with UNSUPPORTED if the OS/filesystem cannot guarantee
 * atomic no-replace directory rename.
 */
PublishResult publishDirNoOverwrite(const QString& sourceDir, const QString& targetDir);

/**
 * Writes to a temporary file beside \p targetPath and publishes it on commit().
 * When \p allowOverwrite is true, delegates directly to QSaveFile (replacing an existing target).
 * When \p allowOverwrite is false, uses a QTemporaryFile and atomic no-replace publication so
 * an existing target is never overwritten and no partial file is ever visible at \p targetPath.
 */
class StagedFile {
  DECLARE_NON_COPYABLE(StagedFile)

 public:
  StagedFile(const QString& targetPath, bool allowOverwrite);
  ~StagedFile();

  bool open();

  QIODevice* device();

  bool commit(QString* errorMessage = nullptr, PublishStatus* statusOut = nullptr);

  void cancel();

  const QString& targetPath() const { return m_targetPath; }
  bool allowOverwrite() const { return m_allowOverwrite; }
  const QString& errorString() const { return m_errorString; }

 private:
  QString m_targetPath;
  bool m_allowOverwrite = true;
  QString m_errorString;
  std::unique_ptr<QSaveFile> m_saveFile;
  std::unique_ptr<QTemporaryFile> m_tempFile;
};

}  // namespace atomic_publish

#endif  // SCANTAILOR_CORE_ATOMICFILEPUBLISH_H_
