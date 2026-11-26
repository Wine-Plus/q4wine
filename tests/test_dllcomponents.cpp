#include "backend/componentrepository.h"
#include "backend/dllcomponents.h"
#include "backend/runner.h"
#include "testutil.h"

using namespace testutil;

class TestDllComponents : public QObject {
  Q_OBJECT
  Sandbox sandbox;

  q4w::WineTarget makePrefix(const QString &name, bool wow64) {
    const QString root = sandbox.path("wine");
    if (!QFileInfo::exists(root + "/bin/wine")) makeFakeWineTree(root);
    q4w::WineTarget t;
    t.runner = *q4w::WineRunner::fromRoot(root, q4w::WineRunner::Kind::Custom);
    t.prefixPath = sandbox.path(name);
    writeFile(t.prefixPath + "/drive_c/windows/system32/d3d11.dll", "builtin64-d3d11");
    writeFile(t.prefixPath + "/drive_c/windows/system32/dxgi.dll", "builtin64-dxgi");
    if (wow64) writeFile(t.prefixPath + "/drive_c/windows/syswow64/d3d11.dll", "builtin32-d3d11");
    return t;
  }

  void makeVersion(const q4w::DllComponentManager &m, const QString &version) {
    const QString d = m.versionsDir("dxvk") + "/" + version;
    for (const char *dll : {"d3d9", "d3d11", "dxgi"}) {
      writeFile(d + "/x64/" + dll + ".dll", (version + "-64-" + dll).toUtf8());
      writeFile(d + "/x32/" + dll + ".dll", (version + "-32-" + dll).toUtf8());
    }
  }

 private slots:
  void overridesRegistryText() {
    const QString set = q4w::DllComponentManager::overridesReg({"d3d11", "dxgi"}, false);
    QVERIFY(set.startsWith("REGEDIT4"));
    QVERIFY(set.contains("[HKEY_CURRENT_USER\\Software\\Wine\\DllOverrides]"));
    QVERIFY(set.contains("\"d3d11\"=\"native\""));
    QVERIFY(q4w::DllComponentManager::overridesReg({"d3d11"}, true).contains("\"d3d11\"=-"));
  }

  void enableBacksUpAndDisableRestores() {
    q4w::DllComponentManager m(sandbox.path("components"));
    makeVersion(m, "dxvk-2.0");
    makeVersion(m, "dxvk-10.0");
    QCOMPARE(m.installedVersions("dxvk"), (QStringList{"dxvk-10.0", "dxvk-2.0"}));  // numeric sort

    q4w::WineTarget t = makePrefix("pfx64", true);
    const QString sys = t.prefixPath + "/drive_c/windows/system32/";
    const QString wow = t.prefixPath + "/drive_c/windows/syswow64/";
    q4w::Result r = m.enable(t, "dxvk", "dxvk-2.0");
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(readFile(sys + "d3d11.dll"), QByteArray("dxvk-2.0-64-d3d11"));
    QCOMPARE(readFile(wow + "d3d11.dll"), QByteArray("dxvk-2.0-32-d3d11"));
    QCOMPARE(readFile(sys + "d3d9.dll"), QByteArray("dxvk-2.0-64-d3d9"));
    QCOMPARE(readFile(sys + "d3d11.dll.q4wine-orig"), QByteArray("builtin64-d3d11"));

    auto st = q4w::DllComponentManager::state(t.prefixPath, "dxvk");
    QVERIFY(st);
    QCOMPARE(st->version, QString("dxvk-2.0"));
    QCOMPARE(st->files.size(), 6);
    QCOMPARE(st->backups.size(), 3);  // d3d11 x2 + dxgi existed

    // Switching version keeps the original builtin as the backup.
    QVERIFY(m.enable(t, "dxvk", "dxvk-10.0").ok);
    QCOMPARE(readFile(sys + "d3d11.dll"), QByteArray("dxvk-10.0-64-d3d11"));
    QCOMPARE(readFile(sys + "d3d11.dll.q4wine-orig"), QByteArray("builtin64-d3d11"));

    r = m.disable(t, "dxvk");
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(readFile(sys + "d3d11.dll"), QByteArray("builtin64-d3d11"));
    QCOMPARE(readFile(sys + "dxgi.dll"), QByteArray("builtin64-dxgi"));
    QCOMPARE(readFile(wow + "d3d11.dll"), QByteArray("builtin32-d3d11"));
    QVERIFY(!QFile::exists(sys + "d3d9.dll"));  // did not exist before
    QVERIFY(!QFile::exists(sys + "d3d11.dll.q4wine-orig"));
    QVERIFY(!q4w::DllComponentManager::state(t.prefixPath, "dxvk"));
    QVERIFY(!m.disable(t, "dxvk").ok);
  }

