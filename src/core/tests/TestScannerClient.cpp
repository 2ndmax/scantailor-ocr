// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QPointer>
#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTimer>
#include <boost/test/unit_test.hpp>

#include "scanner/ScannerClient.h"
#include "scanner/ScannerProtocol.h"

namespace {

bool waitForCondition(const std::function<bool()>& condition, int timeoutMs = 5000) {
  if (condition()) {
    return true;
  }
  QEventLoop loop;
  QTimer deadline;
  deadline.setSingleShot(true);
  QTimer poll;
  poll.setInterval(10);
  QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
  QObject::connect(&poll, &QTimer::timeout, &loop, [&]() {
    if (condition()) {
      loop.quit();
    }
  });
  deadline.start(timeoutMs);
  poll.start();
  loop.exec();
  return condition();
}

}  // namespace

BOOST_AUTO_TEST_SUITE(ScannerClientTestSuite)

BOOST_AUTO_TEST_CASE(test_partial_scanner_lines) {
  QByteArray buffer("first\r\nsecond\npart");
  QByteArray line;
  BOOST_REQUIRE(scanner_protocol::takeLine(buffer, line));
  BOOST_CHECK(line == "first");
  BOOST_REQUIRE(scanner_protocol::takeLine(buffer, line));
  BOOST_CHECK(line == "second");
  BOOST_CHECK(!scanner_protocol::takeLine(buffer, line));
  buffer += "ial\n";
  BOOST_REQUIRE(scanner_protocol::takeLine(buffer, line));
  BOOST_CHECK(line == "partial");
  BOOST_CHECK(buffer.isEmpty());
}

BOOST_AUTO_TEST_CASE(test_protocol_roundtrip_requests_and_messages) {
  const QByteArray listReq = scanner_protocol::makeListRequest(1);
  BOOST_CHECK(listReq.contains("\"cmd\":\"list\""));
  BOOST_CHECK(listReq.endsWith('\n'));

  ScanRequest req;
  req.outputPath = QStringLiteral("C:/scans/page_001.tif");
  req.dpi = 300;
  req.color = ScanColorMode::Grayscale;
  req.areaMm = {10.0, 20.0, 158.0, 230.0};
  req.showUI = false;
  const QByteArray scanReq = scanner_protocol::makeScanRequest(7, req);
  BOOST_CHECK(scanReq.contains("\"cmd\":\"scan\""));
  BOOST_CHECK(scanReq.contains("\"color\":\"gray\""));
  BOOST_CHECK(scanReq.contains("\"areaMm\":[10,20,158,230]"));

  const auto prog = scanner_protocol::parseMessageLine(R"({"event":"progress","id":7,"stage":"transferring"})");
  BOOST_CHECK(prog.kind == scanner_protocol::HelperMessage::Kind::Progress);
  BOOST_CHECK_EQUAL(prog.id, 7);
  BOOST_CHECK(prog.stage == QLatin1String("transferring"));

  const auto errResp = scanner_protocol::parseMessageLine(R"({"id":7,"ok":false,"error":"No paper","code":12})");
  BOOST_CHECK(errResp.kind == scanner_protocol::HelperMessage::Kind::Response);
  BOOST_CHECK(!errResp.ok);
  BOOST_CHECK(errResp.error == QLatin1String("No paper"));
  BOOST_CHECK_EQUAL(errResp.errorCode, 12);
}

