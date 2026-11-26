/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "backend/snapshots.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QUuid>
#include <algorithm>

#include "backend/archive.h"
#include "backend/paths.h"

namespace q4w {

namespace {
QString canonical(const QString &path) {
  const QString c = QFileInfo(path).canonicalFilePath();
  return c.isEmpty() ? QDir::cleanPath(QFileInfo(path).absoluteFilePath()) : c;
}

bool validId(const QString &id) {
  static const QRegularExpression re(QStringLiteral("^[0-9]{8}-[0-9]{9}-[0-9a-f]{4}$"));
  return re.match(id).hasMatch();
}

qint64 dirSize(const QString &dir) {
  qint64 total = 0;
  QDirIterator it(dir, QDir::Files | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                  QDirIterator::Subdirectories);
  while (it.hasNext()) {
    it.next();
    if (!it.fileInfo().isSymLink()) total += it.fileInfo().size();
  }
  return total;
}
}  // namespace

SnapshotManager::SnapshotManager(const QString &root)
    : root_(root.isEmpty() ? Paths::snapshotsDir() : root) {}

QString SnapshotManager::storageDir(const QString &prefixPath) const {
  const QString c = canonical(prefixPath);
  const QString key = QFileInfo(c).fileName().replace(QRegularExpression("[^A-Za-z0-9_.-]"), "_") +
                      "-" +
                      QString::fromLatin1(
                          QCryptographicHash::hash(c.toUtf8(), QCryptographicHash::Sha256).toHex().left(12));
  return root_ + "/" + key;
}

QStringList SnapshotManager::defaultExcludes() {
  // Snapshots are faithful by default: even MSI's $PatchCache$ and
  // C:\windows\temp can matter to installers. Callers may add excludes.
  return {};
}

QList<Snapshot> SnapshotManager::list(const QString &prefixPath) const {
  QList<Snapshot> out;
  const QDir dir(storageDir(prefixPath));
  for (const QString &meta : dir.entryList({"*.json"}, QDir::Files)) {
    QFile f(dir.filePath(meta));
    if (!f.open(QIODevice::ReadOnly)) continue;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    Snapshot s;
    s.id = o.value("id").toString();
    if (!validId(s.id) || meta != s.id + ".json") continue;
    s.created = QDateTime::fromString(o.value("created").toString(), Qt::ISODateWithMs);
    s.message = o.value("message").toString();
    s.prefixPath = o.value("prefix").toString();
    s.runner = o.value("runner").toString();
    s.archivePath = dir.filePath(s.id + ".tar.zst");
    s.archiveSize = QFileInfo(s.archivePath).size();
    if (!QFileInfo::exists(s.archivePath)) continue;
    out << s;
  }
  std::sort(out.begin(), out.end(), [](const Snapshot &a, const Snapshot &b) {
    return a.created != b.created ? a.created > b.created : a.id > b.id;
  });
  return out;
}

std::optional<Snapshot> SnapshotManager::find(const QString &prefixPath, const QString &id) const {
  for (const Snapshot &s : list(prefixPath))
    if (s.id == id) return s;
  return std::nullopt;
}

std::optional<Snapshot> SnapshotManager::create(const WineTarget &target, const QString &message,
                                                const Task &task, QString *error,
                                                const QStringList &extraExcludes) const {
  auto fail = [&](const QString &m) -> std::optional<Snapshot> {
    if (error) *error = m;
    return std::nullopt;
  };
  const QString prefix = canonical(target.prefixPath);
  if (!QFileInfo::exists(prefix + "/system.reg"))
    return fail(QStringLiteral("%1 is not a Wine prefix").arg(target.prefixPath));

  const QString dir = Paths::ensure(storageDir(prefix));
  // Worst case the archive is as big as the prefix; require that much room.
  const qint64 needed = dirSize(prefix) / 2;
  const QStorageInfo storage(dir);
  if (storage.isValid() && storage.bytesAvailable() < needed + 50 * 1024 * 1024)
    return fail(QStringLiteral("Not enough free space in %1 for a snapshot").arg(dir));

  if (target.runner.isValid()) {
    task.say(QStringLiteral("Stopping Wine processes of the prefix..."));
    if (WineTool::killPrefix(target).timedOut) return fail(QStringLiteral("Could not stop wineserver"));
  }

  Snapshot s;
  s.created = QDateTime::currentDateTimeUtc();
  for (const Snapshot &existing : list(prefix))
    if (existing.created >= s.created) s.created = existing.created.addMSecs(1);
  s.id = s.created.toString("yyyyMMdd-HHmmsszzz") + "-" +
         QString::number(QRandomGenerator::global()->bounded(0x10000), 16).rightJustified(4, '0');
  s.message = message;
  s.prefixPath = prefix;
  s.runner = target.runner.name;
  s.archivePath = dir + "/" + s.id + ".tar.zst";

  task.say(QStringLiteral("Creating snapshot %1...").arg(s.id));
  if (Result r = Archive::create(prefix, s.archivePath, defaultExcludes() + extraExcludes, task); !r)
    return fail(r.error);
  s.archiveSize = QFileInfo(s.archivePath).size();

  const QJsonObject meta{{"id", s.id},
                         {"created", s.created.toString(Qt::ISODateWithMs)},
                         {"message", s.message},
                         {"prefix", s.prefixPath},
                         {"runner", s.runner},
                         {"format", "tar.zst"}};
  QFile f(dir + "/" + s.id + ".json");
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
      f.write(QJsonDocument(meta).toJson()) < 0) {
    QFile::remove(s.archivePath);
    return fail(QStringLiteral("Cannot write snapshot metadata"));
  }
  task.say(QStringLiteral("Snapshot %1 created (%2 MiB)").arg(s.id).arg(s.archiveSize / (1024 * 1024)));
  return s;
}

