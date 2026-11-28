/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "backend/runner.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QUuid>

#include "backend/archive.h"
#include "backend/componentrepository.h"
#include "backend/downloader.h"
#include "backend/paths.h"

namespace q4w {

namespace {
bool isExec(const QString &path) {
  const QFileInfo fi(path);
  return fi.isFile() && fi.isExecutable();
}

QString firstDir(const QString &root, const QStringList &candidates) {
  for (const QString &c : candidates) {
    const QString p = root + "/" + c;
    if (QFileInfo(p).isDir()) return QDir::cleanPath(p);
  }
  return QString();
}

bool validName(const QString &name) {
  return !name.isEmpty() && !name.contains('/') && name != "." && name != "..";
}
}  // namespace

bool WineRunner::isValid() const { return isExec(wine) && isExec(wineserver); }

QString WineRunner::kindName() const {
  switch (kind) {
    case Kind::System: return QStringLiteral("system");
    case Kind::Managed: return QStringLiteral("managed");
    case Kind::Custom: return QStringLiteral("custom");
  }
  return QString();
}

QString WineRunner::queryVersion(int timeoutMs) const {
  if (!isExec(wine)) return QString();
  QProcess p;
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  env.insert("WINEDEBUG", "-all");
  p.setProcessEnvironment(env);
  p.start(wine, {"--version"});
  if (!p.waitForFinished(timeoutMs)) {
    p.kill();
    p.waitForFinished(1000);
    return QString();
  }
  return QString::fromLocal8Bit(p.readAllStandardOutput()).trimmed();
}

std::optional<WineRunner> WineRunner::fromRoot(const QString &dir, Kind kind,
                                               const QString &name) {
  // Proton keeps the Wine tree in dist/ (older) or files/ (newer).
  QString root = QDir::cleanPath(dir);
  bool proton = false;
  for (const char *sub : {"files", "dist"}) {
    if (isExec(root + "/" + sub + "/bin/wine")) {
      root = root + "/" + sub;
      proton = QFileInfo::exists(dir + "/proton");
      break;
    }
  }

  WineRunner r;
  r.kind = kind;
  r.root = QDir::cleanPath(dir);
  r.name = name.isEmpty() ? QFileInfo(r.root).fileName() : name;
  r.proton = proton;
  // wine64 was the 64-bit loader before Wine 10's unified WoW64 binary.
  r.wine = isExec(root + "/bin/wine") ? root + "/bin/wine" : root + "/bin/wine64";
  r.wineserver = root + "/bin/wineserver";
  r.dllPath64 = firstDir(root, {"lib/wine/x86_64-windows", "lib64/wine/x86_64-windows",
                                "lib64/wine"});
  r.dllPath32 = firstDir(root, {"lib/wine/i386-windows", "lib32/wine/i386-windows",
                                "lib/wine"});
  if (r.dllPath32 == r.dllPath64) r.dllPath32.clear();
  if (!r.isValid()) return std::nullopt;
  return r;
}

std::optional<WineRunner> WineRunner::system() {
  const QString onPath = QStandardPaths::findExecutable("wine");
  if (onPath.isEmpty()) return std::nullopt;
  const QString real = QFileInfo(onPath).canonicalFilePath();

  // WineHQ packages: /usr/bin/wine -> /opt/wine-<branch>/bin/wine.
  const QString realRoot = QFileInfo(QFileInfo(real).absolutePath()).absolutePath();
  if (auto r = fromRoot(realRoot, Kind::System)) {
    r->name = QStringLiteral("system");
    r->wine = onPath;  // keep the stable PATH entry (survives upgrades)
    return r;
  }

  // Distro packages (e.g. Debian): /usr/bin/wine is a wrapper script and the
  // build lives in /usr/lib/wine; wineserver may be on PATH or there.
  WineRunner r;
  r.kind = Kind::System;
  r.name = QStringLiteral("system");
  r.wine = onPath;
  r.wineserver = QStandardPaths::findExecutable("wineserver");
  for (const QString &dir : {QStringLiteral("/usr/lib/wine"),
                             QStringLiteral("/usr/lib/x86_64-linux-gnu/wine"),
                             QStringLiteral("/usr/lib64/wine")}) {
    if (r.wineserver.isEmpty() && isExec(dir + "/wineserver")) r.wineserver = dir + "/wineserver";
    if (r.dllPath64.isEmpty()) r.dllPath64 = firstDir(dir, {"x86_64-windows"});
  }
  r.dllPath32 = firstDir(QStringLiteral("/usr/lib"),
                         {"wine/i386-windows", "i386-linux-gnu/wine/i386-windows"});
  if (!r.isValid()) return std::nullopt;
  return r;
}

RunnerManager::RunnerManager(const QString &runnersDir)
    : dir_(runnersDir.isEmpty() ? Paths::runnersDir() : runnersDir) {}

QList<WineRunner> RunnerManager::installed() const {
  QList<WineRunner> out;
  const QStringList names =
      QDir(dir_).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
  for (const QString &n : names) {
    if (n.startsWith('.')) continue;  // staging dirs
    if (auto r = WineRunner::fromRoot(dir_ + "/" + n, WineRunner::Kind::Managed, n))
      out << *r;
  }
  if (auto sys = WineRunner::system()) out << *sys;
  return out;
}

std::optional<WineRunner> RunnerManager::findInstalled(const QString &name) const {
  for (const WineRunner &r : installed())
    if (r.name == name) return r;
  return std::nullopt;
}

bool RunnerManager::isInstalled(const QString &name) const {
  return validName(name) && QFileInfo(dir_ + "/" + name).isDir();
}

namespace {
// Written into each managed runner at install time: which archive it came from
constexpr const char *kBuildRecord = ".q4wine-build.json";
}  // namespace

Result RunnerManager::install(const ComponentRepository &repo,
                              const ComponentInfo &info,
                              const Downloader &downloader,
                              const Task &task) const {
  return installBuild(repo, info, downloader, task, false);
}

Result RunnerManager::update(const ComponentRepository &repo, const ComponentInfo &info,
                             const Downloader &downloader, const Task &task) const {
  return installBuild(repo, info, downloader, task, true);
}

QString RunnerManager::installedChecksum(const QString &name) const {
  if (!isInstalled(name)) return QString();
  QFile f(dir_ + "/" + name + "/" + kBuildRecord);
  if (!f.open(QIODevice::ReadOnly)) return QString();
  return QJsonDocument::fromJson(f.readAll()).object().value("md5").toString();
}

RunnerManager::UpdateState RunnerManager::updateState(const ComponentRepository &repo,
                                                      const QString &name,
                                                      QString *error) const {
  const auto info = repo.find(name);
  if (!isInstalled(name) || !info || info->category != "runners") return UpdateState::NotListed;
  const QString have = installedChecksum(name);
  if (have.isEmpty()) return UpdateState::Unknown;
  const auto manifest = repo.manifest(*info, error);
  const auto file = manifest ? manifest->fileForHost() : std::nullopt;
  if (!file || file->md5.isEmpty()) return UpdateState::Unknown;
  return file->md5.compare(have, Qt::CaseInsensitive) == 0 ? UpdateState::UpToDate
                                                           : UpdateState::Available;
}

Result RunnerManager::installBuild(const ComponentRepository &repo, const ComponentInfo &info,
                                   const Downloader &downloader, const Task &task,
                                   bool replace) const {
  if (info.category != "runners")
    return Result::failure(QStringLiteral("%1 is not a runner").arg(info.name));
  if (!validName(info.name))
    return Result::failure(QStringLiteral("Invalid runner name '%1'").arg(info.name));
  if (!replace && isInstalled(info.name))
    return Result::failure(QStringLiteral("Runner %1 is already installed").arg(info.name));
  if (replace && !isInstalled(info.name))
    return Result::failure(QStringLiteral("Runner %1 is not installed").arg(info.name));

  QString error;
  task.say(QStringLiteral("Fetching manifest for %1").arg(info.name));
  const auto manifest = repo.manifest(info, &error);
  if (!manifest) return Result::failure(error);
  const auto file = manifest->fileForHost();
  if (!file)
    return Result::failure(QStringLiteral("%1 has no build for this architecture").arg(info.name));

  DownloadRequest req;
  req.url = file->url;
  req.fileName = file->rename.isEmpty() ? file->fileName : file->rename;
  req.md5 = file->md5;
  req.expectedSize = file->size;
  const QString archive = downloader.fetch(req, task, &error);
  if (archive.isEmpty()) return Result::failure(error);
  if (task.cancelled()) return Result::failure(QStringLiteral("Cancelled"));

  Paths::ensure(dir_);
  const QString staging = dir_ + "/.staging-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
  auto cleanup = [&]() { QDir(staging).removeRecursively(); };

  task.say(QStringLiteral("Extracting %1").arg(QFileInfo(archive).fileName()));
  QStringList tops;
  if (Result r = Archive::extract(archive, staging, task, &tops); !r) {
    cleanup();
    return r;
  }

  // Locate the build: Post rename source, or a single top-level directory,
  // or the staging dir itself (archive without a root folder).
  QString built;
  for (const auto &rename : manifest->renames) {
    if (validName(rename.first) && QFileInfo(staging + "/" + rename.first).isDir()) {
      built = staging + "/" + rename.first;
      break;
    }
  }
  if (built.isEmpty() && tops.size() == 1 && QFileInfo(staging + "/" + tops.first()).isDir())
    built = staging + "/" + tops.first();
  if (built.isEmpty()) built = staging;

  if (!WineRunner::fromRoot(built, WineRunner::Kind::Managed, info.name)) {
    cleanup();
    return Result::failure(QStringLiteral("%1 does not contain a usable Wine build "
                                          "(bin/wine and bin/wineserver)").arg(info.name));
  }

  // Remember which archive this is, so a rebuild under the same name is noticed
  {
    QFile record(built + "/" + kBuildRecord);
    if (record.open(QIODevice::WriteOnly | QIODevice::Truncate))
      record.write(QJsonDocument(QJsonObject{
                                     {"name", info.name},
                                     {"md5", file->md5},
                                     {"size", double(file->size)},
                                     {"url", file->url.toString()},
                                     {"installed", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                                 })
                       .toJson());
  }

  const QString target = dir_ + "/" + info.name;
  // Updating: move the old build aside, put the new one in place, then drop the old
  const QString old = dir_ + "/." + info.name + ".q4wine-old-" +
                      QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
  if (replace && !QDir().rename(target, old)) {
    cleanup();
    return Result::failure(QStringLiteral("Cannot replace %1 (is it in use?)").arg(target));
  }
  if (!QDir().rename(built, target)) {
    if (replace) QDir().rename(old, target);
    cleanup();
    return Result::failure(QStringLiteral("Cannot move runner into %1").arg(target));
  }
  cleanup();
  if (replace) {
    QDir(old).removeRecursively();
    task.say(QStringLiteral("Updated %1 in %2").arg(info.name, target));
  } else {
    task.say(QStringLiteral("Installed %1 into %2").arg(info.name, target));
  }
  return Result::success();
}

Result RunnerManager::remove(const QString &name) const {
  if (!isInstalled(name))
    return Result::failure(QStringLiteral("Runner %1 is not a managed runner").arg(name));
  const QString path = dir_ + "/" + name;
  if (!QDir(path).removeRecursively())
    return Result::failure(QStringLiteral("Cannot remove %1").arg(path));
  return Result::success();
}

}  // namespace q4w
