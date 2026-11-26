/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "backend/dllcomponents.h"

#include <QCollator>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>
#include <algorithm>

#include "backend/archive.h"
#include "backend/componentrepository.h"
#include "backend/downloader.h"
#include "backend/paths.h"

namespace q4w {

namespace {
const char *kBackupSuffix = ".q4wine-orig";

QString stateFile(const QString &prefixPath) { return prefixPath + "/.q4wine/components.json"; }

QJsonObject readStates(const QString &prefixPath) {
  QFile f(stateFile(prefixPath));
  if (!f.open(QIODevice::ReadOnly)) return {};
  return QJsonDocument::fromJson(f.readAll()).object();
}

bool writeStates(const QString &prefixPath, const QJsonObject &obj) {
  QDir().mkpath(prefixPath + "/.q4wine");
  const QString path = stateFile(prefixPath);
  QFile f(path + ".tmp");
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
  f.write(QJsonDocument(obj).toJson());
  f.close();
  QFile::remove(path);
  return QFile::rename(path + ".tmp", path);
}

DllComponentState fromJson(const QString &type, const QJsonObject &o) {
  DllComponentState s;
  s.type = type;
  s.version = o.value("version").toString();
  s.installed = QDateTime::fromString(o.value("installed").toString(), Qt::ISODate);
  for (const auto &v : o.value("files").toArray()) s.files << v.toString();
  for (const auto &v : o.value("backups").toArray()) s.backups << v.toString();
  return s;
}

QJsonObject toJson(const DllComponentState &s) {
  return {{"version", s.version},
          {"installed", s.installed.toString(Qt::ISODate)},
          {"files", QJsonArray::fromStringList(s.files)},
          {"backups", QJsonArray::fromStringList(s.backups)}};
}

//! Copy via a temp file in the target dir, then rename: never a half-written DLL.
bool atomicCopy(const QString &src, const QString &dst) {
  const QString tmp = dst + ".q4wine-tmp";
  QFile::remove(tmp);
  if (!QFile::copy(src, tmp)) return false;
  QFile::remove(dst);
  return QFile::rename(tmp, dst);
}

bool validName(const QString &n) {
  return !n.isEmpty() && !n.contains('/') && n != "." && n != "..";
}
}  // namespace

QList<DllComponentType> DllComponentType::all() {
  return {
      {"dxvk", "DXVK (Direct3D 8/9/10/11 over Vulkan)",
       {"d3d8", "d3d9", "d3d10core", "d3d11", "dxgi"}, {"x64"}, {"x32"}},
      {"vkd3d", "VKD3D-Proton (Direct3D 12 over Vulkan)",
       {"d3d12", "d3d12core"}, {"x64"}, {"x86", "x32"}},
  };
}

std::optional<DllComponentType> DllComponentType::byId(const QString &id) {
  for (const DllComponentType &t : all())
    if (t.id == id) return t;
  return std::nullopt;
}

DllComponentManager::DllComponentManager(const QString &root)
    : root_(root.isEmpty() ? Paths::dataRoot() + "/components" : root) {}

QString DllComponentManager::versionsDir(const QString &type) const { return root_ + "/" + type; }

QStringList DllComponentManager::installedVersions(const QString &type) const {
  QStringList names = QDir(versionsDir(type)).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
  names.erase(std::remove_if(names.begin(), names.end(),
                             [](const QString &n) { return n.startsWith('.'); }),
              names.end());
  QCollator collator;
  collator.setNumericMode(true);
  std::sort(names.begin(), names.end(),
            [&](const QString &a, const QString &b) { return collator.compare(a, b) > 0; });
  return names;
}

bool DllComponentManager::hasVersion(const QString &type, const QString &version) const {
  return validName(version) && QFileInfo(versionsDir(type) + "/" + version).isDir();
}

Result DllComponentManager::downloadVersion(const ComponentRepository &repo,
                                            const ComponentInfo &info,
                                            const Downloader &downloader,
                                            const Task &task) const {
  const auto type = DllComponentType::byId(info.category);
  if (!type) return Result::failure(QStringLiteral("Unsupported component type %1").arg(info.category));
  if (!validName(info.name)) return Result::failure(QStringLiteral("Invalid name %1").arg(info.name));
  if (hasVersion(info.category, info.name)) return Result::success();

  QString error;
  const auto manifest = repo.manifest(info, &error);
  if (!manifest) return Result::failure(error);
  const auto file = manifest->fileForHost();
  if (!file) return Result::failure(QStringLiteral("No file for this host in %1").arg(info.name));
  DownloadRequest req{file->url, file->rename.isEmpty() ? file->fileName : file->rename, file->md5,
                      QString(), file->size};
  const QString archive = downloader.fetch(req, task, &error);
  if (archive.isEmpty()) return Result::failure(error);

  const QString dir = Paths::ensure(versionsDir(info.category));
  const QString staging = dir + "/.staging-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
  QStringList tops;
  if (Result r = Archive::extract(archive, staging, task, &tops); !r) {
    QDir(staging).removeRecursively();
    return r;
  }
  QString built = staging;
  if (tops.size() == 1 && QFileInfo(staging + "/" + tops.first()).isDir())
    built = staging + "/" + tops.first();
  bool hasDlls = false;
  for (const QString &sub : type->dirs64 + type->dirs32)
    hasDlls |= QFileInfo(built + "/" + sub).isDir();
  if (!hasDlls || !QDir().rename(built, dir + "/" + info.name)) {
    QDir(staging).removeRecursively();
    return Result::failure(QStringLiteral("%1 has an unexpected layout").arg(info.name));
  }
  QDir(staging).removeRecursively();
  task.say(QStringLiteral("Downloaded %1").arg(info.name));
  return Result::success();
}

Result DllComponentManager::removeVersion(const QString &type, const QString &version) const {
  if (!hasVersion(type, version))
    return Result::failure(QStringLiteral("%1 is not downloaded").arg(version));
  return QDir(versionsDir(type) + "/" + version).removeRecursively()
             ? Result::success()
             : Result::failure(QStringLiteral("Cannot remove %1").arg(version));
}

std::optional<DllComponentState> DllComponentManager::state(const QString &prefixPath,
                                                            const QString &type) {
  const QJsonObject all = readStates(prefixPath);
  if (!all.contains(type)) return std::nullopt;
  return fromJson(type, all.value(type).toObject());
}

QList<DllComponentState> DllComponentManager::states(const QString &prefixPath) {
  QList<DllComponentState> out;
  const QJsonObject all = readStates(prefixPath);
  for (auto it = all.begin(); it != all.end(); ++it) out << fromJson(it.key(), it.value().toObject());
  return out;
}

QString DllComponentManager::overridesReg(const QStringList &dlls, bool remove) {
  QString reg = QStringLiteral("REGEDIT4\n\n[HKEY_CURRENT_USER\\Software\\Wine\\DllOverrides]\n");
  for (const QString &d : dlls)
    reg += remove ? QStringLiteral("\"%1\"=-\n").arg(d) : QStringLiteral("\"%1\"=\"native\"\n").arg(d);
  return reg;
}

Result DllComponentManager::enable(const WineTarget &target, const QString &typeId,
                                   const QString &version, const Task &task) const {
  const auto type = DllComponentType::byId(typeId);
  if (!type) return Result::failure(QStringLiteral("Unknown component type %1").arg(typeId));
  if (!hasVersion(typeId, version))
    return Result::failure(QStringLiteral("%1 %2 is not downloaded").arg(type->displayName, version));
  const QString windows = target.prefixPath + "/drive_c/windows";
  if (!QFileInfo(windows + "/system32").isDir())
    return Result::failure(QStringLiteral("%1 is not an initialised Wine prefix").arg(target.prefixPath));

  // Switching versions: restore the originals first so backups stay pristine.
  if (state(target.prefixPath, typeId)) {
    if (Result r = disable(target, typeId, task); !r) return r;
  }

  const bool wow64 = QFileInfo(windows + "/syswow64").isDir();
  const QString src = versionsDir(typeId) + "/" + version;
  struct Plan { QString from, to; };
  QList<Plan> plan;
  auto addDir = [&](const QStringList &subs, const QString &dest) {
    for (const QString &sub : subs) {
      if (!QFileInfo(src + "/" + sub).isDir()) continue;
      for (const QString &dll : type->dlls) {
        const QString f = src + "/" + sub + "/" + dll + ".dll";
        if (QFileInfo::exists(f)) plan << Plan{f, dest + "/" + dll + ".dll"};
      }
      return;  // first matching subdir only
    }
  };
  if (wow64) {
    addDir(type->dirs64, windows + "/system32");
    addDir(type->dirs32, windows + "/syswow64");
  } else {
    addDir(type->dirs32, windows + "/system32");
  }
  if (plan.isEmpty()) return Result::failure(QStringLiteral("No DLLs to install from %1").arg(version));

  if (WineTool::killPrefix(target).timedOut)
    return Result::failure(QStringLiteral("Could not stop the prefix's wineserver"));

  DllComponentState st;
  st.type = typeId;
  st.version = version;
  st.installed = QDateTime::currentDateTimeUtc();
  QDir prefixDir(target.prefixPath);
  auto rollback = [&]() {
    for (const QString &rel : st.files) QFile::remove(prefixDir.filePath(rel));
    for (const QString &rel : st.backups)
      QFile::rename(prefixDir.filePath(rel) + kBackupSuffix, prefixDir.filePath(rel));
  };
  for (const Plan &p : plan) {
    const QString rel = prefixDir.relativeFilePath(p.to);
    if (QFileInfo::exists(p.to)) {
      QFile::remove(p.to + kBackupSuffix);
      if (!QFile::rename(p.to, p.to + kBackupSuffix)) {
        rollback();
        return Result::failure(QStringLiteral("Cannot back up %1").arg(rel));
      }
      st.backups << rel;
    }
    if (!atomicCopy(p.from, p.to)) {
      rollback();
      return Result::failure(QStringLiteral("Cannot write %1").arg(rel));
    }
    st.files << rel;
    task.say(QStringLiteral("Installed %1").arg(rel));
  }

  const CommandResult reg = WineTool::importRegistry(target, overridesReg(type->dlls, false), task);
  if (!reg.ok()) {
    rollback();
    return Result::failure(QStringLiteral("Setting DLL overrides failed (%1)").arg(reg.describe()));
  }
  QJsonObject all = readStates(target.prefixPath);
  all.insert(typeId, toJson(st));
  if (!writeStates(target.prefixPath, all))
    return Result::failure(QStringLiteral("Cannot record component state in the prefix"));
  task.say(QStringLiteral("%1 %2 enabled").arg(type->displayName, version));
  return Result::success();
}

Result DllComponentManager::disable(const WineTarget &target, const QString &typeId,
                                    const Task &task) const {
  const auto type = DllComponentType::byId(typeId);
  if (!type) return Result::failure(QStringLiteral("Unknown component type %1").arg(typeId));
  const auto st = state(target.prefixPath, typeId);
  if (!st) return Result::failure(QStringLiteral("%1 is not enabled in this prefix").arg(type->displayName));

  WineTool::killPrefix(target);
  QDir prefixDir(target.prefixPath);
  QStringList problems;
  for (const QString &rel : st->files) {
    if (rel.contains("..")) continue;
    const QString path = prefixDir.filePath(rel);
    QFile::remove(path);
    if (st->backups.contains(rel) && !QFile::rename(path + kBackupSuffix, path))
      problems << rel;
  }
  const CommandResult reg = WineTool::importRegistry(target, overridesReg(type->dlls, true), task);
  if (!reg.ok()) problems << QStringLiteral("registry (%1)").arg(reg.describe());

  QJsonObject all = readStates(target.prefixPath);
  all.remove(typeId);
  writeStates(target.prefixPath, all);
  if (!problems.isEmpty())
    return Result::failure(QStringLiteral("Could not fully restore: %1").arg(problems.join(", ")));
  task.say(QStringLiteral("%1 disabled, original DLLs restored").arg(type->displayName));
  return Result::success();
}

}  // namespace q4w
