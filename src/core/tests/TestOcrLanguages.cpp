// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include <ExportJob.h>
#include <OcrLanguages.h>
#include <TessdataDownloader.h>

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <boost/test/unit_test.hpp>
#ifndef Q_OS_WIN
#include <unistd.h>
#endif

#include "TestHelpers.h"

namespace {
/** Points TESSDATA_PREFIX to a folder for the lifetime of the object. */
class TessdataPrefix {
 public:
  explicit TessdataPrefix(const QString& dir)
      : m_old(qgetenv("TESSDATA_PREFIX")), m_hadOld(qEnvironmentVariableIsSet("TESSDATA_PREFIX")) {
    qputenv("TESSDATA_PREFIX", QFile::encodeName(dir));
  }

  ~TessdataPrefix() {
    if (m_hadOld) {
      qputenv("TESSDATA_PREFIX", m_old);
    } else {
      qunsetenv("TESSDATA_PREFIX");
    }
  }

 private:
  QByteArray m_old;
  bool m_hadOld;
};

/**
 * Points OcrLanguages::userDir() to a private QTemporaryDir for the lifetime of the object
 * so parallel test runs stay isolated without touching shared QStandardPaths folders.
 */
class TestUserDir {
 public:
  TestUserDir() : m_path(m_dir.isValid() ? QDir::cleanPath(m_dir.filePath("tessdata")) : QString()) {
    if (!m_path.isEmpty()) {
      OcrLanguages::setUserDirOverride(m_path);
    }
  }

  ~TestUserDir() { OcrLanguages::setUserDirOverride(QString()); }

  TestUserDir(const TestUserDir&) = delete;
  TestUserDir& operator=(const TestUserDir&) = delete;
  TestUserDir(TestUserDir&&) = delete;
  TestUserDir& operator=(TestUserDir&&) = delete;

  const QString& path() const { return m_path; }

 private:
  QTemporaryDir m_dir;
  QString m_path;
};
}  // namespace

BOOST_AUTO_TEST_SUITE(OcrLanguagesTestSuite)

BOOST_AUTO_TEST_CASE(test_default_user_dir_ends_with_tessdata) {
  struct TestModeGuard {
    explicit TestModeGuard(const bool enabled) : wasEnabled(QStandardPaths::isTestModeEnabled()) {
      QStandardPaths::setTestModeEnabled(enabled);
    }
    ~TestModeGuard() { QStandardPaths::setTestModeEnabled(wasEnabled); }
    bool wasEnabled;
  };
  const TestModeGuard guard(true);
  OcrLanguages::setUserDirOverride(QString());
  const QString defaultDir = OcrLanguages::userDir();
  BOOST_CHECK(!defaultDir.isEmpty());
  BOOST_CHECK(defaultDir.endsWith(QStringLiteral("/tessdata")));
}

BOOST_AUTO_TEST_CASE(test_git_blob_sha1) {
  // The same as "echo hello | git hash-object --stdin".
  BOOST_CHECK(TessdataDownloader::gitBlobSha1("hello\n") == "ce013625030ba8dba906f756967f9e9ca394464a");
  BOOST_CHECK(TessdataDownloader::gitBlobSha1("") == "e69de29bb2d1d6434b8b29ae775ad8c2e48c5391");
}

