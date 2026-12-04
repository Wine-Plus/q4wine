/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "backend/prefixtransfer.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QStandardPaths>
#include <QScopeGuard>
#include <QUuid>

#include <pwd.h>
#include <unistd.h>

#include "backend/archive.h"
#include "backend/database.h"
#include "backend/paths.h"
#include "backend/winetool.h"

namespace q4w::PrefixTransfer {

namespace {

// icon columns that belong to the database rows, not to the launcher
const QSet<QString> kRowColumns{"id", "dir_id", "prefix_id"};

//! The profile name Wine uses: $USER, else the account name (ntdll/unix/loader.c)
QString currentUser() {
  const QString user = qEnvironmentVariable("USER");
  if (!user.isEmpty()) return user.section('/', -1).section('\\', -1);
  if (const struct passwd *pw = getpwuid(getuid()); pw && pw->pw_name && *pw->pw_name)
    return QString::fromLocal8Bit(pw->pw_name);
  return QStringLiteral("wine");
}

//! The Windows profile folder name in drive_c/users.
QString profileUser(const QString &prefixPath) {
  const QDir users(prefixPath + "/drive_c/users");
  if (users.exists(currentUser())) return currentUser();
  for (const QString &d : users.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
    if (d != "Public" && d != "Default") return d;
  return QString();
}

//! A path below oldBase moved below newBase; others unchanged.
QString rebase(const QString &s, const QString &oldBase, const QString &newBase) {
  if (oldBase.isEmpty() || oldBase == newBase) return s;
  if (s == oldBase || s.startsWith(oldBase + "/")) return newBase + s.mid(oldBase.size());
  return s;
}

struct Relocation {
  QString oldPrefix, newPrefix, oldHome, newHome;
  QString apply(const QString &s) const {
    const QString moved = rebase(s, oldPrefix, newPrefix);
    return moved != s ? moved : rebase(s, oldHome, newHome);
  }
};

//! "/home/trax" as Wine writes it in .reg files: \\home\\trax
QString regPath(const QString &unixPath) {
  QString p = unixPath;
  return p.replace('/', QStringLiteral("\\\\"));
}

int replaceAll(QString &text, const QString &from, const QString &to) {
  if (from.isEmpty() || from == to) return 0;
  const int n = text.count(from);
  if (n) text.replace(from, to);
  return n;
}

void fixRegistry(const QString &prefix, const QString &oldUser, const QString &newUser,
                 const Relocation &rel, QStringList *notes) {
  for (const char *file : {"system.reg", "user.reg", "userdef.reg"}) {
    QFile f(prefix + "/" + file);
    if (!f.open(QIODevice::ReadOnly)) continue;
    QString text = QString::fromUtf8(f.readAll());
    f.close();
    int changes = 0;
    if (!oldUser.isEmpty() && !newUser.isEmpty() && oldUser != newUser) {
      // C:\\users\\old\\... and C:\\users\\old"
      QRegularExpression re(QStringLiteral(R"((\\\\users\\\\)%1(?=\\\\|"))")
                                .arg(QRegularExpression::escape(oldUser)),
                            QRegularExpression::CaseInsensitiveOption);
      changes += text.count(re);
      text.replace(re, QStringLiteral("\\1") + newUser);
      changes += replaceAll(text, "\"USERNAME\"=\"" + oldUser + "\"", "\"USERNAME\"=\"" + newUser + "\"");
    }
    // Unix paths through Z:, the prefix before the home folder that contains it
    for (const auto &[from, to] : {qMakePair(rel.oldPrefix, rel.newPrefix),
                                   qMakePair(rel.oldHome, rel.newHome)}) {
      if (from == to) continue;
      for (const QString &end : {QStringLiteral("\\\\"), QStringLiteral("\"")})
        changes += replaceAll(text, "Z:" + regPath(from) + end, "Z:" + regPath(to) + end);
    }
    if (!changes) continue;
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      f.write(text.toUtf8());
      *notes << QStringLiteral("%1: updated %2 path(s) for this user and home folder").arg(file).arg(changes);
    }
  }
}

void fixLinks(const QString &prefix, const QString &user, const Relocation &rel, QStringList *notes) {
  QStringList dirs{prefix + "/dosdevices"};
  if (!user.isEmpty()) dirs << prefix + "/drive_c/users/" + user;
  for (const QString &dir : dirs) {
    QDirIterator it(dir, QDir::AllEntries | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot);
    while (it.hasNext()) {
      const QFileInfo fi(it.next());
      if (!fi.isSymLink()) continue;
      // readlink, not the resolved target: relative links like c: -> ../drive_c stay
      QByteArray buf(4096, 0);
      const QByteArray path = QFile::encodeName(fi.filePath());
      const ssize_t n = ::readlink(path.constData(), buf.data(), size_t(buf.size() - 1));
      if (n <= 0) continue;
      const QString link = QFile::decodeName(buf.left(int(n)));
      const QString moved = link.startsWith('/') ? rel.apply(link) : link;
      if (moved != link) {
        QFile::remove(fi.filePath());
        QFile::link(moved, fi.filePath());
        *notes << QStringLiteral("%1 -> %2 (was %3)").arg(fi.fileName(), moved, link);
      }
      // Drives that point to media or devices of the other machine
      if (dir.endsWith("/dosdevices") && fi.fileName() != "c:" && fi.fileName() != "z:" &&
          !QFileInfo::exists(moved.startsWith('/') ? moved : fi.absolutePath() + "/" + moved)) {
        QFile::remove(fi.filePath());
        *notes << QStringLiteral("dropped drive %1 (%2 does not exist here)").arg(fi.fileName(), moved);
      }
    }
  }
}

}  // namespace

