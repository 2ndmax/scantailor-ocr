// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ScannerSession.h"

#include <QFileInfo>
#include <QPointer>
#include <QScopeGuard>
#include <QStringList>
#include <utility>

#include "ScannerProtocol.h"

ScannerClient::Session::Session(ScannerClient& client) : QObject(&client), m_client(client) {
  m_commandTimer = new QTimer(this);
  m_commandTimer->setSingleShot(true);
  connect(m_commandTimer, &QTimer::timeout, this, &ScannerClient::Session::onSessionTimeout);
}

ScannerClient::Session::~Session() {
  stopProcess((m_callbackDepth > 0) ? StopMode::Immediate : StopMode::Graceful);
}

void ScannerClient::Session::clearPendingCommand() {
  m_commandTimer->stop();
  m_pendingCommand = PendingCommand::None;
  m_pendingId = -1;
}

void ScannerClient::Session::resetSource() {
  m_sessionOpen = false;
  m_currentSource = ScannerInfo{};
  m_capabilities = ScannerCapabilities{};
}

void ScannerClient::Session::openSource(const ScannerInfo& source) {
  if (!source.isValid()) {
    emit m_client.errorOccurred(ScannerClient::tr("No scanner selected."));
    return;
  }

  if (m_sessionProcess && m_sessionArch != source.arch) {
    stopProcess(StopMode::Graceful);
  }

  if (!m_sessionProcess || m_sessionProcess->state() != QProcess::Running) {
    QString startErr;
    if (!startSessionHelper(source.arch, &startErr)) {
      emit m_client.errorOccurred(startErr);
      return;
    }
  }

  m_sessionOpen = false;
  m_pendingSource = source;
  m_capabilities = ScannerCapabilities{};
  const qint64 reqId = m_client.m_nextId++;
  sendCommandToSession(scanner_protocol::makeOpenRequest(reqId, source.name), PendingCommand::Open, reqId);
}

void ScannerClient::Session::preview(const QString& outputPath, int dpi) {
  if (outputPath.isEmpty()) {
    emit m_client.errorOccurred(ScannerClient::tr("Preview output path is empty."));
    return;
  }
  const qint64 reqId = m_client.m_nextId++;
  sendCommandToSession(scanner_protocol::makePreviewRequest(reqId, outputPath, dpi), PendingCommand::Preview, reqId);
}

void ScannerClient::Session::scan(const ScanRequest& request) {
  if (request.outputPath.isEmpty()) {
    emit m_client.errorOccurred(ScannerClient::tr("Scan output path is empty."));
    return;
  }

  ScanRequest clamped = request;
  if (clamped.areaMm.isValid() && m_capabilities.isValid()) {
    clamped.areaMm = scanner_protocol::clampScanAreaMm(clamped.areaMm, m_capabilities.physicalWidthMm,
                                                       m_capabilities.physicalHeightMm);
  }

  const qint64 reqId = m_client.m_nextId++;
  sendCommandToSession(scanner_protocol::makeScanRequest(reqId, clamped), PendingCommand::Scan, reqId);
}

void ScannerClient::Session::closeSource() {
  if (!m_sessionProcess || m_sessionProcess->state() != QProcess::Running) {
    resetSource();
    return;
  }
  if (isBusy()) {
    return;
  }
  resetSource();
  const qint64 reqId = m_client.m_nextId++;
  sendCommandToSession(scanner_protocol::makeCloseRequest(reqId), PendingCommand::Close, reqId);
}

void ScannerClient::Session::shutdown() {
  stopProcess(StopMode::Graceful);
}