BOOST_AUTO_TEST_CASE(test_listed_file_names_stay_in_the_folder) {
  // The name comes from the answer of the server; it must not lead out of the tessdata folder.
  const auto entry = [](const QString& name) {
    QJsonObject obj;
    obj.insert("type", "file");
    obj.insert("name", name);
    obj.insert("download_url", "https://raw.githubusercontent.com/tesseract-ocr/tessdata_best/main/deu.traineddata");
    obj.insert("sha", "ce013625030ba8dba906f756967f9e9ca394464a");
    obj.insert("size", 6);
    return obj;
  };
  TessdataFile file;
  BOOST_CHECK(TessdataDownloader::listedFile(entry("deu.traineddata"), QString(), &file));
  BOOST_CHECK(file.code == "deu");
  BOOST_CHECK(TessdataDownloader::listedFile(entry("Latin.traineddata"), "script", &file));
  BOOST_CHECK(file.code == "script/Latin");
  BOOST_CHECK(!TessdataDownloader::listedFile(entry("../../x.traineddata"), QString(), &file));
  BOOST_CHECK(!TessdataDownloader::listedFile(entry("..\\..\\x.traineddata"), QString(), &file));
  BOOST_CHECK(!TessdataDownloader::listedFile(entry("a/b.traineddata"), QString(), &file));
  BOOST_CHECK(!TessdataDownloader::listedFile(entry("C:x.traineddata"), QString(), &file));

  BOOST_CHECK(TessdataDownloader::isTargetWithinDir(OcrLanguages::filePath("./tessdata", "deu"), "./tessdata"));
  BOOST_CHECK(
      TessdataDownloader::isTargetWithinDir(OcrLanguages::filePath("./tessdata", "script/Latin"), "./tessdata"));
  BOOST_CHECK(!TessdataDownloader::isTargetWithinDir(OcrLanguages::filePath("./tessdata", "../evil"), "./tessdata"));
  BOOST_CHECK(!TessdataDownloader::isTargetWithinDir("./tessdata_other/deu.traineddata", "./tessdata"));
}

BOOST_AUTO_TEST_CASE(test_display_name) {
  BOOST_CHECK(OcrLanguages::isScript("script/Latin"));
  BOOST_CHECK(!OcrLanguages::isScript("deu"));
  BOOST_CHECK(OcrLanguages::displayName("script/Latin").startsWith("Latin"));
  // Unknown codes are shown as they are.
  BOOST_CHECK(OcrLanguages::displayName("xyz_abc") == "xyz_abc");
  // Historical languages Qt doesn't know get a name of their own.
  BOOST_CHECK(OcrLanguages::displayName("enm") == "Middle English (enm)");
  BOOST_CHECK(OcrLanguages::displayName("nor") == "Norsk (nor)");
  BOOST_CHECK(!OcrLanguages::isRecognitionModel("equ"));
  BOOST_CHECK(!OcrLanguages::isRecognitionModel("osd"));
  BOOST_CHECK(OcrLanguages::isRecognitionModel("deu"));
}

BOOST_AUTO_TEST_CASE(test_available_and_common_dir) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  BOOST_REQUIRE(Tests::writeFile(dir.filePath("aaa.traineddata"), "a"));
  BOOST_REQUIRE(Tests::writeFile(dir.filePath("bbb.traineddata"), "b"));
  BOOST_REQUIRE(Tests::writeFile(dir.filePath("osd.traineddata"), "o"));
  BOOST_REQUIRE(Tests::writeFile(dir.filePath("equ.traineddata"), "e"));
  BOOST_REQUIRE(Tests::writeFile(dir.filePath("script/Latin.traineddata"), "l"));
  const TessdataPrefix prefix(dir.path());

  const std::map<QString, QString> languages = OcrLanguages::available();
  BOOST_CHECK(languages.count("aaa") == 1);
  BOOST_CHECK(languages.count("bbb") == 1);
  BOOST_CHECK(languages.count("script/Latin") == 1);
  BOOST_CHECK(languages.count("osd") == 0);
  BOOST_CHECK(languages.count("equ") == 0);

  const QString common = OcrLanguages::commonDir(QStringList{"aaa", "bbb", "script/Latin"});
  BOOST_CHECK(QDir(common) == QDir(dir.path()));
  BOOST_CHECK(OcrLanguages::commonDir(QStringList{"aaa", "missing"}).isEmpty());
}

