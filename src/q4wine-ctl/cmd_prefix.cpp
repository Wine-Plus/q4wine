/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

// q4wine-ctl prefix ...: list / create / set-runner / kill / winver

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>

#include "backend/database.h"
#include "backend/prefixtransfer.h"
#include "backend/recipes.h"
#include "backend/runner.h"
#include "backend/winetool.h"
#include "ctl.h"

namespace ctl {

namespace {

int prefixList(const Args &) {
  if (q4w::Result r = q4w::Database::ensureOpen(); !r) return fail(r.error);
  for (const q4w::PrefixRecord &p : q4w::Database::prefixes()) {
    out() << p.name << "\t" << p.path << "\t" << (p.arch.isEmpty() ? "-" : p.arch) << "\t"
          << (p.versionName.isEmpty() ? p.runner.name : p.versionName) << Qt::endl;
  }
  return 0;
}

int prefixCreate(const Args &a) {
  const QString name = a.at(0);
  if (name.isEmpty()) return fail("usage: q4wine-ctl prefix create NAME [--dir DIR] "
                                  "[--arch win64|win32] [--runner NAME]");
  QString error;
  if (!createPrefix(name, a.value("dir"), a.value("arch", "win64"), a.value("runner", "system"),
                    !a.has("verbose"), &error))
    return fail(error);
  out() << "Created prefix '" << name << "'" << Qt::endl;
  return 0;
}

}  // namespace

std::optional<q4w::WineTarget> createPrefix(const QString &name, const QString &dirIn,
                                            const QString &arch, const QString &runnerName,
                                            bool quiet, QString *error) {
  auto failed = [&](const QString &m) -> std::optional<q4w::WineTarget> {
    *error = m;
    return std::nullopt;
  };
  if (q4w::Result r = q4w::Database::ensureOpen(); !r) return failed(r.error);
  if (q4w::Database::prefix(name)) return failed(QString("Prefix '%1' already exists").arg(name));
  const QString dir = QDir(dirIn.isEmpty() ? QDir::homePath() + "/wine/" + name : dirIn).absolutePath();
  if (QFileInfo::exists(dir + "/system.reg"))
    return failed(QString("%1 already contains a Wine prefix (import it in Q4Wine instead)").arg(dir));
  if (arch != "win64" && arch != "win32") return failed("arch must be win64 or win32");

  q4w::RunnerManager rm;
  auto runner = rm.findInstalled(runnerName.isEmpty() ? QStringLiteral("system") : runnerName);
  if (!runner) return failed(QString("Unknown runner '%1'").arg(runnerName));

  // Make sure the runner exists as a Q4Wine version; "system" maps to Default.
  QString version = "Default";
  if (runner->kind != q4w::WineRunner::Kind::System) {
    if (q4w::Database::registerRunner(*runner, error) < 0) return std::nullopt;
    version = runner->name;
  }

  q4w::WineTarget t{dir, arch, *runner, {}};
  err() << "Creating " << arch << " prefix in " << dir << " with " << runner->name << Qt::endl;
  const q4w::CommandResult boot = q4w::WineTool::wineboot(t, false, consoleTask(quiet));
  if (!boot.ok() || !QFileInfo::exists(dir + "/system.reg"))
    return failed("wineboot failed (" + boot.describe() + "):\n" + boot.output.right(2000));
  if (q4w::Result r = q4w::Database::addPrefix(name, dir, arch, version); !r) return failed(r.error);
  return t;
}

namespace {

int prefixSetRunner(const Args &a) {
  const QString prefix = a.at(0), runnerName = a.at(1);
  if (prefix.isEmpty() || runnerName.isEmpty())
    return fail("usage: q4wine-ctl prefix set-runner PREFIX RUNNER|Default");
  if (q4w::Result r = q4w::Database::ensureOpen(); !r) return fail(r.error);
  QString version = runnerName;
  q4w::RunnerManager rm;
  auto runner = rm.findInstalled(runnerName);
  if (runner && runner->kind != q4w::WineRunner::Kind::System) {
    QString error;
    if (q4w::Database::registerRunner(*runner, &error) < 0) return fail(error);
  } else if (runnerName == "system") {
    version = "Default";
  }
  auto before = q4w::Database::prefix(prefix);
  if (!before) return fail(QString("Unknown prefix '%1'").arg(prefix));
  if (q4w::Result r = q4w::Database::setPrefixVersion(prefix, version); !r) return fail(r.error);

  // Like Bottles: stop the old wineserver and let the new build update the prefix.
  if (!a.has("no-update")) {
    q4w::WineTarget old{before->path, before->arch, before->runner, {}};
    if (old.runner.isValid()) q4w::WineTool::killPrefix(old);
    QString error;
    auto t = target(a, 0, &error);
    if (!t) return fail(error);
    err() << "Updating prefix with " << t->runner.name << " (wineboot -u)" << Qt::endl;
    const q4w::CommandResult r = q4w::WineTool::wineboot(*t, true);
    if (!r.ok()) err() << "warning: wineboot -u: " << r.describe() << Qt::endl;
  }
  out() << "Prefix '" << prefix << "' now uses " << version << Qt::endl;
  return 0;
}

int prefixKill(const Args &a) {
  QString error;
  auto t = target(a, 0, &error);
  if (!t) return fail(error);
  const q4w::CommandResult r = q4w::WineTool::killPrefix(*t);
  return r.ok() ? 0 : fail(r.describe());
}

int prefixWinver(const Args &a) {
  QString error;
  auto t = target(a, 0, &error);
  if (!t) return fail(error);
  const QString version = a.has("path") ? a.at(0) : a.at(1);
  if (version.isEmpty()) {
    out() << q4w::WineTool::queryRegistry(*t, "HKLM\\Software\\Microsoft\\Windows NT\\CurrentVersion",
                                          "ProductName")
          << Qt::endl;
    return 0;
  }
  const q4w::CommandResult r = q4w::WineTool::setWindowsVersion(*t, version);
  return r.ok() ? 0 : fail("winecfg -v " + version + ": " + r.describe());
}

int prefixLauncher(const Args &a) {
  const QString prefixName = a.at(0), name = a.at(1), exe = a.at(2);
  if (prefixName.isEmpty() || name.isEmpty() || exe.isEmpty())
    return fail("usage: q4wine-ctl prefix launcher PREFIX NAME EXE [--folder F] [--args A] [--description D]");
  if (q4w::Result r = q4w::Database::ensureOpen(); !r) return fail(r.error);
  const auto rec = q4w::Database::prefix(prefixName);
  if (!rec) return fail(QString("unknown prefix '%1'").arg(prefixName));
  // EXE is a Windows path (C:\...) inside the prefix or a Unix path.
  const bool windowsPath = exe.size() > 2 && exe[1] == ':';
  const QString unixPath = windowsPath ? q4w::Recipes::toUnixPath(rec->path, exe) : exe;
  const QFileInfo fi(unixPath);
  if (unixPath.isEmpty() || !fi.isFile()) return fail(QString("%1 does not exist").arg(exe));
  const QString folder = a.value("folder", "Programs");
  if (q4w::Result r = q4w::Database::addLauncher(prefixName, folder, name, fi.absoluteFilePath(),
                                                 a.value("args"), fi.absolutePath(),
                                                 a.value("description"));
      !r)
    return fail(r.error);
  out() << "Added launcher " << prefixName << "/" << folder << "/" << name << " -> "
        << fi.absoluteFilePath() << Qt::endl;
  return 0;
}

}  // namespace

int prefixExport(const Args &a) {
  const QString name = a.at(0), file = a.at(1);
  if (name.isEmpty() || file.isEmpty()) return fail("usage: q4wine-ctl prefix export PREFIX FILE.tar.zst");
  if (q4w::Result db = q4w::Database::ensureOpen(); !db) return fail(db.error);
  QString archive = QFileInfo(file).absoluteFilePath();
  if (!archive.endsWith(".tar.zst")) archive += ".tar.zst";
  if (QFileInfo::exists(archive) && !a.has("force"))
    return fail(archive + " exists (use --force to overwrite)");
  QString error;
  auto plan = q4w::PrefixTransfer::planExport(name, &error);
  if (!plan) return fail(error);
  plan->omitWineFiles = !a.has("full");
  if (q4w::Result r = q4w::PrefixTransfer::writeExport(*plan, archive, consoleTask(a.has("quiet"))); !r)
    return fail(r.error);
  out() << "Exported " << name << " with " << plan->manifest.value("launchers").toArray().size()
        << " launcher(s) to " << archive << " (" << QFileInfo(archive).size() / (1024 * 1024)
        << " MiB)" << Qt::endl;
  return 0;
}

int prefixImport(const Args &a) {
  const QString file = a.at(0);
  if (file.isEmpty()) return fail("usage: q4wine-ctl prefix import FILE [--name NAME] [--dir DIR] [--runner VERSION]");
  if (q4w::Result db = q4w::Database::ensureOpen(); !db) return fail(db.error);
  QString error;
  const auto manifest = q4w::PrefixTransfer::readManifest(file, &error);
  if (!manifest) return fail(error);
  const QString name = a.value("name", manifest->value("name").toString());
  if (name.isEmpty()) return fail("the archive has no prefix name; use --name");
  if (q4w::Database::prefix(name)) return fail(QString("Prefix '%1' already exists; use --name").arg(name));
  const QString dir = a.value("dir", q4w::PrefixTransfer::defaultImportDir(name));
  QString version = a.value("runner");
  if (version.isEmpty()) {
    version = q4w::PrefixTransfer::suggestedVersion(*manifest);
    const QString wanted = manifest->value("runner").toString();
    if (version != wanted)
      err() << "note: Wine version '" << wanted << "' is not installed here, using Default "
            << "(install it with: q4wine-ctl runner install " << wanted << ")" << Qt::endl;
  }
  const q4w::WineRunner runner =
      q4w::Database::versionRunner(version, manifest->value("arch").toString()).value_or(q4w::WineRunner());
  const auto unpacked = q4w::PrefixTransfer::unpackImport(file, *manifest, name, dir, runner,
                                                          consoleTask(a.has("quiet")), &error);
  if (!unpacked) return fail(error);
  for (const QString &n : unpacked->notes) out() << "  " << n << Qt::endl;
  if (q4w::Result r = q4w::PrefixTransfer::registerImport(*manifest, name, *unpacked, version); !r)
    return fail(r.error + " (the files are in " + unpacked->prefixPath + ")");
  out() << "Imported " << name << " into " << unpacked->prefixPath << " using " << version << Qt::endl;
  return 0;
}

void registerPrefixCommands() {
  add({"prefix", "list", "prefix list", "Prefixes known to Q4Wine", {}, prefixList});
  add({"prefix", "create",
       "prefix create NAME [--dir DIR] [--arch win64|win32] [--runner NAME] [--verbose]",
       "Create a prefix with wineboot and register it in Q4Wine", {"dir", "arch", "runner"},
       prefixCreate});
  add({"prefix", "set-runner", "prefix set-runner PREFIX RUNNER|Default [--no-update]",
       "Switch a prefix to another runner and run wineboot -u", {}, prefixSetRunner});
  add({"prefix", "kill", "prefix kill PREFIX | --path DIR",
       "Stop all Wine processes of a prefix", {"path", "runner"}, prefixKill});
  add({"prefix", "winver", "prefix winver PREFIX [win10|win7|winxp|...]",
       "Show or set the Windows version", {"path", "runner"}, prefixWinver});
  add({"prefix", "launcher",
       "prefix launcher PREFIX NAME EXE [--folder F] [--args A] [--description D]",
       "Add a program launcher (EXE as C:\\... or Unix path) to a prefix folder",
       {"folder", "args", "description"}, prefixLauncher});
  add({"prefix", "export", "prefix export PREFIX FILE.tar.zst [--full] [--force] [--quiet]",
       "Pack a prefix with its launchers and settings into one archive (stops its programs). "
       "Wine's own DLLs are left out and re-created on import; --full keeps them",
       {}, prefixExport});
  add({"prefix", "import", "prefix import FILE [--name NAME] [--dir DIR] [--runner VERSION] [--quiet]",
       "Unpack an exported prefix, adapt it to this user and register it with its launchers",
       {"name", "dir", "runner"}, prefixImport});
}

}  // namespace ctl