BOOST_AUTO_TEST_CASE(test_deduplicate_sources_prefers_x64) {
  const QList<ScannerInfo> x64{
      {QStringLiteral("Plustek A360"), QStringLiteral("Plustek"), ScannerArch::X64},
      {QStringLiteral("Only64"), QStringLiteral("VendorA"), ScannerArch::X64},
  };
  const QList<ScannerInfo> x86{
      {QStringLiteral("Plustek A360"), QStringLiteral("Plustek"), ScannerArch::X86},
      {QStringLiteral("Legacy32"), QStringLiteral("VendorB"), ScannerArch::X86},
  };

  const QList<ScannerInfo> merged = scanner_protocol::deduplicateSources(x64, x86);
  BOOST_REQUIRE_EQUAL(merged.size(), 3);
  BOOST_CHECK(merged[0].name == QLatin1String("Plustek A360"));
  BOOST_CHECK(merged[0].arch == ScannerArch::X64);
  BOOST_CHECK(merged[1].name == QLatin1String("Only64"));
  BOOST_CHECK(merged[2].name == QLatin1String("Legacy32"));
  BOOST_CHECK(merged[2].arch == ScannerArch::X86);
}

BOOST_AUTO_TEST_CASE(test_clamp_scan_area_mm) {
  const ScanAreaMm overflow{-5.0, -2.0, 400.0, 500.0};
  const ScanAreaMm clamped = scanner_protocol::clampScanAreaMm(overflow, 304.8, 431.8);
  BOOST_CHECK_CLOSE(clamped.left, 0.0, 0.001);
  BOOST_CHECK_CLOSE(clamped.top, 0.0, 0.001);
  BOOST_CHECK_CLOSE(clamped.right, 304.8, 0.001);
  BOOST_CHECK_CLOSE(clamped.bottom, 431.8, 0.001);

  const ScanAreaMm tooTiny{303.0, 430.0, 303.5, 430.5};
  const ScanAreaMm minClamped = scanner_protocol::clampScanAreaMm(tooTiny, 304.8, 431.8, 5.0);
  BOOST_CHECK(minClamped.width() >= 5.0 - 0.001);
  BOOST_CHECK(minClamped.height() >= 5.0 - 0.001);
  BOOST_CHECK(minClamped.right <= 304.8 + 0.001);
  BOOST_CHECK(minClamped.bottom <= 431.8 + 0.001);

  const ScanAreaMm inverted{100.0, 100.0, 50.0, 50.0};
  const ScanAreaMm fallback = scanner_protocol::clampScanAreaMm(inverted, 210.0, 297.0);
  BOOST_CHECK_CLOSE(fallback.left, 0.0, 0.001);
  BOOST_CHECK_CLOSE(fallback.right, 210.0, 0.001);
  BOOST_CHECK_CLOSE(fallback.bottom, 297.0, 0.001);
}

BOOST_AUTO_TEST_CASE(test_command_guards_preserve_pending_request) {
  ScannerClient client(QStringLiteral(MOCK_SCANNER_HELPER_X64), QString());
  QStringList errors;
  QObject::connect(&client, &ScannerClient::errorOccurred, [&](const QString& msg) { errors.append(msg); });
  client.preview(QString());
  client.scan(ScanRequest{});
  BOOST_REQUIRE_EQUAL(errors.size(), 2);
  BOOST_CHECK(errors[0] == errors[1]);
  BOOST_CHECK(!client.isBusy());

  client.openSource({QStringLiteral("Shared Scanner"), QStringLiteral("Mock"), ScannerArch::X64});
  BOOST_REQUIRE(client.isBusy());
  client.preview(QString());
  client.scan(ScanRequest{});
  client.listSources();
  client.closeSource();  // A busy close is silently ignored.
  BOOST_REQUIRE_EQUAL(errors.size(), 5);
  BOOST_CHECK(errors[2] != errors[0]);
  BOOST_CHECK(errors[2] == errors[3] && errors[3] == errors[4]);
  BOOST_REQUIRE(waitForCondition([&]() { return client.isSessionOpen(); }));
  BOOST_CHECK(!client.isBusy());
}