Result SnapshotManager::restore(const WineTarget &target, const QString &id, const Task &task) const {
  if (!validId(id)) return Result::failure(QStringLiteral("Invalid snapshot id %1").arg(id));
  const QString prefix = canonical(target.prefixPath);
  const auto snap = find(prefix, id);
  if (!snap) return Result::failure(QStringLiteral("Snapshot %1 not found").arg(id));

  if (target.runner.isValid()) {
    task.say(QStringLiteral("Stopping Wine processes of the prefix..."));
    if (WineTool::killPrefix(target).timedOut) return Result::failure(QStringLiteral("Could not stop wineserver"));
  }

  const QString tag = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
  const QString incoming = prefix + ".q4wine-restore-" + tag;
  const QString old = prefix + ".q4wine-old-" + tag;
  task.say(QStringLiteral("Extracting snapshot %1...").arg(id));
  if (Result r = Archive::extract(snap->archivePath, incoming, task); !r) {
    QDir(incoming).removeRecursively();
    return r;
  }
  if (!QFileInfo::exists(incoming + "/system.reg")) {
    QDir(incoming).removeRecursively();
    return Result::failure(QStringLiteral("Snapshot %1 does not contain a prefix").arg(id));
  }
  if (!QDir().rename(prefix, old)) {
    QDir(incoming).removeRecursively();
    return Result::failure(QStringLiteral("Cannot move the current prefix aside"));
  }
  if (!QDir().rename(incoming, prefix)) {
    QDir().rename(old, prefix);  // put the original back
    QDir(incoming).removeRecursively();
    return Result::failure(QStringLiteral("Cannot move the restored prefix into place"));
  }
  task.say(QStringLiteral("Removing the previous prefix state..."));
  QDir(old).removeRecursively();
  task.say(QStringLiteral("Restored snapshot %1").arg(id));
  return Result::success();
}

Result SnapshotManager::remove(const QString &prefixPath, const QString &id) const {
  const auto snap = find(prefixPath, id);
  if (!snap) return Result::failure(QStringLiteral("Snapshot %1 not found").arg(id));
  QFile::remove(snap->archivePath);
  QFile::remove(QFileInfo(snap->archivePath).absolutePath() + "/" + id + ".json");
  return Result::success();
}

int SnapshotManager::prune(const QString &prefixPath, int keep, const QString &messagePrefix) const {
  int removed = 0, kept = 0;
  for (const Snapshot &s : list(prefixPath)) {
    if (!s.message.startsWith(messagePrefix)) continue;
    if (kept < keep) {
      ++kept;
      continue;
    }
    if (remove(prefixPath, s.id)) ++removed;
  }
  return removed;
}

}  // namespace q4w
