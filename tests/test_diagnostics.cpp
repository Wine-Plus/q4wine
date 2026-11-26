#include "backend/diagnostics.h"
#include "backend/runner.h"
#include "testutil.h"

using namespace testutil;

class TestDiagnostics : public QObject {
  Q_OBJECT
  Sandbox sandbox;

 private slots:
  void mapsDllsToWinetricksVerbs() {
    using q4w::Diagnostics::verbForDll;
    QCOMPARE(verbForDll("MSVCP140.dll"), QString("vcrun2022"));
    QCOMPARE(verbForDll("vcruntime140_1.dll"), QString("vcrun2022"));
    QCOMPARE(verbForDll("msvcr100.dll"), QString("vcrun2010"));
    QCOMPARE(verbForDll("d3dx9_43.dll"), QString("d3dx9"));
    QCOMPARE(verbForDll("MSVBVM60.DLL"), QString("vb6run"));
    QCOMPARE(verbForDll("gdiplus"), QString("gdiplus"));
    QCOMPARE(verbForDll("mscoree.dll"), QString("dotnet48"));
    QVERIFY(verbForDll("vendor_custom.dll").isEmpty());
  }

  void analyzesRealisticWineLog() {
    // Line formats as printed by Wine 9-11 (ntdll loader, exception handler).
    const QString log =
        "0024:fixme:ntdll:NtQuerySystemInformation info_class SYSTEM_PERFORMANCE_INFORMATION\n"
        "0024:err:module:import_dll Library MSVCP140.dll (which is needed by L\"C:\\\\Program Files\\\\App\\\\app.exe\") not found\n"
        "0024:err:module:import_dll Library MSVCP140.dll (which is needed by L\"C:\\\\Program Files\\\\App\\\\plugin.dll\") not found\n"
        "0024:err:module:import_dll Library vendor_sdk.dll (which is needed by L\"C:\\\\Program Files\\\\App\\\\app.exe\") not found\n"
        "0024:err:module:loader_init Importing dlls for L\"C:\\\\Program Files\\\\App\\\\app.exe\" failed, status c0000135\n"
        "wine: Call from 00006FFFFFF4A2B5 to unimplemented function api-ms-win-core-psm-appnotify-l1-1-0.dll.RegisterAppStateChangeNotification, aborting\n"
        "wine: Unhandled exception 0xe0434352 in thread 24 at address 00006FFFFFF4A2B5 (thread 0024), starting debugger...\n"
        "wine: Unhandled page fault on read access to 0000000000000000 at address 0000000140001234 (thread 0028), starting debugger...\n"
        "0030:err:mscoree:CLRRuntimeInfo_GetRuntimeHost Wine Mono is not installed\n"
        "0034:err:d3d:wined3d_adapter_init_gl_caps Failed to create a GL context.\n";
    const auto findings = q4w::Diagnostics::analyzeLog(log);

    auto find = [&](q4w::LogFinding::Kind k, const QString &subject) -> const q4w::LogFinding * {
      for (const auto &f : findings)
        if (f.kind == k && f.subject.contains(subject, Qt::CaseInsensitive)) return &f;
      return nullptr;
    };
    const auto *msvcp = find(q4w::LogFinding::Kind::MissingDll, "MSVCP140");
    QVERIFY(msvcp);
    QCOMPARE(msvcp->count, 2);
    QCOMPARE(msvcp->winetricksVerb, QString("vcrun2022"));
    const auto *vendor = find(q4w::LogFinding::Kind::MissingDll, "vendor_sdk");
    QVERIFY(vendor);
    QVERIFY(vendor->winetricksVerb.isEmpty());
    QVERIFY(find(q4w::LogFinding::Kind::Unimplemented, "RegisterAppStateChangeNotification"));
    const auto *clr = find(q4w::LogFinding::Kind::DotNet, "0xe0434352");
    QVERIFY(clr);
    QCOMPARE(clr->winetricksVerb, QString("dotnet48"));
    QVERIFY(find(q4w::LogFinding::Kind::DotNet, "mscoree"));
    QVERIFY(find(q4w::LogFinding::Kind::Exception, "page fault (read at 0000000000000000)"));
    QVERIFY(find(q4w::LogFinding::Kind::Graphics, "err:d3d"));
    // fixme lines are ignored; nothing spurious.
    QCOMPARE(findings.size(), 7);
    QCOMPARE(findings.first().kind, q4w::LogFinding::Kind::MissingDll);  // sorted by kind
  }

  void presetsAreWellFormed() {
    const auto presets = q4w::Diagnostics::debugPresets();
    QVERIFY(presets.size() >= 8);
    for (const auto &p : presets) {
      QVERIFY(!p.id.isEmpty() && !p.title.isEmpty());
      QVERIFY(QRegularExpression("^[-+a-z0-9_,]+$").match(p.channels).hasMatch());
    }
  }

  void prefixReportOnFakePrefix() {
    q4w::WineTarget t;
    t.prefixPath = sandbox.path("pfx");
    writeFile(t.prefixPath + "/system.reg", "WINE REGISTRY Version 2\n;; All keys relative to \\\\Machine\n\n#arch=win64\n");
    writeFile(t.prefixPath + "/winetricks.log", "corefonts\nvcrun2022\n");
    QDir().mkpath(t.prefixPath + "/drive_c");
    QDir().mkpath(t.prefixPath + "/dosdevices");
    QFile::link("../drive_c", t.prefixPath + "/dosdevices/c:");
    const q4w::Report r = q4w::Diagnostics::prefix(t);
    const QString text = r.toText();
    QVERIFY2(text.contains("Architecture: win64"), qPrintable(text));
    QVERIFY(text.contains("corefonts, vcrun2022"));
    QVERIFY(text.contains("[ok]") && text.contains("Ownership"));
    QVERIFY(text.contains("no usable Wine build"));  // no runner given
    QCOMPARE(r.toJson().value("checks").toArray().size(), r.checks.size());

    q4w::WineTarget missing;
    missing.prefixPath = sandbox.path("nope");
    QCOMPARE(q4w::Diagnostics::prefix(missing).count(q4w::Check::Level::Error), 1);
  }

  void systemReportRuns() {
    const q4w::Report r = q4w::Diagnostics::system();
    const QString text = r.toText();
    QVERIFY(text.contains("[System]"));
    QVERIFY(text.contains("[Graphics]"));
    QVERIFY(text.contains("[Tools]"));
    QVERIFY(text.contains("winetricks"));
  }

  void debugRunCapturesLog() {
    makeFakeWineTree(sandbox.path("wine"));
    q4w::WineTarget t;
    t.runner = *q4w::WineRunner::fromRoot(sandbox.path("wine"), q4w::WineRunner::Kind::Custom);
    t.prefixPath = sandbox.path("pfx");
    QString logFile = sandbox.path("debug.log");
    int code = -1;
    const q4w::Result r =
        q4w::Diagnostics::runWithDebug(t, "C:\\app.exe", {"--arg"}, "+loaddll", {}, &logFile, &code);
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(code, 0);
    const QString text = readFile(logFile);
    QVERIFY(text.contains("# WINEDEBUG=+loaddll"));
    QVERIFY(text.contains("fake wine C:\\app.exe --arg"));
    QVERIFY(text.contains("# exit: exit code 0"));
  }
};

QTEST_GUILESS_MAIN(TestDiagnostics)
#include "test_diagnostics.moc"