QStringList wineBuiltinFiles(const QString &prefixPath, qint64 *totalSize) {
  // winebuild puts this at offset 0x40 of every builtin module (see
  // dlls/ntdll/loader.c: builtin_signature); "Wine placeholder DLL" stubs are
  // tiny and left alone.
  static const QByteArray signature("Wine builtin DLL");
  // Only where a prefix update (wineboot -u) puts them back. Mono's files and
  // the .NET framework stubs come from the Mono installer, which a missing
  // file would make Wine download and run again.
  auto restored = [](const QString &rel) {
    static const QStringList dirs{"drive_c/windows/system32/", "drive_c/windows/syswow64/",
                                  "drive_c/windows/winsxs/", "drive_c/windows/command/",
                                  "drive_c/windows/twain_32/", "drive_c/windows/twain_64/"};
    const QString lower = rel.toLower();
    if (lower.count('/') == 2 && lower.startsWith("drive_c/windows/")) return true;  // e.g. explorer.exe
    for (const QString &d : dirs)
      if (lower.startsWith(d)) return !lower.contains("/gecko/");
    return false;
  };
  QStringList out;
  qint64 total = 0;
  const QDir root(prefixPath);
  QDirIterator it(prefixPath + "/drive_c/windows", QDir::Files | QDir::Hidden | QDir::System,
                  QDirIterator::Subdirectories);
  while (it.hasNext()) {
    const QFileInfo fi(it.next());
    if (fi.isSymLink() || fi.size() < 0x50) continue;
    QFile f(fi.filePath());
    if (!f.open(QIODevice::ReadOnly)) continue;
    const QByteArray head = f.read(0x50);
    const QString rel = root.relativeFilePath(fi.filePath());
    if (head.size() == 0x50 && head.startsWith("MZ") && head.mid(0x40, signature.size()) == signature &&
        restored(rel)) {
      out << rel;
      total += fi.size();
    }
  }
  if (totalSize) *totalSize = total;
  return out;
}