bool ScannerClient::Session::startSessionHelper(ScannerArch arch, QString* errorOut) {
  const QString helperPath = (arch == ScannerArch::X64) ? m_client.m_helpers.x64 : m_client.m_helpers.x86;
  if (helperPath.isEmpty()) {
    if (errorOut) {
      *errorOut = ScannerClient::tr("The %1 scanner helper is not installed.").arg(scanner_protocol::archToWire(arch));
    }
    return false;
  }

  // Start the process before connecting signals so a synchronous FailedToStart cannot
  // destroy the QProcess via onSessionProcessError() while start()/waitForStarted() runs.
  auto process = std::make_unique<QProcess>();
  process->setWorkingDirectory(QFileInfo(helperPath).absolutePath());
  process->start(helperPath, QStringList());
  if (!process->waitForStarted(5000)) {
    if (errorOut) {
      *errorOut = ScannerClient::tr("Failed to start scanner helper (%1).").arg(scanner_protocol::archToWire(arch));
    }
    return false;
  }

  ++m_sessionGeneration;
  m_shuttingDown = false;
  m_stdoutBuffer.clear();
  m_sessionArch = arch;
  m_sessionProcess = std::move(process);

  connect(m_sessionProcess.get(), &QProcess::readyReadStandardOutput, this,
          &ScannerClient::Session::onSessionReadyRead);
  connect(m_sessionProcess.get(), &QProcess::finished, this, &ScannerClient::Session::onSessionFinished);
  connect(m_sessionProcess.get(), &QProcess::errorOccurred, this, &ScannerClient::Session::onSessionProcessError);
  return true;
}

void ScannerClient::Session::stopProcess(StopMode mode) {
  ++m_sessionGeneration;
  clearPendingCommand();
  resetSource();
  m_pendingSource = ScannerInfo{};
  m_stdoutBuffer.clear();

  if (!m_sessionProcess) {
    return;
  }

  const bool deferDelete = (m_callbackDepth > 0);
  m_shuttingDown = true;
  QProcess* proc = m_sessionProcess.release();
  proc->disconnect(this);
  bool kill = mode == StopMode::Immediate && proc->state() != QProcess::NotRunning;
  if (mode == StopMode::Graceful && proc->state() == QProcess::Running) {
    proc->write(scanner_protocol::makeQuitRequest(m_client.m_nextId++));
    proc->closeWriteChannel();
    if (!proc->waitForFinished(1500)) {
      proc->terminate();
      kill = !proc->waitForFinished(1000);
    }
  }
  if (kill) {
    proc->kill();
    proc->waitForFinished(500);
  }
  if (deferDelete) {
    // Keep parentless so synchronous ~Session() cannot defeat deferred deletion while a callback unwinds.
    proc->deleteLater();
  } else {
    delete proc;
  }
  m_shuttingDown = false;
}

void ScannerClient::Session::sendCommandToSession(const QByteArray& line, PendingCommand cmd, qint64 id) {
  m_pendingCommand = cmd;
  m_pendingId = id;
  m_commandTimer->start(m_client.m_commandTimeoutMs);
  m_sessionProcess->write(line);
}

void ScannerClient::Session::onSessionReadyRead() {
  ++m_callbackDepth;
  const auto guard = qScopeGuard([self = QPointer<Session>(this)]() {
    if (self) {
      --self->m_callbackDepth;
    }
  });
  drainStdout(/*includeTrailing=*/false);
}

void ScannerClient::Session::drainStdout(bool includeTrailing) {
  if (!m_sessionProcess) {
    return;
  }
  const quint64 gen = m_sessionGeneration;
  QPointer<Session> self(this);
  m_stdoutBuffer.append(m_sessionProcess->readAllStandardOutput());
  QByteArray line;
  while (scanner_protocol::takeLine(m_stdoutBuffer, line)) {
    processSessionLine(line);
    if (!self || (m_sessionGeneration != gen)) {
      return;
    }
  }
  if (includeTrailing && !m_stdoutBuffer.isEmpty()) {
    const QByteArray trailing = m_stdoutBuffer;
    m_stdoutBuffer.clear();
    processSessionLine(trailing);
  }
}

