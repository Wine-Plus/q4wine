#include <QCryptographicHash>

#include "backend/archive.h"
#include "backend/componentrepository.h"
#include "backend/downloader.h"
#include "backend/runner.h"
#include "testutil.h"

using namespace testutil;

class TestRunner : public QObject {
  Q_OBJECT
  Sandbox sandbox;

  //! Local components repo with one runner whose archive root is renamed by Post.
  QUrl makeRepo(const QString &name, bool corruptChecksum = false) {
    const QString repo = sandbox.path("repo-" + name);
    const QString build = sandbox.path("build-" + name + "/wine-src-1.0");
    makeFakeWineTree(build);
    const QString archive = repo + "/files/" + name + ".tar.gz";
    QDir().mkpath(repo + "/files");
    // Archive with "wine-src-1.0/" as root folder, like upstream tarballs.
    q4w::Archive::create(QFileInfo(build).absolutePath(), archive);
    QString md5 = q4w::Downloader::fileHash(archive, QCryptographicHash::Md5);
    if (corruptChecksum) md5 = QString(32, '0');
    writeFile(repo + "/index.yml",
              (name + ":\n  Category: runners\n  Sub-category: wine\n  Channel: stable\n").toUtf8());
    writeFile(repo + "/runners/wine/" + name + ".yml",
              ("Name: " + name + "\nFile:\n- file_name: " + name + ".tar.gz\n  url: " +
               QUrl::fromLocalFile(archive).toString() + "\n  file_checksum: " + md5 +
               "\nPost:\n- action: rename\n  source: wine-src-1.0\n  dest: " + name + "\n")
                  .toUtf8());
    return QUrl::fromLocalFile(repo + "/");
  }

 private slots:
  void detectsPlainLayout() {
    const QString root = sandbox.path("plain");
    makeFakeWineTree(root);
    const auto r = q4w::WineRunner::fromRoot(root, q4w::WineRunner::Kind::Custom);
    QVERIFY(r);
    QCOMPARE(r->name, QString("plain"));
    QCOMPARE(r->wine, root + "/bin/wine");
    QCOMPARE(r->dllPath64, root + "/lib/wine/x86_64-windows");
    QCOMPARE(r->dllPath32, root + "/lib/wine/i386-windows");
    QCOMPARE(r->queryVersion(), QString("wine-9.99 (Fake)"));
    QVERIFY(!r->proton);
  }

  void detectsProtonLayout() {
    const QString root = sandbox.path("GE-Proton9-1");
    makeFakeWineTree(root + "/files");
    writeFile(root + "/proton", "#!/usr/bin/env python3\n", kExec);
    const auto r = q4w::WineRunner::fromRoot(root, q4w::WineRunner::Kind::Managed);
    QVERIFY(r);
    QVERIFY(r->proton);
    QCOMPARE(r->wine, root + "/files/bin/wine");
    QCOMPARE(r->root, root);
  }

  void rejectsNonWineDirectory() {
    const QString root = sandbox.path("notwine");
    writeFile(root + "/bin/something", "x", kExec);
    QVERIFY(!q4w::WineRunner::fromRoot(root, q4w::WineRunner::Kind::Custom));
  }

  void installListRemove() {
    q4w::ComponentRepository repo({makeRepo("fake-wine-1.0")}, sandbox.path("rc"));
    QVERIFY(repo.refresh().ok);
    q4w::RunnerManager rm(sandbox.path("runners"));
    q4w::Downloader dl(sandbox.path("dl"));
    QStringList log;
    q4w::Task task;
    task.log = [&](const QString &l) { log << l; };

    const auto info = repo.find("fake-wine-1.0");
    QVERIFY(info);
    q4w::Result r = rm.install(repo, *info, dl, task);
    QVERIFY2(r.ok, qPrintable(r.error + "\n" + log.join('\n')));
    QVERIFY(rm.isInstalled("fake-wine-1.0"));
    const auto installed = rm.findInstalled("fake-wine-1.0");
    QVERIFY(installed);
    QCOMPARE(installed->kind, q4w::WineRunner::Kind::Managed);
    QCOMPARE(installed->wine, sandbox.path("runners/fake-wine-1.0/bin/wine"));
    // No staging leftovers.
    QCOMPARE(QDir(sandbox.path("runners")).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList{"fake-wine-1.0"});

    QVERIFY(!rm.install(repo, *info, dl, task).ok);  // already installed
    QVERIFY(rm.remove("fake-wine-1.0").ok);
    QVERIFY(!rm.isInstalled("fake-wine-1.0"));
    QVERIFY(!rm.remove("fake-wine-1.0").ok);
    QVERIFY(!rm.remove("../etc").ok);
  }

  void checksumMismatchInstallsNothing() {
    q4w::ComponentRepository repo({makeRepo("bad-wine", true)}, sandbox.path("rc2"));
    QVERIFY(repo.refresh().ok);
    q4w::RunnerManager rm(sandbox.path("runners2"));
    q4w::Downloader dl(sandbox.path("dl2"));
    const q4w::Result r = rm.install(repo, *repo.find("bad-wine"), dl);
    QVERIFY(!r.ok);
    QVERIFY(r.error.contains("MD5"));
    QVERIFY(!rm.isInstalled("bad-wine"));
  }

  void systemRunnerMatchesPath() {
    const QString onPath = QStandardPaths::findExecutable("wine");
    const auto sys = q4w::WineRunner::system();
    if (onPath.isEmpty()) {
      QVERIFY(!sys);
      QSKIP("no system Wine installed");
    }
    QVERIFY(sys);
    QCOMPARE(sys->name, QString("system"));
    QCOMPARE(sys->wine, onPath);
    QVERIFY(QFileInfo(sys->wineserver).isExecutable());
    QVERIFY(sys->queryVersion().startsWith("wine-"));
  }
};

QTEST_GUILESS_MAIN(TestRunner)
#include "test_runner.moc"
