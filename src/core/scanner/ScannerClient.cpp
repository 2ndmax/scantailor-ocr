// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ScannerClient.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStringList>
#include <QTimer>
#include <utility>

#include "ScannerProtocol.h"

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
  m_commandTimer = new QTimer(this);
  m_commandTimer->setSingleShot(true);
  connect(m_commandTimer, &QTimer::timeout, this, &ScannerClient::onSessionTimeout);

  m_listTimer = new QTimer(this);
  m_listTimer->setSingleShot(true);
  connect(m_listTimer, &QTimer::timeout, this, [this]() {
    if (!m_listingActive) {
      return;
    }
    for (const auto& probe : m_listProbes) {
      if (!probe->settled) {
        probe->error = tr("Scanner discovery (%1) timed out.").arg(scanner_protocol::archToWire(probe->arch));
        probe->settled = true;
        if (probe->process && probe->process->state() != QProcess::NotRunning) {
          probe->process->kill();
          probe->process->waitForFinished(500);
        }
      }
    }
    checkListFinished();
  });
}

ScannerClient::ScannerClient(QString x64HelperPath, QString x86HelperPath, QObject* parent) : ScannerClient(parent) {
  setHelperPaths(std::move(x64HelperPath), std::move(x86HelperPath));
}

ScannerClient::~ScannerClient() {
  cleanupListProbes();
  shutdown();
}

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

void ScannerClient::listSources() {
  if (isBusy()) {
    emit errorOccurred(tr("A scanner operation is already in progress."));
    return;
  }
  if (!m_helpers.hasAny()) {
    emit sourcesListed({}, tr("No TWAIN scanner helper executables were found."));
    return;
  }

  // Close any idle open session before enumerating so exclusive TWAIN drivers remain free.
  if (m_sessionProcess) {
    stopSessionProcessGracefully();
  }

  cleanupListProbes();
  m_listingActive = true;

  auto launchProbe = [this](ScannerArch arch, const QString& exePath) {
    if (exePath.isEmpty()) {
      return;
    }
    auto probe = std::make_unique<ListProbe>();
    probe->arch = arch;
    probe->process = std::make_unique<QProcess>();
    probe->process->setWorkingDirectory(QFileInfo(exePath).absolutePath());
    ListProbe* rawProbe = probe.get();
    QProcess* proc = probe->process.get();

    connect(proc, &QProcess::readyReadStandardOutput, this, [this, rawProbe]() {
      if (!m_listingActive || rawProbe->settled || !rawProbe->process) {
        return;
      }
      rawProbe->buffer.append(rawProbe->process->readAllStandardOutput());
      qsizetype nl = -1;
      while ((nl = rawProbe->buffer.indexOf('\n')) >= 0) {
        QByteArray line = rawProbe->buffer.left(nl);
        rawProbe->buffer.remove(0, nl + 1);
        if (line.endsWith('\r')) {
          line.chop(1);
        }
        if (handleListProbeLine(*rawProbe, line)) {
          finishListProbe(*rawProbe);
          return;
        }
      }
    });

    connect(proc, &QProcess::finished, this, [this, rawProbe](int exitCode, QProcess::ExitStatus exitStatus) {
      if (!m_listingActive || rawProbe->settled) {
        return;
      }
      if (!rawProbe->buffer.isEmpty()) {
        const QByteArray trailing = rawProbe->buffer;
        rawProbe->buffer.clear();
        if (handleListProbeLine(*rawProbe, trailing)) {
          finishListProbe(*rawProbe);
          return;
        }
      }
      if (!rawProbe->gotResponse && rawProbe->error.isEmpty()
          && (exitStatus != QProcess::NormalExit || exitCode != 0)) {
        rawProbe->error = tr("Scanner helper (%1) exited unexpectedly (code %2).")
                              .arg(scanner_protocol::archToWire(rawProbe->arch))
                              .arg(exitCode);
      }
      finishListProbe(*rawProbe);
    });

    connect(proc, &QProcess::errorOccurred, this, [this, rawProbe](QProcess::ProcessError err) {
      if (!m_listingActive || rawProbe->settled) {
        return;
      }
      if (err == QProcess::FailedToStart) {
        rawProbe->error = tr("Could not start scanner helper (%1).").arg(scanner_protocol::archToWire(rawProbe->arch));
        finishListProbe(*rawProbe);
      }
    });

    m_listProbes.push_back(std::move(probe));
    proc->start(exePath, QStringList());
    if (proc->state() != QProcess::NotRunning) {
      const qint64 listId = m_nextId++;
      const qint64 quitId = m_nextId++;
      proc->write(scanner_protocol::makeListRequest(listId));
      proc->write(scanner_protocol::makeQuitRequest(quitId));
      proc->closeWriteChannel();
    }
  };

  launchProbe(ScannerArch::X64, m_helpers.x64);
  launchProbe(ScannerArch::X86, m_helpers.x86);

  if (m_listProbes.empty()) {
    m_listingActive = false;
    emit sourcesListed({}, tr("No TWAIN scanner helper executables could be started."));
    return;
  }

  m_listTimer->start(m_listTimeoutMs);
}

