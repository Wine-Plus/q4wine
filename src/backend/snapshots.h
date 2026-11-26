/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_BACKEND_SNAPSHOTS_H
#define Q4WINE_BACKEND_SNAPSHOTS_H

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

#include "backend/common.h"
#include "backend/winetool.h"

namespace q4w {

struct Snapshot {
  QString id;          //!< sortable, e.g. 20261126-201530123-ab12 (UTC, ms)
  QDateTime created;   //!< UTC
  QString message;
  QString prefixPath;  //!< prefix the snapshot was taken from
  QString runner;      //!< runner name at snapshot time
  qint64 archiveSize = 0;
  QString archivePath;
};

/*! \brief Whole-prefix snapshots as compressed tar archives.
 *
 * Stored outside the prefix in Paths::snapshotsDir()/<key>/, where key is
 * derived from the prefix's canonical path, as <id>.tar.zst plus <id>.json.
 * The archives are plain tarballs: they can also be restored by hand with
 * `tar --zstd -xf`. Wine processes of the prefix are stopped first so the
 * registry files are consistent.
 *
 * Restore extracts next to the prefix and swaps directories only after a
 * complete, successful extraction, so a failed restore leaves the prefix as
 * it was.
 */
class SnapshotManager {
 public:
  explicit SnapshotManager(const QString &root = QString());

  QString storageDir(const QString &prefixPath) const;
  QList<Snapshot> list(const QString &prefixPath) const;  //!< newest first
  std::optional<Snapshot> find(const QString &prefixPath, const QString &id) const;

  //! Paths relative to the prefix that are never stored (caches etc.).
  static QStringList defaultExcludes();

  std::optional<Snapshot> create(const WineTarget &target, const QString &message,
                                 const Task &task = {}, QString *error = nullptr,
                                 const QStringList &extraExcludes = {}) const;
  Result restore(const WineTarget &target, const QString &id, const Task &task = {}) const;
  Result remove(const QString &prefixPath, const QString &id) const;
  //! Keep only the newest `keep` snapshots whose message starts with prefix.
  int prune(const QString &prefixPath, int keep, const QString &messagePrefix) const;

 private:
  QString root_;
};

}  // namespace q4w

#endif
