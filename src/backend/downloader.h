/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_BACKEND_DOWNLOADER_H
#define Q4WINE_BACKEND_DOWNLOADER_H

#include <QByteArray>
#include <QCryptographicHash>
#include <QString>
#include <QUrl>

#include "backend/common.h"

namespace q4w {

struct DownloadRequest {
  QUrl url;
  QString fileName;  //!< Name in the cache; defaults to the URL file name.
  QString md5;       //!< Expected MD5 (hex), optional.
  QString sha256;    //!< Expected SHA-256 (hex), optional.
  qint64 expectedSize = -1;
};

/*! \brief Blocking HTTP(S)/file downloader with a verified shared cache.
 *
 * Runs its own event loop, so it can be used from the CLI and from worker
 * threads. Files are written to "<name>.part" and renamed once complete and
 * verified. A cached file is reused only when it passes verification (or,
 * with no checksum, when its size matches expectedSize).
 */
class Downloader {
 public:
  explicit Downloader(const QString &cacheDir = QString());

  //! Download (or reuse) a file. Returns its cache path, empty on failure.
  QString fetch(const DownloadRequest &request, const Task &task = {},
                QString *error = nullptr) const;

  //! Fetch a small resource into memory (indexes, manifests).
  static bool get(const QUrl &url, QByteArray *data, QString *error,
                  int timeoutMs = 15000);

  static QString fileHash(const QString &path,
                          QCryptographicHash::Algorithm algorithm);
  static bool verify(const QString &path, const DownloadRequest &request,
                     QString *error);
  static QByteArray userAgent();

  QString cacheDir() const { return cacheDir_; }

 private:
  QString cacheDir_;
};

}  // namespace q4w

#endif