BOOST_AUTO_TEST_CASE(test_client_lifecycle_with_mock_helpers) {
  ScannerClient client(QStringLiteral(MOCK_SCANNER_HELPER_X64), QStringLiteral(MOCK_SCANNER_HELPER_X86));
  BOOST_CHECK(client.helperPaths().hasAny());

  QList<ScannerInfo> listed;
  QString listWarning;
  bool listedDone = false;
  QObject::connect(&client, &ScannerClient::sourcesListed,
                   [&](const QList<ScannerInfo>& sources, const QString& warning) {
                     listed = sources;
                     listWarning = warning;
                     listedDone = true;
                   });

  client.listSources();
  BOOST_REQUIRE(waitForCondition([&]() { return listedDone; }));
  BOOST_CHECK(listWarning.isEmpty());
  BOOST_REQUIRE_EQUAL(listed.size(), 3);
  BOOST_CHECK(listed[0].name == QLatin1String("Shared Scanner"));
  BOOST_CHECK(listed[0].arch == ScannerArch::X64);
  BOOST_CHECK(listed[1].name == QLatin1String("Modern 64bit Scanner"));
  BOOST_CHECK(listed[2].name == QLatin1String("Legacy 32bit Scanner"));
  BOOST_CHECK(listed[2].arch == ScannerArch::X86);

  // Open warm session
  ScannerInfo openedSrc;
  ScannerCapabilities caps;
  bool opened = false;
  QObject::connect(&client, &ScannerClient::sessionOpened, [&](const ScannerInfo& src, const ScannerCapabilities& c) {
    openedSrc = src;
    caps = c;
    opened = true;
  });
  client.openSource(listed[0]);
  BOOST_REQUIRE(waitForCondition([&]() { return opened; }));
  BOOST_CHECK(client.isSessionOpen());
  BOOST_CHECK_CLOSE(caps.physicalWidthMm, 304.8, 0.001);
  BOOST_CHECK_CLOSE(caps.physicalHeightMm, 431.8, 0.001);
  BOOST_CHECK_EQUAL(caps.dpiMax, 1200);

  // Preview + progress signals
  QTemporaryDir tempDir;
  BOOST_REQUIRE(tempDir.isValid());
  QStringList stages;
  QString previewPath;
  int previewW = 0;
  int previewH = 0;
  bool previewDone = false;
  QObject::connect(&client, &ScannerClient::scanProgress, [&](const QString& stage) { stages.append(stage); });
  QObject::connect(&client, &ScannerClient::previewFinished, [&](const QString& p, int w, int h) {
    previewPath = p;
    previewW = w;
    previewH = h;
    previewDone = true;
  });

  const QString expectedPreview = tempDir.filePath(QStringLiteral("preview.tif"));
  client.preview(expectedPreview, 100);
  BOOST_REQUIRE(waitForCondition([&]() { return previewDone; }));
  BOOST_CHECK(previewPath == expectedPreview);
  BOOST_CHECK_EQUAL(previewW, 1200);
  BOOST_CHECK_EQUAL(previewH, 1700);
  BOOST_CHECK(QFile::exists(expectedPreview));
  BOOST_CHECK(stages
              == QStringList({QStringLiteral("started"), QStringLiteral("transferring"), QStringLiteral("saved")}));

  // Scan
  QString scanPath;
  ScanAreaMm acceptedArea;
  bool scanDone = false;
  QObject::connect(&client, &ScannerClient::scanFinished, [&](const QString& p, const ScanAreaMm& area) {
    scanPath = p;
    acceptedArea = area;
    scanDone = true;
  });

  ScanRequest req;
  req.outputPath = tempDir.filePath(QStringLiteral("scan_0001.tif"));
  req.dpi = 300;
  req.color = ScanColorMode::Color;
  req.areaMm = {0.0, 0.0, 148.0, 210.0};
  client.scan(req);
  BOOST_REQUIRE(waitForCondition([&]() { return scanDone; }));
  BOOST_CHECK(scanPath == req.outputPath);
  BOOST_CHECK(QFile::exists(req.outputPath));
  BOOST_CHECK_CLOSE(acceptedArea.right, 148.0, 0.001);
  BOOST_CHECK_CLOSE(acceptedArea.bottom, 210.0, 0.001);

  // Error response and crash recovery
  QString lastError;
  QObject::connect(&client, &ScannerClient::errorOccurred, [&](const QString& msg) { lastError = msg; });

  client.openSource({QStringLiteral("ERR_SOURCE"), QStringLiteral("Mock"), ScannerArch::X64});
  BOOST_REQUIRE(waitForCondition([&]() { return !lastError.isEmpty(); }));
  BOOST_CHECK(lastError.contains(QLatin1String("Mock open error")));
  BOOST_CHECK(!client.isSessionOpen());

  lastError.clear();
  client.openSource({QStringLiteral("CRASH_SOURCE"), QStringLiteral("Mock"), ScannerArch::X64});
  BOOST_REQUIRE(waitForCondition([&]() { return !lastError.isEmpty(); }));
  BOOST_CHECK(!client.isSessionOpen());
  BOOST_CHECK(!client.isBusy());
}

