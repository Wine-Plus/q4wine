#include <QtTest>

#include "core/prefixoptions.h"

class TestPrefixOptions : public QObject {
  Q_OBJECT

 private slots:
  void defaultsStoreNothing() {
    PrefixOptions o;
    QVERIFY(o.isDefault());
    QVERIFY(!o.wantsSandbox());
    QVERIFY(o.toJson().isEmpty());
    QVERIFY(PrefixOptions::fromJson(QString()).isDefault());
    QVERIFY(PrefixOptions::fromJson("not json").isDefault());

    // Blank lines and spaces are not settings.
    o.env << "  " << "";
    o.writablePaths << " ";
    o.desktop = " ";
    QVERIFY(o.isDefault());
    QVERIFY(o.toJson().isEmpty());
  }

  void jsonRoundTrip() {
    PrefixOptions o;
    o.blockNetwork = true;
    o.protectFiles = true;
    o.noMenuEntries = true;
    o.desktop = "1024x768";
    o.dllOverrides = "d3d9=n,b;dinput8=n";
    o.writablePaths << "/home/me/Work" << " /srv/data ";
    o.env << "WINEESYNC=1" << "" << " DXVK_HUD=fps,frametimes ";

    const PrefixOptions r = PrefixOptions::fromJson(o.toJson());
    QVERIFY(r.blockNetwork);
    QVERIFY(r.protectFiles);
    QVERIFY(r.noMenuEntries);
    QCOMPARE(r.desktop, QString("1024x768"));
    QCOMPARE(r.dllOverrides, QString("d3d9=n,b;dinput8=n"));
    QCOMPARE(r.writablePaths, QStringList() << "/home/me/Work" << "/srv/data");
    QCOMPARE(r.env, QStringList() << "WINEESYNC=1" << "DXVK_HUD=fps,frametimes");
    QVERIFY(r.validationError().isEmpty());
  }

  void environmentLines() {
    QVERIFY(PrefixOptions::envLineError("A=1").isEmpty());
    QVERIFY(PrefixOptions::envLineError("_A9=").isEmpty());
    QVERIFY(PrefixOptions::envLineError("  ").isEmpty());
    QVERIFY(PrefixOptions::envLineError("PATH_X=/opt/a b:/c").isEmpty());
    QVERIFY(!PrefixOptions::envLineError("no equals sign").isEmpty());
    QVERIFY(!PrefixOptions::envLineError("9A=1").isEmpty());
    QVERIFY(!PrefixOptions::envLineError("A B=1").isEmpty());
    // Nothing that could end a quote or start a substitution.
    QVERIFY(!PrefixOptions::envLineError("A=it's").isEmpty());
    QVERIFY(!PrefixOptions::envLineError("A=\"x\"").isEmpty());
    QVERIFY(!PrefixOptions::envLineError("A=$(reboot)").isEmpty());
    QVERIFY(!PrefixOptions::envLineError("A=`reboot`").isEmpty());
    QVERIFY(!PrefixOptions::envLineError("A=x\\y").isEmpty());

    PrefixOptions o;
    o.env << "GOOD=a b" << "BAD='; reboot; '" << "ALSO=1";
    QVERIFY(!o.validationError().isEmpty());
    // An unusable line is left out, never passed on.
    QCOMPARE(o.envAssignments(), QStringList() << "GOOD='a b'" << "ALSO='1'");
  }

  void validation() {
    PrefixOptions o;
    o.desktop = "1024x768";
    QVERIFY(o.validationError().isEmpty());
    o.desktop = "big";
    QVERIFY(!o.validationError().isEmpty());
    o.desktop = "1024x768; reboot";
    QVERIFY(!o.validationError().isEmpty());
    o.desktop.clear();
    o.dllOverrides = "d3d9=n';reboot;'";
    QVERIFY(!o.validationError().isEmpty());
  }

