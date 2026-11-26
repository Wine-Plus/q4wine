#include <QCryptographicHash>
#include <QDirIterator>

#include "backend/runner.h"
#include "backend/snapshots.h"
#include "testutil.h"

using namespace testutil;

class TestSnapshots : public QObject {
  Q_OBJECT
  Sandbox sandbox;
  q4w::WineTarget target;

  //! path -> type/mode/content-hash/link-target, for exact tree comparison.
  static QMap<QString, QString> manifest(const QString &root) {
    QMap<QString, QString> m;
    QDirIterator it(root, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
      it.next();
      const QFileInfo fi = it.fileInfo();
      const QString rel = QDir(root).relativeFilePath(fi.filePath());
      QString v;
      if (fi.isSymLink()) {
        v = "link:" + QFile::symLinkTarget(fi.filePath()).replace(root, "<root>");
      } else if (fi.isDir()) {
        v = "dir";
      } else {
        v = QString("file:%1:%2").arg(int(fi.permissions()), 0, 16).arg(
            QString(QCryptographicHash::hash(readFile(fi.filePath()), QCryptographicHash::Sha256).toHex()));
      }
      m.insert(rel, v);
    }
    return m;
  }

 private slots:
  void initTestCase() {
    const QString wine = sandbox.path("wine");
    makeFakeWineTree(wine);
    target.runner = *q4w::WineRunner::fromRoot(wine, q4w::WineRunner::Kind::Custom);
    target.prefixPath = sandbox.path("prefixes/office");
    const QString p = target.prefixPath;
    writeFile(p + "/system.reg", "WINE REGISTRY Version 2\n;; system\n");
    writeFile(p + "/user.reg", "WINE REGISTRY Version 2\n;; user\n");
    QByteArray binary;
    for (int i = 0; i < 2 * 1024 * 1024; ++i) binary.append(char(i * 7 % 251));
    writeFile(p + "/drive_c/Program Files/App/app.exe", binary, kExec);
    writeFile(p + "/drive_c/users/trax/Documents/Grüße – ünïcode.txt", "text");
    QDir().mkpath(p + "/drive_c/windows/Installer/$PatchCache$");
    QDir().mkpath(p + "/drive_c/empty");
    QDir().mkpath(p + "/dosdevices");
    QFile::link("../drive_c", p + "/dosdevices/c:");
    QFile::link("/", p + "/dosdevices/z:");
  }

  void createListRestoreIsExact() {
    q4w::SnapshotManager sm(sandbox.path("snaps"));
    const auto before = manifest(target.prefixPath);
    QString error;
    const auto snap = sm.create(target, "before install", {}, &error);
    QVERIFY2(snap, qPrintable(error));
    QVERIFY(snap->archiveSize > 0);
    QVERIFY(snap->archiveSize < 2 * 1024 * 1024);  // compressed
    QCOMPARE(sm.list(target.prefixPath).size(), 1);
    QCOMPARE(sm.list(target.prefixPath).first().message, QString("before install"));
    QCOMPARE(sm.list(target.prefixPath).first().runner, target.runner.name);

    // Mutate: modify, add, delete, chmod, relink.
    writeFile(target.prefixPath + "/user.reg", "changed");
    writeFile(target.prefixPath + "/drive_c/new.txt", "new");
    QFile::remove(target.prefixPath + "/drive_c/Program Files/App/app.exe");
    QDir(target.prefixPath + "/drive_c/empty").removeRecursively();
    QFile::remove(target.prefixPath + "/dosdevices/z:");
    QFile::link("/tmp", target.prefixPath + "/dosdevices/z:");
    QVERIFY(manifest(target.prefixPath) != before);

    QStringList log;
    q4w::Task task;
    task.log = [&](const QString &l) { log << l; };
    const q4w::Result r = sm.restore(target, snap->id, task);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(manifest(target.prefixPath), before);
    // No leftovers next to the prefix.
    QCOMPARE(QDir(sandbox.path("prefixes")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot),
             QStringList{"office"});
  }

  void failedRestoreLeavesPrefixUntouched() {
    q4w::SnapshotManager sm(sandbox.path("snaps"));
    QString error;
    const auto snap = sm.create(target, "to be corrupted", {}, &error);
    QVERIFY2(snap, qPrintable(error));
    writeFile(target.prefixPath + "/marker.txt", "current state");
    const auto current = manifest(target.prefixPath);

    QFile f(snap->archivePath);
    QVERIFY(f.open(QIODevice::ReadWrite));
    f.resize(f.size() / 2);  // truncated archive
    f.close();
    QVERIFY(!sm.restore(target, snap->id).ok);
    QCOMPARE(manifest(target.prefixPath), current);
    QCOMPARE(QDir(sandbox.path("prefixes")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot),
             QStringList{"office"});
    QVERIFY(sm.remove(target.prefixPath, snap->id).ok);
  }

  void rejectsBadInput() {
    q4w::SnapshotManager sm(sandbox.path("snaps"));
    QVERIFY(!sm.restore(target, "../../etc").ok);
    QVERIFY(!sm.restore(target, "20990101-000000000-0000").ok);
    q4w::WineTarget notPrefix = target;
    notPrefix.prefixPath = sandbox.path("nothing-here");
    QDir().mkpath(notPrefix.prefixPath);
    QString error;
    QVERIFY(!sm.create(notPrefix, "x", {}, &error));
    QVERIFY(error.contains("not a Wine prefix"));
  }

  void excludesAndPrune() {
    q4w::SnapshotManager sm(sandbox.path("snaps-prune"));
    QString error;
    const auto s1 = sm.create(target, "auto: one", {}, &error, {"drive_c/Program Files"});
    QVERIFY2(s1, qPrintable(error));
    QVERIFY(!q4w::Archive::list(s1->archivePath).contains("drive_c/Program Files/App/app.exe"));
    QVERIFY(sm.create(target, "auto: two", {}, &error));
    QVERIFY(sm.create(target, "manual", {}, &error));
    QVERIFY(sm.create(target, "auto: three", {}, &error));
    QCOMPARE(sm.prune(target.prefixPath, 2, "auto:"), 1);
    const auto remaining = sm.list(target.prefixPath);
    QCOMPARE(remaining.size(), 3);
    QVERIFY(std::none_of(remaining.begin(), remaining.end(),
                         [](const q4w::Snapshot &s) { return s.message == "auto: one"; }));
  }
};

QTEST_GUILESS_MAIN(TestSnapshots)
#include "test_snapshots.moc"