BOOST_AUTO_TEST_CASE(test_discovery_first_probe_start_failure_keeps_second_probe_and_emits_once) {
  auto makeDeletedHelper = [](const QTemporaryDir& dir, const QString& name) {
    const QString path = dir.filePath(name);
    QFile f(path);
    BOOST_REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("not an executable");
    f.close();
    return path;
  };

  // Both helpers configured; x64 disappears before start().
  {
    QTemporaryDir tempDir;
    BOOST_REQUIRE(tempDir.isValid());
    const QString badX64 = makeDeletedHelper(tempDir, QStringLiteral("missing_x64.exe"));
    ScannerClient client(badX64, QStringLiteral(MOCK_SCANNER_HELPER_X86));
    BOOST_REQUIRE(QFile::remove(badX64));

    int emitCount = 0;
    QList<ScannerInfo> listed;
    QString warning;
    QObject::connect(&client, &ScannerClient::sourcesListed,
                     [&](const QList<ScannerInfo>& sources, const QString& warn) {
                       ++emitCount;
                       listed = sources;
                       warning = warn;
                     });

    client.listSources();
    BOOST_REQUIRE(waitForCondition([&]() { return emitCount > 0; }));
    // Give any delayed second signal or orphaned callback a chance to arrive.
    QEventLoop settle;
    QTimer::singleShot(250, &settle, &QEventLoop::quit);
    settle.exec();

    BOOST_CHECK_EQUAL(emitCount, 1);
    BOOST_CHECK(warning.contains(QStringLiteral("x64")));
    BOOST_CHECK_EQUAL(listed.size(), 2);
  }

  // Only x64 configured; x64 disappears before start().
  {
    QTemporaryDir tempDir;
    BOOST_REQUIRE(tempDir.isValid());
    const QString badX64 = makeDeletedHelper(tempDir, QStringLiteral("only_missing_x64.exe"));
    ScannerClient client(badX64, QString());
    BOOST_REQUIRE(QFile::remove(badX64));

    int emitCount = 0;
    QString warning;
    QObject::connect(&client, &ScannerClient::sourcesListed, [&](const QList<ScannerInfo>&, const QString& warn) {
      ++emitCount;
      warning = warn;
    });

    client.listSources();
    QEventLoop settle;
    QTimer::singleShot(250, &settle, &QEventLoop::quit);
    settle.exec();

    BOOST_CHECK_EQUAL(emitCount, 1);
    BOOST_CHECK(warning.contains(QStringLiteral("Could not start scanner helper (x64).")));
  }
}

