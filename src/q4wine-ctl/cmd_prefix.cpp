/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

// q4wine-ctl prefix ...: list / create / set-runner / kill / winver

#include <QDir>
#include <QFileInfo>

#include "backend/database.h"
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
  if (q4w::Result r = q4w::Database::ensureOpen(); !r) return fail(r.error);
  if (q4w::Database::prefix(name)) return fail(QString("Prefix '%1' already exists").arg(name));

  const QString dir = QDir(a.value("dir", QDir::homePath() + "/wine/" + name)).absolutePath();
  if (QFileInfo::exists(dir + "/system.reg"))
    return fail(QString("%1 already contains a Wine prefix (import it in Q4Wine instead)").arg(dir));
  const QString arch = a.value("arch", "win64");
  if (arch != "win64" && arch != "win32") return fail("--arch must be win64 or win32");

  q4w::RunnerManager rm;
  const QString runnerName = a.value("runner", "system");
  auto runner = rm.findInstalled(runnerName);
  if (!runner) return fail(QString("Unknown runner '%1'").arg(runnerName));

  // Make sure the runner exists as a Q4Wine version; "system" maps to Default.
  QString version = "Default";
  if (runner->kind != q4w::WineRunner::Kind::System) {
    QString error;
    if (q4w::Database::registerRunner(*runner, &error) < 0) return fail(error);
    version = runner->name;
  }

  q4w::WineTarget t{dir, arch, *runner, {}};
  err() << "Creating " << arch << " prefix in " << dir << " with " << runner->name << Qt::endl;
  const q4w::CommandResult boot = q4w::WineTool::wineboot(t, false, consoleTask(!a.has("verbose")));
  if (!boot.ok() || !QFileInfo::exists(dir + "/system.reg"))
    return fail("wineboot failed (" + boot.describe() + "):\n" + boot.output.right(2000));

  if (q4w::Result r = q4w::Database::addPrefix(name, dir, arch, version); !r) return fail(r.error);
  out() << "Created prefix '" << name << "' at " << dir << Qt::endl;
  return 0;
}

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

}  // namespace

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
}

}  // namespace ctl
