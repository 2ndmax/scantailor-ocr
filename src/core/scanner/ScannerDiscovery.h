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

 private:
  struct ListProbe {
    ScannerArch arch = ScannerArch::X64;
    std::unique_ptr<QProcess> process;
    QByteArray buffer;
    QList<ScannerInfo> sources;
    QString error;
    bool gotResponse = false;
    bool settled = false;
  };

  bool handleListProbeLine(ListProbe& probe, const QByteArray& line);
  void finishListProbe(ListProbe& probe);
  void checkListFinished();
  void cleanupListProbes();

  ScannerClient& m_client;
  bool m_listingActive = false;
  std::vector<std::unique_ptr<ListProbe>> m_listProbes;
  QTimer* m_listTimer = nullptr;
};

#endif
