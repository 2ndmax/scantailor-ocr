// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_SCANNER_SCANNERSESSION_H_
#define SCANTAILOR_CORE_SCANNER_SCANNERSESSION_H_

#include <QProcess>
#include <QTimer>

#include "ScannerClient.h"

class ScannerClient::Session : public QObject {
 public:
  explicit Session(ScannerClient& client);
  ~Session() override;

  bool canAcquire() const {
    return m_sessionOpen && m_sessionProcess && m_sessionProcess->state() == QProcess::Running;
  }
  bool isBusy() const { return m_pendingCommand != PendingCommand::None; }
  bool isSessionOpen() const { return m_sessionOpen; }
  const ScannerInfo& currentSource() const { return m_currentSource; }
  const ScannerCapabilities& currentCapabilities() const { return m_capabilities; }

  void openSource(const ScannerInfo& source);
  void preview(const QString& outputPath, int dpi = 100);
  void scan(const ScanRequest& request);
  void closeSource();
  void shutdown();

 private:
  enum class PendingCommand {
    None,
    Open,
    Preview,
    Scan,
    Close,
  };

  void clearPendingCommand();
  void resetSource();
  bool startSessionHelper(ScannerArch arch, QString* errorOut);
  enum class StopMode { Graceful, Immediate };
  void stopProcess(StopMode mode);
  void sendCommandToSession(const QByteArray& line, PendingCommand cmd, qint64 id);
  void drainStdout(bool includeTrailing);
  void processSessionLine(const QByteArray& line);

  void onSessionReadyRead();
  void onSessionFinished(int exitCode, QProcess::ExitStatus exitStatus);
  void onSessionProcessError(QProcess::ProcessError error);
  void onSessionTimeout();

  ScannerClient& m_client;
  std::unique_ptr<QProcess> m_sessionProcess;
  ScannerArch m_sessionArch = ScannerArch::X64;
  bool m_sessionOpen = false;
  bool m_shuttingDown = false;
  int m_callbackDepth = 0;
  quint64 m_sessionGeneration = 0;
  ScannerInfo m_currentSource;
  ScannerInfo m_pendingSource;
  ScannerCapabilities m_capabilities;

  PendingCommand m_pendingCommand = PendingCommand::None;
  qint64 m_pendingId = -1;
  QByteArray m_stdoutBuffer;
  QTimer* m_commandTimer = nullptr;
};

#endif
