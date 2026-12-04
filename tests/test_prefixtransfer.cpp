#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlQuery>

#include "backend/archive.h"
#include "backend/database.h"
#include "backend/prefixtransfer.h"
#include "testutil.h"

using namespace testutil;


class TestPrefixTransfer : public QObject {
  Q_OBJECT
  Sandbox sandbox;
  QString src;

 private slots:
  void initTestCase() {
    QVERIFY(createQ4WineDatabase());
    QVERIFY(q4w::Database::ensureOpen().ok);

    // A prefix made by "olduser" with home /home/olduser
    src = sandbox.path("wine/game");
    writeFile(src + "/system.reg",
              "[Software\\\\Microsoft\\\\Windows NT\\\\CurrentVersion\\\\ProfileList\\\\S-1]\n"
              "\"ProfileImagePath\"=\"C:\\\\users\\\\olduser\"\n"
              "\"Font\"=\"Z:\\\\home\\\\olduser\\\\.fonts\\\\a.ttf\"\n"
              "\"Other\"=\"C:\\\\users\\\\olduser2\\\\x\"\n");
    writeFile(src + "/user.reg",
              "[Environment]\n\"USERNAME\"=\"olduser\"\n"
              "\"AppData\"=\"C:\\\\users\\\\olduser\\\\AppData\\\\Roaming\"\n");
    writeFile(src + "/drive_c/Games/game.exe", "MZ");
    // One of Wine's own DLLs (signature at 0x40) and one a program installed
    QByteArray builtin(0x200, '\0');
    builtin.replace(0, 2, "MZ");
    builtin.replace(0x40, 16, "Wine builtin DLL");
    writeFile(src + "/drive_c/windows/system32/kernel32.dll", builtin);
    QByteArray native(0x200, '\0');
    native.replace(0, 2, "MZ");
    native.replace(0x40, 16, "This program can");
    writeFile(src + "/drive_c/windows/system32/msvcp140.dll", native);
    QDir().mkpath(src + "/drive_c/users/olduser/AppData");
    QDir().mkpath(src + "/drive_c/users/Public");
    QVERIFY(QFile::link("/home/olduser/Desktop", src + "/drive_c/users/olduser/Desktop"));
    QDir().mkpath(src + "/dosdevices");
    QVERIFY(QFile::link("../drive_c", src + "/dosdevices/c:"));
    QVERIFY(QFile::link("/", src + "/dosdevices/z:"));
    QVERIFY(QFile::link("/nonexistent/media/stick", src + "/dosdevices/h:"));

    QVERIFY(q4w::Database::addPrefix("game", src, "win64", "Default").ok);
    QVERIFY(q4w::Database::addLauncher("game", "Games", "Game", src + "/drive_c/Games/game.exe",
                                       "-fullscreen", src + "/drive_c/Games", "A game").ok);

    // Options as the prefix settings dialog stores them (PrefixOptions)
    QSqlQuery o;
    o.prepare("UPDATE prefix SET options=:o WHERE name='game'");
    o.bindValue(":o", QString("{\"blockNetwork\":true,\"env\":[\"DXVK_HUD=fps\"],"
                              "\"writablePaths\":[\"/home/olduser/Work\",\"%1/drive_c/Games\","
                              "\"/srv/shared\"]}").arg(src));
    QVERIFY(o.exec());
  }