void ScannerClient::Session::processSessionLine(const QByteArray& line) {
  if (line.trimmed().isEmpty()) {
    return;
  }

  const scanner_protocol::HelperMessage msg = scanner_protocol::parseMessageLine(line);
  if (msg.kind == scanner_protocol::HelperMessage::Kind::Progress) {
    if (msg.id == m_pendingId) {
      emit m_client.scanProgress(msg.stage);
    }
    return;
  }

  if (msg.kind != scanner_protocol::HelperMessage::Kind::Response) {
    return;
  }
  if (m_pendingCommand == PendingCommand::None || msg.id != m_pendingId) {
    return;
  }

  const PendingCommand completedCmd = m_pendingCommand;
  clearPendingCommand();

  if (!msg.ok) {
    if (completedCmd == PendingCommand::Open) {
      m_sessionOpen = false;
      m_currentSource = ScannerInfo{};
      m_pendingSource = ScannerInfo{};
    }
    emit m_client.errorOccurred(msg.error.isEmpty() ? ScannerClient::tr("Scanner command failed.") : msg.error);
    return;
  }

  switch (completedCmd) {
    case PendingCommand::Open: {
      m_capabilities = scanner_protocol::parseCapabilities(msg.payload);
      m_currentSource = m_pendingSource;
      m_pendingSource = ScannerInfo{};
      m_sessionOpen = true;
      // Copy before emitting so subsequent slots stay valid if an earlier slot resets or destroys the session.
      const ScannerInfo openedSource = m_currentSource;
      const ScannerCapabilities openedCaps = m_capabilities;
      emit m_client.sessionOpened(openedSource, openedCaps);
      break;
    }
    case PendingCommand::Preview: {
      QString path;
      int w = 0;
      int h = 0;
      if (scanner_protocol::parsePreviewResult(msg.payload, &path, &w, &h)) {
        emit m_client.previewFinished(path, w, h);
      } else {
        emit m_client.errorOccurred(ScannerClient::tr("Invalid preview response from scanner helper."));
      }
      break;
    }
    case PendingCommand::Scan: {
      QString path;
      ScanAreaMm acceptedArea;
      if (scanner_protocol::parseScanResult(msg.payload, &path, &acceptedArea)) {
        emit m_client.scanFinished(path, acceptedArea);
      } else {
        emit m_client.errorOccurred(ScannerClient::tr("Invalid scan response from scanner helper."));
      }
      break;
    }
    case PendingCommand::Close:
    case PendingCommand::None:
      break;
  }
}

void ScannerClient::Session::onSessionFinished(int exitCode, QProcess::ExitStatus exitStatus) {
  ++m_callbackDepth;
  const auto guard = qScopeGuard([self = QPointer<Session>(this)]() {
    if (self) {
      --self->m_callbackDepth;
    }
  });
  if (m_shuttingDown) {
    return;
  }
  const quint64 gen = m_sessionGeneration;
  QPointer<Session> self(this);
  drainStdout(/*includeTrailing=*/true);
  if (!self || (m_sessionGeneration != gen)) {
    return;
  }
  const bool hadPending = (m_pendingCommand != PendingCommand::None);
  const bool hadSession = m_sessionOpen;
  stopProcess(StopMode::Immediate);

  if (hadPending || hadSession) {
    if (exitStatus != QProcess::NormalExit || exitCode != 0) {
      emit m_client.errorOccurred(
          ScannerClient::tr("Scanner helper process stopped unexpectedly (code %1).").arg(exitCode));
    } else if (hadPending) {
      emit m_client.errorOccurred(ScannerClient::tr("Scanner helper process closed before completing the command."));
    }
  }
}

void ScannerClient::Session::onSessionProcessError(QProcess::ProcessError error) {
  ++m_callbackDepth;
  const auto guard = qScopeGuard([self = QPointer<Session>(this)]() {
    if (self) {
      --self->m_callbackDepth;
    }
  });
  if (m_shuttingDown || !m_sessionProcess) {
    return;
  }
  if (error == QProcess::Crashed || error == QProcess::FailedToStart || error == QProcess::WriteError) {
    const QString detail = m_sessionProcess->errorString();
    const bool notify = (m_pendingCommand != PendingCommand::None) || m_sessionOpen;
    stopProcess(StopMode::Immediate);
    if (notify) {
      emit m_client.errorOccurred(ScannerClient::tr("Scanner helper error: %1").arg(detail));
    }
  }
}

void ScannerClient::Session::onSessionTimeout() {
  if (m_pendingCommand == PendingCommand::None) {
    return;
  }
  stopProcess(StopMode::Immediate);
  emit m_client.errorOccurred(ScannerClient::tr("Scanner operation timed out."));
}
