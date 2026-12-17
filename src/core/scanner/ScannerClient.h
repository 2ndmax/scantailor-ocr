// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_SCANNER_SCANNERCLIENT_H_
#define SCANTAILOR_CORE_SCANNER_SCANNERCLIENT_H_

#include <QList>
#include <QObject>
#include <QString>
#include <memory>

#include "ScannerTypes.h"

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

  bool isBusy() const;
  bool isSessionOpen() const;
  const ScannerInfo& currentSource() const;
  const ScannerCapabilities& currentCapabilities() const;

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
  class Discovery;
  class Session;
  bool readyForCommand(bool requireOpenSession = false);

  HelperPaths m_helpers;
  int m_commandTimeoutMs = 120000;
  int m_listTimeoutMs = 15000;
  qint64 m_nextId = 1;
  std::unique_ptr<Session> m_session;
  std::unique_ptr<Discovery> m_discovery;
};

#endif  // SCANTAILOR_CORE_SCANNER_SCANNERCLIENT_H_
