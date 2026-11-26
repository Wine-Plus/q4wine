// Shared helpers for backend tests.
#ifndef Q4WINE_TESTUTIL_H
#define Q4WINE_TESTUTIL_H

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QCryptographicHash>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QtTest>

#include "backend/archive.h"
#include "backend/downloader.h"
#include "backend/paths.h"

namespace testutil {

inline bool writeFile(const QString &path, const QByteArray &data,
                      QFileDevice::Permissions perms = QFileDevice::Permissions()) {
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
  if (f.write(data) != data.size()) return false;
  f.close();
  if (perms) f.setPermissions(perms);
  return true;
}

inline QByteArray readFile(const QString &path) {
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

constexpr QFileDevice::Permissions kExec =
    QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
    QFileDevice::ReadGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther |
    QFileDevice::ExeOther;

//! A fake Wine build: bin/wine prints a version, bin/wineserver succeeds.
inline void makeFakeWineTree(const QString &root, const QString &version = "wine-9.99 (Fake)") {
  writeFile(root + "/bin/wine",
            "#!/bin/sh\nif [ \"$1\" = \"--version\" ]; then echo '" + version.toUtf8() +
                "'; exit 0; fi\nprintf 'fake wine %s\\n' \"$*\"\n",
            kExec);
  writeFile(root + "/bin/wineserver", "#!/bin/sh\nexit 0\n", kExec);
  writeFile(root + "/lib/wine/x86_64-windows/kernel32.dll", "MZ64");
  writeFile(root + "/lib/wine/i386-windows/kernel32.dll", "MZ32");
}

//! Local components repo (under base) with one runner whose archive root
//! folder is renamed by a Post action, like real upstream tarballs.
inline QUrl makeRunnerRepo(const QString &base, const QString &name, bool corruptChecksum = false) {
  const QString repo = base + "/repo-" + name;
  const QString build = base + "/build-" + name + "/wine-src-1.0";
  makeFakeWineTree(build);
  const QString archive = repo + "/files/" + name + ".tar.gz";
  QDir().mkpath(repo + "/files");
  q4w::Archive::create(QFileInfo(build).absolutePath(), archive);
  QString md5 = q4w::Downloader::fileHash(archive, QCryptographicHash::Md5);
  if (corruptChecksum) md5 = QString(32, '0');
  writeFile(repo + "/index.yml",
            (name + ":\n  Category: runners\n  Sub-category: wine\n  Channel: stable\n"
                    "  Date: '1764419531'\n").toUtf8());
  writeFile(repo + "/runners/wine/" + name + ".yml",
            ("Name: " + name + "\nFile:\n- file_name: " + name + ".tar.gz\n  url: " +
             QUrl::fromLocalFile(archive).toString() + "\n  file_checksum: " + md5 +
             "\nPost:\n- action: rename\n  source: wine-src-1.0\n  dest: " + name + "\n")
                .toUtf8());
  return QUrl::fromLocalFile(repo + "/");
}

// Schema exactly as created and migrated by src/core/database/db.cpp.
inline const char *kSchema[] = {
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

//! Create Q4Wine's SQLite schema at Paths::databaseFile() (sandboxed).
inline bool createQ4WineDatabase() {
  QDir().mkpath(QFileInfo(q4w::Paths::databaseFile()).absolutePath());
  bool ok = true;
  {
    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "q4wine-test-setup");
    db.setDatabaseName(q4w::Paths::databaseFile());
    ok = db.open();
    QSqlQuery q(db);
    for (const char *sql : kSchema) ok = ok && q.exec(sql);
    db.close();
  }
  QSqlDatabase::removeDatabase("q4wine-test-setup");
  return ok;
}

//! Point all backend paths into a temporary directory.
struct Sandbox {
  QTemporaryDir dir;
  Sandbox() {
    qputenv("Q4WINE_DATA_HOME", (dir.path() + "/data").toUtf8());
    qputenv("Q4WINE_CACHE_HOME", (dir.path() + "/cache").toUtf8());
    qputenv("Q4WINE_CONFIG_HOME", (dir.path() + "/config").toUtf8());
  }
  QString path(const QString &rel = QString()) const {
    return rel.isEmpty() ? dir.path() : dir.path() + "/" + rel;
  }
};

}  // namespace testutil

#endif
