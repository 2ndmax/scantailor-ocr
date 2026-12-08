// Copyright (C) 2026  ScanTailor OCR contributors
// Use of this source code is governed by the GNU GPLv3 license that can be found in the LICENSE file.

#include "TessdataDownloader.h"

#include <QtNetwork/qtnetworkglobal.h>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <mutex>

#if QT_CONFIG(ssl)
#include <QSslSocket>
#endif

#include "OcrLanguages.h"

namespace {
const QString kListingUrl = QStringLiteral("https://api.github.com/repos/tesseract-ocr/tessdata_best/contents/");
const QString kSuffix = QStringLiteral(".traineddata");
// The time without any data after which a transfer is given up.
constexpr int kTransferTimeoutMs = 30000;
constexpr qint64 kMaxListingBytes = 8 * 1024 * 1024;
constexpr qint64 kMaxTraineddataBytes = 256 * 1024 * 1024;
constexpr int kMaxRedirects = 5;
}  // namespace

TessdataDownloader::TessdataDownloader(QObject* parent) : QObject(parent), m_network(new QNetworkAccessManager(this)) {
  // Without a timeout, a connection that drops silently (e.g. a change of the WLAN) would keep
  // the dialog waiting forever.
  m_network->setTransferTimeout(kTransferTimeoutMs);
  // Use the proxy settings of the system, as needed in many company and school networks.
  QNetworkProxyFactory::setUseSystemConfiguration(true);

#if QT_CONFIG(ssl) && defined(Q_OS_WIN)
  // Qt prefers its OpenSSL backend, but OpenSSL isn't shipped with the program.
  // Windows' own TLS implementation (Schannel) needs no extra files and uses the
  // certificates of the system. This only works before the first TLS connection.
  static std::once_flag once;
  std::call_once(once, [] {
    const QString schannel = QStringLiteral("schannel");
    if (QSslSocket::availableBackends().contains(schannel)) {
      QSslSocket::setActiveBackend(schannel);
    }
  });
#endif
}

TessdataDownloader::~TessdataDownloader() {
  if (m_reply) {
    // Don't let the aborted reply call back into a half destroyed object.
    m_reply->disconnect(this);
    m_reply->abort();
    m_reply->deleteLater();
  }
  if (m_file) {
    m_file->cancelWriting();
  }
}

QByteArray TessdataDownloader::gitBlobSha1(const QByteArray& content) {
  QCryptographicHash hash(QCryptographicHash::Sha1);
  hash.addData("blob " + QByteArray::number(content.size()) + '\0');
  hash.addData(content);
  return hash.result().toHex();
}

bool TessdataDownloader::isAllowedDownloadUrl(const QUrl& url) {
  if (!url.isValid() || !url.userInfo().isEmpty()) {
    return false;
  }
  if (url.scheme().compare(QLatin1String("https"), Qt::CaseInsensitive) != 0) {
    return false;
  }
  const QString host = url.host().toLower();
  static const QStringList kAllowedHosts{
      QStringLiteral("api.github.com"),
      QStringLiteral("raw.githubusercontent.com"),
      QStringLiteral("github.com"),
      QStringLiteral("objects.githubusercontent.com"),
      QStringLiteral("release-assets.githubusercontent.com"),
      QStringLiteral("codeload.github.com"),
  };
  return kAllowedHosts.contains(host);
}

QNetworkReply* TessdataDownloader::get(const QString& url, const bool githubApi) {
  QNetworkRequest request{QUrl(url)};
  // GitHub rejects requests without a user agent.
  request.setRawHeader("User-Agent", "ScanTailor-OCR");
  if (githubApi) {
    request.setRawHeader("Accept", "application/vnd.github+json");
  }
  // Verify redirects manually so every target stays on HTTPS and an allowlisted GitHub host.
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
  m_redirectCount = 0;
  QNetworkReply* reply = m_network->get(request);
  connect(reply, &QNetworkReply::redirected, this, [this, reply](const QUrl& redirectUrl) {
    ++m_redirectCount;
    if ((m_redirectCount <= kMaxRedirects) && isAllowedDownloadUrl(redirectUrl)) {
      reply->redirectAllowed();
    } else {
      reply->abort();
    }
  });
  return reply;
}