BOOST_AUTO_TEST_CASE(test_gather_in_user_dir) {
  // Keep away from the real user folders.
  const TestUserDir testUserDir;
  const QString& userDir = testUserDir.path();
  BOOST_REQUIRE(!userDir.isEmpty());

  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  BOOST_REQUIRE(Tests::writeFile(dir.filePath("aaa.traineddata"), "content of aaa"));
  BOOST_REQUIRE(Tests::writeFile(OcrLanguages::filePath(userDir, "ccc"), "c"));
  const TessdataPrefix prefix(dir.path());

  // "aaa" and "ccc" are in different folders, so "aaa" is copied next to "ccc".
  BOOST_CHECK(OcrLanguages::commonDir(QStringList{"aaa", "ccc"}).isEmpty());
  QString error;
  const QString gathered = OcrLanguages::gatherInUserDir(QStringList{"aaa", "ccc"}, &error);
  BOOST_CHECK(QDir(gathered) == QDir(userDir));
  BOOST_CHECK(error.isEmpty());
  QFile copy(OcrLanguages::filePath(userDir, "aaa"));
  BOOST_REQUIRE(copy.open(QIODevice::ReadOnly));
  BOOST_CHECK(copy.readAll() == "content of aaa");
  copy.close();
  BOOST_CHECK(!QFile::exists(OcrLanguages::filePath(userDir, "aaa") + ".part"));
  BOOST_CHECK(!OcrLanguages::commonDir(QStringList{"aaa", "ccc"}).isEmpty());

  // A language that doesn't exist anywhere.
  BOOST_CHECK(OcrLanguages::gatherInUserDir(QStringList{"missing"}, &error).isEmpty());
  BOOST_CHECK(!error.isEmpty());
}

BOOST_AUTO_TEST_CASE(test_missing_languages) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  BOOST_REQUIRE(Tests::writeFile(dir.filePath("aaa.traineddata"), "a"));
  const TessdataPrefix prefix(dir.path());

  BOOST_CHECK(OcrLanguages::missing(QStringList{"aaa", "zzy", "zzx"}) == (QStringList{"zzy", "zzx"}));
  BOOST_CHECK(OcrLanguages::missing(QStringList{"aaa"}).isEmpty());
}

BOOST_AUTO_TEST_CASE(test_set_up_ocr) {
  // Keep away from the real user folders.
  const TestUserDir testUserDir;
  const QString& userDir = testUserDir.path();
  BOOST_REQUIRE(!userDir.isEmpty());
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  BOOST_REQUIRE(Tests::writeFile(dir.filePath("aaa.traineddata"), "a"));
  BOOST_REQUIRE(Tests::writeFile(dir.filePath("bbb.traineddata"), "b"));
  BOOST_REQUIRE(Tests::writeFile(OcrLanguages::filePath(userDir, "ccc"), "c"));
  const TessdataPrefix prefix(dir.path());
  QString error;

  ExportOptions none;
  BOOST_CHECK(none.setUpOcr(QStringList(), 1, &error) == ExportOptions::OcrSetup::NO_LANGUAGE);
  BOOST_CHECK(!none.ocr);

  // All in one folder.
  ExportOptions together;
  BOOST_CHECK(together.setUpOcr(QStringList{"aaa", "bbb"}, 1, &error) == ExportOptions::OcrSetup::DONE);
  BOOST_CHECK(together.ocr);
  BOOST_CHECK(QDir(together.ocrDataDir) == QDir(dir.path()));
  BOOST_CHECK(together.ocrLanguages == "aaa+bbb");
  BOOST_CHECK_EQUAL(together.ocrPageLayout, 1);

  // Spread over two folders: copied into the user's folder.
  ExportOptions spread;
  BOOST_CHECK(spread.setUpOcr(QStringList{"aaa", "ccc"}, 0, &error) == ExportOptions::OcrSetup::DONE);
  BOOST_CHECK(QDir(spread.ocrDataDir) == QDir(userDir));
  BOOST_CHECK(QFile::exists(OcrLanguages::filePath(userDir, "aaa")));

  // A language that doesn't exist can't be copied.
  ExportOptions failed;
  BOOST_CHECK(failed.setUpOcr(QStringList{"aaa", "zzy"}, 0, &error) == ExportOptions::OcrSetup::NOT_GATHERED);
  BOOST_CHECK(!failed.ocr);
  BOOST_CHECK(!error.isEmpty());
}

