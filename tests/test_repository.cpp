#include "backend/componentrepository.h"
#include "testutil.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>

using namespace testutil;

class TestRepository : public QObject {
  Q_OBJECT
  Sandbox sandbox;

 private slots:
  void parsesIndexAndSkipsInvalidEntries() {
    const QByteArray yaml =
        "# comment\n"
        "kron4ek-wine-11.21-amd64:\n  Category: runners\n  Sub-category: wine\n"
        "  Channel: stable\n  Date: '1764419531'\n"
        "dxvk-3.1.1:\n  Category: dxvk\n  Channel: stable\n"
        "broken: just-a-string\n"
        "nocat:\n  Channel: stable\n";
    QString error;
    const auto idx = q4w::ComponentRepository::parseIndex(yaml, &error);
    QCOMPARE(idx.size(), 2);
    QCOMPARE(idx[0].name, QString("kron4ek-wine-11.21-amd64"));
    QCOMPARE(idx[0].subCategory, QString("wine"));
    QCOMPARE(idx[0].date, qint64(1764419531));
    QCOMPARE(idx[1].category, QString("dxvk"));
  }

  void invalidYamlReportsError() {
    QString error;
    QVERIFY(q4w::ComponentRepository::parseIndex("a: [unclosed", &error).isEmpty());
    QVERIFY(!error.isEmpty());
  }

  void parsesManifest() {
    // Verbatim shape of a real bottlesdevs/components manifest.
    const QByteArray yaml =
        "Name: kron4ek-wine-11.21-amd64\nProvider: Kron4ek\nMaintainer: CI\nChannel: stable\n"
        "File:\n- file_name: wine-11.21-amd64.tar.xz\n"
        "  url: https://github.com/Kron4ek/Wine-Builds/releases/download/11.21/wine-11.21-amd64.tar.xz\n"
        "  file_checksum: 7349c806baa3cc5d16ff8e2a30575cd1\n  file_size: 100390416\n"
        "  rename: wine-11.21-amd64.tar.xz\n"
        "Post:\n- action: rename\n  source: wine-11.21-amd64\n  dest: kron4ek-wine-11.21-amd64\n";
    QString error;
    const auto m = q4w::ComponentRepository::parseManifest(yaml, &error);
    QVERIFY2(m.has_value(), qPrintable(error));
    QCOMPARE(m->provider, QString("Kron4ek"));
    QCOMPARE(m->files.size(), 1);
    QCOMPARE(m->files[0].size, qint64(100390416));
    QCOMPARE(m->files[0].md5, QString("7349c806baa3cc5d16ff8e2a30575cd1"));
    QCOMPARE(m->renames.size(), 1);
    QCOMPARE(m->renames[0].first, QString("wine-11.21-amd64"));
    QVERIFY(m->fileForHost().has_value());
  }

  void picksHostArchitectureFile() {
    const QByteArray yaml =
        "Name: x\nFile:\n"
        "- file_name: arm.tar\n  url: https://e/arm.tar\n  architecture: aarch64\n"
        "- file_name: x86.tar\n  url: https://e/x86.tar\n  architecture: x86_64\n";
    const auto m = q4w::ComponentRepository::parseManifest(yaml, nullptr);
    QVERIFY(m);
    const auto f = m->fileForHost();
    QVERIFY(f);
    if (QSysInfo::currentCpuArchitecture() == "x86_64") QCOMPARE(f->fileName, QString("x86.tar"));
  }

  void refreshFromLocalRepoThenOfflineCache() {
    const QString repoDir = sandbox.path("repo");
    QVERIFY(writeFile(repoDir + "/index.yml",
                      "old:\n  Category: runners\n  Sub-category: wine\n  Channel: stable\n  Date: '100'\n"
                      "new:\n  Category: runners\n  Sub-category: wine\n  Channel: stable\n  Date: '200'\n"
                      "pr:\n  Category: runners\n  Sub-category: proton\n  Channel: stable\n"));
    QVERIFY(writeFile(repoDir + "/runners/wine/new.yml",
                      "Name: new\nFile:\n- file_name: new.tar\n  url: file:///nonexistent/new.tar\n"));

    const QUrl source = QUrl::fromLocalFile(repoDir + "/");
    {
      q4w::ComponentRepository repo({source}, sandbox.path("repocache"));
      q4w::Result r = repo.refresh();
      QVERIFY2(r.ok, qPrintable(r.error));
      const auto wine = repo.components("runners", "wine");
      QCOMPARE(wine.size(), 2);
      QCOMPARE(wine[0].name, QString("new"));  // newest first
      QCOMPARE(repo.components("runners").size(), 3);
      QString error;
      QVERIFY2(repo.manifest(*repo.find("new"), &error).has_value(), qPrintable(error));
    }

    // Repository gone: the cached index and manifest still work.
    QDir(repoDir).removeRecursively();
    q4w::ComponentRepository cached({source}, sandbox.path("repocache"));
    QVERIFY(cached.refresh().ok);
    QCOMPARE(cached.components("runners", "wine").size(), 2);
    QVERIFY(cached.manifest(*cached.find("new"), nullptr, true).has_value());
  }

  void fallsBackToSecondSource() {
    const QString good = sandbox.path("good");
    QVERIFY(writeFile(good + "/index.yml", "a:\n  Category: dxvk\n  Channel: stable\n"));
    q4w::ComponentRepository repo({QUrl::fromLocalFile(sandbox.path("missing") + "/"),
                                   QUrl::fromLocalFile(good + "/")},
                                  sandbox.path("repocache2"));
    QVERIFY(repo.refresh().ok);
    QCOMPARE(repo.activeSource(), QUrl::fromLocalFile(good + "/"));
  }