QString TessdataDownloader::replyError(QNetworkReply* reply) {
  if (reply->error() == QNetworkReply::OperationCanceledError) {
    // Not cancelled by the user (that is handled before): the transfer timeout ended it.
    return tr("No data arrived for %1 seconds. Please check the connection and try again.")
        .arg(kTransferTimeoutMs / 1000);
  }
  const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  if (((status == 403) || (status == 429)) && (reply->rawHeader("X-RateLimit-Remaining") == "0")) {
    return tr(
        "GitHub allows only a limited number of requests per hour without signing in. Please try again "
        "later.");
  }
  return reply->errorString();
}

/*================================== Listing ==================================*/

bool TessdataDownloader::listedFile(const QJsonObject& entry, const QString& listingPath, TessdataFile* file) {
  const QString name = entry.value("name").toString();
  // The name comes from the answer of the server and becomes part of the target path. Only plain
  // names like those of tessdata pass, nothing that leads out of the folder ("..", "/", "\", ":").
  static const QRegularExpression safeName(QStringLiteral("^[A-Za-z0-9_-]+\\.traineddata$"));
  if ((entry.value("type").toString() != "file") || !safeName.match(name).hasMatch()) {
    return false;
  }
  const double rawSize = entry.value("size").toDouble(-1.0);
  if (!std::isfinite(rawSize) || (rawSize <= 0.0) || (rawSize > static_cast<double>(kMaxTraineddataBytes))) {
    return false;
  }
  const qint64 parsedSize = static_cast<qint64>(rawSize);
  if ((parsedSize <= 0) || (parsedSize > kMaxTraineddataBytes)) {
    return false;
  }
  const QByteArray sha = entry.value("sha").toString().toLatin1();
  static const QRegularExpression shaHex(QStringLiteral("^[0-9a-fA-F]{40}$"));
  if (!shaHex.match(QString::fromLatin1(sha)).hasMatch()) {
    return false;
  }
  const QString url = entry.value("download_url").toString();
  if (!isAllowedDownloadUrl(QUrl(url))) {
    return false;
  }
  const QString codePrefix = listingPath.isEmpty() ? QString() : listingPath + '/';
  file->code = codePrefix + name.chopped(kSuffix.size());
  file->url = url;
  file->sha = sha.toLower();
  file->size = parsedSize;
  return OcrLanguages::isRecognitionModel(file->code);
}

void TessdataDownloader::fetchList() {
  if (isBusy()) {
    return;
  }
  m_cancelled = false;
  m_listedFiles.clear();
  // The languages, then the script models.
  m_pendingListings = QStringList{QString(), QStringLiteral("script")};
  requestListing(m_pendingListings.takeFirst());
}

void TessdataDownloader::requestListing(const QString& path) {
  m_listingBuffer.clear();
  m_listingTooLarge = false;
  m_reply = get(kListingUrl + path, true);
  m_reply->setProperty("listingPath", path);
  connect(m_reply, &QNetworkReply::readyRead, this, &TessdataDownloader::listingReadyRead);
  connect(m_reply, &QNetworkReply::finished, this, &TessdataDownloader::listingFinished);
}

void TessdataDownloader::listingReadyRead() {
  if (!m_reply || m_listingTooLarge) {
    return;
  }
  const QByteArray chunk = m_reply->readAll();
  if (m_listingBuffer.size() + chunk.size() > kMaxListingBytes) {
    m_listingTooLarge = true;
    m_listingBuffer.clear();
    m_reply->abort();
    return;
  }
  m_listingBuffer.append(chunk);
}

void TessdataDownloader::listingFinished() {
  if (m_reply && !m_listingTooLarge && (m_reply->error() == QNetworkReply::NoError)
      && (m_reply->bytesAvailable() > 0)) {
    listingReadyRead();
  }
  QNetworkReply* reply = m_reply;
  m_reply = nullptr;
  if (!reply) {
    return;
  }
  reply->deleteLater();
  if (m_cancelled) {
    m_listingBuffer.clear();
    return;
  }

  const QString path = reply->property("listingPath").toString();
  if (m_listingTooLarge) {
    m_listingBuffer.clear();
    if (path.isEmpty()) {
      emit listReady(std::vector<TessdataFile>(), tr("GitHub sent an unexpected response."));
      return;
    }
    // The script models are optional; offer the languages anyway.
  } else if (reply->error() != QNetworkReply::NoError) {
    m_listingBuffer.clear();
    if (path.isEmpty()) {
      emit listReady(std::vector<TessdataFile>(), replyError(reply));
      return;
    }
    // The script models are optional; offer the languages anyway.
  } else {
    const QJsonDocument doc = QJsonDocument::fromJson(m_listingBuffer);
    m_listingBuffer.clear();
    if (!doc.isArray() && path.isEmpty()) {
      emit listReady(std::vector<TessdataFile>(), tr("GitHub sent an unexpected response."));
      return;
    }
    const QJsonArray items = doc.array();
    for (const QJsonValue& value : items) {
      TessdataFile file;
      if (listedFile(value.toObject(), path, &file)) {
        m_listedFiles.push_back(file);
      }
    }
  }

  if (!m_pendingListings.isEmpty()) {
    requestListing(m_pendingListings.takeFirst());
    return;
  }
  emit listReady(m_listedFiles, QString());
}  // TessdataDownloader::listingFinished

