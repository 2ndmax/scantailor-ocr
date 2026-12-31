// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ScannerClient.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include "ScannerDiscovery.h"
#include "ScannerSession.h"

namespace {

QString executableCandidate(const QString& path) {
  if (path.isEmpty()) {
    return {};
  }
  const QFileInfo fi(path);
  return (fi.exists() && fi.isFile()) ? fi.absoluteFilePath() : QString();
}

}  // namespace

ScannerClient::ScannerClient(QObject* parent) : QObject(parent), m_helpers(findHelperExecutables()) {
  m_session = std::make_unique<Session>(*this);
  m_discovery = std::make_unique<Discovery>(*this);
}

ScannerClient::ScannerClient(const QString& x64HelperPath, const QString& x86HelperPath, QObject* parent)
    : ScannerClient(parent) {
  setHelperPaths(x64HelperPath, x86HelperPath);
}

ScannerClient::~ScannerClient() = default;

QString ScannerClient::defaultHelpersBaseDir() {
  return QCoreApplication::applicationDirPath();
}

ScannerClient::HelperPaths ScannerClient::findHelperExecutables(const QString& baseDir) {
  const QString root = baseDir.isEmpty() ? defaultHelpersBaseDir() : baseDir;
  HelperPaths paths;
  if (root.isEmpty()) {
    return paths;
  }
  const QDir dir(root);
#ifdef Q_OS_WIN
  paths.x64 = executableCandidate(dir.filePath(QStringLiteral("twain/x64/twain_helper_x64.exe")));
  paths.x86 = executableCandidate(dir.filePath(QStringLiteral("twain/x86/twain_helper_x86.exe")));
#else
  paths.x64 = executableCandidate(dir.filePath(QStringLiteral("twain/x64/twain_helper_x64")));
  paths.x86 = executableCandidate(dir.filePath(QStringLiteral("twain/x86/twain_helper_x86")));
#endif
  return paths;
}

bool ScannerClient::hasAvailableHelpers(const QString& baseDir) {
  return findHelperExecutables(baseDir).hasAny();
}

void ScannerClient::setHelperPaths(const QString& x64HelperPath, const QString& x86HelperPath) {
  m_helpers.x64 = executableCandidate(x64HelperPath);
  m_helpers.x86 = executableCandidate(x86HelperPath);
}

void ScannerClient::setCommandTimeoutMs(int timeoutMs) {
  m_commandTimeoutMs = qMax(100, timeoutMs);
}

void ScannerClient::setListTimeoutMs(int timeoutMs) {
  m_listTimeoutMs = qMax(100, timeoutMs);
}

bool ScannerClient::isBusy() const {
  return m_session->isBusy();
}
bool ScannerClient::isSessionOpen() const {
  return m_session->isSessionOpen();
}
const ScannerInfo& ScannerClient::currentSource() const {
  return m_session->currentSource();
}
const ScannerCapabilities& ScannerClient::currentCapabilities() const {
  return m_session->currentCapabilities();
}

bool ScannerClient::readyForCommand(bool requireOpenSession) {
  if (isBusy()) {
    emit errorOccurred(tr("A scanner operation is already in progress."));
    return false;
  }
  if (requireOpenSession && !m_session->canAcquire()) {
    emit errorOccurred(tr("No open scanner session."));
    return false;
  }
  return true;
}

void ScannerClient::listSources() {
  if (!readyForCommand()) {
    return;
  }
  if (!m_helpers.hasAny()) {
    emit sourcesListed({}, tr("No TWAIN scanner helper executables were found."));
    return;
  }

  // Close any idle open session before enumerating so exclusive TWAIN drivers remain free.
  m_session->shutdown();
  m_discovery->start();
}

void ScannerClient::openSource(const ScannerInfo& source) {
  if (readyForCommand()) {
    m_session->openSource(source);
  }
}

void ScannerClient::preview(const QString& outputPath, int dpi) {
  if (readyForCommand(true)) {
    m_session->preview(outputPath, dpi);
  }
}

void ScannerClient::scan(const ScanRequest& request) {
  if (readyForCommand(true)) {
    m_session->scan(request);
  }
}

void ScannerClient::closeSource() {
  m_session->closeSource();
}

void ScannerClient::shutdown() {
  m_discovery->cancel();
  m_session->shutdown();
}
