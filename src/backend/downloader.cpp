/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "backend/downloader.h"

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>

#include "backend/paths.h"

#ifndef Q4WINE_BACKEND_VERSION
#define Q4WINE_BACKEND_VERSION "dev"
#endif

namespace q4w {

namespace {
void setError(QString *error, const QString &message) {
  if (error) *error = message;
}

QNetworkRequest makeRequest(const QUrl &url) {
  QNetworkRequest request(url);
  request.setHeader(QNetworkRequest::UserAgentHeader, Downloader::userAgent());
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::NoLessSafeRedirectPolicy);
  return request;
}
}  // namespace

Downloader::Downloader(const QString &cacheDir)
    : cacheDir_(cacheDir.isEmpty() ? Paths::downloadsDir() : cacheDir) {}

QByteArray Downloader::userAgent() {
  return QByteArray("q4wine/") + Q4WINE_BACKEND_VERSION;
}

QString Downloader::fileHash(const QString &path,
                             QCryptographicHash::Algorithm algorithm) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) return QString();
  QCryptographicHash hash(algorithm);
  if (!hash.addData(&file)) return QString();
  return QString::fromLatin1(hash.result().toHex());
}

bool Downloader::verify(const QString &path, const DownloadRequest &request,
                        QString *error) {
  QFileInfo info(path);
  if (!info.isFile()) {
    setError(error, QStringLiteral("File %1 does not exist").arg(path));
    return false;
  }
  if (request.expectedSize >= 0 && info.size() != request.expectedSize &&
      request.md5.isEmpty() && request.sha256.isEmpty()) {
    setError(error, QStringLiteral("Size mismatch for %1: %2 != %3")
                        .arg(path)
                        .arg(info.size())
                        .arg(request.expectedSize));
    return false;
  }
  if (!request.sha256.isEmpty()) {
    const QString actual = fileHash(path, QCryptographicHash::Sha256);
    if (actual.compare(request.sha256, Qt::CaseInsensitive) != 0) {
      setError(error, QStringLiteral("SHA-256 mismatch for %1: expected %2, got %3")
                          .arg(info.fileName(), request.sha256, actual));
      return false;
    }
  }
  if (!request.md5.isEmpty()) {
    const QString actual = fileHash(path, QCryptographicHash::Md5);
    if (actual.compare(request.md5, Qt::CaseInsensitive) != 0) {
      setError(error, QStringLiteral("MD5 mismatch for %1: expected %2, got %3")
                          .arg(info.fileName(), request.md5, actual));
      return false;
    }
  }
  return true;
}

bool Downloader::get(const QUrl &url, QByteArray *data, QString *error,
                     int timeoutMs) {
  QNetworkAccessManager nam;
  QNetworkReply *reply = nam.get(makeRequest(url));
  QEventLoop loop;
  QTimer timer;
  timer.setSingleShot(true);
  QObject::connect(&timer, &QTimer::timeout, reply, &QNetworkReply::abort);
  QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
  timer.start(timeoutMs);
  if (!reply->isFinished()) loop.exec();
  const bool ok = reply->error() == QNetworkReply::NoError;
  if (ok) {
    *data = reply->readAll();
  } else {
    setError(error, QStringLiteral("%1: %2").arg(url.toString(), reply->errorString()));
  }
  reply->deleteLater();
  return ok;
}

QString Downloader::fetch(const DownloadRequest &request, const Task &task,
                          QString *error) const {
  QString name = request.fileName;
  if (name.isEmpty()) name = request.url.fileName();
  if (name.isEmpty() || name.contains('/') || name == "." || name == "..") {
    setError(error, QStringLiteral("Invalid download file name '%1'").arg(name));
    return QString();
  }

  // Cache key: hash of the URL, so different files sharing a name never clash.
  const QString key = QString::fromLatin1(
      QCryptographicHash::hash(request.url.toEncoded(), QCryptographicHash::Sha256)
          .toHex()
          .left(16));
  const QString dir = Paths::ensure(cacheDir_ + "/" + key);
  const QString target = dir + "/" + name;
  const bool hasChecksum = !request.md5.isEmpty() || !request.sha256.isEmpty();

  if (QFileInfo::exists(target)) {
    QString why;
    if ((hasChecksum || request.expectedSize >= 0) && verify(target, request, &why)) {
      task.say(QStringLiteral("Using cached %1").arg(name));
      return target;
    }
    QFile::remove(target);
  }

  const QString part = target + ".part";
  QFile out(part);
  if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    setError(error, QStringLiteral("Cannot write %1: %2").arg(part, out.errorString()));
    return QString();
  }

  task.say(QStringLiteral("Downloading %1").arg(request.url.toString()));
  QNetworkAccessManager nam;
  QNetworkReply *reply = nam.get(makeRequest(request.url));
  QEventLoop loop;
  bool writeFailed = false;
  QTimer cancelPoll;
  QObject::connect(reply, &QNetworkReply::readyRead, [&]() {
    const QByteArray chunk = reply->readAll();
    if (out.write(chunk) != chunk.size()) {
      writeFailed = true;
      reply->abort();
    }
  });
  QObject::connect(reply, &QNetworkReply::downloadProgress,
                   [&](qint64 done, qint64 total) {
                     task.step(done, total > 0 ? total : request.expectedSize);
                   });
  QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
  QObject::connect(&cancelPoll, &QTimer::timeout, [&]() {
    if (task.cancelled()) reply->abort();
  });
  cancelPoll.start(200);
  if (!reply->isFinished()) loop.exec();
  cancelPoll.stop();

  const QByteArray rest = reply->readAll();
  if (!rest.isEmpty() && out.write(rest) != rest.size()) writeFailed = true;
  out.close();

  QString failure;
  if (task.cancelled()) {
    failure = QStringLiteral("Download cancelled");
  } else if (writeFailed) {
    failure = QStringLiteral("Write error while downloading %1").arg(name);
  } else if (reply->error() != QNetworkReply::NoError) {
    failure = QStringLiteral("Download of %1 failed: %2")
                  .arg(request.url.toString(), reply->errorString());
  }
  reply->deleteLater();

  if (failure.isEmpty() && !verify(part, request, &failure)) {
    // verify() already filled 'failure'
  }
  if (!failure.isEmpty()) {
    QFile::remove(part);
    setError(error, failure);
    return QString();
  }

  QFile::remove(target);
  if (!QFile::rename(part, target)) {
    QFile::remove(part);
    setError(error, QStringLiteral("Cannot move %1 into place").arg(part));
    return QString();
  }
  return target;
}

}  // namespace q4w