std::optional<ExportPlan> planExport(const QString &prefixName, QString *error) {
  auto fail = [&](const QString &m) -> std::optional<ExportPlan> {
    if (error) *error = m;
    return std::nullopt;
  };
  const auto rec = Database::prefix(prefixName);
  if (!rec) return fail(QStringLiteral("Unknown prefix '%1'").arg(prefixName));
  if (!QFileInfo::exists(rec->path + "/system.reg"))
    return fail(QStringLiteral("%1 is not a Wine prefix (not created yet?)").arg(rec->path));

  ExportPlan plan;
  plan.prefixPath = QDir(rec->path).absolutePath();
  plan.runner = rec->runner;

  QJsonObject settings;
  QSqlQuery p;
  p.prepare("SELECT mountpoint_windrive, cdrom_mount, run_string FROM prefix WHERE id=:id");
  p.bindValue(":id", rec->id);
  if (p.exec() && p.next()) {
    const QSqlRecord r = p.record();
    for (int i = 0; i < r.count(); ++i)
      if (!p.value(i).isNull()) settings[r.fieldName(i)] = p.value(i).toString();
  }
  // The prefix's options (PrefixOptions, JSON). A query of its own: a
  // database the GUI has not opened since there are options has no such
  // column, and that must not cost the export the other settings.
  QSqlQuery po;
  po.prepare("SELECT options FROM prefix WHERE id=:id");
  po.bindValue(":id", rec->id);
  if (po.exec() && po.next() && !po.value(0).toString().isEmpty())
    settings["options"] = po.value(0).toString();

  QJsonArray folders;
  QSqlQuery d;
  d.prepare("SELECT name FROM dir WHERE prefix_id=:id ORDER BY id");
  d.bindValue(":id", rec->id);
  if (d.exec())
    while (d.next()) folders << d.value(0).toString();

  QJsonArray launchers;
  QSqlQuery q;
  q.prepare("SELECT i.*, d.name AS q4w_folder FROM icon i LEFT JOIN dir d ON d.id = i.dir_id "
            "WHERE i.prefix_id=:id ORDER BY i.id");
  q.bindValue(":id", rec->id);
  if (!q.exec()) return fail(q.lastError().text());
  while (q.next()) {
    const QSqlRecord r = q.record();
    QJsonObject fields;
    for (int i = 0; i < r.count(); ++i) {
      const QString col = r.fieldName(i);
      if (kRowColumns.contains(col) || col == "q4w_folder" || q.value(i).isNull()) continue;
      fields[col] = q.value(i).toString();
    }
    QJsonObject l{{"folder", q.value("q4w_folder").toString()}, {"fields", fields}};
    // Icons extracted from programs live outside the prefix: take them along
    const QString icon = fields.value("icon_path").toString();
    if (icon.startsWith('/') && QFileInfo(icon).isFile() && !icon.startsWith(plan.prefixPath + "/")) {
      const QString entry = QStringLiteral("icons/%1-%2").arg(launchers.size()).arg(QFileInfo(icon).fileName());
      plan.iconFiles << qMakePair(entry, icon);
      l["iconFile"] = entry;
    }
    launchers << l;
  }

  plan.manifest = QJsonObject{
      {"format", "q4wine-prefix"},
      {"version", kFormatVersion},
      {"created", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
      {"name", rec->name},
      {"arch", rec->arch},
      {"runner", rec->versionName.isEmpty() ? QStringLiteral("Default") : rec->versionName},
      {"wine", rec->runner.isValid() ? QFileInfo(rec->runner.root).fileName() : QString()},
      {"prefixPath", plan.prefixPath},
      {"home", QDir::homePath()},
      {"user", profileUser(plan.prefixPath)},
      {"settings", settings},
      {"folders", folders},
      {"launchers", launchers},
  };
  return plan;
}

Result writeExport(const ExportPlan &plan, const QString &archivePath, const Task &task) {
  if (plan.runner.isValid()) {
    task.say(QStringLiteral("Stopping Wine processes of the prefix..."));
    WineTarget target;
    target.prefixPath = plan.prefixPath;
    target.runner = plan.runner;
    if (WineTool::killPrefix(target).timedOut)
      return Result::failure(QStringLiteral("Could not stop wineserver"));
  }
  QStringList exclude;
  QJsonObject manifest = plan.manifest;
  if (plan.omitWineFiles) {
    qint64 size = 0;
    exclude = wineBuiltinFiles(plan.prefixPath, &size);
    // Without it Wine sees the prefix as out of date and puts its files back
    // on the first start (wineboot in bootstrap mode, see ntdll/unix/env.c)
    exclude << QStringLiteral(".update-timestamp");
    manifest["wineFilesOmitted"] = true;
    task.say(QStringLiteral("Leaving out %1 Wine files (%2 MiB); the import re-creates them")
                 .arg(exclude.size()).arg(size / (1024 * 1024)));
  }
  QList<QPair<QString, QByteArray>> extra;
  extra << qMakePair(QString::fromLatin1(kManifestName),
                     QJsonDocument(manifest).toJson(QJsonDocument::Indented));
  for (const auto &[entry, file] : plan.iconFiles) {
    QFile f(file);
    if (f.open(QIODevice::ReadOnly)) extra << qMakePair(entry, f.readAll());
  }
  task.say(QStringLiteral("Writing %1...").arg(archivePath));
  return Archive::create(plan.prefixPath, archivePath, exclude, task, QStringLiteral("prefix/"), extra);
}

std::optional<QJsonObject> readManifest(const QString &archivePath, QString *error) {
  QString readError;
  const auto data = Archive::readFile(archivePath, kManifestName, 16 * 1024 * 1024, &readError);
  if (!data) {
    // Q4Wine's old export: a plain tar of the prefix folder, nothing else
    const QStringList entries = Archive::list(archivePath);
    if (entries.contains("system.reg") || entries.contains("./system.reg")) {
      QString name = QFileInfo(archivePath).fileName().section('.', 0, 0);
      return QJsonObject{{"format", "q4wine-prefix"}, {"version", 0}, {"legacy", true},
                         {"name", name}, {"runner", "Default"}};
    }
    if (error) *error = QStringLiteral("%1 is not a Q4Wine prefix archive (%2)").arg(archivePath, readError);
    return std::nullopt;
  }
  QJsonParseError pe;
  const QJsonDocument doc = QJsonDocument::fromJson(*data, &pe);
  const QJsonObject m = doc.object();
  if (pe.error != QJsonParseError::NoError || m.value("format").toString() != "q4wine-prefix") {
    if (error) *error = QStringLiteral("%1 has an invalid manifest").arg(archivePath);
    return std::nullopt;
  }
  if (m.value("version").toInt() > kFormatVersion) {
    if (error) *error = QStringLiteral("%1 was made by a newer Q4Wine-Plus; please update").arg(archivePath);
    return std::nullopt;
  }
  return m;
}

QString defaultImportDir(const QString &name) {
  return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/wineprefixes/" + name;
}

std::optional<ImportResult> unpackImport(const QString &archivePath, const QJsonObject &manifest,
                                         const QString &name, const QString &destDir,
                                         const WineRunner &runner, const Task &task,
                                         QString *error) {
  auto fail = [&](const QString &m) -> std::optional<ImportResult> {
    if (error) *error = m;
    return std::nullopt;
  };
  const QString dest = QDir::cleanPath(QDir(destDir).absolutePath());
  if (QFileInfo::exists(dest) && !QDir(dest).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
    return fail(QStringLiteral("%1 already exists and is not empty").arg(dest));
  const QString parent = QFileInfo(dest).absolutePath();
  if (!QDir().mkpath(parent)) return fail(QStringLiteral("Cannot create %1").arg(parent));

  // Unpack next to the destination, so moving the prefix into place is a rename
  const QString staging = parent + "/." + QFileInfo(dest).fileName() + ".q4wine-import-" +
                          QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
  task.say(QStringLiteral("Unpacking %1...").arg(archivePath));
  if (Result r = Archive::extract(archivePath, staging, task); !r) {
    QDir(staging).removeRecursively();
    return fail(r.error);
  }
  auto cleanup = qScopeGuard([&] { QDir(staging).removeRecursively(); });
  // Old Q4Wine exports hold the prefix at the top level
  const QString unpacked = manifest.value("legacy").toBool() ? staging : staging + "/prefix";
  if (!QFileInfo::exists(unpacked + "/system.reg"))
    return fail(QStringLiteral("The archive does not contain a Wine prefix"));
  if (QFileInfo::exists(dest)) QDir().rmdir(dest);
  if (!QDir().rename(unpacked, dest))
    return fail(QStringLiteral("Cannot move the prefix to %1").arg(dest));

  ImportResult out;
  out.prefixPath = dest;
  const QDir icons(staging + "/icons");
  if (icons.exists()) {
    const QString iconDir = Paths::ensure(Paths::configRoot() + "/icons");
    for (const QString &f : icons.entryList(QDir::Files)) {
      const QString target = iconDir + "/" + name + "-" + f;
      QFile::remove(target);
      if (QFile::rename(icons.filePath(f), target)) out.icons["icons/" + f] = target;
    }
  }

  // Adapt the prefix to this machine and user
  task.say(QStringLiteral("Adapting the prefix to this system..."));
  QString oldUser = manifest.value("user").toString();
  QString oldHome = manifest.value("home").toString();
  if (oldUser.isEmpty()) {
    // Old exports don't say: the profile folder and its Desktop link do
    const QDir users(dest + "/drive_c/users");
    for (const QString &d : users.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
      if (d != "Public" && d != "Default") { oldUser = d; break; }
    const QString desktop = QFileInfo(users.filePath(oldUser + "/Desktop")).symLinkTarget();
    if (oldHome.isEmpty() && desktop.endsWith("/Desktop")) oldHome = QFileInfo(desktop).absolutePath();
  }
  const Relocation rel{manifest.value("prefixPath").toString(), dest, oldHome, QDir::homePath()};
  QString user = currentUser();
  const QDir users(dest + "/drive_c/users");
  if (!oldUser.isEmpty() && oldUser != user && users.exists(oldUser)) {
    if (users.exists(user)) {
      out.notes << QStringLiteral("profile %1 kept: %2 already exists").arg(oldUser, user);
      user = oldUser;
    } else if (QDir().rename(users.filePath(oldUser), users.filePath(user))) {
      out.notes << QStringLiteral("profile %1 renamed to %2").arg(oldUser, user);
    } else {
      user = oldUser;
    }
  }
  fixRegistry(dest, oldUser, user, rel, &out.notes);
  fixLinks(dest, user, rel, &out.notes);

  // The export left out Wine's own files: let this Wine put its versions back.
  // Wine only does that by itself when its version changes, so always run it.
  if (manifest.value("wineFilesOmitted").toBool()) {
    if (!runner.isValid()) {
      out.notes << QStringLiteral("Wine's own files are missing: no Wine version to re-create "
                                  "them; run 'wineboot -u' in the prefix before using it");
    } else {
      task.say(QStringLiteral("Re-creating Wine's files with %1...").arg(runner.name));
      QFile::remove(dest + "/.update-timestamp");  // forces the update
      WineTarget target;
      target.prefixPath = dest;
      target.arch = manifest.value("arch").toString();
      target.runner = runner;
      const CommandResult boot = WineTool::wineboot(target, true, task);
      if (!boot.ok() || !QFileInfo::exists(dest + "/drive_c/windows/system32/kernel32.dll"))
        return fail(QStringLiteral("Could not re-create Wine's files in %1: %2")
                        .arg(dest, boot.describe()));
      out.notes << QStringLiteral("Wine's own files re-created by %1").arg(runner.name);
    }
  }
  return out;
}

QString suggestedVersion(const QJsonObject &manifest) {
  const QString v = manifest.value("runner").toString();
  if (v.isEmpty() || v == "Default") return QStringLiteral("Default");
  QSqlQuery q;
  q.prepare("SELECT 1 FROM versions WHERE name=:n");
  q.bindValue(":n", v);
  return q.exec() && q.next() ? v : QStringLiteral("Default");
}

Result registerImport(const QJsonObject &manifest, const QString &name,
                      const ImportResult &unpacked, const QString &versionName) {
  if (Database::prefix(name)) return Result::failure(QStringLiteral("Prefix '%1' already exists").arg(name));
  const Relocation rel{manifest.value("prefixPath").toString(), unpacked.prefixPath,
                       manifest.value("home").toString(), QDir::homePath()};
  QSqlDatabase db = QSqlDatabase::database();
  db.transaction();
  auto fail = [&](const QSqlQuery &q) {
    db.rollback();
    return Result::failure(q.lastError().text());
  };

  const QJsonObject settings = manifest.value("settings").toObject();
  QSqlQuery p;
  p.prepare("INSERT INTO prefix(name, path, arch, run_string, mountpoint_windrive, cdrom_mount, "
            "version_id) VALUES(:name, :path, :arch, :rs, :mp, :cd, "
            "(SELECT id FROM versions WHERE name=:v))");
  p.bindValue(":name", name);
  p.bindValue(":path", unpacked.prefixPath);
  const QString arch = manifest.value("arch").toString();
  p.bindValue(":arch", arch.isEmpty() ? QVariant() : arch);
  auto opt = [&](const char *key) {
    const QJsonValue v = settings.value(key);
    return v.isString() ? QVariant(v.toString()) : QVariant();
  };
  p.bindValue(":rs", opt("run_string"));
  p.bindValue(":mp", opt("mountpoint_windrive"));
  p.bindValue(":cd", opt("cdrom_mount"));
  p.bindValue(":v", versionName.isEmpty() ? QStringLiteral("Default") : versionName);
  if (!p.exec()) return fail(p);
  const QVariant prefixId = p.lastInsertId();

  // The options travel with the prefix. The folders that stay writable are
  // paths on the other machine, and move like those of the launchers do.
  // Not worth failing the import over if the column is not there yet.
  if (settings.value("options").isString()) {
    QJsonObject options =
        QJsonDocument::fromJson(settings.value("options").toString().toUtf8()).object();
    if (options.value("writablePaths").isArray()) {
      QJsonArray paths;
      for (const QJsonValue &path : options.value("writablePaths").toArray())
        paths << rel.apply(path.toString());
      options["writablePaths"] = paths;
    }
    if (!options.isEmpty()) {
      QSqlQuery po;
      po.prepare("UPDATE prefix SET options=:o WHERE id=:id");
      po.bindValue(":o", QString::fromUtf8(QJsonDocument(options).toJson(QJsonDocument::Compact)));
      po.bindValue(":id", prefixId);
      po.exec();
    }
  }

  QMap<QString, QVariant> dirIds;
  auto dirId = [&](const QString &folder) -> QVariant {
    if (dirIds.contains(folder)) return dirIds[folder];
    QSqlQuery d;
    d.prepare("INSERT INTO dir(name, prefix_id) VALUES(:n, :p)");
    d.bindValue(":n", folder);
    d.bindValue(":p", prefixId);
    if (!d.exec()) return QVariant();
    return dirIds[folder] = d.lastInsertId();
  };
  for (const QJsonValue &f : manifest.value("folders").toArray())
    if (!dirId(f.toString()).isValid()) return Result::failure(QStringLiteral("Cannot add folder %1").arg(f.toString()));

  // Only columns this database has (exports from newer versions may have more)
  QSet<QString> columns;
  QSqlQuery info("PRAGMA table_info(icon)");
  while (info.next()) columns.insert(info.value(1).toString());

  for (const QJsonValue &lv : manifest.value("launchers").toArray()) {
    const QJsonObject l = lv.toObject();
    QJsonObject fields = l.value("fields").toObject();
    QStringList cols{"dir_id", "prefix_id"};
    QVariantList values{l.value("folder").toString().isEmpty() ? QVariant() : dirId(l.value("folder").toString()),
                        prefixId};
    const QString iconFile = unpacked.icons.value(l.value("iconFile").toString());
    if (!iconFile.isEmpty()) fields["icon_path"] = iconFile;
    for (auto it = fields.begin(); it != fields.end(); ++it) {
      if (!columns.contains(it.key()) || kRowColumns.contains(it.key())) continue;
      cols << it.key();
      values << rel.apply(it.value().toString());
    }
    QStringList marks;
    for (int i = 0; i < cols.size(); ++i) marks << "?";
    QSqlQuery q;
    q.prepare(QStringLiteral("INSERT INTO icon(%1) VALUES(%2)").arg(cols.join(", "), marks.join(", ")));
    for (const QVariant &v : values) q.addBindValue(v);
    if (!q.exec()) return fail(q);
  }
  db.commit();
  return Result::success();
}

}  // namespace q4w::PrefixTransfer
