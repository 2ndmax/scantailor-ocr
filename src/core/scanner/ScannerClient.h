// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_SCANNER_SCANNERCLIENT_H_
#define SCANTAILOR_CORE_SCANNER_SCANNERCLIENT_H_

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QProcess>
#include <QString>
#include <memory>

#include "ScannerTypes.h"

class QTimer;

/**
 * \brief Manages out-of-process TWAIN/scanner helpers over a JSON-Lines protocol.
 *
 * Uses only QtCore so both the GUI application and headless CLI tools can link it.
 */
class ScannerClient : public QObject {
  Q_OBJECT
 public:
  struct HelperPaths {
    QString x64;
    QString x86;

    bool hasAny() const { return !x64.isEmpty() || !x86.isEmpty(); }
  };

  explicit ScannerClient(QObject* parent = nullptr);
  ScannerClient(const QString& x64HelperPath, const QString& x86HelperPath, QObject* parent = nullptr);
  ~ScannerClient() override;

  static QString defaultHelpersBaseDir();
  static HelperPaths findHelperExecutables(const QString& baseDir = QString());
  static bool hasAvailableHelpers(const QString& baseDir = QString());

  void setHelperPaths(const QString& x64HelperPath, const QString& x86HelperPath);
  const HelperPaths& helperPaths() const { return m_helpers; }

  void setCommandTimeoutMs(int timeoutMs);
  int commandTimeoutMs() const { return m_commandTimeoutMs; }

  void setListTimeoutMs(int timeoutMs);
  int listTimeoutMs() const { return m_listTimeoutMs; }

  bool isBusy() const { return m_pendingCommand != PendingCommand::None; }
  bool isSessionOpen() const { return m_sessionOpen; }
  const ScannerInfo& currentSource() const { return m_currentSource; }
  const ScannerCapabilities& currentCapabilities() const { return m_capabilities; }

 public slots:
  void listSources();
  void openSource(const ScannerInfo& source);
  void preview(const QString& outputPath, int dpi = 100);
  void scan(const ScanRequest& request);
  void closeSource();
  void shutdown();

 signals:
  void sourcesListed(const QList<ScannerInfo>& sources, const QString& warning);
  void sessionOpened(const ScannerInfo& source, const ScannerCapabilities& capabilities);
  void scanProgress(const QString& stage);
  void previewFinished(const QString& path, int widthPx, int heightPx);
  void scanFinished(const QString& path, const ScanAreaMm& acceptedAreaMm);
  void errorOccurred(const QString& message);

 private:
  enum class PendingCommand {
    None,
    Open,
    Preview,
    Scan,
    Close,
  };

  struct ListProbe {
    ScannerArch arch = ScannerArch::X64;
    std::unique_ptr<QProcess> process;
    QByteArray buffer;
    QList<ScannerInfo> sources;
    QString error;
    bool gotResponse = false;
    bool settled = false;
  };

  bool startSessionHelper(ScannerArch arch, QString* errorOut);
  void stopSessionProcessGracefully();
  void terminateSessionProcessNow();
  void sendCommandToSession(const QByteArray& line, PendingCommand cmd, qint64 id);

  void onSessionReadyRead();
  void onSessionFinished(int exitCode, QProcess::ExitStatus exitStatus);
  void onSessionProcessError(QProcess::ProcessError error);
  void onSessionTimeout();

  bool handleListProbeLine(ListProbe& probe, const QByteArray& line);
  void finishListProbe(ListProbe& probe);
  void checkListFinished();
  void cleanupListProbes();

  HelperPaths m_helpers;
  int m_commandTimeoutMs = 120000;
  int m_listTimeoutMs = 15000;

  std::unique_ptr<QProcess> m_sessionProcess;
  ScannerArch m_sessionArch = ScannerArch::X64;
  bool m_sessionOpen = false;
  bool m_shuttingDown = false;
  ScannerInfo m_currentSource;
  ScannerInfo m_pendingSource;
  ScannerCapabilities m_capabilities;

  PendingCommand m_pendingCommand = PendingCommand::None;
  qint64 m_pendingId = -1;
  qint64 m_nextId = 1;
  QByteArray m_stdoutBuffer;
  QTimer* m_commandTimer = nullptr;

  bool m_listingActive = false;
  std::vector<std::unique_ptr<ListProbe>> m_listProbes;
  QTimer* m_listTimer = nullptr;
};

#endif  // SCANTAILOR_CORE_SCANNER_SCANNERCLIENT_H_