  void mergesExtraRepositories() {
    const QString main = sandbox.path("main"), mine = sandbox.path("mine");
    QVERIFY(writeFile(main + "/index.yml",
                      "kron4ek-1:\n  Category: runners\n  Sub-category: wine\n  Channel: stable\n  Date: '100'\n"
                      "same:\n  Category: runners\n  Sub-category: wine\n  Channel: stable\n"));
    QVERIFY(writeFile(mine + "/index.yml",
                      "wine-custom-11.22:\n  Category: runners\n  Sub-category: wine\n  Channel: stable\n  Date: '50'\n"
                      "same:\n  Category: runners\n  Sub-category: wine\n  Channel: stable\n"));
    QVERIFY(writeFile(mine + "/runners/wine/wine-custom-11.22.yml",
                      "Name: wine-custom-11.22\nFile:\n- file_name: w.tar.xz\n  url: file:///x/w.tar.xz\n"));
    const QUrl mainUrl = QUrl::fromLocalFile(main + "/"), mineUrl = QUrl::fromLocalFile(mine + "/");
    const QUrl missing = QUrl::fromLocalFile(sandbox.path("gone") + "/");

    q4w::ComponentRepository repo({mainUrl}, sandbox.path("rc-extra"), {mineUrl, missing});
    q4w::Result r = repo.refresh();
    QVERIFY2(r.ok, qPrintable(r.error));
    QCOMPARE(repo.components("runners").size(), 3);  // name clash counted once
    QCOMPARE(repo.find("wine-custom-11.22")->source, mineUrl);
    QCOMPARE(repo.find("kron4ek-1")->source, mainUrl);
    QCOMPARE(repo.find("same")->source, mineUrl);  // extra repositories win
    QCOMPARE(repo.warnings().size(), 1);           // the missing one, not fatal
    QString error;
    QVERIFY2(repo.manifest(*repo.find("wine-custom-11.22"), &error).has_value(), qPrintable(error));

    // An extra repository alone is enough when the main one is unreachable.
    q4w::ComponentRepository onlyMine({missing}, sandbox.path("rc-extra2"), {mineUrl});
    QVERIFY(onlyMine.refresh().ok);
    QVERIFY(onlyMine.find("wine-custom-11.22"));
  }

  void extraRepositoryConfigFile() {
    qputenv("Q4WINE_CONFIG_HOME", sandbox.path("cfg").toUtf8());
    qunsetenv("Q4WINE_EXTRA_REPOS");
    const QUrl url("https://raw.githubusercontent.com/someone/wine-custom/repo/");
    QVERIFY(q4w::ComponentRepository::addExtraSource(url).ok);
    QVERIFY(q4w::ComponentRepository::addExtraSource(url).ok);  // no duplicates
    QVERIFY(!q4w::ComponentRepository::addExtraSource(QUrl("ftp://x/")).ok);
    QCOMPARE(q4w::ComponentRepository::configuredExtraSources(), QList<QUrl>{url});
    qputenv("Q4WINE_EXTRA_REPOS", "file:///tmp/a/ file:///tmp/b/");
    // Wine-Plus is built in and comes first
    const QList<QUrl> all = q4w::ComponentRepository::extraSources();
    QCOMPARE(all.size(), 4);
    QCOMPARE(all.first(), q4w::ComponentRepository::winePlusSource());
    QVERIFY(!q4w::ComponentRepository::removeExtraSource(all.first()).ok);
    qputenv("Q4WINE_NO_WINE_PLUS", "1");
    QCOMPARE(q4w::ComponentRepository::extraSources().size(), 3);
    qunsetenv("Q4WINE_NO_WINE_PLUS");
    QVERIFY(q4w::ComponentRepository::removeExtraSource(url).ok);
    QVERIFY(q4w::ComponentRepository::configuredExtraSources().isEmpty());
    qunsetenv("Q4WINE_EXTRA_REPOS");
  }

  void recommendedRunner() {
    // Offline from a seeded cache: <cache>/<sha256(url)[:16]>/index.yml
    const QUrl plus = q4w::ComponentRepository::winePlusSource();
    const QString cache = sandbox.path("rc-plus");
    const QString key = QString::fromLatin1(
        QCryptographicHash::hash(plus.toEncoded(), QCryptographicHash::Sha256).toHex().left(16));
    QVERIFY(QDir().mkpath(cache + "/" + key));
    QFile f(cache + "/" + key + "/index.yml");
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("wine-plus-11.21-amd64: {Category: runners, Sub-category: wine, Channel: stable, Date: '100'}\n"
            "wine-plus-11.22-amd64: {Category: runners, Sub-category: wine, Channel: stable, Date: '200'}\n"
            "wine-plus-12.0-rc1-amd64: {Category: runners, Sub-category: wine, Channel: rc, Date: '300'}\n");
    f.close();
    q4w::ComponentRepository repo(QList<QUrl>{}, cache, {plus});
    QVERIFY(!repo.recommendedRunner());  // nothing loaded yet
    QVERIFY(repo.refresh(true).ok);
    const auto rec = repo.recommendedRunner();
    QVERIFY(rec);
    QCOMPARE(rec->name, QString("wine-plus-11.22-amd64"));  // newest stable
  }
};

QTEST_GUILESS_MAIN(TestRepository)
#include "test_repository.moc"