BOOST_AUTO_TEST_CASE(test_session_start_failure_reports_once_and_remains_usable) {
  QTemporaryDir tempDir;
  BOOST_REQUIRE(tempDir.isValid());
  const QString badHelper = tempDir.filePath(QStringLiteral("missing_session_helper.exe"));
  {
    QFile f(badHelper);
    BOOST_REQUIRE(f.open(QIODevice::WriteOnly));
    f.write("not an executable");
  }

  ScannerClient client(badHelper, QString());
  BOOST_REQUIRE(QFile::remove(badHelper));

  QStringList errors;
  QObject::connect(&client, &ScannerClient::errorOccurred, [&](const QString& msg) { errors.append(msg); });

  client.openSource({QStringLiteral("Shared Scanner"), QStringLiteral("Mock"), ScannerArch::X64});
  QEventLoop settle;
  QTimer::singleShot(150, &settle, &QEventLoop::quit);
  settle.exec();

  BOOST_CHECK_EQUAL(errors.size(), 1);
  BOOST_CHECK(!client.isSessionOpen());
  BOOST_CHECK(!client.isBusy());

  // Client remains usable after switching to a working helper.
  client.setHelperPaths(QStringLiteral(MOCK_SCANNER_HELPER_X64), QString());
  bool opened = false;
  QObject::connect(&client, &ScannerClient::sessionOpened, [&]() { opened = true; });
  client.openSource({QStringLiteral("Shared Scanner"), QStringLiteral("Mock"), ScannerArch::X64});
  BOOST_REQUIRE(waitForCondition([&]() { return opened; }));
  BOOST_CHECK(client.isSessionOpen());
}

BOOST_AUTO_TEST_CASE(test_session_reentrant_slots_destroy_shutdown_replace_and_chain) {
  // 1) Destroy ScannerClient inside scanProgress while another line is buffered.
  {
    auto* rawClient = new ScannerClient(QStringLiteral(MOCK_SCANNER_HELPER_X64), QString());
    QPointer<ScannerClient> guard(rawClient);
    bool progressSeen = false;
    QObject::connect(rawClient, &ScannerClient::scanProgress, rawClient, [&]() {
      progressSeen = true;
      delete rawClient;
    });
    rawClient->openSource({QStringLiteral("MULTI_LINE_OPEN"), QStringLiteral("Mock"), ScannerArch::X64});
    BOOST_REQUIRE(waitForCondition([&]() { return progressSeen && guard.isNull(); }));
    QEventLoop settle;
    QTimer::singleShot(150, &settle, &QEventLoop::quit);
    settle.exec();
  }

  // 2) Shutdown inside scanProgress suppresses buffered open response.
  {
    ScannerClient client(QStringLiteral(MOCK_SCANNER_HELPER_X64), QString());
    bool progressSeen = false;
    bool opened = false;
    QObject::connect(&client, &ScannerClient::scanProgress, [&]() {
      progressSeen = true;
      client.shutdown();
    });
    QObject::connect(&client, &ScannerClient::sessionOpened, [&]() { opened = true; });
    client.openSource({QStringLiteral("MULTI_LINE_OPEN"), QStringLiteral("Mock"), ScannerArch::X64});
    BOOST_REQUIRE(waitForCondition([&]() { return progressSeen; }));
    QEventLoop settle;
    QTimer::singleShot(150, &settle, &QEventLoop::quit);
    settle.exec();
    BOOST_CHECK(!opened);
    BOOST_CHECK(!client.isSessionOpen());
  }

  // 3) Replace helper (different arch) inside sessionOpened drops stale progress lines.
  {
    ScannerClient client(QStringLiteral(MOCK_SCANNER_HELPER_X64), QStringLiteral(MOCK_SCANNER_HELPER_X86));
    int openedCount = 0;
    QStringList stages;
    QObject::connect(&client, &ScannerClient::scanProgress, [&](const QString& stage) { stages.append(stage); });
    QObject::connect(&client, &ScannerClient::sessionOpened, [&](const ScannerInfo& src) {
      ++openedCount;
      if (src.arch == ScannerArch::X64) {
        client.openSource({QStringLiteral("SECOND_X86"), QStringLiteral("Mock"), ScannerArch::X86});
      }
    });
    client.openSource({QStringLiteral("MULTI_LINE_OPEN"), QStringLiteral("Mock"), ScannerArch::X64});
    BOOST_REQUIRE(waitForCondition([&]() { return openedCount == 2; }));
    QEventLoop settle;
    QTimer::singleShot(150, &settle, &QEventLoop::quit);
    settle.exec();
    BOOST_CHECK_EQUAL(openedCount, 2);
    BOOST_CHECK(client.currentSource().arch == ScannerArch::X86);
    BOOST_CHECK(!stages.contains(QStringLiteral("after_open")));
  }

  // 4) Chain preview() inside sessionOpened on the same session.
  {
    QTemporaryDir tempDir;
    BOOST_REQUIRE(tempDir.isValid());
    ScannerClient client(QStringLiteral(MOCK_SCANNER_HELPER_X64), QString());
    bool previewDone = false;
    QObject::connect(&client, &ScannerClient::sessionOpened,
                     [&]() { client.preview(tempDir.filePath(QStringLiteral("chained_burst")), 100); });
    QObject::connect(&client, &ScannerClient::previewFinished, [&]() { previewDone = true; });
    client.openSource({QStringLiteral("MULTI_LINE_OPEN"), QStringLiteral("Mock"), ScannerArch::X64});
    BOOST_REQUIRE(waitForCondition([&]() { return previewDone; }));
    BOOST_CHECK(client.isSessionOpen());
  }
}

