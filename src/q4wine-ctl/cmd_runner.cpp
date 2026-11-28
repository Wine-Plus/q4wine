/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

// q4wine-ctl runner ...: list / available / install / remove / register
// q4wine-ctl repo ...: list / add / remove (extra component repositories)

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
  for (const QString &w : repo.warnings()) err() << "warning: " << w << Qt::endl;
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
  QString name = a.at(0);
  if (name.isEmpty()) return fail("usage: q4wine-ctl runner install NAME|wine-plus");
  q4w::ComponentRepository repo;
  if (q4w::Result r = repo.refresh(a.has("offline")); !r) return fail(r.error);
  // "wine-plus" stands for the newest stable Wine-Plus build
  const auto info = name == "wine-plus" ? repo.recommendedRunner() : repo.find(name);
  if (!info) return fail(QString("'%1' is not in the components repository").arg(name));
  name = info->name;
  q4w::RunnerManager rm;
  q4w::Downloader dl;
  if (rm.isInstalled(name)) {
    out() << name << " is already installed" << Qt::endl;
  } else if (q4w::Result r = rm.install(repo, *info, dl, consoleTask(a.has("quiet"))); !r) {
    return fail(r.error);
  }
  if (!a.has("no-register")) {
    if (q4w::Result db = q4w::Database::ensureOpen(); !db) {
      err() << "note: not registered as a Q4Wine version: " << db.error << Qt::endl;
    } else if (auto runner = rm.findInstalled(name)) {
      QString error;
      if (q4w::Database::registerRunner(*runner, &error) < 0) return fail(error);
      out() << "Registered Q4Wine version '" << name << "'" << Qt::endl;
      if (a.has("default")) {
        // The Default version is what new prefixes and the Default prefix use
        q4w::WineRunner def = *runner;
        def.name = QStringLiteral("Default");
        if (q4w::Database::registerRunner(def, &error) < 0) return fail(error);
        out() << "Default Wine is now " << name << Qt::endl;
      }
    }
  }
  return 0;
}

int runnerUpdate(const Args &a) {
  q4w::ComponentRepository repo;
  if (q4w::Result r = repo.refresh(a.has("offline")); !r) return fail(r.error);
  q4w::RunnerManager rm;
  QStringList names;
  if (!a.at(0).isEmpty()) {
    names << a.at(0);
  } else {
    for (const q4w::WineRunner &r : rm.installed())
      if (r.kind == q4w::WineRunner::Kind::Managed) names << r.name;
  }
  const bool apply = !a.at(0).isEmpty() || a.has("all");
  int updated = 0;
  for (const QString &name : names) {
    QString error;
    const auto state = rm.updateState(repo, name, &error);
    const char *text = state == q4w::RunnerManager::UpdateState::UpToDate   ? "up to date"
                       : state == q4w::RunnerManager::UpdateState::Available ? "update available"
                       : state == q4w::RunnerManager::UpdateState::Unknown
                           ? "installed build unknown (can be reinstalled)"
                           : "not in the repositories";
    if (!apply) {
      out() << name << "\t" << text << Qt::endl;
      continue;
    }
    // Updating one runner by name also reinstalls an unknown build; --all only updates
    const bool go = state == q4w::RunnerManager::UpdateState::Available ||
                    (state == q4w::RunnerManager::UpdateState::Unknown && !a.at(0).isEmpty());
    if (!go) {
      out() << name << ": " << text << Qt::endl;
      if (state == q4w::RunnerManager::UpdateState::NotListed && !a.at(0).isEmpty()) return fail("cannot update " + name);
      continue;
    }
    q4w::Downloader dl;
    if (q4w::Result r = rm.update(repo, *repo.find(name), dl, consoleTask(a.has("quiet"))); !r)
      return fail(r.error);
    ++updated;
    out() << "Updated " << name << Qt::endl;
  }
  if (!apply && !names.isEmpty()) out() << "Run 'q4wine-ctl runner update NAME' or '--all' to update." << Qt::endl;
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

int repoList(const Args &) {
  for (const QUrl &u : q4w::ComponentRepository::defaultSources())
    out() << "builtin\t" << u.toString() << Qt::endl;
  const QList<QUrl> configured = q4w::ComponentRepository::configuredExtraSources();
  for (const QUrl &u : q4w::ComponentRepository::extraSources()) {
    const char *kind = configured.contains(u)                           ? "extra"
                       : u == q4w::ComponentRepository::winePlusSource() ? "builtin"
                                                                         : "env";
    out() << kind << "\t" << u.toString() << Qt::endl;
  }
  return 0;
}

int repoAdd(const Args &a) {
  if (a.at(0).isEmpty()) return fail("usage: q4wine-ctl repo add URL");
  const QUrl url = QUrl::fromUserInput(a.at(0));
  if (q4w::Result r = q4w::ComponentRepository::addExtraSource(url); !r) return fail(r.error);
  // Check that it can be read, but keep it configured either way.
  q4w::ComponentRepository repo(QList<QUrl>{}, QString(), {url});
  if (q4w::Result r = repo.refresh(); !r) {
    err() << "warning: added, but cannot read it yet: " << r.error << Qt::endl;
    return 0;
  }
  out() << "Added " << url.toString() << " (" << repo.components("runners").size()
        << " runner(s), " << (repo.components("dxvk").size() + repo.components("vkd3d").size())
        << " DXVK/VKD3D build(s))" << Qt::endl;
  return 0;
}

int repoRemove(const Args &a) {
  if (a.at(0).isEmpty()) return fail("usage: q4wine-ctl repo remove URL");
  if (q4w::Result r = q4w::ComponentRepository::removeExtraSource(QUrl::fromUserInput(a.at(0))); !r)
    return fail(r.error);
  out() << "Removed " << a.at(0) << Qt::endl;
  return 0;
}

void registerRunnerCommands() {
  add({"runner", "list", "runner list [--versions]",
       "Installed runners (managed + system Wine)", {}, runnerList});
  add({"runner", "available",
       "runner available [FILTER] [--type wine|proton] [--channel stable|rc|unstable|all] "
       "[--limit N] [--offline]",
       "Runners in the components repository", {"type", "channel", "limit"}, runnerAvailable});
  add({"runner", "install", "runner install NAME|wine-plus [--default] [--no-register] [--offline] [--quiet]",
       "Download, verify and install a runner, then register it as a Q4Wine version. "
       "'wine-plus' installs the newest stable Wine-Plus; --default also makes it the Default Wine",
       {}, runnerInstall});
  add({"runner", "update", "runner update [NAME | --all] [--offline] [--quiet]",
       "Check installed runners for rebuilt versions in the repositories; with NAME or --all, "
       "replace them in place (prefixes keep working)", {}, runnerUpdate});
  add({"runner", "remove", "runner remove NAME",
       "Remove a managed runner (refused while a prefix uses it)", {}, runnerRemove});
  add({"runner", "register", "runner register NAME",
       "Register an installed runner as a Q4Wine version", {}, runnerRegister});
  add({"repo", "list", "repo list",
       "Component repositories (built-in, extra, Q4WINE_EXTRA_REPOS)", {}, repoList});
  add({"repo", "add", "repo add URL",
       "Add a Bottles-format repository, e.g. your own Wine builds", {}, repoAdd});
  add({"repo", "remove", "repo remove URL", "Remove an extra repository", {}, repoRemove});
}

}  // namespace ctl