  void exportAndImport() {
    QString error;
    auto plan = q4w::PrefixTransfer::planExport("game", &error);
    QVERIFY2(plan, qPrintable(error));
    QCOMPARE(plan->manifest.value("user").toString(), QString("olduser"));
    plan->manifest["home"] = "/home/olduser";  // as if exported on the other machine
    plan->runner = q4w::WineRunner();          // nothing to stop
    const QString archive = sandbox.path("game.tar.zst");
    QVERIFY(q4w::PrefixTransfer::writeExport(*plan, archive).ok);

    const auto m = q4w::PrefixTransfer::readManifest(archive, &error);
    QVERIFY2(m, qPrintable(error));
    QCOMPARE(m->value("name").toString(), QString("game"));
    QVERIFY(m->value("folders").toArray().contains(QJsonValue("Games")));

    qputenv("USER", "newuser");
    const QString dest = sandbox.path("imported/game2");
    const auto r = q4w::PrefixTransfer::unpackImport(archive, *m, "game2", dest, q4w::WineRunner(), {}, &error);
    QVERIFY2(r, qPrintable(error));

    // Profile renamed, registry and links follow the new user and home
    QVERIFY(QDir(dest + "/drive_c/users/newuser").exists());
    QVERIFY(!QDir(dest + "/drive_c/users/olduser").exists());
    const QByteArray sys = readFile(dest + "/system.reg");
    QVERIFY(sys.contains("\"C:\\\\users\\\\newuser\""));
    QVERIFY(sys.contains("C:\\\\users\\\\olduser2\\\\x"));  // other names untouched
    QString home = QDir::homePath();
    QVERIFY(sys.contains(("Z:" + home.replace('/', "\\\\") + "\\\\.fonts").toUtf8()));
    const QByteArray user = readFile(dest + "/user.reg");
    QVERIFY(user.contains("\"USERNAME\"=\"newuser\""));
    QVERIFY(user.contains("C:\\\\users\\\\newuser\\\\AppData"));
    QCOMPARE(QFileInfo(dest + "/drive_c/users/newuser/Desktop").symLinkTarget(),
             QDir::homePath() + "/Desktop");
    // Drives: c: and z: kept, the other machine's media dropped
    QVERIFY(QFileInfo(dest + "/dosdevices/c:").isSymLink());
    QVERIFY(QFileInfo(dest + "/dosdevices/z:").isSymLink());
    QVERIFY(!QFileInfo(dest + "/dosdevices/h:").isSymLink());
    QVERIFY(QFile::exists(dest + "/drive_c/Games/game.exe"));
    // Wine's own files were left out (no Wine here to re-create them), others kept
    QCOMPARE(q4w::PrefixTransfer::wineBuiltinFiles(src), QStringList{"drive_c/windows/system32/kernel32.dll"});
    QVERIFY(m->value("wineFilesOmitted").toBool());
    QVERIFY(!QFile::exists(dest + "/drive_c/windows/system32/kernel32.dll"));
    QVERIFY(QFile::exists(dest + "/drive_c/windows/system32/msvcp140.dll"));
    QVERIFY(r->notes.join('\n').contains("wineboot -u"));

    // Registered with its launchers, paths moved to the new folder
    QVERIFY(q4w::PrefixTransfer::registerImport(*m, "game2", *r, "Default").ok);
    const auto p = q4w::Database::prefix("game2");
    QVERIFY(p);
    QCOMPARE(p->path, dest);
    QSqlQuery q;
    q.prepare("SELECT i.exec, i.cmdargs, i.wrkdir, d.name FROM icon i JOIN dir d ON d.id=i.dir_id "
              "WHERE i.name='Game' AND i.prefix_id=(SELECT id FROM prefix WHERE name='game2')");
    QVERIFY(q.exec() && q.next());
    QCOMPARE(q.value(0).toString(), dest + "/drive_c/Games/game.exe");
    QCOMPARE(q.value(1).toString(), QString("-fullscreen"));
    QCOMPARE(q.value(2).toString(), dest + "/drive_c/Games");
    QCOMPARE(q.value(3).toString(), QString("Games"));
    QSqlQuery n("SELECT COUNT(*) FROM icon WHERE prefix_id=(SELECT id FROM prefix WHERE name='game2')");
    QSqlQuery o("SELECT COUNT(*) FROM icon WHERE prefix_id=(SELECT id FROM prefix WHERE name='game')");
    QVERIFY(n.next() && o.next());
    QCOMPARE(n.value(0).toInt(), o.value(0).toInt());  // no duplicated system launchers

    // The options came along, with the writable folders moved like the rest
    QVERIFY(m->value("settings").toObject().value("options").isString());
    QSqlQuery po("SELECT options FROM prefix WHERE name='game2'");
    QVERIFY(po.next());
    const QJsonObject options = QJsonDocument::fromJson(po.value(0).toString().toUtf8()).object();
    QVERIFY(options.value("blockNetwork").toBool());
    QCOMPARE(options.value("env").toArray(), QJsonArray{"DXVK_HUD=fps"});
    QCOMPARE(options.value("writablePaths").toArray(),
             (QJsonArray{QDir::homePath() + "/Work", dest + "/drive_c/Games", "/srv/shared"}));

    // A second import into the same folder or under the same name is refused
    QVERIFY(!q4w::PrefixTransfer::unpackImport(archive, *m, "game3", dest, q4w::WineRunner(), {}, &error));
    QVERIFY(!q4w::PrefixTransfer::registerImport(*m, "game2", *r, "Default").ok);
    qunsetenv("USER");
  }

  void oldQ4WineArchive() {
    // The original Q4Wine exported a plain tar of the prefix folder
    const QString archive = sandbox.path("old.tbz.tar.gz");
    QVERIFY(q4w::Archive::create(src, archive).ok);
    QString error;
    const auto m = q4w::PrefixTransfer::readManifest(archive, &error);
    QVERIFY2(m, qPrintable(error));
    QVERIFY(m->value("legacy").toBool());
    qputenv("USER", "newuser");
    const auto r = q4w::PrefixTransfer::unpackImport(archive, *m, "old", sandbox.path("imported/old"), q4w::WineRunner(), {}, &error);
    QVERIFY2(r, qPrintable(error));
    QVERIFY(QDir(sandbox.path("imported/old/drive_c/users/newuser")).exists());
    QVERIFY(q4w::PrefixTransfer::registerImport(*m, "old", *r, QString()).ok);
    qunsetenv("USER");
  }

  void notAnArchive() {
    writeFile(sandbox.path("junk.tar.zst"), "not an archive");
    QString error;
    QVERIFY(!q4w::PrefixTransfer::readManifest(sandbox.path("junk.tar.zst"), &error));
    QVERIFY(!error.isEmpty());
  }
};

QTEST_GUILESS_MAIN(TestPrefixTransfer)
#include "test_prefixtransfer.moc"
