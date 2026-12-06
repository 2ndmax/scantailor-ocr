// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ProjectLock.h"

#include <QDir>
#include <QFileInfo>

namespace {
QString canonicalKey(const QString& projectFile) {
  return QDir::cleanPath(QFileInfo(projectFile).absoluteFilePath());
}
}  // namespace

ProjectLock::~ProjectLock() {
  release();
}

QString ProjectLock::lockFilePath(const QString& projectFile) {
  return QFileInfo(projectFile).absoluteFilePath() + QStringLiteral(".lock");
}

bool ProjectLock::holdsLockFor(const QString& projectFile) const {
  if (!m_lockFile || projectFile.trimmed().isEmpty()) {
    return false;
  }
#ifdef Q_OS_WIN
  return m_projectFile.compare(canonicalKey(projectFile), Qt::CaseInsensitive) == 0;
#else
  return m_projectFile == canonicalKey(projectFile);
#endif
}

bool ProjectLock::acquire(const QString& projectFile, LockInfo* holder) {
  if (holdsLockFor(projectFile)) {
    return true;
  }
  release();

  if (projectFile.trimmed().isEmpty()) {
    return false;
  }

  const QString key = canonicalKey(projectFile);

  auto lock = std::make_unique<QLockFile>(lockFilePath(projectFile));
  // 0 disables time-based staleness: locks of live processes (e.g. a project open in the GUI for
  // hours) stay valid, while locks of dead PIDs are automatically cleaned up by QLockFile.
  lock->setStaleLockTime(0);
  if (lock->tryLock(0)) {
    m_lockFile = std::move(lock);
    m_projectFile = key;
    return true;
  }

  if (holder) {
    *holder = LockInfo{};
    if (lock->error() == QLockFile::PermissionError) {
      holder->permissionError = true;
    } else {
      lock->getLockInfo(&holder->pid, &holder->hostname, &holder->appName);
    }
  }
  return false;
}

void ProjectLock::release() {
  if (m_lockFile) {
    m_lockFile->unlock();
    m_lockFile.reset();
  }
  m_projectFile.clear();
}

bool ProjectLock::isLockedByOther(const QString& projectFile, LockInfo* holder) {
  ProjectLock probe;
  if (probe.acquire(projectFile, holder)) {
    probe.release();
    return false;
  }
  return true;
}

QString ProjectLock::formatLockedMessage(const QString& projectFile, const LockInfo& holder) {
  const QString path = QDir::toNativeSeparators(projectFile);
  if (holder.permissionError) {
    return tr("Could not create the lock file for %1. Check write permissions for its folder.").arg(path);
  }
  if (!holder.appName.isEmpty() && (holder.pid > 0)) {
    return tr("The project is currently open in %1 (PID %2): %3. Close it there first.")
        .arg(holder.appName)
        .arg(holder.pid)
        .arg(path);
  }
  if (holder.pid > 0) {
    return tr("The project is currently locked by another process (PID %1): %2. Close it there first.")
        .arg(holder.pid)
        .arg(path);
  }
  return tr("The project is currently locked by another process: %1. Close it there first.").arg(path);
}