  void dllOverrides() {
    PrefixOptions o;
    QVERIFY(o.mergedDllOverrides(QString()).isEmpty());
    // A launcher's own pass through, quoted once.
    QCOMPARE(o.mergedDllOverrides("'d3d9=n'"), QString("'d3d9=n'"));
    QCOMPARE(o.mergedDllOverrides("d3d9=n"), QString("'d3d9=n'"));

    o.noMenuEntries = true;
    QCOMPARE(o.mergedDllOverrides(QString()),
             QString("'winemenubuilder.exe=d'"));

    // The prefix's first, the launcher's last: the last one wins in Wine.
    o.dllOverrides = "d3d9=b; dinput8=n ;";
    QCOMPARE(o.mergedDllOverrides("'d3d9=n;msvcrt=n,b'"),
             QString("'winemenubuilder.exe=d;d3d9=b;dinput8=n;d3d9=n;msvcrt=n,b'"));

    // Unusable text is dropped rather than put into the command.
    o.dllOverrides = "x=n';reboot;'";
    QCOMPARE(o.mergedDllOverrides(QString()),
             QString("'winemenubuilder.exe=d'"));
  }

  void sandboxCommand() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString prefix = tmp.path() + "/prefix";
    const QString work = tmp.path() + "/work";
    const QString runtime = tmp.path() + "/runtime";
    QVERIFY(QDir().mkpath(prefix));
    QVERIFY(QDir().mkpath(work));
    QVERIFY(QDir().mkpath(runtime));
    const QString cPrefix = QFileInfo(prefix).canonicalFilePath();
    const QString cWork = QFileInfo(work).canonicalFilePath();
    const QString cRuntime = QFileInfo(runtime).canonicalFilePath();

    PrefixOptions o;
    QVERIFY(o.sandboxCommand("/usr/bin/bwrap", prefix, runtime).isEmpty());

    o.blockNetwork = true;
    QCOMPARE(o.sandboxCommand("/usr/bin/bwrap", prefix, runtime),
             QString("'/usr/bin/bwrap' --dev-bind / / --unshare-net "));

    o.blockNetwork = false;
    o.protectFiles = true;
    o.writablePaths << work << (tmp.path() + "/missing") << "relative/path"
                    << "/";
    QString cmd = o.sandboxCommand("/usr/bin/bwrap", prefix, runtime);
    QVERIFY(cmd.startsWith("'/usr/bin/bwrap' --ro-bind / / "));
    QVERIFY(cmd.contains("--bind /tmp /tmp "));
    QVERIFY(cmd.contains(QString("--bind '%1' '%1' ").arg(cPrefix)));
    QVERIFY(cmd.contains(QString("--bind '%1' '%1' ").arg(cWork)));
    QVERIFY(cmd.contains(QString("--bind '%1' '%1' ").arg(cRuntime)));
    // Nothing that is not there, not absolute, or the whole system.
    QVERIFY(!cmd.contains("missing"));
    QVERIFY(!cmd.contains("relative"));
    QVERIFY(!cmd.contains("--bind '/' '/'"));
    QVERIFY(!cmd.contains("--unshare-net"));
    QVERIFY(cmd.endsWith(' '));

    o.blockNetwork = true;
    QVERIFY(o.sandboxCommand("/usr/bin/bwrap", prefix, runtime)
                .endsWith("--unshare-net "));

    // A prefix that is yet to be created: the directory it will be made in
    // has to be writable instead.
    cmd = o.sandboxCommand("/usr/bin/bwrap", tmp.path() + "/new/prefix", QString());
    QVERIFY(cmd.contains(
        QString("--bind '%1' '%1' ").arg(QFileInfo(tmp.path()).canonicalFilePath())));

    // A path that would break out of its quotes is left out.
    const QString odd = tmp.path() + "/it's";
    QVERIFY(QDir().mkpath(odd));
    o.writablePaths = QStringList() << odd;
    QVERIFY(!o.sandboxCommand("/usr/bin/bwrap", prefix, QString()).contains("it"));
    QVERIFY(o.sandboxCommand("/usr/bin/bw'rap", prefix, QString()).isEmpty());
  }
};

QTEST_GUILESS_MAIN(TestPrefixOptions)
#include "test_prefixoptions.moc"