namespace {
struct DownloadResult {
  QStringList downloaded;
  QString error;
  bool cancelled = false;
  bool done = false;
  int progressSignals = 0;
};

DownloadResult runDownload(TessdataDownloader& downloader,
                           const std::vector<TessdataFile>& files,
                           const QString& targetDir,
                           const bool cancelImmediately = false) {
  DownloadResult result;
  QEventLoop loop;
  QTimer timeout;
  timeout.setSingleShot(true);
  QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
  QObject::connect(&downloader, &TessdataDownloader::progress, &loop,
                   [&result](qint64, qint64) { ++result.progressSignals; });
  QObject::connect(&downloader, &TessdataDownloader::finished, &loop,
                   [&](const QStringList& downloaded, const QString& error, const bool cancelled) {
                     result.downloaded = downloaded;
                     result.error = error;
                     result.cancelled = cancelled;
                     result.done = true;
                     loop.quit();
                   });
  timeout.start(5000);
  downloader.download(files, targetDir);
  if (cancelImmediately && downloader.isBusy()) {
    downloader.cancel();
  }
  if (!result.done) {
    loop.exec();
  }
  return result;
}
}  // namespace

BOOST_AUTO_TEST_CASE(test_tessdata_downloader_offline_success_and_script_subfolder) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString srcDir = dir.filePath("src");
  const QString dstDir = dir.filePath("dst");
  const QByteArray deuBytes("fake-deu-traineddata-payload");
  const QByteArray latinBytes("fake-latin-script-payload-12345");
  const QString deuSrc = QDir(srcDir).filePath("deu.traineddata");
  const QString latinSrc = QDir(srcDir).filePath("Latin.traineddata");
  BOOST_REQUIRE(Tests::writeFile(deuSrc, deuBytes));
  BOOST_REQUIRE(Tests::writeFile(latinSrc, latinBytes));

  const std::vector<TessdataFile> files{{QStringLiteral("deu"), QUrl::fromLocalFile(deuSrc).toString(),
                                         TessdataDownloader::gitBlobSha1(deuBytes), deuBytes.size()},
                                        {QStringLiteral("script/Latin"), QUrl::fromLocalFile(latinSrc).toString(),
                                         TessdataDownloader::gitBlobSha1(latinBytes), latinBytes.size()}};

  TessdataDownloader downloader;
  downloader.setAllowLocalFileUrlsForTesting(true);
  const DownloadResult res = runDownload(downloader, files, dstDir);
  BOOST_REQUIRE(res.done);
  BOOST_CHECK(!res.cancelled);
  BOOST_CHECK(res.error.isEmpty());
  BOOST_CHECK(res.downloaded == (QStringList{"deu", "script/Latin"}));
  BOOST_CHECK_GT(res.progressSignals, 0);
  BOOST_CHECK(!downloader.isBusy());
  BOOST_CHECK(Tests::readFile(OcrLanguages::filePath(dstDir, "deu")) == deuBytes);
  BOOST_CHECK(Tests::readFile(OcrLanguages::filePath(dstDir, "script/Latin")) == latinBytes);
}