void ScannerClient::openSource(const ScannerInfo& source) {
  if (isBusy()) {
    emit errorOccurred(tr("A scanner operation is already in progress."));
    return;
  }
  if (!source.isValid()) {
    emit errorOccurred(tr("No scanner selected."));
    return;
  }

  if (m_sessionProcess && m_sessionArch != source.arch) {
    stopSessionProcessGracefully();
  }

  if (!m_sessionProcess || m_sessionProcess->state() != QProcess::Running) {
    QString startErr;
    if (!startSessionHelper(source.arch, &startErr)) {
      emit errorOccurred(startErr);
      return;
    }
  }

  m_sessionOpen = false;
  m_pendingSource = source;
  m_capabilities = ScannerCapabilities{};
  const qint64 reqId = m_nextId++;
  sendCommandToSession(scanner_protocol::makeOpenRequest(reqId, source.name), PendingCommand::Open, reqId);
}

void ScannerClient::preview(const QString& outputPath, int dpi) {
  if (isBusy()) {
    emit errorOccurred(tr("A scanner operation is already in progress."));
    return;
  }
  if (!m_sessionOpen || !m_sessionProcess || m_sessionProcess->state() != QProcess::Running) {
    emit errorOccurred(tr("No open scanner session."));
    return;
  }
  if (outputPath.isEmpty()) {
    emit errorOccurred(tr("Preview output path is empty."));
    return;
  }
  const qint64 reqId = m_nextId++;
  sendCommandToSession(scanner_protocol::makePreviewRequest(reqId, outputPath, dpi), PendingCommand::Preview, reqId);
}

void ScannerClient::scan(const ScanRequest& request) {
  if (isBusy()) {
    emit errorOccurred(tr("A scanner operation is already in progress."));
    return;
  }
  if (!m_sessionOpen || !m_sessionProcess || m_sessionProcess->state() != QProcess::Running) {
    emit errorOccurred(tr("No open scanner session."));
    return;
  }
  if (request.outputPath.isEmpty()) {
    emit errorOccurred(tr("Scan output path is empty."));
    return;
  }

  ScanRequest clamped = request;
  if (clamped.areaMm.isValid() && m_capabilities.isValid()) {
    clamped.areaMm = scanner_protocol::clampScanAreaMm(clamped.areaMm, m_capabilities.physicalWidthMm,
                                                       m_capabilities.physicalHeightMm);
  }

  const qint64 reqId = m_nextId++;
  sendCommandToSession(scanner_protocol::makeScanRequest(reqId, clamped), PendingCommand::Scan, reqId);
}

void ScannerClient::closeSource() {
  if (!m_sessionProcess || m_sessionProcess->state() != QProcess::Running) {
    m_sessionOpen = false;
    m_currentSource = ScannerInfo{};
    m_capabilities = ScannerCapabilities{};
    return;
  }
  if (isBusy()) {
    return;
  }
  m_sessionOpen = false;
  m_currentSource = ScannerInfo{};
  m_capabilities = ScannerCapabilities{};
  const qint64 reqId = m_nextId++;
  sendCommandToSession(scanner_protocol::makeCloseRequest(reqId), PendingCommand::Close, reqId);
}

void ScannerClient::shutdown() {
  m_commandTimer->stop();
  m_pendingCommand = PendingCommand::None;
  m_pendingId = -1;
  stopSessionProcessGracefully();
}

bool ScannerClient::startSessionHelper(ScannerArch arch, QString* errorOut) {
  const QString helperPath = (arch == ScannerArch::X64) ? m_helpers.x64 : m_helpers.x86;
  if (helperPath.isEmpty()) {
    if (errorOut) {
      *errorOut = tr("The %1 scanner helper is not installed.").arg(scanner_protocol::archToWire(arch));
    }
    return false;
  }

  m_shuttingDown = false;
  m_stdoutBuffer.clear();
  m_sessionArch = arch;
  m_sessionProcess = std::make_unique<QProcess>();
  m_sessionProcess->setWorkingDirectory(QFileInfo(helperPath).absolutePath());

  connect(m_sessionProcess.get(), &QProcess::readyReadStandardOutput, this, &ScannerClient::onSessionReadyRead);
  connect(m_sessionProcess.get(), &QProcess::finished, this, &ScannerClient::onSessionFinished);
  connect(m_sessionProcess.get(), &QProcess::errorOccurred, this, &ScannerClient::onSessionProcessError);

  m_sessionProcess->start(helperPath, QStringList());
  if (!m_sessionProcess->waitForStarted(5000)) {
    if (errorOut) {
      *errorOut = tr("Failed to start scanner helper (%1).").arg(scanner_protocol::archToWire(arch));
    }
    m_sessionProcess.reset();
    return false;
  }
  return true;
}

