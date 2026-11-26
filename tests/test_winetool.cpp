// Integration test against a real Wine build. Skipped when no Wine is found.
// Set Q4WINE_TEST_RUNNER to a runner root to test a specific build.

#include <thread>

#include "backend/dllcomponents.h"
#include "backend/recipes.h"
#include "backend/runner.h"
#include "backend/winetool.h"
#include "testutil.h"

using namespace testutil;

class TestWineTool : public QObject {
  Q_OBJECT
  Sandbox sandbox;
  q4w::WineTarget target;

 private slots:
  void initTestCase() {
    const QString root = qEnvironmentVariable("Q4WINE_TEST_RUNNER");
    std::optional<q4w::WineRunner> r = root.isEmpty()
        ? q4w::WineRunner::system()
        : q4w::WineRunner::fromRoot(root, q4w::WineRunner::Kind::Custom);
    if (!r) QSKIP("no Wine available");
    target.runner = *r;
    target.prefixPath = sandbox.path("prefix");
    target.arch = "win64";
    // Keep the test prefix away from display servers.
    target.env.insert("DISPLAY", "");
    target.env.insert("WAYLAND_DISPLAY", "");
  }

  void environmentIsExplicit() {
    const QProcessEnvironment env = q4w::WineTool::environment(target);
    QCOMPARE(env.value("WINEPREFIX"), target.prefixPath);
    QCOMPARE(env.value("WINESERVER"), target.runner.wineserver);
    QCOMPARE(env.value("WINEARCH"), QString("win64"));
    QVERIFY(env.value("PATH").startsWith(QFileInfo(target.runner.wine).absolutePath()));
    q4w::WineTarget t = target;
    t.env.insert("WINEDLLOVERRIDES", "mscoree=d");
    QCOMPARE(q4w::WineTool::environment(t).value("WINEDLLOVERRIDES"), QString("mscoree=d"));
  }

  void createPrefixAndUseRegistry() {
    const q4w::CommandResult boot = q4w::WineTool::wineboot(target);
    QVERIFY2(boot.ok(), qPrintable(boot.describe() + "\n" + boot.output.right(3000)));
    QVERIFY(QFileInfo::exists(target.prefixPath + "/system.reg"));
    QVERIFY(QFileInfo::exists(target.prefixPath + "/drive_c/windows/system32/kernel32.dll"));

    const QString key = "HKEY_CURRENT_USER\\Software\\Q4WineTest";
    const q4w::CommandResult imp = q4w::WineTool::importRegistry(
        target, "REGEDIT4\n\n[" + key + "]\n\"Greeting\"=\"Grüße aus Q4Wine\"\n");
    QVERIFY2(imp.ok(), qPrintable(imp.describe() + "\n" + imp.output));
    QCOMPARE(q4w::WineTool::queryRegistry(target, key, "Greeting"), QString("Grüße aus Q4Wine"));
    QVERIFY(q4w::WineTool::queryRegistry(target, key, "Missing").isEmpty());
    // Temp .reg file is cleaned up.
    QVERIFY(QDir(target.prefixPath + "/drive_c/windows/temp").entryList({"q4wine-*.reg"}).isEmpty());
  }

  void windowsVersion() {
    QVERIFY(q4w::WineTool::setWindowsVersion(target, "win7").ok());
    QCOMPARE(q4w::WineTool::queryRegistry(
                 target, "HKLM\\Software\\Microsoft\\Windows NT\\CurrentVersion", "ProductName"),
             QString("Microsoft Windows 7"));
    QVERIFY(q4w::WineTool::setWindowsVersion(target, "win10").ok());
  }

  void dllComponentOverridesInRealPrefix() {
    q4w::DllComponentManager m(sandbox.path("components"));
    const QString v = m.versionsDir("dxvk") + "/dxvk-fake";
    for (const char *sub : {"x64", "x32"}) writeFile(v + "/" + sub + "/d3d11.dll", "MZ-fake");
    const QString sys = target.prefixPath + "/drive_c/windows/system32/d3d11.dll";
    const QByteArray original = readFile(sys);
    QVERIFY(!original.isEmpty());

    q4w::Result r = m.enable(target, "dxvk", "dxvk-fake");
    QVERIFY2(r.ok, qPrintable(r.error));
    const QString key = "HKEY_CURRENT_USER\\Software\\Wine\\DllOverrides";
    QCOMPARE(q4w::WineTool::queryRegistry(target, key, "d3d11"), QString("native"));
    QCOMPARE(q4w::WineTool::queryRegistry(target, key, "dxgi"), QString("native"));
    QCOMPARE(readFile(sys), QByteArray("MZ-fake"));

    r = m.disable(target, "dxvk");
    QVERIFY2(r.ok, qPrintable(r.error));
    QVERIFY(q4w::WineTool::queryRegistry(target, key, "d3d11").isEmpty());
    QCOMPARE(readFile(sys), original);
  }

  void realRecipeInstall() {
    // Downloads the 7-Zip installer (1.6 MB): opt in with Q4WINE_TEST_NETWORK=1.
    if (qEnvironmentVariable("Q4WINE_TEST_NETWORK") != "1") QSKIP("set Q4WINE_TEST_NETWORK=1");
    QStringList errors;
    const auto recipe = q4w::Recipes::load(QStringLiteral(Q4WINE_TEST_RECIPES) + "/7zip.yml", &errors);
    QVERIFY2(recipe, qPrintable(errors.join('\n')));
    QStringList log;
    q4w::Task task;
    task.log = [&](const QString &l) { log << l; };
    q4w::RecipeOutcome outcome;
    const q4w::Result r = q4w::Recipes::run(*recipe, target, {}, task, &outcome);
    QVERIFY2(r.ok, qPrintable(r.error + "\n" + log.join('\n').right(3000)));
    QCOMPARE(outcome.launchers.size(), 1);
    QVERIFY(QFileInfo(outcome.launcherExecs.first()).isFile());
  }

  void cancellationStopsProcess() {
    std::atomic_bool cancel{false};
    q4w::Task task;
    task.cancel = &cancel;
    task.log = [&](const QString &) {};
    std::thread stopper([&]() {
      std::this_thread::sleep_for(std::chrono::milliseconds(500));
      cancel = true;
    });
    QElapsedTimer t;
    t.start();
    // `sleep` from the Wine environment: cancellation is generic.
    const q4w::CommandResult r = q4w::WineTool::runProgram(target, "sleep", {"30"}, task);
    stopper.join();
    QVERIFY(r.cancelled);
    QVERIFY(t.elapsed() < 10000);
  }

  void cleanupTestCase() {
    if (target.runner.isValid()) q4w::WineTool::killPrefix(target);
  }
};

QTEST_GUILESS_MAIN(TestWineTool)
#include "test_winetool.moc"