BOOST_AUTO_TEST_CASE(test_discovery_and_session_drain_output_at_exit) {
  const auto restoreEnv = qScopeGuard([]() { qunsetenv("MOCK_SCANNER_LIST_MODE"); });

  for (const char* mode : {"burst_exit", "no_newline_exit"}) {
    qputenv("MOCK_SCANNER_LIST_MODE", mode);
    ScannerClient client(QStringLiteral(MOCK_SCANNER_HELPER_X64), QStringLiteral(MOCK_SCANNER_HELPER_X86));
    for (int iter = 0; iter < 15; ++iter) {
      bool done = false;
      QList<ScannerInfo> listed;
      QString warning;
      const auto conn = QObject::connect(&client, &ScannerClient::sourcesListed,
                                         [&](const QList<ScannerInfo>& sources, const QString& warn) {
                                           listed = sources;
                                           warning = warn;
                                           done = true;
                                         });
      client.listSources();
      BOOST_REQUIRE_MESSAGE(waitForCondition([&]() { return done; }), mode);
      QObject::disconnect(conn);
      BOOST_CHECK_MESSAGE(warning.isEmpty(), std::string(mode) + ": " + warning.toStdString());
      BOOST_CHECK_EQUAL(listed.size(), 3);
    }
  }

  qunsetenv("MOCK_SCANNER_LIST_MODE");
  ScannerClient client(QStringLiteral(MOCK_SCANNER_HELPER_X64), QString());
  for (int iter = 0; iter < 15; ++iter) {
    bool opened = false;
    QStringList errors;
    const auto c1 = QObject::connect(&client, &ScannerClient::sessionOpened, [&]() { opened = true; });
    const auto c2
        = QObject::connect(&client, &ScannerClient::errorOccurred, [&](const QString& msg) { errors.append(msg); });
    client.openSource({QStringLiteral("FAST_REPLY_EXIT"), QStringLiteral("Mock"), ScannerArch::X64});
    BOOST_REQUIRE(waitForCondition([&]() { return opened || !errors.isEmpty(); }));
    QObject::disconnect(c1);
    QObject::disconnect(c2);
    BOOST_CHECK_MESSAGE(opened, errors.join(QStringLiteral("; ")).toStdString());
    client.shutdown();
  }
}