void ScannerClient::stopSessionProcessGracefully() {
  m_sessionOpen = false;
  m_currentSource = ScannerInfo{};
  m_pendingSource = ScannerInfo{};
  m_capabilities = ScannerCapabilities{};
  m_stdoutBuffer.clear();

  if (!m_sessionProcess) {
    return;
  }

  m_shuttingDown = true;
  m_sessionProcess->disconnect(this);
  if (m_sessionProcess->state() == QProcess::Running) {
    m_sessionProcess->write(scanner_protocol::makeQuitRequest(m_nextId++));
    m_sessionProcess->closeWriteChannel();
    if (!m_sessionProcess->waitForFinished(1500)) {
      m_sessionProcess->terminate();
      if (!m_sessionProcess->waitForFinished(1000)) {
        m_sessionProcess->kill();
        m_sessionProcess->waitForFinished(500);
      }
    }
  }
  m_sessionProcess.reset();
  m_shuttingDown = false;
}

void ScannerClient::terminateSessionProcessNow() {
  m_commandTimer->stop();
  m_pendingCommand = PendingCommand::None;
  m_pendingId = -1;
  m_sessionOpen = false;
  m_currentSource = ScannerInfo{};
  m_pendingSource = ScannerInfo{};
  m_capabilities = ScannerCapabilities{};
  m_stdoutBuffer.clear();

  if (!m_sessionProcess) {
    return;
  }
  m_shuttingDown = true;
  m_sessionProcess->disconnect(this);
  if (m_sessionProcess->state() != QProcess::NotRunning) {
    m_sessionProcess->kill();
    m_sessionProcess->waitForFinished(500);
  }
  m_sessionProcess.reset();
  m_shuttingDown = false;
}

void ScannerClient::sendCommandToSession(const QByteArray& line, PendingCommand cmd, qint64 id) {
  m_pendingCommand = cmd;
  m_pendingId = id;
  m_commandTimer->start(m_commandTimeoutMs);
  m_sessionProcess->write(line);
}

void ScannerClient::onSessionReadyRead() {
  if (!m_sessionProcess) {
    return;
  }
  m_stdoutBuffer.append(m_sessionProcess->readAllStandardOutput());
  qsizetype nl = -1;
  while ((nl = m_stdoutBuffer.indexOf('\n')) >= 0) {
    QByteArray line = m_stdoutBuffer.left(nl);
    m_stdoutBuffer.remove(0, nl + 1);
    if (line.endsWith('\r')) {
      line.chop(1);
    }
    if (line.trimmed().isEmpty()) {
      continue;
    }

    const scanner_protocol::HelperMessage msg = scanner_protocol::parseMessageLine(line);
    if (msg.kind == scanner_protocol::HelperMessage::Kind::Progress) {
      if (msg.id == m_pendingId) {
        emit scanProgress(msg.stage);
      }
      continue;
    }

    if (msg.kind != scanner_protocol::HelperMessage::Kind::Response) {
      continue;
    }
    if (m_pendingCommand == PendingCommand::None || msg.id != m_pendingId) {
      continue;
    }

    const PendingCommand completedCmd = m_pendingCommand;
    m_commandTimer->stop();
    m_pendingCommand = PendingCommand::None;
    m_pendingId = -1;

    if (!msg.ok) {
      if (completedCmd == PendingCommand::Open) {
        m_sessionOpen = false;
        m_currentSource = ScannerInfo{};
        m_pendingSource = ScannerInfo{};
      }
      emit errorOccurred(msg.error.isEmpty() ? tr("Scanner command failed.") : msg.error);
      continue;
    }

    switch (completedCmd) {
      case PendingCommand::Open:
        m_capabilities = scanner_protocol::parseCapabilities(msg.payload);
        m_currentSource = m_pendingSource;
        m_pendingSource = ScannerInfo{};
        m_sessionOpen = true;
        emit sessionOpened(m_currentSource, m_capabilities);
        break;
      case PendingCommand::Preview: {
        QString path;
        int w = 0;
        int h = 0;
        if (scanner_protocol::parsePreviewResult(msg.payload, &path, &w, &h)) {
          emit previewFinished(path, w, h);
        } else {
          emit errorOccurred(tr("Invalid preview response from scanner helper."));
        }
        break;
      }
      case PendingCommand::Scan: {
        QString path;
        ScanAreaMm acceptedArea;
        if (scanner_protocol::parseScanResult(msg.payload, &path, &acceptedArea)) {
          emit scanFinished(path, acceptedArea);
        } else {
          emit errorOccurred(tr("Invalid scan response from scanner helper."));
        }
        break;
      }
      case PendingCommand::Close:
      case PendingCommand::None:
        break;
    }
  }
}

