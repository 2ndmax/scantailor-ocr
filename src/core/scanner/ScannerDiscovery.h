// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#ifndef SCANTAILOR_CORE_SCANNER_SCANNERDISCOVERY_H_
#define SCANTAILOR_CORE_SCANNER_SCANNERDISCOVERY_H_

#include <QProcess>
#include <QTimer>
#include <vector>

#include "ScannerClient.h"

class ScannerClient::Discovery : public QObject {
 public:
  explicit Discovery(ScannerClient& client);
  ~Discovery() override;
  void start();
  void cancel();

 private:
  struct ListProbe {
    ScannerArch arch = ScannerArch::X64;
    QString exePath;
    std::unique_ptr<QProcess> process;
    QByteArray buffer;
    QList<ScannerInfo> sources;
    QString error;
    bool gotResponse = false;
    bool settled = false;
  };

  void registerProbe(ScannerArch arch, const QString& exePath);
  void startProbe(ListProbe& probe, quint64 generation);
  bool drainProbeOutput(ListProbe& probe, bool includeTrailing);
  bool handleListProbeLine(ListProbe& probe, const QByteArray& line);
  void finishListProbe(ListProbe& probe);
  void checkListFinished();
  void cleanupListProbes();

  ScannerClient& m_client;
  bool m_listingActive = false;
  bool m_launching = false;
  int m_callbackDepth = 0;
  quint64 m_generation = 0;
  std::vector<std::unique_ptr<ListProbe>> m_listProbes;
  QTimer* m_listTimer = nullptr;
};

#endif