/*================================= Downloading =================================*/

void TessdataDownloader::download(const std::vector<TessdataFile>& files, const QString& targetDir) {
  if (isBusy()) {
    return;
  }
  m_cancelled = false;
  m_queue.assign(files.begin(), files.end());
  m_targetDir = targetDir;
  m_downloaded.clear();
  m_bytesTotal = 0;
  for (const TessdataFile& file : files) {
    m_bytesTotal += file.size;
  }
  m_bytesDone = 0;
  startNextDownload();
}

namespace {
bool isLinkOrJunction(const QFileInfo& info) {
  if (info.isSymLink()) {
    return true;
  }
#if QT_VERSION >= QT_VERSION_CHECK(6, 4, 0)
  if (info.isJunction()) {
    return true;
  }
#endif
  return false;
}
}  // namespace

bool TessdataDownloader::isTargetWithinDir(const QString& targetFilePath, const QString& targetDir) {
  const QString cleanBase = QDir::cleanPath(QDir(targetDir).absolutePath());
  QString cleanPrefix = cleanBase;
  if (!cleanPrefix.endsWith(QLatin1Char('/'))) {
    cleanPrefix += QLatin1Char('/');
  }
  const QString cleanTarget = QDir::cleanPath(QFileInfo(targetFilePath).absoluteFilePath());
#ifdef Q_OS_WIN
  const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
  const Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
  if (!cleanTarget.startsWith(cleanPrefix, cs)) {
    return false;
  }
  const QFileInfo targetInfo(cleanTarget);
  if (isLinkOrJunction(targetInfo)) {
    return false;
  }
  const QFileInfo baseInfo(cleanBase);
  if (isLinkOrJunction(baseInfo)) {
    return false;
  }
  const QString canonicalBase = baseInfo.canonicalFilePath();
  if (!canonicalBase.isEmpty()) {
    QString canonicalPrefix = canonicalBase;
    if (!canonicalPrefix.endsWith(QLatin1Char('/'))) {
      canonicalPrefix += QLatin1Char('/');
    }
    QString cur = targetInfo.absolutePath();
    QString deepestExisting;
    while (true) {
      const QFileInfo curInfo(cur);
      if (isLinkOrJunction(curInfo)) {
        return false;
      }
      if (deepestExisting.isEmpty() && curInfo.exists()) {
        if (!curInfo.isDir()) {
          return false;
        }
        deepestExisting = curInfo.canonicalFilePath();
      }
      if (cur.compare(cleanBase, cs) == 0) {
        break;
      }
      const QString parent = QFileInfo(cur).absolutePath();
      if ((parent == cur) || !parent.startsWith(cleanBase, cs)) {
        break;
      }
      cur = parent;
    }
    if (!deepestExisting.isEmpty() && (deepestExisting.compare(canonicalBase, cs) != 0)
        && !deepestExisting.startsWith(canonicalPrefix, cs)) {
      return false;
    }
  }
  return true;
}