void ScannerClient::onSessionFinished(int exitCode, QProcess::ExitStatus exitStatus) {
  if (m_shuttingDown) {
    return;
  }
  const bool hadPending = (m_pendingCommand != PendingCommand::None);
  const bool hadSession = m_sessionOpen;
  terminateSessionProcessNow();

  if (hadPending || hadSession) {
    if (exitStatus != QProcess::NormalExit || exitCode != 0) {
      emit errorOccurred(tr("Scanner helper process stopped unexpectedly (code %1).").arg(exitCode));
    } else if (hadPending) {
      emit errorOccurred(tr("Scanner helper process closed before completing the command."));
    }
  }
}

void ScannerClient::onSessionProcessError(QProcess::ProcessError error) {
  if (m_shuttingDown || !m_sessionProcess) {
    return;
  }
  if (error == QProcess::Crashed || error == QProcess::FailedToStart || error == QProcess::WriteError) {
    const QString detail = m_sessionProcess->errorString();
    const bool notify = (m_pendingCommand != PendingCommand::None) || m_sessionOpen;
    terminateSessionProcessNow();
    if (notify) {
      emit errorOccurred(tr("Scanner helper error: %1").arg(detail));
    }
  }
}

void ScannerClient::onSessionTimeout() {
  if (m_pendingCommand == PendingCommand::None) {
    return;
  }
  terminateSessionProcessNow();
  emit errorOccurred(tr("Scanner operation timed out."));
}

bool ScannerClient::handleListProbeLine(ListProbe& probe, const QByteArray& line) {
  if (probe.settled || line.trimmed().isEmpty()) {
    return false;
  }
  const scanner_protocol::HelperMessage msg = scanner_protocol::parseMessageLine(line);
  if (msg.kind != scanner_protocol::HelperMessage::Kind::Response) {
    return false;
  }
  if (!msg.payload.contains(QStringLiteral("sources")) && msg.ok) {
    // Response for "quit" after "list".
    return false;
  }
  if (msg.ok) {
    probe.sources = scanner_protocol::parseListSources(msg.payload, probe.arch);
  } else {
    probe.error = msg.error.isEmpty() ? tr("Failed to list scanners.") : msg.error;
  }
  probe.gotResponse = true;
  return true;
}

void ScannerClient::finishListProbe(ListProbe& probe) {
  if (probe.settled) {
    return;
  }
  if (!probe.gotResponse && probe.error.isEmpty()) {
    probe.error = tr("Scanner helper (%1) closed without returning a scanner list.")
                      .arg(scanner_protocol::archToWire(probe.arch));
  }
  probe.settled = true;
  checkListFinished();
}

void ScannerClient::checkListFinished() {
  if (!m_listingActive) {
    return;
  }
  for (const auto& probe : m_listProbes) {
    if (!probe->settled) {
      return;
    }
  }

  m_listTimer->stop();
  m_listingActive = false;

  QList<ScannerInfo> x64Sources;
  QList<ScannerInfo> x86Sources;
  QStringList warnings;
  for (const auto& probe : m_listProbes) {
    if (probe->arch == ScannerArch::X64) {
      x64Sources.append(probe->sources);
    } else {
      x86Sources.append(probe->sources);
    }
    if (!probe->error.isEmpty()) {
      warnings.append(probe->error);
    }
  }

  cleanupListProbes();

  const QList<ScannerInfo> merged = scanner_protocol::deduplicateSources(x64Sources, x86Sources);
  emit sourcesListed(merged, warnings.join(QLatin1Char('\n')));
}

void ScannerClient::cleanupListProbes() {
  m_listTimer->stop();
  m_listingActive = false;
  for (const auto& probe : m_listProbes) {
    if (probe->process) {
      QProcess* proc = probe->process.release();
      proc->disconnect(this);
      if (proc->state() != QProcess::NotRunning) {
        proc->kill();
        proc->waitForFinished(500);
      }
      proc->deleteLater();
    }
  }
  m_listProbes.clear();
}
