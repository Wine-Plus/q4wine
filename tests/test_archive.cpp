#include <archive.h>
#include <archive_entry.h>

#include "backend/archive.h"
#include "testutil.h"

using namespace testutil;

class TestArchive : public QObject {
  Q_OBJECT

 private:
  // Write a raw tar with arbitrary (possibly malicious) entry names.
  static void writeRawTar(const QString &path, const QList<QPair<QByteArray, QByteArray>> &files,
                          const QList<QPair<QByteArray, QByteArray>> &symlinks = {}) {
    struct archive *a = archive_write_new();
    archive_write_set_format_pax_restricted(a);
    QByteArray name = QFile::encodeName(path);
    QVERIFY(archive_write_open_filename(a, name.constData()) == ARCHIVE_OK);
    for (const auto &l : symlinks) {
      struct archive_entry *e = archive_entry_new();
      archive_entry_set_pathname(e, l.first.constData());
      archive_entry_set_filetype(e, AE_IFLNK);
      archive_entry_set_perm(e, 0777);
      archive_entry_set_symlink(e, l.second.constData());
      archive_write_header(a, e);
      archive_entry_free(e);
    }
    for (const auto &f : files) {
      struct archive_entry *e = archive_entry_new();
      archive_entry_set_pathname(e, f.first.constData());
      archive_entry_set_filetype(e, AE_IFREG);
      archive_entry_set_perm(e, 0644);
      archive_entry_set_size(e, f.second.size());
      archive_write_header(a, e);
      archive_write_data(a, f.second.constData(), size_t(f.second.size()));
      archive_entry_free(e);
    }
    archive_write_close(a);
    archive_write_free(a);
  }

 private slots:
  void roundTripPreservesFilesSymlinksAndModes() {
    QTemporaryDir tmp;
    const QString src = tmp.path() + "/prefix";
    QVERIFY(writeFile(src + "/drive_c/windows/system32/a.dll", "AAAA"));
    QVERIFY(writeFile(src + "/system.reg", "WINE REGISTRY Version 2\n"));
    QVERIFY(writeFile(src + "/bin/tool", "#!/bin/sh\n", kExec));
    QVERIFY(writeFile(src + "/cache/big.bin", QByteArray(100000, 'x')));
    QDir().mkpath(src + "/dosdevices");
    QVERIFY(QFile::link("../drive_c", src + "/dosdevices/c:"));
    QVERIFY(QFile::link("/", src + "/dosdevices/z:"));

    for (const QString &ext : {QStringLiteral(".tar.zst"), QStringLiteral(".tar.gz")}) {
      const QString archivePath = tmp.path() + "/snap" + ext;
      qint64 lastDone = 0, lastTotal = 0;
      q4w::Task task;
      task.progress = [&](qint64 d, qint64 t) { lastDone = d; lastTotal = t; };
      q4w::Result r = q4w::Archive::create(src, archivePath, {"cache"}, task);
      QVERIFY2(r.ok, qPrintable(r.error));
      QVERIFY(lastTotal > 0);
      QCOMPARE(lastDone, lastTotal);
      QVERIFY(!QFile::exists(archivePath + ".part"));

      const QStringList entries = q4w::Archive::list(archivePath);
      QVERIFY(entries.contains("system.reg"));
      QVERIFY(!entries.contains("cache/big.bin"));
      QVERIFY(!entries.contains("cache"));

      const QString dst = tmp.path() + "/restored" + ext;
      QStringList tops;
      r = q4w::Archive::extract(archivePath, dst, {}, &tops);
      QVERIFY2(r.ok, qPrintable(r.error));
      QCOMPARE(readFile(dst + "/drive_c/windows/system32/a.dll"), QByteArray("AAAA"));
      QVERIFY(QFileInfo(dst + "/bin/tool").isExecutable());
      QCOMPARE(QFileInfo(dst + "/dosdevices/c:").symLinkTarget(), QDir(dst + "/drive_c").absolutePath());
      QVERIFY(QFileInfo(dst + "/dosdevices/z:").isSymLink());
      QVERIFY(!QFileInfo::exists(dst + "/cache"));
      QVERIFY(tops.contains("drive_c"));
    }
  }

  void rejectsParentTraversal() {
    QTemporaryDir tmp;
    const QString bad = tmp.path() + "/bad.tar";
    writeRawTar(bad, {{"ok.txt", "fine"}, {"../escaped.txt", "evil"}});
    const q4w::Result r = q4w::Archive::extract(bad, tmp.path() + "/out");
    QVERIFY(!r.ok);
    QVERIFY(!QFile::exists(tmp.path() + "/escaped.txt"));
  }

  void rejectsAbsolutePaths() {
    QTemporaryDir tmp;
    const QString bad = tmp.path() + "/abs.tar";
    const QByteArray target = (tmp.path() + "/absolute.txt").toUtf8();
    writeRawTar(bad, {{target, "evil"}});
    QVERIFY(!q4w::Archive::extract(bad, tmp.path() + "/out").ok);
    QVERIFY(!QFile::exists(QString::fromUtf8(target)));
  }

  void refusesWritingThroughSymlink() {
    QTemporaryDir tmp;
    const QString outside = tmp.path() + "/outside";
    QDir().mkpath(outside);
    const QString bad = tmp.path() + "/link.tar";
    writeRawTar(bad, {{"link/pwned.txt", "evil"}}, {{"link", outside.toUtf8()}});
    QVERIFY(!q4w::Archive::extract(bad, tmp.path() + "/out").ok);
    QVERIFY(!QFile::exists(outside + "/pwned.txt"));
  }
};

QTEST_GUILESS_MAIN(TestArchive)
#include "test_archive.moc"