BOOST_AUTO_TEST_CASE(test_tessdata_downloader_offline_errors_and_rollback) {
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString srcDir = dir.filePath("src");
  const QString dstDir = dir.filePath("dst");
  const QByteArray payload("some-traineddata");
  const QString srcFile = QDir(srcDir).filePath("eng.traineddata");
  BOOST_REQUIRE(Tests::writeFile(srcFile, payload));

  TessdataDownloader downloader;
  downloader.setAllowLocalFileUrlsForTesting(true);

  // 1. Empty queue finishes immediately without error.
  {
    const DownloadResult res = runDownload(downloader, {}, dstDir);
    BOOST_REQUIRE(res.done);
    BOOST_CHECK(res.error.isEmpty());
    BOOST_CHECK(!res.cancelled);
    BOOST_CHECK(res.downloaded.isEmpty());
  }

  // 2. SHA-1 mismatch must fail and leave no target file behind.
  {
    const TessdataFile badSha{QStringLiteral("eng"), QUrl::fromLocalFile(srcFile).toString(),
                              QByteArray("0000000000000000000000000000000000000000"), payload.size()};
    const DownloadResult res = runDownload(downloader, {badSha}, dstDir);
    BOOST_REQUIRE(res.done);
    BOOST_CHECK(!res.cancelled);
    BOOST_CHECK(!res.error.isEmpty());
    BOOST_CHECK(res.downloaded.isEmpty());
    BOOST_CHECK(!QFile::exists(OcrLanguages::filePath(dstDir, "eng")));
  }

  // 3. Size mismatch must fail and leave no target file behind.
  {
    const TessdataFile badSize{QStringLiteral("eng"), QUrl::fromLocalFile(srcFile).toString(),
                               TessdataDownloader::gitBlobSha1(payload), payload.size() + 10};
    const DownloadResult res = runDownload(downloader, {badSize}, dstDir);
    BOOST_REQUIRE(res.done);
    BOOST_CHECK(!res.cancelled);
    BOOST_CHECK(!res.error.isEmpty());
    BOOST_CHECK(!QFile::exists(OcrLanguages::filePath(dstDir, "eng")));
  }

  // 4. Missing source file must fail cleanly without leaving a target file.
  {
    const TessdataFile missingSrc{QStringLiteral("fra"),
                                  QUrl::fromLocalFile(QDir(srcDir).filePath("missing.traineddata")).toString(),
                                  TessdataDownloader::gitBlobSha1(payload), payload.size()};
    const DownloadResult res = runDownload(downloader, {missingSrc}, dstDir);
    BOOST_REQUIRE(res.done);
    BOOST_CHECK(!res.cancelled);
    BOOST_CHECK(!res.error.isEmpty());
    BOOST_CHECK(!QFile::exists(OcrLanguages::filePath(dstDir, "fra")));
  }

  // 5. Path traversal code is rejected before opening QSaveFile.
  {
    const TessdataFile escape{QStringLiteral("../escape"), QUrl::fromLocalFile(srcFile).toString(),
                              TessdataDownloader::gitBlobSha1(payload), payload.size()};
    const DownloadResult res = runDownload(downloader, {escape}, dstDir);
    BOOST_REQUIRE(res.done);
    BOOST_CHECK(!res.cancelled);
    BOOST_CHECK(!res.error.isEmpty());
    BOOST_CHECK(!QFile::exists(dir.filePath("escape.traineddata")));
  }

  // 6. Cancelling mid-download reports cancelled=true and commits no file.
  {
    const TessdataFile okFile{QStringLiteral("ita"), QUrl::fromLocalFile(srcFile).toString(),
                              TessdataDownloader::gitBlobSha1(payload), payload.size()};
    const DownloadResult res = runDownload(downloader, {okFile}, dstDir, /*cancelImmediately=*/true);
    BOOST_REQUIRE(res.done);
    BOOST_CHECK(res.cancelled);
    BOOST_CHECK(res.error.isEmpty());
    BOOST_CHECK(!QFile::exists(OcrLanguages::filePath(dstDir, "ita")));
  }

  // 7. Stream exceeding declared file.size fails and leaves no target file behind.
  {
    const TessdataFile smallDeclared{QStringLiteral("por"), QUrl::fromLocalFile(srcFile).toString(),
                                     TessdataDownloader::gitBlobSha1(payload), payload.size() - 4};
    const DownloadResult res = runDownload(downloader, {smallDeclared}, dstDir);
    BOOST_REQUIRE(res.done);
    BOOST_CHECK(!res.cancelled);
    BOOST_CHECK(!res.error.isEmpty());
    BOOST_CHECK(!QFile::exists(OcrLanguages::filePath(dstDir, "por")));
  }
}

