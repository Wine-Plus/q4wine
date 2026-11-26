#include "backend/recipes.h"
#include "backend/runner.h"
#include "testutil.h"

using namespace testutil;

class TestRecipes : public QObject {
  Q_OBJECT
  Sandbox sandbox;

  static QStringList errorsOf(const QByteArray &yaml) {
    QStringList errors;
    q4w::Recipes::parse(yaml, &errors);
    return errors;
  }

 private slots:
  void bundledRecipesAreValid() {
    QStringList problems;
    const auto all = q4w::Recipes::available(&problems);
    QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    QStringList ids;
    for (const auto &r : all) ids << r.id;
    QVERIFY(ids.contains("notepad-plus-plus"));
    QVERIFY(ids.contains("7zip"));
    QVERIFY(ids.contains("dotnet-desktop-app"));
    for (const auto &r : all)
      if (r.id == "dotnet-desktop-app") {
        QCOMPARE(r.dependencies, (QStringList{"corefonts", "vcrun2022", "dotnet48"}));
        QCOMPARE(r.localSteps(), QList<int>{1});
      }
  }

  void validationCatchesMistakes() {
    QVERIFY(errorsOf("name: x\n").join(' ').contains("'id'"));
    QVERIFY(errorsOf("id: x\n").join(' ').contains("'name'"));
    QVERIFY(errorsOf("id: Bad Id\nname: x\n").join(' ').contains("'id'"));
    QVERIFY(errorsOf("id: x\nname: x\nprefix: {arch: win128}\n").join(' ').contains("arch"));
    QVERIFY(errorsOf("id: x\nname: x\ndependencies: ['--force']\n").join(' ').contains("verb"));
    QVERIFY(errorsOf("id: x\nname: x\nsteps: [{action: rm}]\n").join(' ').contains("unknown action"));
    // Downloads: https + sha256 mandatory.
    QVERIFY(errorsOf("id: x\nname: x\nsteps: [{action: install, url: 'http://e/a.exe', sha256: "
                     "'0000000000000000000000000000000000000000000000000000000000000000'}]\n")
                .join(' ').contains("https"));
    QVERIFY(errorsOf("id: x\nname: x\nsteps: [{action: install, url: 'https://e/a.exe'}]\n")
                .join(' ').contains("sha256"));
    QVERIFY(errorsOf("id: x\nname: x\nsteps: [{action: install}]\n").join(' ').contains("url"));
    QVERIFY(errorsOf("id: x\nname: x\nsteps: [{action: wine, program: /bin/sh}]\n")
                .join(' ').contains("program"));
    QVERIFY(errorsOf("id: x\nname: x\nsteps: [{action: override, dlls: {'a\"b': native}}]\n")
                .join(' ').contains("invalid override"));
    QVERIFY(errorsOf("id: x\nname: x\nlaunchers: [{name: a, path: /usr/bin/x}]\n")
                .join(' ').contains("launchers"));
    QVERIFY(errorsOf("id: x\nname: [unclosed\n").join(' ').contains("YAML"));
    QVERIFY(errorsOf("id: ok\nname: OK\n").isEmpty());
  }

  void windowsPathMappingIsCaseInsensitive() {
    const QString p = sandbox.path("pfx");
    writeFile(p + "/drive_c/Program Files/My App/App.EXE", "MZ");
    QDir().mkpath(p + "/dosdevices");
    QFile::link("../drive_c", p + "/dosdevices/c:");
    const QString real = QFileInfo(p + "/drive_c/Program Files/My App/App.EXE").canonicalFilePath();
    QCOMPARE(q4w::Recipes::toUnixPath(p, "C:\\Program Files\\My App\\App.EXE"), real);
    QCOMPARE(q4w::Recipes::toUnixPath(p, "c:\\program files\\my app\\app.exe"), real);
    QVERIFY(q4w::Recipes::toUnixPath(p, "relative\\path").isEmpty());
    QVERIFY(q4w::Recipes::toUnixPath(p, "Q:\\nope").isEmpty());
  }

  void runsStepsAndResolvesLaunchers() {
    makeFakeWineTree(sandbox.path("wine"));
    q4w::WineTarget t;
    t.runner = *q4w::WineRunner::fromRoot(sandbox.path("wine"), q4w::WineRunner::Kind::Custom);
    t.prefixPath = sandbox.path("run-pfx");
    writeFile(t.prefixPath + "/system.reg", "WINE REGISTRY Version 2\n");
    // The fake "installer" result: the file the check and launcher expect.
    writeFile(t.prefixPath + "/drive_c/Program Files/Tool/tool.exe", "MZ");
    writeFile(sandbox.path("media/setup.exe"), "MZ-installer");

    QStringList errors;
    const auto recipe = q4w::Recipes::parse(
        "id: tool\nname: Tool\n"
        "steps:\n"
        "  - {action: install, local: true, arguments: [/quiet]}\n"
        "  - {action: override, dlls: {riched20: 'native,builtin'}}\n"
        "  - action: registry\n    reg: \"REGEDIT4\\n\\n[HKEY_CURRENT_USER\\\\Software\\\\T]\\n\\\"a\\\"=\\\"b\\\"\\n\"\n"
        "checks: ['C:\\Program Files\\Tool\\tool.exe']\n"
        "launchers:\n"
        "  - {name: Tool, path: 'C:\\Program Files\\Tool\\tool.exe', folder: Tools}\n"
        "  - {name: Ghost, path: 'C:\\Program Files\\Tool\\ghost.exe'}\n",
        &errors);
    QVERIFY2(recipe, qPrintable(errors.join('\n')));
    QCOMPARE(recipe->localSteps(), QList<int>{0});

    q4w::RecipeOutcome outcome;
    QVERIFY(!q4w::Recipes::run(*recipe, t, {}, {}, &outcome).ok);  // missing local file
    QStringList log;
    q4w::Task task;
    task.log = [&](const QString &l) { log << l; };
    const q4w::Result r =
        q4w::Recipes::run(*recipe, t, {{0, sandbox.path("media/setup.exe")}}, task, &outcome);
    QVERIFY2(r.ok, qPrintable(r.error + "\n" + log.join('\n')));
    QCOMPARE(outcome.launchers.size(), 1);
    QCOMPARE(outcome.launchers[0].folder, QString("Tools"));
    QVERIFY(outcome.launcherExecs[0].endsWith("/drive_c/Program Files/Tool/tool.exe"));
    QCOMPARE(outcome.warnings.size(), 1);  // Ghost
    QVERIFY(log.join('\n').contains("fake wine " + sandbox.path("media/setup.exe") + " /quiet"));

    // A failing check fails the run.
    QFile::remove(t.prefixPath + "/drive_c/Program Files/Tool/tool.exe");
    const q4w::Result missing =
        q4w::Recipes::run(*recipe, t, {{0, sandbox.path("media/setup.exe")}}, {}, &outcome);
    QVERIFY(!missing.ok);
    QVERIFY(missing.error.contains("missing"));
  }
};

QTEST_GUILESS_MAIN(TestRecipes)
#include "test_recipes.moc"
