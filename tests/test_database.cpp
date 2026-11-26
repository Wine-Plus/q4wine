#include <QSqlDatabase>
#include <QSqlQuery>

#include "backend/database.h"
#include "backend/paths.h"
#include "testutil.h"

using namespace testutil;

// Schema exactly as created and migrated by src/core/database/db.cpp.
static const char *kSchema[] = {
    "CREATE TABLE prefix (wine_dllpath TEXT, wine_loader TEXT, wine_server TEXT, wine_exec TEXT, "
    "cdrom_mount TEXT, id INTEGER PRIMARY KEY, name TEXT, path TEXT, version TEXT, arch TEXT, "
    "mountpoint_windrive TEXT, run_string TEXT, version_id INTEGER)",
    "CREATE TABLE dir (id INTEGER PRIMARY KEY, name TEXT, prefix_id NUMERIC)",
    "CREATE TABLE icon (wrkdir TEXT, override TEXT, winedebug TEXT, useconsole NUMERIC, display TEXT, "
    "cmdargs TEXT, exec TEXT, icon_path TEXT, desc TEXT, desktop TEXT, nice TEXT, dir_id NUMERIC, "
    "id INTEGER PRIMARY KEY, name TEXT, prefix_id NUMERIC, lang TEXT, prerun TEXT, postrun TEXT)",
    "CREATE TABLE versions (wine_dllpath32 TEXT, wine_dllpath64 TEXT, wine_loader TEXT, "
    "wine_server TEXT, wine_exec TEXT, id INTEGER PRIMARY KEY, name TEXT)",
    "INSERT INTO versions(name, wine_exec, wine_server, wine_loader) VALUES('Default', "
    "'/usr/bin/wine', '/usr/bin/wineserver', '/usr/bin/wine')",
    "INSERT INTO prefix(name, path, version_id) VALUES('Default', NULL, 1)",
};

class TestDatabase : public QObject {
  Q_OBJECT
  Sandbox sandbox;

 private slots:
  void initTestCase() {
    QDir().mkpath(QFileInfo(q4w::Paths::databaseFile()).absolutePath());
    QVERIFY(q4w::Paths::databaseFile().startsWith(sandbox.path()));
    {
      QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "setup");
      db.setDatabaseName(q4w::Paths::databaseFile());
      QVERIFY(db.open());
      QSqlQuery q(db);
      for (const char *sql : kSchema) QVERIFY2(q.exec(sql), sql);
      db.close();
    }
    QSqlDatabase::removeDatabase("setup");
    const q4w::Result r = q4w::Database::ensureOpen();
    QVERIFY2(r.ok, qPrintable(r.error));
  }

  void defaultPrefixResolvesHomeWine() {
    const auto p = q4w::Database::prefix("Default");
    QVERIFY(p);
    QCOMPARE(p->path, QDir::homePath() + "/.wine");
    QCOMPARE(p->versionName, QString("Default"));
    QCOMPARE(p->runner.wine, QString("/usr/bin/wine"));
  }

  void registerRunnerIsIdempotentAndUpdates() {
    q4w::WineRunner r;
    r.name = "kron4ek-test";
    r.wine = q4w::Paths::runnersDir() + "/kron4ek-test/bin/wine";
    r.wineserver = q4w::Paths::runnersDir() + "/kron4ek-test/bin/wineserver";
    r.dllPath64 = q4w::Paths::runnersDir() + "/kron4ek-test/lib/wine/x86_64-windows";
    QString error;
    const int id = q4w::Database::registerRunner(r, &error);
    QVERIFY2(id > 0, qPrintable(error));
    r.dllPath32 = "/x/i386-windows";
    QCOMPARE(q4w::Database::registerRunner(r, &error), id);
    QSqlQuery q("SELECT COUNT(*), wine_dllpath32, wine_loader FROM versions WHERE name='kron4ek-test'");
    QVERIFY(q.next());
    QCOMPARE(q.value(0).toInt(), 1);
    QCOMPARE(q.value(1).toString(), QString("/x/i386-windows"));
    QCOMPARE(q.value(2).toString(), r.wine);
  }

  void addPrefixCreatesSystemLaunchersAndUsesVersion() {
    q4w::Result r = q4w::Database::addPrefix("apps", sandbox.path("prefixes/apps"), "win64", "kron4ek-test");
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(!q4w::Database::addPrefix("apps", "/tmp/x", "win64", "").ok);

    const auto p = q4w::Database::prefix("apps");
    QVERIFY(p);
    QCOMPARE(p->arch, QString("win64"));
    QCOMPARE(p->versionName, QString("kron4ek-test"));
    QCOMPARE(p->runner.kind, q4w::WineRunner::Kind::Managed);
    QCOMPARE(p->runner.root, q4w::Paths::runnersDir() + "/kron4ek-test");

    QSqlQuery q("SELECT COUNT(*) FROM icon i JOIN dir d ON i.dir_id=d.id JOIN prefix p ON "
                "i.prefix_id=p.id WHERE p.name='apps' AND d.name='system'");
    QVERIFY(q.next());
    QCOMPARE(q.value(0).toInt(), 8);
    QSqlQuery rs("SELECT run_string FROM prefix WHERE name='apps'");
    QVERIFY(rs.next());
    QVERIFY(rs.value(0).toString().contains("%WINE_BIN%"));
    QCOMPARE(q4w::Database::prefixesUsingVersion("kron4ek-test"), QStringList{"apps"});
  }

  void unregisterRefusedWhileInUse() {
    QVERIFY(!q4w::Database::unregisterRunner("kron4ek-test").ok);
    QVERIFY(!q4w::Database::unregisterRunner("Default").ok);
    QVERIFY(q4w::Database::setPrefixVersion("apps", "Default").ok);
    QVERIFY(!q4w::Database::setPrefixVersion("apps", "no-such-version").ok);
    QVERIFY(!q4w::Database::setPrefixVersion("no-such-prefix", "Default").ok);
    QVERIFY(q4w::Database::unregisterRunner("kron4ek-test").ok);
  }

  void addLauncherRejectsDuplicates() {
    QVERIFY(q4w::Database::addLauncher("apps", "Office", "Word", "winword.exe", "",
                                       "/drive_c/Program Files", "Word").ok);
    QVERIFY(!q4w::Database::addLauncher("apps", "Office", "Word", "winword.exe", "", "").ok);
    QVERIFY(q4w::Database::addLauncher("apps", "Office", "Excel", "excel.exe", "", "").ok);
    QSqlQuery q("SELECT COUNT(*) FROM dir WHERE name='Office'");
    QVERIFY(q.next());
    QCOMPARE(q.value(0).toInt(), 1);
  }
};

QTEST_GUILESS_MAIN(TestDatabase)
#include "test_database.moc"