  void win32PrefixUses32BitDlls() {
    q4w::DllComponentManager m(sandbox.path("components"));
    q4w::WineTarget t = makePrefix("pfx32", false);
    QVERIFY(m.enable(t, "dxvk", "dxvk-2.0").ok);
    QCOMPARE(readFile(t.prefixPath + "/drive_c/windows/system32/d3d11.dll"),
             QByteArray("dxvk-2.0-32-d3d11"));
    QVERIFY(!QFileInfo::exists(t.prefixPath + "/drive_c/windows/syswow64"));
  }

  void refusesUnknownInputs() {
    q4w::DllComponentManager m(sandbox.path("components"));
    q4w::WineTarget t = makePrefix("pfx-bad", true);
    QVERIFY(!m.enable(t, "dxvk", "not-downloaded").ok);
    QVERIFY(!m.enable(t, "dxvk", "../../etc").ok);
    QVERIFY(!m.enable(t, "nope", "dxvk-2.0").ok);
    t.prefixPath = sandbox.path("not-a-prefix");
    QVERIFY(!m.enable(t, "dxvk", "dxvk-2.0").ok);
  }

  void downloadsFromRepository() {
    // Build a dxvk-like archive and a local repository for it.
    const QString src = sandbox.path("src/dxvk-9.9");
    writeFile(src + "/x64/d3d11.dll", "64");
    writeFile(src + "/x32/d3d11.dll", "32");
    const QString repo = sandbox.path("repo");
    QVERIFY(q4w::Archive::create(sandbox.path("src"), repo + "/f/dxvk-9.9.tar.gz").ok);
    const QString md5 = q4w::Downloader::fileHash(repo + "/f/dxvk-9.9.tar.gz", QCryptographicHash::Md5);
    writeFile(repo + "/index.yml", "dxvk-9.9:\n  Category: dxvk\n  Channel: stable\n");
    writeFile(repo + "/dxvk/dxvk-9.9.yml",
              ("Name: dxvk-9.9\nFile:\n- file_name: dxvk-9.9.tar.gz\n  url: " +
               QUrl::fromLocalFile(repo + "/f/dxvk-9.9.tar.gz").toString() + "\n  file_checksum: " +
               md5 + "\n").toUtf8());
    q4w::ComponentRepository r({QUrl::fromLocalFile(repo + "/")}, sandbox.path("rc"));
    QVERIFY(r.refresh().ok);
    q4w::DllComponentManager m(sandbox.path("components2"));
    q4w::Downloader dl(sandbox.path("dl"));
    const q4w::Result res = m.downloadVersion(r, *r.find("dxvk-9.9"), dl);
    QVERIFY2(res.ok, qPrintable(res.error));
    QVERIFY(m.hasVersion("dxvk", "dxvk-9.9"));
    QCOMPARE(readFile(m.versionsDir("dxvk") + "/dxvk-9.9/x64/d3d11.dll"), QByteArray("64"));
    QVERIFY(m.removeVersion("dxvk", "dxvk-9.9").ok);
    QVERIFY(!m.hasVersion("dxvk", "dxvk-9.9"));
  }
};

QTEST_GUILESS_MAIN(TestDllComponents)
#include "test_dllcomponents.moc"
