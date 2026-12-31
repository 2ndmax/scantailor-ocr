// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "ScannerDiscovery.h"

#include <QFileInfo>
#include <QPointer>
#include <QScopeGuard>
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
    const quint64 gen = m_generation;
    QPointer<Discovery> self(this);
    // Mark probes settled and collect processes before waiting so reentrancy cannot invalidate iterators.
    std::vector<QPointer<QProcess>> toStop;
    for (const auto& probe : m_listProbes) {
      if (!probe->settled) {
        probe->error
            = ScannerClient::tr("Scanner discovery (%1) timed out.").arg(scanner_protocol::archToWire(probe->arch));
        probe->settled = true;
        if (probe->process && probe->process->state() != QProcess::NotRunning) {
          toStop.emplace_back(probe->process.get());
        }
      }
    }
    for (const QPointer<QProcess>& proc : toStop) {
      if (proc && proc->state() != QProcess::NotRunning) {
        proc->kill();
        proc->waitForFinished(500);
      }
      if (!self || (m_generation != gen) || !m_listingActive) {
        return;
      }
    }
    checkListFinished();
  });
}

ScannerClient::Discovery::~Discovery() {
  cleanupListProbes();
}

void ScannerClient::Discovery::cancel() {
  cleanupListProbes();
}

void ScannerClient::Discovery::start() {
  cleanupListProbes();

  // Register all intended probes before starting any process so a synchronous FailedToStart on
  // the first probe cannot complete discovery before the remaining probes are accounted for.
  registerProbe(ScannerArch::X64, m_client.m_helpers.x64);
  registerProbe(ScannerArch::X86, m_client.m_helpers.x86);

  if (m_listProbes.empty()) {
    emit m_client.sourcesListed({}, ScannerClient::tr("No TWAIN scanner helper executables could be started."));
    return;
  }

  m_listingActive = true;
  m_launching = true;
  const quint64 gen = m_generation;
  QPointer<Discovery> self(this);

  for (const auto& probe : m_listProbes) {
    startProbe(*probe, gen);
    if (!self || (m_generation != gen) || !m_listingActive) {
      return;
    }
  }

  m_launching = false;
  checkListFinished();
  if (self && (m_generation == gen) && m_listingActive) {
    m_listTimer->start(m_client.m_listTimeoutMs);
  }
}

void ScannerClient::Discovery::registerProbe(ScannerArch arch, const QString& exePath) {
  if (exePath.isEmpty()) {
    return;
  }
  auto probe = std::make_unique<ListProbe>();
  probe->arch = arch;
  probe->exePath = exePath;
  probe->process = std::make_unique<QProcess>();
  probe->process->setWorkingDirectory(QFileInfo(exePath).absolutePath());
  ListProbe* rawProbe = probe.get();
  QProcess* proc = probe->process.get();
  const quint64 gen = m_generation;

  connect(proc, &QProcess::readyReadStandardOutput, this, [this, rawProbe, gen]() {
    ++m_callbackDepth;
    const auto guard = qScopeGuard([self = QPointer<Discovery>(this)]() {
      if (self) {
        --self->m_callbackDepth;
      }
    });
    if ((m_generation != gen) || !m_listingActive || rawProbe->settled || !rawProbe->process) {
      return;
    }
    (void) drainProbeOutput(*rawProbe, /*includeTrailing=*/false);
  });

  connect(proc, &QProcess::finished, this, [this, rawProbe, gen](int exitCode, QProcess::ExitStatus exitStatus) {
    ++m_callbackDepth;
    const auto guard = qScopeGuard([self = QPointer<Discovery>(this)]() {
      if (self) {
        --self->m_callbackDepth;
      }
    });
    if ((m_generation != gen) || !m_listingActive || rawProbe->settled) {
      return;
    }
    if (drainProbeOutput(*rawProbe, /*includeTrailing=*/true)) {
      return;
    }
    if (!rawProbe->gotResponse && rawProbe->error.isEmpty() && (exitStatus != QProcess::NormalExit || exitCode != 0)) {
      rawProbe->error = ScannerClient::tr("Scanner helper (%1) exited unexpectedly (code %2).")
                            .arg(scanner_protocol::archToWire(rawProbe->arch))
                            .arg(exitCode);
    }
    finishListProbe(*rawProbe);
  });

  connect(proc, &QProcess::errorOccurred, this, [this, rawProbe, gen](QProcess::ProcessError err) {
    ++m_callbackDepth;
    const auto guard = qScopeGuard([self = QPointer<Discovery>(this)]() {
      if (self) {
        --self->m_callbackDepth;
      }
    });
    if ((m_generation != gen) || !m_listingActive || rawProbe->settled) {
      return;
    }
    if (err == QProcess::FailedToStart) {
      rawProbe->error
          = ScannerClient::tr("Could not start scanner helper (%1).").arg(scanner_protocol::archToWire(rawProbe->arch));
      finishListProbe(*rawProbe);
    }
  });

  m_listProbes.push_back(std::move(probe));
}

void ScannerClient::Discovery::startProbe(ListProbe& probe, quint64 generation) {
  QProcess* proc = probe.process.get();
  proc->start(probe.exePath, QStringList());
  if ((m_generation == generation) && m_listingActive && !probe.settled && (proc->state() != QProcess::NotRunning)) {
    const qint64 listId = m_client.m_nextId++;
    const qint64 quitId = m_client.m_nextId++;
    proc->write(scanner_protocol::makeListRequest(listId));
    proc->write(scanner_protocol::makeQuitRequest(quitId));
    proc->closeWriteChannel();
  }
}

bool ScannerClient::Discovery::drainProbeOutput(ListProbe& probe, bool includeTrailing) {
  if (probe.process) {
    probe.buffer.append(probe.process->readAllStandardOutput());
  }
  QByteArray line;
  while (scanner_protocol::takeLine(probe.buffer, line)) {
    if (handleListProbeLine(probe, line)) {
      finishListProbe(probe);
      return true;
    }
  }
  if (includeTrailing && !probe.buffer.isEmpty()) {
    const QByteArray trailing = probe.buffer;
    probe.buffer.clear();
    if (handleListProbeLine(probe, trailing)) {
      finishListProbe(probe);
      return true;
    }
  }
  return false;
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
  if (!m_listingActive || m_launching) {
    return;
  }
  for (const auto& probe : m_listProbes) {
    if (!probe->settled) {
      return;
    }
  }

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
  ++m_generation;
  m_listTimer->stop();
  m_listingActive = false;
  m_launching = false;
  std::vector<std::unique_ptr<ListProbe>> probes = std::move(m_listProbes);
  m_listProbes.clear();
  const bool deferDelete = (m_callbackDepth > 0);
  for (const auto& probe : probes) {
    if (probe->process) {
      QProcess* proc = probe->process.release();
      proc->disconnect(this);
      if (proc->state() != QProcess::NotRunning) {
        proc->kill();
        proc->waitForFinished(500);
      }
      if (deferDelete) {
        // Keep parentless so synchronous ~Discovery() cannot defeat deferred deletion while a callback unwinds.
        proc->deleteLater();
      } else {
        delete proc;
      }
    }
  }
}
