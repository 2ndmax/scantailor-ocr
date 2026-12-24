// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "AtomicFilePublish.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTemporaryFile>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#ifdef Q_OS_LINUX
#include <sys/syscall.h>
#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE (1U << 0)
#endif
#endif
#endif

namespace atomic_publish {
namespace {

QString nativePath(const QString& path) {
  return QDir::toNativeSeparators(path);
}

#ifdef Q_OS_WIN

std::wstring toWinPath(const QString& path) {
  QString native = QDir::toNativeSeparators(QDir::cleanPath(QFileInfo(path).absoluteFilePath()));
  if ((native.size() >= MAX_PATH) && !native.startsWith(QStringLiteral("\\\\?\\"))) {
    if (native.startsWith(QStringLiteral("\\\\"))) {
      native = QStringLiteral("\\\\?\\UNC\\") + native.mid(2);
    } else {
      native = QStringLiteral("\\\\?\\") + native;
    }
  }
  return native.toStdWString();
}

QString formatWinError(const DWORD code) {
  wchar_t* buffer = nullptr;
  const DWORD len
      = ::FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                         nullptr, code, 0, reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
  QString text;
  if ((len != 0) && (buffer != nullptr)) {
    text = QString::fromWCharArray(buffer, static_cast<int>(len)).trimmed();
    ::LocalFree(buffer);
  }
  return text;
}

PublishResult moveNoReplaceWin(const QString& sourcePath, const QString& targetPath) {
  const std::wstring srcW = toWinPath(sourcePath);
  const std::wstring dstW = toWinPath(targetPath);
  // MoveFileExW without MOVEFILE_REPLACE_EXISTING maps to NtSetInformationFile(FileRenameInformation)
  // with ReplaceIfExists = FALSE, atomically failing if the destination already exists.
  if (::MoveFileExW(srcW.c_str(), dstW.c_str(), 0) != 0) {
    return {PublishStatus::OK, {}};
  }
  const DWORD err = ::GetLastError();
  if ((err == ERROR_ALREADY_EXISTS) || (err == ERROR_FILE_EXISTS)) {
    return {PublishStatus::ALREADY_EXISTS, formatWinError(err)};
  }
  // Renaming onto an existing directory or symlink can report ERROR_ACCESS_DENIED on Windows.
  if (err == ERROR_ACCESS_DENIED) {
    const QFileInfo targetInfo(targetPath);
    if (targetInfo.exists() || targetInfo.isSymLink()) {
      return {PublishStatus::ALREADY_EXISTS, formatWinError(err)};
    }
  }
  return {PublishStatus::FAILED, formatWinError(err)};
}

#else  // POSIX

QString formatErrno(const int err) {
  return QString::fromLocal8Bit(std::strerror(err));
}

PublishResult linkAndUnlinkPosix(const QByteArray& srcBytes, const QByteArray& dstBytes) {
  if (::link(srcBytes.constData(), dstBytes.constData()) == 0) {
    ::unlink(srcBytes.constData());
    return {PublishStatus::OK, {}};
  }
  const int err = errno;
  if (err == EEXIST) {
    return {PublishStatus::ALREADY_EXISTS, formatErrno(err)};
  }
  if ((err == EPERM) || (err == EOPNOTSUPP) || (err == EXDEV) || (err == ENOSYS) || (err == EMLINK)) {
    return {PublishStatus::UNSUPPORTED, formatErrno(err)};
  }
  return {PublishStatus::FAILED, formatErrno(err)};
}

PublishResult publishNoReplacePosix(const QString& sourcePath, const QString& targetPath, const bool isDir) {
  const QByteArray srcBytes = QFile::encodeName(sourcePath);
  const QByteArray dstBytes = QFile::encodeName(targetPath);

#if defined(Q_OS_LINUX) && defined(SYS_renameat2)
  if (::syscall(SYS_renameat2, AT_FDCWD, srcBytes.constData(), AT_FDCWD, dstBytes.constData(), RENAME_NOREPLACE) == 0) {
    return {PublishStatus::OK, {}};
  }
  {
    const int err = errno;
    if (err == EEXIST) {
      return {PublishStatus::ALREADY_EXISTS, formatErrno(err)};
    }
    if ((err != ENOSYS) && (err != EINVAL) && (err != EOPNOTSUPP)) {
      return {PublishStatus::FAILED, formatErrno(err)};
    }
  }
#elif defined(Q_OS_DARWIN)
  if (::renamex_np(srcBytes.constData(), dstBytes.constData(), RENAME_EXCL) == 0) {
    return {PublishStatus::OK, {}};
  }
  {
    const int err = errno;
    if (err == EEXIST) {
      return {PublishStatus::ALREADY_EXISTS, formatErrno(err)};
    }
    if ((err != ENOTSUP) && (err != EINVAL) && (err != ENOSYS)) {
      return {PublishStatus::FAILED, formatErrno(err)};
    }
  }
#endif

  if (!isDir) {
    return linkAndUnlinkPosix(srcBytes, dstBytes);
  }
  return {PublishStatus::UNSUPPORTED, QString()};
}

#endif

QString publishFailureMessage(const QString& targetPath, const PublishResult& result) {
  switch (result.status) {
    case PublishStatus::OK:
      return QString();
    case PublishStatus::ALREADY_EXISTS:
      return QCoreApplication::translate("AtomicFilePublish", "The target already exists: %1")
          .arg(nativePath(targetPath));
    case PublishStatus::UNSUPPORTED:
      return QCoreApplication::translate("AtomicFilePublish",
                                         "The filesystem does not support atomic non-overwriting writes for %1.")
          .arg(nativePath(targetPath));
    case PublishStatus::FAILED: {
      QString msg = QCoreApplication::translate("AtomicFilePublish", "Could not write %1.").arg(nativePath(targetPath));
      if (!result.detail.isEmpty()) {
        msg += QLatin1Char(' ') + result.detail;
      }
      return msg;
    }
  }
  return QString();
}

}  // namespace

PublishResult publishFileNoOverwrite(const QString& sourcePath, const QString& targetPath) {
#ifdef Q_OS_WIN
  return moveNoReplaceWin(sourcePath, targetPath);
#else
  return publishNoReplacePosix(sourcePath, targetPath, /*isDir=*/false);
#endif
}

PublishResult publishDirNoOverwrite(const QString& sourceDir, const QString& targetDir) {
#ifdef Q_OS_WIN
  return moveNoReplaceWin(sourceDir, targetDir);
#else
  return publishNoReplacePosix(sourceDir, targetDir, /*isDir=*/true);
#endif
}

StagedFile::StagedFile(const QString& targetPath, const bool allowOverwrite)
    : m_targetPath(targetPath), m_allowOverwrite(allowOverwrite) {}

StagedFile::~StagedFile() {
  cancel();
}

bool StagedFile::open() {
  m_errorString.clear();
  if (m_allowOverwrite) {
    m_saveFile = std::make_unique<QSaveFile>(m_targetPath);
    if (!m_saveFile->open(QIODevice::WriteOnly)) {
      m_errorString = m_saveFile->errorString();
      m_saveFile.reset();
      return false;
    }
    return true;
  }

  m_tempFile = std::make_unique<QTemporaryFile>(m_targetPath + QStringLiteral(".tmp-XXXXXX"));
  if (!m_tempFile->open()) {
    m_errorString = m_tempFile->errorString();
    m_tempFile.reset();
    return false;
  }
  return true;
}

QIODevice* StagedFile::device() {
  if (m_saveFile) {
    return m_saveFile.get();
  }
  return m_tempFile.get();
}

bool StagedFile::commit(QString* errorMessage, PublishStatus* statusOut) {
  if (m_allowOverwrite) {
    if (!m_saveFile) {
      if (statusOut) {
        *statusOut = PublishStatus::FAILED;
      }
      return false;
    }
    if (m_saveFile->commit()) {
      m_saveFile.reset();
      if (statusOut) {
        *statusOut = PublishStatus::OK;
      }
      return true;
    }
    m_errorString = m_saveFile->errorString();
    m_saveFile.reset();
    if (statusOut) {
      *statusOut = PublishStatus::FAILED;
    }
    if (errorMessage) {
      *errorMessage = publishFailureMessage(m_targetPath, {PublishStatus::FAILED, m_errorString});
    }
    return false;
  }

  if (!m_tempFile) {
    if (statusOut) {
      *statusOut = PublishStatus::FAILED;
    }
    return false;
  }
  if (!m_tempFile->flush()) {
    m_errorString = m_tempFile->errorString();
    m_tempFile.reset();
    if (statusOut) {
      *statusOut = PublishStatus::FAILED;
    }
    if (errorMessage) {
      *errorMessage = publishFailureMessage(m_targetPath, {PublishStatus::FAILED, m_errorString});
    }
    return false;
  }
  const QString tempPath = m_tempFile->fileName();
#ifndef Q_OS_WIN
  // Match QSaveFile permissions (umask-respecting 0666) instead of QTemporaryFile's 0600.
  const mode_t mask = ::umask(0);
  ::umask(mask);
  ::chmod(QFile::encodeName(tempPath).constData(), 0666 & ~mask);
#endif
  // On Windows, QTemporaryFile::close() keeps the OS handle open until the object is destroyed.
  // Disarm auto-remove, destroy the handle so MoveFileExW can rename it, and remove tempPath
  // explicitly if publication fails.
  m_tempFile->setAutoRemove(false);
  m_tempFile->close();
  m_tempFile.reset();

  const PublishResult result = publishFileNoOverwrite(tempPath, m_targetPath);
  if (statusOut) {
    *statusOut = result.status;
  }
  if (result.status == PublishStatus::OK) {
    return true;
  }

  // Only remove our own temporary file; never touch the target.
  QFile::remove(tempPath);
  m_errorString = publishFailureMessage(m_targetPath, result);
  if (errorMessage) {
    *errorMessage = m_errorString;
  }
  return false;
}

void StagedFile::cancel() {
  if (m_saveFile) {
    m_saveFile->cancelWriting();
    m_saveFile.reset();
  }
  if (m_tempFile) {
    // QTemporaryFile deletes only its own temporary file on destruction.
    m_tempFile.reset();
  }
}

}  // namespace atomic_publish
