#include "backend/dependencies.h"
#include "backend/runner.h"
#include "testutil.h"

using namespace testutil;

class TestDependencies : public QObject {
  Q_OBJECT
  Sandbox sandbox;

  q4w::WineTarget fakeTarget(const QString &name) {
    const QString root = sandbox.path("wine-" + name);
    makeFakeWineTree(root);
    q4w::WineTarget t;
    t.runner = *q4w::WineRunner::fromRoot(root, q4w::WineRunner::Kind::Custom);
    t.prefixPath = sandbox.path("prefix-" + name);
    QDir().mkpath(t.prefixPath);
    return t;
  }

  //! Fake winetricks: records argv/env, logs verbs like the real one.
  QString fakeWinetricks(int exitCode = 0) {
    const QString path = sandbox.path(QString("bin/winetricks-%1").arg(exitCode));
    writeFile(path,
              "#!/bin/sh\n"
              "printf '%s\\n' \"$@\" > \"$WINEPREFIX/args.txt\"\n"
              "echo \"WINE=$WINE\" > \"$WINEPREFIX/env.txt\"\n"
              "echo \"WINESERVER=$WINESERVER\" >> \"$WINEPREFIX/env.txt\"\n"
              "for v in \"$@\"; do case \"$v\" in -*) ;; *) echo \"$v\" >> \"$WINEPREFIX/winetricks.log\";; esac; done\n"
              "echo 'Executing w_do_call corefonts'\n"
              "exit " + QByteArray::number(exitCode) + "\n",
              kExec);
    return path;
  }

 private slots:
  void parsesListAll() {
    const QString out =
        "===== apps =====\n"
        "7zip                     7-Zip 24.09 (Igor Pavlov, 2024) [downloadable]\n"
        "===== dlls =====\n"
        "dotnet48                 MS .NET 4.8 (Microsoft, 2019) [cached]\n"
        "vcrun2022                Visual C++ 2015-2022 libraries (Microsoft, 2022) [downloadable]\n"
        "===== settings =====\n"
        "autostart_winedbg=disabled Prevent winedbg from launching when an unhandled exception occurs \n"
        "win10                    Set Windows version to Windows 10 \n"
        "garbage line without category? no\n";
    const auto deps = q4w::WinetricksProvider::parseListAll(out);
    QCOMPARE(deps.size(), 6);
    QCOMPARE(deps[0].category, QString("apps"));
    QCOMPARE(deps[1].id, QString("dotnet48"));
    QCOMPARE(deps[1].title, QString("MS .NET 4.8 (Microsoft, 2019)"));
    QVERIFY(deps[1].cached);
    QVERIFY(!deps[2].cached);
    QCOMPARE(deps[3].id, QString("autostart_winedbg=disabled"));
    QCOMPARE(deps[3].category, QString("settings"));
  }

  void parsesLogAndValidatesVerbs() {
    QCOMPARE(q4w::WinetricksProvider::parseLog("corefonts\nvcrun2022\n\ncorefonts\n--bad\ndotnet48\n"),
             (QStringList{"corefonts", "vcrun2022", "dotnet48"}));
    QVERIFY(q4w::WinetricksProvider::isValidVerb("dotnet48"));
    QVERIFY(q4w::WinetricksProvider::isValidVerb("fontsmooth=rgb"));
    QVERIFY(!q4w::WinetricksProvider::isValidVerb("-q"));
    QVERIFY(!q4w::WinetricksProvider::isValidVerb("a;rm -rf ~"));
    QVERIFY(!q4w::WinetricksProvider::isValidVerb("$(id)"));
    QVERIFY(!q4w::WinetricksProvider::isValidVerb(""));
  }

  void installPassesArgvAndRunnerEnvironment() {
    q4w::WinetricksProvider wt(fakeWinetricks());
    QVERIFY(wt.isAvailable());
    q4w::WineTarget t = fakeTarget("a");
    QStringList log;
    q4w::Task task;
    task.log = [&](const QString &l) { log << l; };
    const q4w::Result r = wt.install(t, {"corefonts", "vcrun2022"}, task);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(QString(readFile(t.prefixPath + "/args.txt")).split('\n', Qt::SkipEmptyParts),
             (QStringList{"-q", "corefonts", "vcrun2022"}));
    const QString env = readFile(t.prefixPath + "/env.txt");
    QVERIFY(env.contains("WINE=" + t.runner.wine));
    QVERIFY(env.contains("WINESERVER=" + t.runner.wineserver));
    QCOMPARE(wt.installed(t), (QStringList{"corefonts", "vcrun2022"}));
    QVERIFY(log.contains("Executing w_do_call corefonts"));
  }

  void rejectsInjectionAndReportsFailure() {
    q4w::WineTarget t = fakeTarget("b");
    q4w::WinetricksProvider ok(fakeWinetricks());
    QVERIFY(!ok.install(t, {"corefonts", "--force"}).ok);
    QVERIFY(!ok.install(t, {}).ok);
    QVERIFY(!QFile::exists(t.prefixPath + "/args.txt"));

    q4w::WinetricksProvider failing(fakeWinetricks(1));
    const q4w::Result r = failing.install(t, {"corefonts"});
    QVERIFY(!r.ok);
    QVERIFY(r.error.contains("exit code 1"));
  }

  void missingBinaryIsReported() {
    q4w::WinetricksProvider wt(sandbox.path("does-not-exist"));
    QString why;
    QVERIFY(!wt.isAvailable(&why));
    QVERIFY(why.contains("winetricks"));
    QVERIFY(!wt.install(fakeTarget("c"), {"corefonts"}).ok);
  }

  void realCatalogIfInstalled() {
    q4w::WinetricksProvider wt;
    if (!wt.isAvailable()) QSKIP("winetricks not installed");
    const auto deps = wt.catalog();
    QVERIFY(deps.size() > 100);
    bool hasDotnet = false;
    for (const auto &d : deps) hasDotnet |= d.id == "dotnet48" && d.category == "dlls";
    QVERIFY(hasDotnet);
  }
};

QTEST_GUILESS_MAIN(TestDependencies)
#include "test_dependencies.moc"
