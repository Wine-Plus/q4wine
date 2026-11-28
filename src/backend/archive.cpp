/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "backend/archive.h"

#include <archive.h>
#include <archive_entry.h>

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <memory>

namespace q4w::Archive {

namespace {

struct ReadDeleter {
  void operator()(struct archive *a) const { archive_read_free(a); }
};
struct WriteDeleter {
  void operator()(struct archive *a) const { archive_write_free(a); }
};
using ReadPtr = std::unique_ptr<struct archive, ReadDeleter>;
using WritePtr = std::unique_ptr<struct archive, WriteDeleter>;

QString err(struct archive *a) {
  const char *s = archive_error_string(a);
  return s ? QString::fromLocal8Bit(s) : QStringLiteral("unknown libarchive error");
}

//! Normalise an archive entry path; empty result = reject.
QString safeRelative(const char *raw) {
  if (!raw) return QString();
  QString path = QString::fromUtf8(raw);
  if (path.startsWith('/')) return QString();
  while (path.startsWith("./")) path.remove(0, 2);
  if (path.isEmpty() || path == ".") return QStringLiteral(".");
  const QStringList parts = path.split('/', Qt::SkipEmptyParts);
  for (const QString &p : parts) {
    if (p == "..") return QString();
  }
  return parts.join('/');
}

/*! True if any parent component of rel (inside root) is a symlink.
 *  libarchive's SECURE_SYMLINKS does not protect absolute target paths, so
 *  the check is done here for every entry and hardlink target. */
bool throughSymlink(const QString &root, const QString &rel) {
  const QStringList parts = rel.split('/');
  QString current = root;
  for (int i = 0; i + 1 < parts.size(); ++i) {
    current += '/' + parts.at(i);
    if (QFileInfo(current).isSymLink()) return true;
  }
  return false;
}

int copyData(struct archive *in, struct archive *out) {
  const void *buff;
  size_t size;
  la_int64_t offset;
  for (;;) {
    int r = archive_read_data_block(in, &buff, &size, &offset);
    if (r == ARCHIVE_EOF) return ARCHIVE_OK;
    if (r < ARCHIVE_OK) return r;
    if (archive_write_data_block(out, buff, size, offset) < ARCHIVE_OK) return ARCHIVE_FATAL;
  }
}

}  // namespace

Result extract(const QString &archivePath, const QString &destDir,
               const Task &task, QStringList *topLevel) {
  ReadPtr in(archive_read_new());
  archive_read_support_filter_all(in.get());
  archive_read_support_format_all(in.get());

  WritePtr out(archive_write_disk_new());
  archive_write_disk_set_options(
      out.get(), ARCHIVE_EXTRACT_TIME | ARCHIVE_EXTRACT_PERM |
                     ARCHIVE_EXTRACT_SECURE_SYMLINKS |
                     ARCHIVE_EXTRACT_SECURE_NODOTDOT | ARCHIVE_EXTRACT_UNLINK);
  archive_write_disk_set_standard_lookup(out.get());

  const QByteArray file = QFile::encodeName(archivePath);
  if (archive_read_open_filename(in.get(), file.constData(), 1 << 16) != ARCHIVE_OK)
    return Result::failure(QStringLiteral("Cannot open %1: %2").arg(archivePath, err(in.get())));

  if (!QDir().mkpath(destDir))
    return Result::failure(QStringLiteral("Cannot create %1").arg(destDir));
  const QString root = QDir(destDir).canonicalPath();
  const qint64 total = QFileInfo(archivePath).size();
  QSet<QString> tops;

  struct archive_entry *entry = nullptr;
  for (;;) {
    if (task.cancelled()) return Result::failure(QStringLiteral("Extraction cancelled"));
    int r = archive_read_next_header(in.get(), &entry);
    if (r == ARCHIVE_EOF) break;
    if (r < ARCHIVE_WARN)
      return Result::failure(QStringLiteral("Corrupt archive %1: %2").arg(archivePath, err(in.get())));

    const QString rel = safeRelative(archive_entry_pathname(entry));
    if (rel.isEmpty())
      return Result::failure(QStringLiteral("Unsafe path in archive: %1")
                                 .arg(QString::fromUtf8(archive_entry_pathname(entry))));
    if (rel == ".") continue;
    if (throughSymlink(root, rel))
      return Result::failure(QStringLiteral("Archive entry %1 would be written through a symlink")
                                 .arg(rel));
    tops.insert(rel.section('/', 0, 0));

    const QByteArray full = QFile::encodeName(root + "/" + rel);
    archive_entry_set_pathname(entry, full.constData());

    if (const char *hard = archive_entry_hardlink(entry)) {
      const QString hrel = safeRelative(hard);
      if (hrel.isEmpty() || hrel == "." || throughSymlink(root, hrel + "/x"))
        return Result::failure(QStringLiteral("Unsafe hardlink in archive: %1")
                                   .arg(QString::fromUtf8(hard)));
      const QByteArray hfull = QFile::encodeName(root + "/" + hrel);
      archive_entry_set_hardlink(entry, hfull.constData());
    }

    r = archive_write_header(out.get(), entry);
    if (r < ARCHIVE_WARN)
      return Result::failure(QStringLiteral("Cannot extract %1: %2").arg(rel, err(out.get())));
    if (archive_entry_size(entry) > 0 && copyData(in.get(), out.get()) != ARCHIVE_OK)
      return Result::failure(QStringLiteral("Cannot write %1: %2").arg(rel, err(out.get())));
    if (archive_write_finish_entry(out.get()) < ARCHIVE_WARN)
      return Result::failure(QStringLiteral("Cannot finish %1: %2").arg(rel, err(out.get())));
    task.step(archive_filter_bytes(in.get(), -1), total);
  }
  if (archive_write_close(out.get()) != ARCHIVE_OK)
    return Result::failure(err(out.get()));
  if (topLevel) {
    *topLevel = QStringList(tops.begin(), tops.end());
    topLevel->sort();
  }
  return Result::success();
}

Result create(const QString &srcDir, const QString &archivePath,
              const QStringList &exclude, const Task &task) {
  return create(srcDir, archivePath, exclude, task, QString(), {});
}

Result create(const QString &srcDir, const QString &archivePath, const QStringList &exclude,
              const Task &task, const QString &pathPrefix,
              const QList<QPair<QString, QByteArray>> &extraFiles) {
  const QString root = QDir(srcDir).absolutePath();
  if (!QFileInfo(root).isDir())
    return Result::failure(QStringLiteral("%1 is not a directory").arg(srcDir));
  const QSet<QString> skip(exclude.begin(), exclude.end());
  auto excluded = [&](const QString &rel) {
    for (QString p = rel; !p.isEmpty(); p = p.section('/', 0, -2)) {
      if (skip.contains(p)) return true;
      if (!p.contains('/')) break;
    }
    return false;
  };

  // Pre-compute total bytes for progress.
  qint64 totalBytes = 0;
  {
    QDirIterator it(root, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
      it.next();
      const QFileInfo fi = it.fileInfo();
      if (fi.isFile() && !fi.isSymLink() && !excluded(QDir(root).relativeFilePath(fi.filePath())))
        totalBytes += fi.size();
    }
  }

  WritePtr out(archive_write_new());
  archive_write_set_format_pax_restricted(out.get());
  int filter = ARCHIVE_OK;
  if (archivePath.endsWith(".zst")) {
    filter = archive_write_add_filter_zstd(out.get());
    if (filter == ARCHIVE_OK) archive_write_set_filter_option(out.get(), "zstd", "compression-level", "3");
  } else if (archivePath.endsWith(".xz")) {
    filter = archive_write_add_filter_xz(out.get());
  } else if (archivePath.endsWith(".gz") || archivePath.endsWith(".tgz")) {
    filter = archive_write_add_filter_gzip(out.get());
  }
  if (filter != ARCHIVE_OK)
    return Result::failure(QStringLiteral("Compression not supported: %1").arg(err(out.get())));

  QDir().mkpath(QFileInfo(archivePath).absolutePath());
  const QString tmp = archivePath + ".part";
  const QByteArray tmpName = QFile::encodeName(tmp);
  if (archive_write_open_filename(out.get(), tmpName.constData()) != ARCHIVE_OK)
    return Result::failure(QStringLiteral("Cannot create %1: %2").arg(tmp, err(out.get())));

  ReadPtr disk(archive_read_disk_new());
  archive_read_disk_set_standard_lookup(disk.get());
  archive_read_disk_set_symlink_physical(disk.get());
  const QByteArray rootName = QFile::encodeName(root);
  if (archive_read_disk_open(disk.get(), rootName.constData()) != ARCHIVE_OK) {
    QFile::remove(tmp);
    return Result::failure(QStringLiteral("Cannot read %1: %2").arg(root, err(disk.get())));
  }

  qint64 written = 0;
  QByteArray buffer(1 << 16, Qt::Uninitialized);
  auto fail = [&](const QString &message) {
    archive_read_close(disk.get());
    archive_write_close(out.get());
    QFile::remove(tmp);
    return Result::failure(message);
  };

  for (const auto &extra : extraFiles) {
    std::unique_ptr<struct archive_entry, void (*)(struct archive_entry *)> e(archive_entry_new(),
                                                                              archive_entry_free);
    const QByteArray name = extra.first.toUtf8();
    archive_entry_set_pathname(e.get(), name.constData());
    archive_entry_set_filetype(e.get(), AE_IFREG);
    archive_entry_set_perm(e.get(), 0644);
    archive_entry_set_size(e.get(), extra.second.size());
    archive_entry_set_mtime(e.get(), QDateTime::currentSecsSinceEpoch(), 0);
    if (archive_write_header(out.get(), e.get()) < ARCHIVE_WARN ||
        archive_write_data(out.get(), extra.second.constData(), size_t(extra.second.size())) < 0)
      return fail(QStringLiteral("Cannot add %1: %2").arg(extra.first, err(out.get())));
  }

  for (;;) {
    if (task.cancelled()) return fail(QStringLiteral("Archive creation cancelled"));
    struct archive_entry *entry = archive_entry_new();
    std::unique_ptr<struct archive_entry, void (*)(struct archive_entry *)> guard(entry, archive_entry_free);
    int r = archive_read_next_header2(disk.get(), entry);
    if (r == ARCHIVE_EOF) break;
    if (r < ARCHIVE_WARN) return fail(QStringLiteral("Cannot read %1: %2").arg(root, err(disk.get())));

    const QString full = QFile::decodeName(archive_entry_sourcepath(entry));
    QString rel = QDir(root).relativeFilePath(full);
    if (rel == ".") {
      archive_read_disk_descend(disk.get());
      continue;  // root itself
    }
    if (excluded(rel)) continue;  // not descending skips the whole subtree
    archive_read_disk_descend(disk.get());

    const QByteArray relName = (pathPrefix + rel).toUtf8();
    archive_entry_set_pathname(entry, relName.constData());
    // Hard links name their target by source path; store it under the prefix too
    if (const char *link = archive_entry_hardlink(entry)) {
      const QByteArray target =
          (pathPrefix + QDir(root).relativeFilePath(QFile::decodeName(link))).toUtf8();
      archive_entry_set_hardlink(entry, target.constData());
    }
    if (archive_write_header(out.get(), entry) < ARCHIVE_WARN)
      return fail(QStringLiteral("Cannot add %1: %2").arg(rel, err(out.get())));

    if (archive_entry_filetype(entry) == AE_IFREG && archive_entry_size(entry) > 0) {
      QFile f(full);
      if (!f.open(QIODevice::ReadOnly)) return fail(QStringLiteral("Cannot read %1").arg(full));
      for (;;) {
        const qint64 n = f.read(buffer.data(), buffer.size());
        if (n < 0) return fail(QStringLiteral("Cannot read %1").arg(full));
        if (n == 0) break;
        if (archive_write_data(out.get(), buffer.constData(), size_t(n)) < 0)
          return fail(QStringLiteral("Cannot write %1: %2").arg(rel, err(out.get())));
        written += n;
        task.step(written, totalBytes);
      }
    }
  }
  archive_read_close(disk.get());
  if (archive_write_close(out.get()) != ARCHIVE_OK) {
    QFile::remove(tmp);
    return Result::failure(err(out.get()));
  }
  QFile::remove(archivePath);
  if (!QFile::rename(tmp, archivePath)) {
    QFile::remove(tmp);
    return Result::failure(QStringLiteral("Cannot move %1 into place").arg(tmp));
  }
  return Result::success();
}

std::optional<QByteArray> readFile(const QString &archivePath, const QString &entryPath,
                                   qint64 maxSize, QString *error) {
  ReadPtr in(archive_read_new());
  archive_read_support_filter_all(in.get());
  archive_read_support_format_all(in.get());
  const QByteArray file = QFile::encodeName(archivePath);
  if (archive_read_open_filename(in.get(), file.constData(), 1 << 16) != ARCHIVE_OK) {
    if (error) *error = err(in.get());
    return std::nullopt;
  }
  struct archive_entry *entry;
  while (archive_read_next_header(in.get(), &entry) == ARCHIVE_OK) {
    QString name = QString::fromUtf8(archive_entry_pathname(entry));
    if (name.startsWith("./")) name = name.mid(2);
    if (name != entryPath || archive_entry_filetype(entry) != AE_IFREG) {
      archive_read_data_skip(in.get());
      continue;
    }
    if (archive_entry_size(entry) > maxSize) {
      if (error) *error = QStringLiteral("%1 is too large").arg(entryPath);
      return std::nullopt;
    }
    QByteArray data(archive_entry_size(entry), Qt::Uninitialized);
    if (archive_read_data(in.get(), data.data(), size_t(data.size())) != data.size()) {
      if (error) *error = err(in.get());
      return std::nullopt;
    }
    return data;
  }
  if (error) *error = QStringLiteral("%1 is not in the archive").arg(entryPath);
  return std::nullopt;
}

QStringList list(const QString &archivePath, QString *error) {
  QStringList out;
  ReadPtr in(archive_read_new());
  archive_read_support_filter_all(in.get());
  archive_read_support_format_all(in.get());
  const QByteArray file = QFile::encodeName(archivePath);
  if (archive_read_open_filename(in.get(), file.constData(), 1 << 16) != ARCHIVE_OK) {
    if (error) *error = err(in.get());
    return out;
  }
  struct archive_entry *entry;
  while (archive_read_next_header(in.get(), &entry) == ARCHIVE_OK) {
    out << QString::fromUtf8(archive_entry_pathname(entry));
    archive_read_data_skip(in.get());
  }
  return out;
}

}  // namespace q4w::Archive