void TessdataDownloader::startNextDownload() {
  if (m_queue.empty()) {
    finishDownloads(QString());
    return;
  }
  const TessdataFile& file = m_queue.front();
  const QUrl parsedUrl(file.url);
  const bool urlAllowed
      = isAllowedDownloadUrl(parsedUrl) || (m_allowLocalFileUrlsForTesting && parsedUrl.isLocalFile());
  if (!urlAllowed || (file.size <= 0) || (file.size > kMaxTraineddataBytes)) {
    finishDownloads(tr("Downloading \"%1\" failed: %2").arg(file.code, tr("Invalid file name.")));
    return;
  }
  const QString target = OcrLanguages::filePath(m_targetDir, file.code);
  // A second guard besides the name check in listedFile(): the file must end up in the folder.
  if (!isTargetWithinDir(target, m_targetDir)) {
    finishDownloads(tr("Could not write %1: %2").arg(QDir::toNativeSeparators(target), tr("Invalid file name.")));
    return;
  }
  if (!QDir().mkpath(QFileInfo(target).absolutePath())) {
    finishDownloads(
        tr("Could not create the folder %1.").arg(QDir::toNativeSeparators(QFileInfo(target).absolutePath())));
    return;
  }
  // Re-check after mkpath so a pre-existing symlinked subdirectory cannot redirect QSaveFile.
  if (!isTargetWithinDir(target, m_targetDir)) {
    finishDownloads(tr("Could not write %1: %2").arg(QDir::toNativeSeparators(target), tr("Invalid file name.")));
    return;
  }
  // QSaveFile writes to a temporary file and only renames it on commit().
  m_file = std::make_unique<QSaveFile>(target);
  if (!m_file->open(QIODevice::WriteOnly)) {
    const QString reason = m_file->errorString();
    m_file.reset();
    finishDownloads(tr("Could not write %1: %2").arg(QDir::toNativeSeparators(target), reason));
    return;
  }
  m_hash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha1);
  m_hash->addData("blob " + QByteArray::number(file.size) + '\0');
  m_bytesReceived = 0;
  m_downloadOversized = false;

  m_reply = get(file.url, false);
  connect(m_reply, &QNetworkReply::readyRead, this, &TessdataDownloader::downloadReadyRead);
  connect(m_reply, &QNetworkReply::downloadProgress, this,
          [this](const qint64 received, qint64) { emit progress(m_bytesDone + received, m_bytesTotal); });
  connect(m_reply, &QNetworkReply::finished, this, &TessdataDownloader::downloadFinished);
}

void TessdataDownloader::downloadReadyRead() {
  if (!m_reply || !m_file || m_downloadOversized || m_queue.empty()) {
    return;
  }
  const QByteArray data = m_reply->readAll();
  const qint64 limit = std::min(m_queue.front().size, kMaxTraineddataBytes);
  if (data.size() > (limit - m_bytesReceived)) {
    m_downloadOversized = true;
    m_reply->abort();
    return;
  }
  m_bytesReceived += data.size();
  m_hash->addData(data);
  if (m_file->write(data) != data.size()) {
    // Reported in downloadFinished() through the file's error state.
    m_reply->abort();
  }
}

void TessdataDownloader::downloadFinished() {
  if (m_reply && !m_downloadOversized && (m_reply->error() == QNetworkReply::NoError)
      && (m_reply->bytesAvailable() > 0)) {
    downloadReadyRead();
  }
  QNetworkReply* reply = m_reply;
  m_reply = nullptr;
  if (!reply || m_queue.empty()) {
    return;
  }
  reply->deleteLater();
  const TessdataFile file = m_queue.front();

  if (m_cancelled) {
    m_file->cancelWriting();
    finishDownloads(QString());
    return;
  }
  if (m_downloadOversized) {
    m_file->cancelWriting();
    finishDownloads(tr("The downloaded file of \"%1\" is incomplete or damaged. Please try again.").arg(file.code));
    return;
  }
  if (m_file->error() != QFileDevice::NoError) {
    const QString reason = m_file->errorString();
    m_file->cancelWriting();
    finishDownloads(tr("Could not write the language file of \"%1\": %2").arg(file.code, reason));
    return;
  }
  if (reply->error() != QNetworkReply::NoError) {
    m_file->cancelWriting();
    finishDownloads(tr("Downloading \"%1\" failed: %2").arg(file.code, replyError(reply)));
    return;
  }
  if ((m_bytesReceived != file.size) || (m_hash->result().toHex() != file.sha)) {
    m_file->cancelWriting();
    finishDownloads(tr("The downloaded file of \"%1\" is incomplete or damaged. Please try again.").arg(file.code));
    return;
  }
  if (!m_file->commit()) {
    finishDownloads(tr("Could not write the language file of \"%1\": %2").arg(file.code, m_file->errorString()));
    return;
  }

  m_file.reset();
  m_downloaded.push_back(file.code);
  m_bytesDone += file.size;
  m_queue.pop_front();
  emit progress(m_bytesDone, m_bytesTotal);
  startNextDownload();
}  // TessdataDownloader::downloadFinished

void TessdataDownloader::finishDownloads(const QString& error) {
  m_queue.clear();
  // An uncommitted QSaveFile discards its temporary file.
  m_file.reset();
  m_hash.reset();
  emit finished(m_downloaded, error, m_cancelled);
}

void TessdataDownloader::cancel() {
  m_cancelled = true;
  if (m_reply) {
    // Leads to listingFinished() or downloadFinished().
    m_reply->abort();
  }
}