BOOST_AUTO_TEST_CASE(test_shutdown_cancels_active_discovery) {
  const auto restoreEnv = qScopeGuard([]() { qunsetenv("MOCK_SCANNER_LIST_MODE"); });
  qputenv("MOCK_SCANNER_LIST_MODE", "slow");

  ScannerClient client(QStringLiteral(MOCK_SCANNER_HELPER_X64), QStringLiteral(MOCK_SCANNER_HELPER_X86));
  bool listedEmitted = false;
  QObject::connect(&client, &ScannerClient::sourcesListed, [&]() { listedEmitted = true; });

  client.listSources();
  QEventLoop waitStart;
  QTimer::singleShot(100, &waitStart, &QEventLoop::quit);
  waitStart.exec();

  client.shutdown();

  QEventLoop waitPastSlow;
  QTimer::singleShot(1800, &waitPastSlow, &QEventLoop::quit);
  waitPastSlow.exec();

  BOOST_CHECK(!listedEmitted);
}

BOOST_AUTO_TEST_CASE(test_reentrant_delete_and_signal_args_lifetime) {
  auto settleEvents = []() {
    QEventLoop settle;
    QTimer::singleShot(150, &settle, &QEventLoop::quit);
    settle.exec();
  };

  // 1) Delete ScannerClient inside sessionOpened.
  {
    auto* rawClient = new ScannerClient(QStringLiteral(MOCK_SCANNER_HELPER_X64), QString());
    QPointer<ScannerClient> guard(rawClient);
    bool opened = false;
    QObject::connect(rawClient, &ScannerClient::sessionOpened, rawClient, [&]() {
      opened = true;
      delete rawClient;
    });
    rawClient->openSource({QStringLiteral("MULTI_LINE_OPEN"), QStringLiteral("Mock"), ScannerArch::X64});
    BOOST_REQUIRE(waitForCondition([&]() { return opened && guard.isNull(); }));
    settleEvents();
  }

  // 2) Delete ScannerClient inside errorOccurred from both protocol error and process exit/crash.
  for (const char* srcName : {"ERR_SOURCE", "CRASH_SOURCE"}) {
    auto* rawClient = new ScannerClient(QStringLiteral(MOCK_SCANNER_HELPER_X64), QString());
    QPointer<ScannerClient> guard(rawClient);
    bool errored = false;
    QObject::connect(rawClient, &ScannerClient::errorOccurred, rawClient, [&]() {
      errored = true;
      delete rawClient;
    });
    rawClient->openSource({QString::fromLatin1(srcName), QStringLiteral("Mock"), ScannerArch::X64});
    BOOST_REQUIRE_MESSAGE(waitForCondition([&]() { return errored && guard.isNull(); }), srcName);
    settleEvents();
  }

  // 3) Delete ScannerClient inside sourcesListed (normal and no_newline_exit).
  {
    const auto restoreEnv = qScopeGuard([]() { qunsetenv("MOCK_SCANNER_LIST_MODE"); });
    for (const char* mode : {"", "no_newline_exit"}) {
      if (mode[0] != '\0') {
        qputenv("MOCK_SCANNER_LIST_MODE", mode);
      } else {
        qunsetenv("MOCK_SCANNER_LIST_MODE");
      }
      auto* rawClient
          = new ScannerClient(QStringLiteral(MOCK_SCANNER_HELPER_X64), QStringLiteral(MOCK_SCANNER_HELPER_X86));
      QPointer<ScannerClient> guard(rawClient);
      bool listed = false;
      QObject::connect(rawClient, &ScannerClient::sourcesListed, rawClient, [&]() {
        listed = true;
        delete rawClient;
      });
      rawClient->listSources();
      BOOST_REQUIRE_MESSAGE(waitForCondition([&]() { return listed && guard.isNull(); }), mode);
      settleEvents();
    }
  }

  // 4) Second sessionOpened slot sees intact source & capabilities after first slot calls shutdown().
  {
    ScannerClient client(QStringLiteral(MOCK_SCANNER_HELPER_X64), QString());
    bool secondCalled = false;
    QString observedName;
    double observedWidth = 0.0;
    QObject::connect(&client, &ScannerClient::sessionOpened, &client, [&]() { client.shutdown(); });
    QObject::connect(&client, &ScannerClient::sessionOpened, &client,
                     [&](const ScannerInfo& source, const ScannerCapabilities& caps) {
                       secondCalled = true;
                       observedName = source.name;
                       observedWidth = caps.physicalWidthMm;
                     });
    client.openSource({QStringLiteral("Shared Scanner"), QStringLiteral("Mock"), ScannerArch::X64});
    BOOST_REQUIRE(waitForCondition([&]() { return secondCalled; }));
    BOOST_CHECK(observedName == QLatin1String("Shared Scanner"));
    BOOST_CHECK_CLOSE(observedWidth, 304.8, 0.001);
    BOOST_CHECK(!client.isSessionOpen());
  }
}