BOOST_AUTO_TEST_CASE(test_tessdata_downloader_url_and_symlink_guards) {
  BOOST_CHECK(TessdataDownloader::isAllowedDownloadUrl(
      QUrl("https://raw.githubusercontent.com/tesseract-ocr/deu.traineddata")));
  BOOST_CHECK(TessdataDownloader::isAllowedDownloadUrl(QUrl("https://github.com/tesseract-ocr/tessdata_best")));
  BOOST_CHECK(TessdataDownloader::isAllowedDownloadUrl(QUrl("https://objects.githubusercontent.com/asset")));
  BOOST_CHECK(!TessdataDownloader::isAllowedDownloadUrl(
      QUrl("http://raw.githubusercontent.com/tesseract-ocr/deu.traineddata")));
  BOOST_CHECK(!TessdataDownloader::isAllowedDownloadUrl(QUrl("file:///etc/passwd")));
  BOOST_CHECK(!TessdataDownloader::isAllowedDownloadUrl(QUrl("https://example.org/deu.traineddata")));
  BOOST_CHECK(!TessdataDownloader::isAllowedDownloadUrl(QUrl("https://user@raw.githubusercontent.com/x")));

  const auto makeEntry = [](const QString& url, const QString& sha, const double size) {
    QJsonObject obj;
    obj.insert("type", "file");
    obj.insert("name", "deu.traineddata");
    obj.insert("download_url", url);
    obj.insert("sha", sha);
    obj.insert("size", size);
    return obj;
  };
  const QString validUrl
      = QStringLiteral("https://raw.githubusercontent.com/tesseract-ocr/tessdata_best/main/deu.traineddata");
  const QString validSha = QStringLiteral("ce013625030ba8dba906f756967f9e9ca394464a");
  TessdataFile file;
  BOOST_CHECK(!TessdataDownloader::listedFile(makeEntry("https://example.org/x", validSha, 10), QString(), &file));
  BOOST_CHECK(
      !TessdataDownloader::listedFile(makeEntry("http://raw.githubusercontent.com/x", validSha, 10), QString(), &file));
  BOOST_CHECK(!TessdataDownloader::listedFile(makeEntry(validUrl, validSha, 0), QString(), &file));
  BOOST_CHECK(!TessdataDownloader::listedFile(makeEntry(validUrl, validSha, 257.0 * 1024 * 1024), QString(), &file));
  BOOST_CHECK(!TessdataDownloader::listedFile(makeEntry(validUrl, "not-a-sha", 10), QString(), &file));

  // Default TessdataDownloader rejects file:// and non-GitHub URLs in download().
  QTemporaryDir dir;
  BOOST_REQUIRE(dir.isValid());
  const QString dstDir = dir.filePath("dst");
  const QString localSrc = dir.filePath("local.traineddata");
  const QByteArray payload("local-payload");
  BOOST_REQUIRE(Tests::writeFile(localSrc, payload));
  TessdataDownloader strictDownloader;
  for (const QString& badUrl : {QUrl::fromLocalFile(localSrc).toString(), QStringLiteral("https://example.org/x")}) {
    const TessdataFile bad{QStringLiteral("deu"), badUrl, TessdataDownloader::gitBlobSha1(payload), payload.size()};
    const DownloadResult res = runDownload(strictDownloader, {bad}, dstDir);
    BOOST_REQUIRE(res.done);
    BOOST_CHECK(!res.error.isEmpty());
    BOOST_CHECK(!QFile::exists(OcrLanguages::filePath(dstDir, "deu")));
  }

  // Directory symlink/junction escape in targetDir is rejected by isTargetWithinDir().
  const QString targetDir = dir.filePath("target");
  const QString outsideDir = dir.filePath("outside");
  BOOST_REQUIRE(QDir().mkpath(targetDir));
  BOOST_REQUIRE(QDir().mkpath(outsideDir));
  const QString linkPath = QDir(targetDir).filePath("script");
#ifdef Q_OS_WIN
  const bool linked = QProcess::execute(QStringLiteral("cmd"),
                                        {QStringLiteral("/c"), QStringLiteral("mklink"), QStringLiteral("/J"),
                                         QDir::toNativeSeparators(linkPath), QDir::toNativeSeparators(outsideDir)})
                      == 0;
#else
  const bool linked
      = ::symlink(QFile::encodeName(outsideDir).constData(), QFile::encodeName(linkPath).constData()) == 0;
#endif
  if (linked) {
    BOOST_CHECK(!TessdataDownloader::isTargetWithinDir(OcrLanguages::filePath(targetDir, "script/Latin"), targetDir));
  }

  // OcrLanguages::filePath rejects traversal, '+', and invalid language specs.
  BOOST_CHECK(OcrLanguages::filePath(targetDir, "../evil").isEmpty());
  BOOST_CHECK(OcrLanguages::filePath(targetDir, "deu+eng").isEmpty());
  BOOST_CHECK(OcrLanguages::filePath(targetDir, "script/a/b").isEmpty());
  BOOST_CHECK(!OcrLanguages::filePath(targetDir, "script/Latin").isEmpty());
}

BOOST_AUTO_TEST_SUITE_END()
