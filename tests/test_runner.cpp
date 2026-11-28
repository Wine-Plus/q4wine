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

  QUrl makeRepo(const QString &name, bool corrupt = false) {
    return makeRunnerRepo(sandbox.path(), name, corrupt);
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

  void updateReplacesRebuiltRunner() {
    using State = q4w::RunnerManager::UpdateState;
    const QString name = "rebuilt-wine";
    q4w::ComponentRepository repo({makeRepo(name)}, sandbox.path("rc-up"));
    QVERIFY(repo.refresh().ok);
    q4w::RunnerManager rm(sandbox.path("runners-up"));
    q4w::Downloader dl(sandbox.path("dl-up"));
    QVERIFY(!rm.update(repo, *repo.find(name), dl).ok);  // not installed yet
    QVERIFY(rm.install(repo, *repo.find(name), dl).ok);
    QVERIFY(!rm.installedChecksum(name).isEmpty());
    QCOMPARE(rm.updateState(repo, name), State::UpToDate);

    // A rebuild under the same name: different archive, new checksum
    writeFile(sandbox.path("build-" + name + "/wine-src-1.0/NEW-BUILD"), "fixed");
    makeRepo(name);
    QVERIFY(repo.refresh().ok);
    QCOMPARE(rm.updateState(repo, name), State::Available);
    const q4w::Result r = rm.update(repo, *repo.find(name), dl);
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(QFile::exists(sandbox.path("runners-up/" + name + "/NEW-BUILD")));
    QVERIFY(rm.findInstalled(name));
    QCOMPARE(rm.updateState(repo, name), State::UpToDate);
    // The old build and the staging folder are gone
    QCOMPARE(QDir(sandbox.path("runners-up")).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden),
             QStringList{name});

    // Installed by an older Q4Wine-Plus: no record, so it can only be reinstalled
    QVERIFY(QFile::remove(sandbox.path("runners-up/" + name + "/.q4wine-build.json")));
    QCOMPARE(rm.updateState(repo, name), State::Unknown);
    QVERIFY(rm.update(repo, *repo.find(name), dl).ok);
    QCOMPARE(rm.updateState(repo, name), State::UpToDate);
    QCOMPARE(rm.updateState(repo, "not-installed"), State::NotListed);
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
