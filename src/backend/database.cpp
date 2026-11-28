/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "backend/database.h"

#include <QDir>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

#include "backend/paths.h"
#include "config.h"

namespace q4w::Database {

namespace {
QVariant nullable(const QString &s) {
  return s.isEmpty() ? QVariant(QMetaType::fromType<QString>()) : QVariant(s);
}

Result fail(const QSqlQuery &q) {
  return Result::failure(QStringLiteral("SQL error: %1").arg(q.lastError().text()));
}

std::optional<WineRunner> runnerFromVersion(int versionId, const QString &arch,
                                            QString *versionName) {
  QSqlQuery q;
  q.prepare("SELECT name, wine_exec, wine_server, wine_loader, wine_dllpath32, "
            "wine_dllpath64 FROM versions WHERE id=:id");
  q.bindValue(":id", versionId);
  if (!q.exec() || !q.next()) return std::nullopt;
  WineRunner r;
  r.name = q.value(0).toString();
  r.kind = WineRunner::Kind::Custom;
  r.wine = q.value(1).toString();
  r.wineserver = q.value(2).toString();
  r.dllPath32 = q.value(4).toString();
  r.dllPath64 = q.value(5).toString();
  if (arch == "win32") r.dllPath64.clear();
  // Recognise managed runners so callers can offer remove/update.
  const QString managed = QDir::cleanPath(Paths::runnersDir()) + "/";
  if (r.wine.startsWith(managed)) {
    r.kind = WineRunner::Kind::Managed;
    r.root = managed + r.wine.mid(managed.size()).section('/', 0, 0);
  }
  if (versionName) *versionName = r.name;
  return r;
}

const char *kPrefixColumns =
    "SELECT id, name, path, arch, version_id, wine_exec, wine_server, "
    "wine_dllpath FROM prefix";

PrefixRecord recordFrom(const QSqlQuery &q) {
  PrefixRecord p;
  p.id = q.value(0).toInt();
  p.name = q.value(1).toString();
  p.path = q.value(2).toString();
  if (p.path.isEmpty()) p.path = QDir::homePath() + "/.wine";  // Q4Wine's Default
  p.arch = q.value(3).toString();
  p.versionId = q.value(4).isNull() ? -1 : q.value(4).toInt();
  if (p.versionId >= 0) {
    if (auto r = runnerFromVersion(p.versionId, p.arch, &p.versionName)) p.runner = *r;
  }
  if (p.runner.wine.isEmpty() && !q.value(5).toString().isEmpty()) {
    // Legacy per-prefix binary paths.
    p.runner.name = QStringLiteral("legacy:%1").arg(p.name);
    p.runner.wine = q.value(5).toString();
    p.runner.wineserver = q.value(6).toString();
    p.runner.dllPath64 = q.value(7).toString();
  }
  return p;
}
}  // namespace

Result ensureOpen() {
  QSqlDatabase db = QSqlDatabase::database(QSqlDatabase::defaultConnection, false);
  if (db.isValid() && db.isOpen()) return Result::success();
  const QString file = Paths::databaseFile();
  if (!QFileInfo::exists(file))
    return Result::failure(QStringLiteral("Q4Wine database %1 not found; start q4wine "
                                          "once to create it").arg(file));
  if (!db.isValid()) db = QSqlDatabase::addDatabase("QSQLITE");
  db.setDatabaseName(file);
  if (!db.open())
    return Result::failure(QStringLiteral("Cannot open %1: %2").arg(file, db.lastError().text()));
  return Result::success();
}

QList<PrefixRecord> prefixes() {
  QList<PrefixRecord> out;
  QSqlQuery q;
  if (!q.exec(QString::fromLatin1(kPrefixColumns) + " ORDER BY name")) return out;
  while (q.next()) out << recordFrom(q);
  return out;
}

std::optional<PrefixRecord> prefix(const QString &name) {
  QSqlQuery q;
  q.prepare(QString::fromLatin1(kPrefixColumns) + " WHERE name=:name");
  q.bindValue(":name", name);
  if (!q.exec() || !q.next()) return std::nullopt;
  return recordFrom(q);
}

int registerRunner(const WineRunner &runner, QString *error) {
  QSqlQuery q;
  q.prepare("SELECT id FROM versions WHERE name=:name");
  q.bindValue(":name", runner.name);
  int id = -1;
  if (q.exec() && q.next()) id = q.value(0).toInt();

  QSqlQuery w;
  if (id >= 0) {
    w.prepare("UPDATE versions SET wine_exec=:exec, wine_server=:server, "
              "wine_loader=:loader, wine_dllpath32=:d32, wine_dllpath64=:d64 "
              "WHERE id=:id");
    w.bindValue(":id", id);
  } else {
    w.prepare("INSERT INTO versions(name, wine_exec, wine_server, wine_loader, "
              "wine_dllpath32, wine_dllpath64) VALUES(:name, :exec, :server, "
              ":loader, :d32, :d64)");
    w.bindValue(":name", runner.name);
  }
  w.bindValue(":exec", runner.wine);
  w.bindValue(":server", runner.wineserver);
  w.bindValue(":loader", runner.wine);
  w.bindValue(":d32", nullable(runner.dllPath32));
  w.bindValue(":d64", nullable(runner.dllPath64));
  if (!w.exec()) {
    if (error) *error = w.lastError().text();
    return -1;
  }
  return id >= 0 ? id : w.lastInsertId().toInt();
}

QStringList prefixesUsingVersion(const QString &name) {
  QStringList out;
  QSqlQuery q;
  q.prepare("SELECT p.name FROM prefix p JOIN versions v ON p.version_id = v.id "
            "WHERE v.name=:name ORDER BY p.name");
  q.bindValue(":name", name);
  if (q.exec())
    while (q.next()) out << q.value(0).toString();
  return out;
}

Result unregisterRunner(const QString &name) {
  if (name == "Default") return Result::failure(QStringLiteral("The Default version cannot be removed"));
  const QStringList users = prefixesUsingVersion(name);
  if (!users.isEmpty())
    return Result::failure(QStringLiteral("Version %1 is used by prefix(es): %2")
                               .arg(name, users.join(", ")));
  QSqlQuery q;
  q.prepare("DELETE FROM versions WHERE name=:name");
  q.bindValue(":name", name);
  return q.exec() ? Result::success() : fail(q);
}

std::optional<WineRunner> versionRunner(const QString &versionName, const QString &arch) {
  QSqlQuery q;
  q.prepare("SELECT id FROM versions WHERE name=:n");
  q.bindValue(":n", versionName.isEmpty() ? QStringLiteral("Default") : versionName);
  if (!q.exec() || !q.next()) return std::nullopt;
  return runnerFromVersion(q.value(0).toInt(), arch, nullptr);
}

Result setPrefixVersion(const QString &prefixName, const QString &versionName) {
  QSqlQuery q;
  q.prepare("UPDATE prefix SET version_id=(SELECT id FROM versions WHERE name=:v) "
            "WHERE name=:p AND EXISTS (SELECT 1 FROM versions WHERE name=:v2)");
  q.bindValue(":v", versionName);
  q.bindValue(":v2", versionName);
  q.bindValue(":p", prefixName);
  if (!q.exec()) return fail(q);
  if (q.numRowsAffected() != 1)
    return Result::failure(QStringLiteral("Unknown prefix '%1' or version '%2'")
                               .arg(prefixName, versionName));
  return Result::success();
}

Result addLauncher(const QString &prefixName, const QString &folder,
                   const QString &name, const QString &exec, const QString &args,
                   const QString &workdir, const QString &description) {
  QSqlQuery d;
  d.prepare("INSERT INTO dir(name, prefix_id) SELECT :dir, id FROM prefix WHERE name=:p "
            "AND NOT EXISTS (SELECT 1 FROM dir WHERE name=:dir2 AND prefix_id="
            "(SELECT id FROM prefix WHERE name=:p2))");
  d.bindValue(":dir", folder);
  d.bindValue(":dir2", folder);
  d.bindValue(":p", prefixName);
  d.bindValue(":p2", prefixName);
  if (!d.exec()) return fail(d);

  QSqlQuery dup;
  dup.prepare("SELECT 1 FROM icon WHERE name=:n AND dir_id=(SELECT id FROM dir WHERE "
              "name=:dir AND prefix_id=(SELECT id FROM prefix WHERE name=:p))");
  dup.bindValue(":n", name);
  dup.bindValue(":dir", folder);
  dup.bindValue(":p", prefixName);
  if (dup.exec() && dup.next())
    return Result::failure(QStringLiteral("Launcher '%1' already exists in %2/%3")
                               .arg(name, prefixName, folder));

  QSqlQuery q;
  q.prepare("INSERT INTO icon(name, exec, cmdargs, wrkdir, desc, useconsole, nice, "
            "dir_id, prefix_id) VALUES(:name, :exec, :args, :wrkdir, :desc, 0, 0, "
            "(SELECT id FROM dir WHERE name=:dir AND prefix_id=(SELECT id FROM prefix "
            "WHERE name=:p)), (SELECT id FROM prefix WHERE name=:p2))");
  q.bindValue(":name", name);
  q.bindValue(":exec", exec);
  q.bindValue(":args", nullable(args));
  q.bindValue(":wrkdir", nullable(workdir));
  q.bindValue(":desc", nullable(description));
  q.bindValue(":dir", folder);
  q.bindValue(":p", prefixName);
  q.bindValue(":p2", prefixName);
  return q.exec() ? Result::success() : fail(q);
}

Result addPrefix(const QString &name, const QString &path, const QString &arch,
                 const QString &versionName) {
  if (prefix(name)) return Result::failure(QStringLiteral("Prefix '%1' already exists").arg(name));
  QSqlQuery q;
  q.prepare("INSERT INTO prefix(name, path, arch, run_string, version_id) "
            "VALUES(:name, :path, :arch, :rs, (SELECT id FROM versions WHERE name=:v))");
  q.bindValue(":name", name);
  q.bindValue(":path", QDir::cleanPath(path));
  q.bindValue(":arch", nullable(arch));
  q.bindValue(":rs", QStringLiteral(RUN_STRING_TEMPLATE_DEFAULT));
  q.bindValue(":v", versionName.isEmpty() ? QStringLiteral("Default") : versionName);
  if (!q.exec()) return fail(q);

  // Same default folders and system launchers Q4Wine's wizard creates
  // (corelib::createPrefixDBStructure).
  struct Sys { const char *exec, *icon, *desc, *name, *args; };
  static const Sys sys[] = {
      {"winecfg.exe", "winecfg", "Configure the general settings for Wine", "winecfg", ""},
      {"wineconsole", "wineconsole", "Wineconsole is similar to wine command wcmd", "wineconsole", "--backend=user cmd"},
      {"uninstaller.exe", "uninstaller", "Uninstall Windows programs under Wine properly", "uninstaller", ""},
      {"regedit.exe", "regedit", "Wine registry editor", "regedit", ""},
      {"explorer.exe", "explorer", "Browse the files in the virtual Wine Drive", "explorer", ""},
      {"taskmgr.exe", "taskmgr", "Wine task manager", "taskmgr", ""},
      {"notepad.exe", "notepad", "Wine notepad text editor", "notepad", ""},
      {"control.exe", "control", "Wine control panel", "control", ""},
  };
  for (const Sys &s : sys) {
    Result r = addLauncher(name, "system", s.name, s.exec, s.args, QString(), s.desc);
    if (!r) return r;
    QSqlQuery icon;
    icon.prepare("UPDATE icon SET icon_path=:i WHERE name=:n AND prefix_id=(SELECT id "
                 "FROM prefix WHERE name=:p)");
    icon.bindValue(":i", s.icon);
    icon.bindValue(":n", s.name);
    icon.bindValue(":p", name);
    icon.exec();
  }
  QSqlQuery a;
  a.prepare("INSERT INTO dir(name, prefix_id) SELECT 'autostart', id FROM prefix WHERE name=:p");
  a.bindValue(":p", name);
  a.exec();
  return Result::success();
}

}  // namespace q4w::Database
