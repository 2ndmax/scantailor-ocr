// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_PROJECTLOCK_H_
#define SCANTAILOR_CORE_PROJECTLOCK_H_

#include <QCoreApplication>
#include <QLockFile>
#include <QString>
#include <memory>

/**
 * Advisory cross-process lock (<project>.ScanTailor.lock via QLockFile) shared by the GUI and CLI
 * to prevent concurrent writes from silently overwriting each other (D-15).
 */
class ProjectLock {
  Q_DECLARE_TR_FUNCTIONS(ProjectLock)

 public:
  struct LockInfo {
    qint64 pid = 0;
    QString hostname;
    QString appName;
    bool permissionError = false;
  };

  ProjectLock() = default;
  ~ProjectLock();

  ProjectLock(const ProjectLock&) = delete;
  ProjectLock& operator=(const ProjectLock&) = delete;

  ProjectLock(ProjectLock&&) noexcept = default;
  ProjectLock& operator=(ProjectLock&&) noexcept = default;

  /** Returns the lock file path for \p projectFile (<projectFile>.lock). */
  static QString lockFilePath(const QString& projectFile);

  /**
   * Acquires the lock for \p projectFile. Releases any previously held lock first.
   * Returns true on success; on failure, fills \p holder (if non-null) and returns false.
   */
  bool acquire(const QString& projectFile, LockInfo* holder = nullptr);

  /** Releases the currently held lock, if any. */
  void release();

  bool isLocked() const { return m_lockFile != nullptr; }

  bool holdsLockFor(const QString& projectFile) const;

  const QString& projectFile() const { return m_projectFile; }

  /**
   * Checks whether \p projectFile is currently locked by another process without keeping the lock.
   * Returns true if locked by another process (filling \p holder), false if free.
   */
  static bool isLockedByOther(const QString& projectFile, LockInfo* holder = nullptr);

  /** Formats a user-facing message explaining why \p projectFile could not be locked. */
  static QString formatLockedMessage(const QString& projectFile, const LockInfo& holder);

 private:
  std::unique_ptr<QLockFile> m_lockFile;
  QString m_projectFile;
};

#endif  // SCANTAILOR_CORE_PROJECTLOCK_H_