#ifdef REAL_TWAIN_HELPER_X64
BOOST_AUTO_TEST_CASE(test_real_twain_helper_protocol_messages) {
  QProcess proc;
  proc.start(QStringLiteral(REAL_TWAIN_HELPER_X64), QStringList());
  BOOST_REQUIRE(proc.waitForStarted(5000));

  ScanRequest scanReq;
  scanReq.outputPath = QStringLiteral("C:/tmp/scan_001.tif");
  scanReq.dpi = 300;
  scanReq.color = ScanColorMode::Color;
  scanReq.areaMm = {0.0, 0.0, 148.0, 210.0};
  scanReq.showUI = false;

  proc.write(scanner_protocol::makeOpenRequest(10, QString()));
  proc.write(scanner_protocol::makePreviewRequest(11, QStringLiteral("C:/tmp/p.tif"), 150));
  proc.write(scanner_protocol::makeScanRequest(12, scanReq));
  proc.write(scanner_protocol::makeCloseRequest(13));
  proc.write(scanner_protocol::makeQuitRequest(14));
  proc.closeWriteChannel();

  BOOST_REQUIRE(proc.waitForFinished(10000));
  BOOST_CHECK_EQUAL(proc.exitStatus(), QProcess::NormalExit);
  BOOST_CHECK_EQUAL(proc.exitCode(), 0);

  const QList<QByteArray> rawLines = proc.readAllStandardOutput().split('\n');
  QList<scanner_protocol::HelperMessage> messages;
  for (QByteArray line : rawLines) {
    if (line.endsWith('\r')) {
      line.chop(1);
    }
    if (line.trimmed().isEmpty()) {
      continue;
    }
    messages.append(scanner_protocol::parseMessageLine(line));
  }

  BOOST_REQUIRE_EQUAL(messages.size(), 5);
  BOOST_CHECK(messages[0].kind == scanner_protocol::HelperMessage::Kind::Response);
  BOOST_CHECK_EQUAL(messages[0].id, 10);
  BOOST_CHECK(!messages[0].ok);
  BOOST_CHECK(messages[0].error == QLatin1String("Missing 'source' parameter"));

  BOOST_CHECK(messages[1].kind == scanner_protocol::HelperMessage::Kind::Response);
  BOOST_CHECK_EQUAL(messages[1].id, 11);
  BOOST_CHECK(!messages[1].ok);
  BOOST_CHECK(messages[1].error == QLatin1String("No scanner source is open"));

  BOOST_CHECK(messages[2].kind == scanner_protocol::HelperMessage::Kind::Response);
  BOOST_CHECK_EQUAL(messages[2].id, 12);
  BOOST_CHECK(!messages[2].ok);
  BOOST_CHECK(messages[2].error == QLatin1String("No scanner source is open"));

  BOOST_CHECK(messages[3].kind == scanner_protocol::HelperMessage::Kind::Response);
  BOOST_CHECK_EQUAL(messages[3].id, 13);
  BOOST_CHECK(messages[3].ok);

  BOOST_CHECK(messages[4].kind == scanner_protocol::HelperMessage::Kind::Response);
  BOOST_CHECK_EQUAL(messages[4].id, 14);
  BOOST_CHECK(messages[4].ok);
}
#endif

BOOST_AUTO_TEST_SUITE_END()
