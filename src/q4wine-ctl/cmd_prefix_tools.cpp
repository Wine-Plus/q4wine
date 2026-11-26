/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

// q4wine-ctl deps | component | snapshot ...

#include <QDateTime>
#include <QLocale>

#include "backend/componentrepository.h"
#include "backend/dependencies.h"
#include "backend/dllcomponents.h"
#include "backend/downloader.h"
#include "backend/snapshots.h"
#include "ctl.h"

namespace ctl {

namespace {

//! Positional index of the first argument after PREFIX (0 with --path).
int argBase(const Args &a) { return a.has("path") ? 0 : 1; }

bool autoSnapshot(const Args &a, const q4w::WineTarget &t, const QString &why) {
  if (!a.has("snapshot")) return true;
  QString error;
  const auto s = q4w::SnapshotManager().create(t, "auto: before " + why, consoleTask(a.has("quiet")), &error);
  if (!s) {
    err() << "error: snapshot failed: " << error << Qt::endl;
    return false;
  }
  out() << "Snapshot " << s->id << " created" << Qt::endl;
  return true;
}

// ---- deps
int depsList(const Args &a) {
  q4w::WinetricksProvider wt;
  QString why;
  if (!wt.isAvailable(&why)) return fail(why);
  const QString category = a.value("category");
  const QString filter = a.at(0);
  for (const q4w::Dependency &d : wt.catalog()) {
    if (!category.isEmpty() && d.category != category) continue;
    if (!filter.isEmpty() && !d.id.contains(filter, Qt::CaseInsensitive) &&
        !d.title.contains(filter, Qt::CaseInsensitive))
      continue;
    out() << d.category << "\t" << d.id << "\t" << d.title << (d.cached ? "\t[cached]" : "") << Qt::endl;
  }
  return 0;
}

int depsInstalled(const Args &a) {
  QString error;
  auto t = target(a, 0, &error);
  if (!t) return fail(error);
  for (const QString &v : q4w::WinetricksProvider().installed(*t)) out() << v << Qt::endl;
  return 0;
}

int depsInstall(const Args &a) {
  QString error;
  auto t = target(a, 0, &error);
  if (!t) return fail(error);
  const QStringList verbs = a.positional.mid(argBase(a));
  if (verbs.isEmpty()) return fail("usage: q4wine-ctl deps install PREFIX VERB...");
  if (!autoSnapshot(a, *t, "winetricks " + verbs.join(' '))) return 1;
  const q4w::Result r = q4w::WinetricksProvider().install(*t, verbs, consoleTask(a.has("quiet")));
  return r ? 0 : fail(r.error);
}

// ---- component
QString typeArg(const Args &a, int i, QString *error) {
  const QString type = a.at(i);
  if (!q4w::DllComponentType::byId(type)) {
    *error = QStringLiteral("component type must be one of: dxvk, vkd3d");
    return QString();
  }
  return type;
}

int componentAvailable(const Args &a) {
  QString error;
  const QString type = typeArg(a, 0, &error);
  if (type.isEmpty()) return fail(error);
  q4w::ComponentRepository repo;
  if (q4w::Result r = repo.refresh(a.has("offline")); !r) return fail(r.error);
  q4w::DllComponentManager m;
  const QString channel = a.value("channel", "stable");
  for (const q4w::ComponentInfo &c : repo.components(type)) {
    if (channel != "all" && c.channel != channel) continue;
    out() << c.name << "\t" << c.channel << (m.hasVersion(type, c.name) ? "\tdownloaded" : "") << Qt::endl;
  }
  return 0;
}

int componentDownload(const Args &a) {
  const QString name = a.at(0);
  if (name.isEmpty()) return fail("usage: q4wine-ctl component download NAME");
  q4w::ComponentRepository repo;
  if (q4w::Result r = repo.refresh(a.has("offline")); !r) return fail(r.error);
  const auto info = repo.find(name);
  if (!info) return fail(QString("'%1' is not in the components repository").arg(name));
  const q4w::Result r =
      q4w::DllComponentManager().downloadVersion(repo, *info, q4w::Downloader(), consoleTask(a.has("quiet")));
  return r ? 0 : fail(r.error);
}

int componentStatus(const Args &a) {
  QString error;
  auto t = target(a, 0, &error);
  if (!t) return fail(error);
  const auto states = q4w::DllComponentManager::states(t->prefixPath);
  if (states.isEmpty()) out() << "No DLL components enabled (Wine's built-in Direct3D is used)" << Qt::endl;
  for (const auto &s : states)
    out() << s.type << "\t" << s.version << "\t" << s.installed.toLocalTime().toString(Qt::ISODate) << Qt::endl;
  return 0;
}

int componentEnable(const Args &a) {
  QString error;
  auto t = target(a, 0, &error);
  if (!t) return fail(error);
  const int b = argBase(a);
  const QString type = typeArg(a, b, &error);
  if (type.isEmpty()) return fail(error);
  q4w::DllComponentManager m;
  QString version = a.at(b + 1);
  if (version.isEmpty()) {
    const QStringList have = m.installedVersions(type);
    if (have.isEmpty()) return fail("no version downloaded; use: q4wine-ctl component download NAME");
    version = have.first();
  }
  if (!autoSnapshot(a, *t, "enabling " + version)) return 1;
  const q4w::Result r = m.enable(*t, type, version, consoleTask(a.has("quiet")));
  return r ? 0 : fail(r.error);
}

int componentDisable(const Args &a) {
  QString error;
  auto t = target(a, 0, &error);
  if (!t) return fail(error);
  const QString type = typeArg(a, argBase(a), &error);
  if (type.isEmpty()) return fail(error);
  const q4w::Result r = q4w::DllComponentManager().disable(*t, type, consoleTask(a.has("quiet")));
  return r ? 0 : fail(r.error);
}

// ---- snapshot
int snapshotList(const Args &a) {
  QString error;
  auto t = target(a, 0, &error);
  if (!t) return fail(error);
  QLocale locale;
  for (const q4w::Snapshot &s : q4w::SnapshotManager().list(t->prefixPath))
    out() << s.id << "\t" << s.created.toLocalTime().toString("yyyy-MM-dd HH:mm:ss") << "\t"
          << locale.formattedDataSize(s.archiveSize) << "\t" << s.message << Qt::endl;
  return 0;
}

int snapshotCreate(const Args &a) {
  QString error;
  auto t = target(a, 0, &error);
  if (!t) return fail(error);
  const QString message = a.positional.mid(argBase(a)).join(' ');
  const auto s = q4w::SnapshotManager().create(t.value(), message.isEmpty() ? "manual" : message,
                                               consoleTask(a.has("quiet")), &error);
  if (!s) return fail(error);
  out() << s->id << Qt::endl;
  return 0;
}

int snapshotRestore(const Args &a) {
  QString error;
  auto t = target(a, 0, &error);
  if (!t) return fail(error);
  const QString id = a.at(argBase(a));
  if (id.isEmpty()) return fail("usage: q4wine-ctl snapshot restore PREFIX ID");
  const q4w::Result r = q4w::SnapshotManager().restore(*t, id, consoleTask(a.has("quiet")));
  return r ? 0 : fail(r.error);
}

int snapshotDelete(const Args &a) {
  QString error;
  auto t = target(a, 0, &error);
  if (!t) return fail(error);
  const QString id = a.at(argBase(a));
  if (id.isEmpty()) return fail("usage: q4wine-ctl snapshot delete PREFIX ID");
  const q4w::Result r = q4w::SnapshotManager().remove(t->prefixPath, id);
  return r ? 0 : fail(r.error);
}

}  // namespace

void registerPrefixToolCommands() {
  add({"deps", "list", "deps list [FILTER] [--category dlls|fonts|apps|settings|...]",
       "Dependencies available through winetricks", {"category"}, depsList});
  add({"deps", "installed", "deps installed PREFIX", "Verbs recorded in the prefix's winetricks.log",
       {}, depsInstalled});
  add({"deps", "install", "deps install PREFIX VERB... [--snapshot] [--quiet]",
       "Install winetricks verbs unattended (optionally snapshot first)", {}, depsInstall});

  add({"component", "available", "component available dxvk|vkd3d [--channel stable|all]",
       "DXVK / VKD3D-Proton versions in the components repository", {"channel"}, componentAvailable});
  add({"component", "download", "component download NAME", "Download a component version",
       {}, componentDownload});
  add({"component", "status", "component status PREFIX", "DLL components enabled in a prefix",
       {}, componentStatus});
  add({"component", "enable", "component enable PREFIX dxvk|vkd3d [VERSION] [--snapshot]",
       "Install DLLs into the prefix and set native overrides (default: newest downloaded)",
       {}, componentEnable});
  add({"component", "disable", "component disable PREFIX dxvk|vkd3d",
       "Restore the original DLLs and remove the overrides", {}, componentDisable});

  add({"snapshot", "list", "snapshot list PREFIX", "Snapshots of a prefix, newest first", {}, snapshotList});
  add({"snapshot", "create", "snapshot create PREFIX [MESSAGE...]", "Snapshot the whole prefix",
       {}, snapshotCreate});
  add({"snapshot", "restore", "snapshot restore PREFIX ID",
       "Replace the prefix with a snapshot (atomic swap)", {}, snapshotRestore});
  add({"snapshot", "delete", "snapshot delete PREFIX ID", "Delete a snapshot", {}, snapshotDelete});
}

}  // namespace ctl
