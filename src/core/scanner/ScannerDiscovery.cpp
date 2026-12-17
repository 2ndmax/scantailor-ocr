// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ScannerDiscovery.h"

#include <QFileInfo>
#include <QStringList>
#include <utility>

#include "ScannerProtocol.h"

ScannerClient::Discovery::Discovery(ScannerClient& client) : QObject(&client), m_client(client) {
  m_listTimer = new QTimer(this);
  m_listTimer->setSingleShot(true);
  connect(m_listTimer, &QTimer::timeout, this, [this]() {
    if (!m_listingActive) {
      return;
    }
    for (const auto& probe : m_listProbes) {
      if (!probe->settled) {
        probe->error
            = ScannerClient::tr("Scanner discovery (%1) timed out.").arg(scanner_protocol::archToWire(probe->arch));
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

ScannerClient::Discovery::~Discovery() {
  cleanupListProbes();
}

void ScannerClient::Discovery::start() {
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
      QByteArray line;
      while (scanner_protocol::takeLine(rawProbe->buffer, line)) {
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
        rawProbe->error = ScannerClient::tr("Scanner helper (%1) exited unexpectedly (code %2).")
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
        rawProbe->error = ScannerClient::tr("Could not start scanner helper (%1).")
                              .arg(scanner_protocol::archToWire(rawProbe->arch));
        finishListProbe(*rawProbe);
      }
    });

    m_listProbes.push_back(std::move(probe));
    proc->start(exePath, QStringList());
    if (proc->state() != QProcess::NotRunning) {
      const qint64 listId = m_client.m_nextId++;
      const qint64 quitId = m_client.m_nextId++;
      proc->write(scanner_protocol::makeListRequest(listId));
      proc->write(scanner_protocol::makeQuitRequest(quitId));
      proc->closeWriteChannel();
    }
  };

  launchProbe(ScannerArch::X64, m_client.m_helpers.x64);
  launchProbe(ScannerArch::X86, m_client.m_helpers.x86);

  if (m_listProbes.empty()) {
    m_listingActive = false;
    emit m_client.sourcesListed({}, ScannerClient::tr("No TWAIN scanner helper executables could be started."));
    return;
  }

  m_listTimer->start(m_client.m_listTimeoutMs);
}

bool ScannerClient::Discovery::handleListProbeLine(ListProbe& probe, const QByteArray& line) {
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
    probe.error = msg.error.isEmpty() ? ScannerClient::tr("Failed to list scanners.") : msg.error;
  }
  probe.gotResponse = true;
  return true;
}

void ScannerClient::Discovery::finishListProbe(ListProbe& probe) {
  if (probe.settled) {
    return;
  }
  if (!probe.gotResponse && probe.error.isEmpty()) {
    probe.error = ScannerClient::tr("Scanner helper (%1) closed without returning a scanner list.")
                      .arg(scanner_protocol::archToWire(probe.arch));
  }
  probe.settled = true;
  checkListFinished();
}

void ScannerClient::Discovery::checkListFinished() {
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
  emit m_client.sourcesListed(merged, warnings.join(QLatin1Char('\n')));
}

void ScannerClient::Discovery::cleanupListProbes() {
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
