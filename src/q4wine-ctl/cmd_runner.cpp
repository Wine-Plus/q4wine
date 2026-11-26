/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

// q4wine-ctl runner ...: list / available / install / remove / register

#include <QDateTime>

#include "backend/componentrepository.h"
#include "backend/database.h"
#include "backend/downloader.h"
#include "backend/runner.h"
#include "ctl.h"

namespace ctl {

namespace {

int runnerList(const Args &a) {
  q4w::RunnerManager rm;
  const bool withDb = q4w::Database::ensureOpen().ok;
  for (const q4w::WineRunner &r : rm.installed()) {
    QString version = a.has("versions") ? r.queryVersion() : QString();
    QString registered;
    if (withDb) {
      const QStringList users = q4w::Database::prefixesUsingVersion(r.name);
      if (!users.isEmpty()) registered = " used-by=" + users.join(',');
    }
    out() << r.name << "\t" << r.kindName() << (r.proton ? " proton" : "") << "\t"
          << r.wine << (version.isEmpty() ? "" : "\t" + version) << registered << Qt::endl;
  }
  return 0;
}

int runnerAvailable(const Args &a) {
  q4w::ComponentRepository repo;
  if (q4w::Result r = repo.refresh(a.has("offline")); !r) return fail(r.error);
  q4w::RunnerManager rm;
  const QString filter = a.at(0);
  const QString channel = a.value("channel", "stable");
  int shown = 0;
  const int limit = a.value("limit", "40").toInt();
  for (const q4w::ComponentInfo &c : repo.components("runners", a.value("type"))) {
    if (channel != "all" && c.channel != channel) continue;
    if (!filter.isEmpty() && !c.name.contains(filter, Qt::CaseInsensitive)) continue;
    if (limit > 0 && shown >= limit) {
      out() << "... (more; use --limit 0 to show all)" << Qt::endl;
      break;
    }
    const QString date = c.date > 0
        ? QDateTime::fromSecsSinceEpoch(c.date).date().toString(Qt::ISODate)
        : QString("-");
    out() << c.name << "\t" << c.subCategory << "\t" << c.channel << "\t" << date
          << (rm.isInstalled(c.name) ? "\tinstalled" : "") << Qt::endl;
    ++shown;
  }
  return 0;
}

int runnerInstall(const Args &a) {
  const QString name = a.at(0);
  if (name.isEmpty()) return fail("usage: q4wine-ctl runner install NAME");
  q4w::ComponentRepository repo;
  if (q4w::Result r = repo.refresh(a.has("offline")); !r) return fail(r.error);
  const auto info = repo.find(name);
  if (!info) return fail(QString("'%1' is not in the components repository").arg(name));
  q4w::RunnerManager rm;
  q4w::Downloader dl;
  if (q4w::Result r = rm.install(repo, *info, dl, consoleTask(a.has("quiet"))); !r)
    return fail(r.error);
  if (!a.has("no-register")) {
    if (q4w::Result db = q4w::Database::ensureOpen(); !db) {
      err() << "note: not registered as a Q4Wine version: " << db.error << Qt::endl;
    } else if (auto runner = rm.findInstalled(name)) {
      QString error;
      if (q4w::Database::registerRunner(*runner, &error) < 0) return fail(error);
      out() << "Registered Q4Wine version '" << name << "'" << Qt::endl;
    }
  }
  return 0;
}

int runnerRemove(const Args &a) {
  const QString name = a.at(0);
  if (name.isEmpty()) return fail("usage: q4wine-ctl runner remove NAME");
  q4w::RunnerManager rm;
  if (!rm.isInstalled(name)) return fail(QString("'%1' is not a managed runner").arg(name));
  if (q4w::Database::ensureOpen().ok) {
    if (q4w::Result r = q4w::Database::unregisterRunner(name); !r) return fail(r.error);
  }
  if (q4w::Result r = rm.remove(name); !r) return fail(r.error);
  out() << "Removed " << name << Qt::endl;
  return 0;
}

int runnerRegister(const Args &a) {
  const QString name = a.at(0);
  if (name.isEmpty()) return fail("usage: q4wine-ctl runner register NAME");
  if (q4w::Result r = q4w::Database::ensureOpen(); !r) return fail(r.error);
  q4w::RunnerManager rm;
  auto runner = rm.findInstalled(name);
  if (!runner) return fail(QString("Unknown runner '%1'").arg(name));
  QString error;
  const int id = q4w::Database::registerRunner(*runner, &error);
  if (id < 0) return fail(error);
  out() << "Registered Q4Wine version '" << name << "' (id " << id << ")" << Qt::endl;
  return 0;
}

}  // namespace

void registerRunnerCommands() {
  add({"runner", "list", "runner list [--versions]",
       "Installed runners (managed + system Wine)", {}, runnerList});
  add({"runner", "available",
       "runner available [FILTER] [--type wine|proton] [--channel stable|rc|unstable|all] "
       "[--limit N] [--offline]",
       "Runners in the components repository", {"type", "channel", "limit"}, runnerAvailable});
  add({"runner", "install", "runner install NAME [--no-register] [--offline] [--quiet]",
       "Download, verify and install a runner, then register it as a Q4Wine version",
       {}, runnerInstall});
  add({"runner", "remove", "runner remove NAME",
       "Remove a managed runner (refused while a prefix uses it)", {}, runnerRemove});
  add({"runner", "register", "runner register NAME",
       "Register an installed runner as a Q4Wine version", {}, runnerRegister});
}

}  // namespace ctl
