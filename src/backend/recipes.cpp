/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "backend/recipes.h"

#include <yaml-cpp/yaml.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include "backend/componentrepository.h"
#include "backend/dependencies.h"
#include "backend/dllcomponents.h"
#include "backend/downloader.h"
#include "backend/paths.h"

namespace q4w {

QList<int> Recipe::localSteps() const {
  QList<int> out;
  for (int i = 0; i < steps.size(); ++i)
    if (steps[i].action == "install" && steps[i].local) out << i;
  return out;
}

namespace Recipes {

namespace {
QString scalar(const YAML::Node &n, const char *key, const QString &def = QString()) {
  const YAML::Node v = n[key];
  if (!v) return def;
  if (!v.IsScalar()) return def;
  return QString::fromStdString(v.as<std::string>());
}

QStringList list(const YAML::Node &n, const char *key, QStringList *errors, const QString &where) {
  QStringList out;
  const YAML::Node v = n[key];
  if (!v) return out;
  if (v.IsScalar()) return {QString::fromStdString(v.as<std::string>())};
  if (!v.IsSequence()) {
    errors->append(QStringLiteral("%1: '%2' must be a list").arg(where, key));
    return out;
  }
  for (const auto &item : v) {
    if (item.IsScalar()) out << QString::fromStdString(item.as<std::string>());
    else errors->append(QStringLiteral("%1: '%2' entries must be strings").arg(where, key));
  }
  return out;
}

const QSet<QString> kActions{"install", "winetricks", "windows", "registry",
                             "override", "component", "wine"};
const QSet<QString> kWindows{"win11", "win10", "win81", "win8", "win7", "win2008r2", "win2008",
                             "vista", "win2003", "winxp", "winxp64", "win2k", "winme", "win98"};

bool isWindowsPath(const QString &p) {
  return QRegularExpression(QStringLiteral("^[A-Za-z]:\\\\")).match(p).hasMatch();
}
}  // namespace

std::optional<Recipe> parse(const QByteArray &yaml, QStringList *errors, const QString &sourceFile) {
  QStringList local;
  QStringList *err = errors ? errors : &local;
  YAML::Node root;
  try {
    root = YAML::Load(yaml.toStdString());
  } catch (const YAML::Exception &e) {
    err->append(QStringLiteral("YAML error: %1").arg(e.what()));
    return std::nullopt;
  }
  if (!root.IsMap()) {
    err->append(QStringLiteral("Recipe must be a YAML map"));
    return std::nullopt;
  }
  const int before = err->size();
  Recipe r;
  r.sourceFile = sourceFile;
  r.id = scalar(root, "id");
  r.name = scalar(root, "name");
  r.description = scalar(root, "description");
  r.category = scalar(root, "category", "Other");
  r.notes = scalar(root, "notes");
  if (!QRegularExpression("^[a-z0-9][a-z0-9_.-]*$").match(r.id).hasMatch())
    err->append(QStringLiteral("'id' must be lowercase letters, digits, '.', '_' or '-'"));
  if (r.name.isEmpty()) err->append(QStringLiteral("'name' is required"));

  if (const YAML::Node p = root["prefix"]; p) {
    r.arch = scalar(p, "arch", "win64");
    r.windows = scalar(p, "windows");
    r.runnerHint = scalar(p, "runner");
    if (r.arch != "win64" && r.arch != "win32") err->append(QStringLiteral("prefix.arch must be win64 or win32"));
    if (!r.windows.isEmpty() && !kWindows.contains(r.windows))
      err->append(QStringLiteral("prefix.windows '%1' is not a known Windows version").arg(r.windows));
  }
  r.dependencies = list(root, "dependencies", err, "dependencies");
  for (const QString &v : r.dependencies)
    if (!WinetricksProvider::isValidVerb(v)) err->append(QStringLiteral("Invalid winetricks verb '%1'").arg(v));

  if (const YAML::Node steps = root["steps"]; steps) {
    if (!steps.IsSequence()) err->append(QStringLiteral("'steps' must be a list"));
    int i = 0;
    for (const auto &n : steps) {
      const QString where = QStringLiteral("steps[%1]").arg(i++);
      if (!n.IsMap()) {
        err->append(where + ": must be a map");
        continue;
      }
      RecipeStep s;
      s.action = scalar(n, "action");
      s.label = scalar(n, "label");
      if (!kActions.contains(s.action)) {
        err->append(QStringLiteral("%1: unknown action '%2'").arg(where, s.action));
        continue;
      }
      if (s.action == "install") {
        s.local = scalar(n, "local") == "true";
        s.url = QUrl(scalar(n, "url"));
        s.sha256 = scalar(n, "sha256").toLower();
        s.fileName = scalar(n, "file_name");
        s.localPrompt = scalar(n, "prompt");
        s.localPatterns = list(n, "patterns", err, where);
        s.arguments = list(n, "arguments", err, where);
        const QStringList codes = list(n, "success_codes", err, where);
        if (!codes.isEmpty()) {
          s.successCodes.clear();
          for (const QString &c : codes) s.successCodes << c.toInt();
        } else {
          s.successCodes = {0, 1641, 3010};  // success, reboot initiated, reboot required
        }
        if (s.local == s.url.isValid())
          err->append(where + ": install needs either 'url' or 'local: true'");
        if (s.url.isValid()) {
          if (s.url.scheme() != "https")
            err->append(where + ": download URLs must use https");
          if (!QRegularExpression("^[0-9a-f]{64}$").match(s.sha256).hasMatch())
            err->append(where + ": downloads require a sha256 checksum");
        }
      } else if (s.action == "winetricks") {
        s.verbs = list(n, "verbs", err, where);
        if (s.verbs.isEmpty()) err->append(where + ": 'verbs' is required");
        for (const QString &v : s.verbs)
          if (!WinetricksProvider::isValidVerb(v)) err->append(QStringLiteral("%1: invalid verb '%2'").arg(where, v));
      } else if (s.action == "windows") {
        s.version = scalar(n, "version");
        if (!kWindows.contains(s.version)) err->append(where + ": unknown Windows version");
      } else if (s.action == "registry") {
        s.reg = scalar(n, "reg");
        if (!s.reg.startsWith("REGEDIT4") && !s.reg.startsWith("Windows Registry Editor"))
          err->append(where + ": 'reg' must be REGEDIT4 text");
      } else if (s.action == "override") {
        if (const YAML::Node d = n["dlls"]; d && d.IsMap()) {
          for (const auto &kv : d)
            s.dlls.insert(QString::fromStdString(kv.first.as<std::string>()),
                          QString::fromStdString(kv.second.as<std::string>()));
        }
        if (s.dlls.isEmpty()) err->append(where + ": 'dlls' map is required");
        static const QRegularExpression mode("^(native|builtin|native,builtin|builtin,native|disabled|)$");
        for (auto it = s.dlls.cbegin(); it != s.dlls.cend(); ++it)
          if (!mode.match(it.value()).hasMatch() || it.key().contains(QRegularExpression("[\"\\\\\\]\\[]")))
            err->append(QStringLiteral("%1: invalid override %2=%3").arg(where, it.key(), it.value()));
      } else if (s.action == "component") {
        s.type = scalar(n, "type");
        s.version = scalar(n, "version", "latest");
        if (!DllComponentType::byId(s.type)) err->append(where + ": unknown component type");
      } else if (s.action == "wine") {
        s.program = scalar(n, "program");
        s.arguments = list(n, "arguments", err, where);
        if (s.program.isEmpty() || s.program.contains('/'))
          err->append(where + ": 'program' must be a Wine program name such as regsvr32");
      }
      r.steps << s;
    }
  }

  if (const YAML::Node ls = root["launchers"]; ls && ls.IsSequence()) {
    for (const auto &n : ls) {
      RecipeLauncher l;
      l.name = scalar(n, "name");
      l.path = scalar(n, "path");
      l.arguments = scalar(n, "arguments");
      l.folder = scalar(n, "folder", "Programs");
      l.description = scalar(n, "description", r.description);
      if (l.name.isEmpty() || !isWindowsPath(l.path))
        err->append(QStringLiteral("launchers: '%1' needs a name and a C:\\ path").arg(l.name));
      r.launchers << l;
    }
  }
  r.checkFiles = list(root, "checks", err, "checks");
  for (const QString &c : r.checkFiles)
    if (!isWindowsPath(c)) err->append(QStringLiteral("checks: '%1' is not a Windows path").arg(c));

  if (err->size() > before) return std::nullopt;
  return r;
}

std::optional<Recipe> load(const QString &file, QStringList *errors) {
  QFile f(file);
  if (!f.open(QIODevice::ReadOnly)) {
    if (errors) errors->append(QStringLiteral("Cannot read %1").arg(file));
    return std::nullopt;
  }
  return parse(f.readAll(), errors, file);
}

QStringList searchPaths() {
  QStringList dirs;
#ifdef Q4WINE_SOURCE_RECIPES_DIR
  dirs << QStringLiteral(Q4WINE_SOURCE_RECIPES_DIR);
#endif
  // Bundled recipes next to the running binary (<prefix>/bin -> <prefix>/share),
  // so relocated installs and the portable tarball find them.
  if (QCoreApplication::instance()) {
    const QString bundled = QDir::cleanPath(QCoreApplication::applicationDirPath() +
                                            QStringLiteral("/../share/q4wine/recipes"));
    if (QFileInfo(bundled).isDir()) dirs << bundled;
  }
#ifdef Q4WINE_DATA_RECIPES_DIR
  if (!dirs.contains(QStringLiteral(Q4WINE_DATA_RECIPES_DIR)))
    dirs << QStringLiteral(Q4WINE_DATA_RECIPES_DIR);
#endif
  const QString extra = qEnvironmentVariable("Q4WINE_RECIPES_PATH");
  if (!extra.isEmpty()) dirs << extra.split(':', Qt::SkipEmptyParts);
  dirs << Paths::userRecipesDir();
  return dirs;
}

QList<Recipe> available(QStringList *problems) {
  QMap<QString, Recipe> byId;
  for (const QString &dir : searchPaths()) {
    for (const QFileInfo &fi : QDir(dir).entryInfoList({"*.yml", "*.yaml"}, QDir::Files, QDir::Name)) {
      QStringList errors;
      if (auto r = load(fi.absoluteFilePath(), &errors)) {
        byId.insert(r->id, *r);
      } else if (problems) {
        problems->append(QStringLiteral("%1: %2").arg(fi.fileName(), errors.join("; ")));
      }
    }
  }
  return byId.values();
}

QString toUnixPath(const QString &prefixPath, const QString &windowsPath) {
  QString p = windowsPath;
  p.replace("%USERNAME%", qEnvironmentVariable("USER"), Qt::CaseInsensitive);
  if (!isWindowsPath(p)) return QString();
  const QChar drive = p.at(0).toLower();
  QString current = prefixPath + "/dosdevices/" + drive + ":";
  if (drive == 'c' && !QFileInfo::exists(current)) current = prefixPath + "/drive_c";
  current = QFileInfo(current).canonicalFilePath();
  if (current.isEmpty()) return QString();
  const QStringList parts = p.mid(3).split('\\', Qt::SkipEmptyParts);
  for (int i = 0; i < parts.size(); ++i) {
    const QString &part = parts.at(i);
    QString next = current + "/" + part;
    if (!QFileInfo::exists(next)) {
      // Wine paths are case-insensitive.
      for (const QString &e : QDir(current).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot))
        if (e.compare(part, Qt::CaseInsensitive) == 0) {
          next = current + "/" + e;
          break;
        }
    }
    current = next;
  }
  return current;
}

namespace {
Result runInstall(const RecipeStep &s, int index, const WineTarget &target,
                  const QMap<int, QString> &localFiles, const Task &task) {
  QString file;
  if (s.local) {
    file = localFiles.value(index);
    if (file.isEmpty() || !QFileInfo(file).isFile())
      return Result::failure(QStringLiteral("No installer file selected for step %1").arg(index + 1));
  } else {
    DownloadRequest req{s.url, s.fileName, QString(), s.sha256, -1};
    QString error;
    file = Downloader().fetch(req, task, &error);
    if (file.isEmpty()) return Result::failure(error);
  }
  const QFileInfo fi(file);
  QStringList args;
  if (fi.suffix().compare("msi", Qt::CaseInsensitive) == 0) {
    args << "msiexec" << "/i" << fi.absoluteFilePath();
  } else {
    args << fi.absoluteFilePath();
  }
  args << s.arguments;
  task.say(QStringLiteral("Running installer %1").arg(fi.fileName()));
  const CommandResult r =
      WineTool::runProgram(target, target.runner.wine, args, task, -1, fi.absolutePath());
  WineTool::wineserver(target, {"-w"}, 30 * 60 * 1000);  // installers often spawn children
  if (r.cancelled) return Result::failure(QStringLiteral("Cancelled"));
  if (r.crashed || r.timedOut || !s.successCodes.contains(r.exitCode))
    return Result::failure(QStringLiteral("Installer %1 failed (%2)").arg(fi.fileName(), r.describe()));
  return Result::success();
}

Result runComponent(const RecipeStep &s, const WineTarget &target, const Task &task) {
  DllComponentManager m;
  QString version = s.version;
  if (version == "latest") {
    ComponentRepository repo;
    if (repo.refresh()) {
      for (const ComponentInfo &c : repo.components(s.type)) {
        if (c.channel != "stable") continue;
        if (!m.hasVersion(s.type, c.name)) {
          if (Result r = m.downloadVersion(repo, c, Downloader(), task); !r) return r;
        }
        version = c.name;
        break;
      }
    }
    if (version == "latest") {
      const QStringList have = m.installedVersions(s.type);
      if (have.isEmpty()) return Result::failure(QStringLiteral("No %1 version available").arg(s.type));
      version = have.first();
    }
  } else if (!m.hasVersion(s.type, version)) {
    ComponentRepository repo;
    if (Result r = repo.refresh(); !r) return r;
    const auto info = repo.find(version);
    if (!info) return Result::failure(QStringLiteral("%1 not found in the repository").arg(version));
    if (Result r = m.downloadVersion(repo, *info, Downloader(), task); !r) return r;
  }
  return m.enable(target, s.type, version, task);
}
}  // namespace

Result run(const Recipe &recipe, const WineTarget &target, const QMap<int, QString> &localFiles,
           const Task &task, RecipeOutcome *outcome) {
  if (!QFileInfo::exists(target.prefixPath + "/system.reg"))
    return Result::failure(QStringLiteral("%1 is not an initialised prefix").arg(target.prefixPath));
  for (int i : recipe.localSteps())
    if (localFiles.value(i).isEmpty())
      return Result::failure(QStringLiteral("Step %1 needs an installer file").arg(i + 1));

  WinetricksProvider winetricks;
  const int total = recipe.steps.size() + 2;
  int done = 0;
  auto stepDone = [&]() { task.step(++done, total); };

  if (!recipe.windows.isEmpty()) {
    task.say(QStringLiteral("Setting Windows version to %1").arg(recipe.windows));
    if (!WineTool::setWindowsVersion(target, recipe.windows).ok())
      return Result::failure(QStringLiteral("Could not set Windows version %1").arg(recipe.windows));
  }
  if (!recipe.dependencies.isEmpty()) {
    if (Result r = winetricks.install(target, recipe.dependencies, task); !r) return r;
  }
  stepDone();

  for (int i = 0; i < recipe.steps.size(); ++i) {
    if (task.cancelled()) return Result::failure(QStringLiteral("Cancelled"));
    const RecipeStep &s = recipe.steps.at(i);
    task.say(QStringLiteral("Step %1/%2: %3").arg(i + 1).arg(recipe.steps.size())
                 .arg(s.label.isEmpty() ? s.action : s.label));
    Result r;
    if (s.action == "install") {
      r = runInstall(s, i, target, localFiles, task);
    } else if (s.action == "winetricks") {
      r = winetricks.install(target, s.verbs, task);
    } else if (s.action == "windows") {
      const CommandResult c = WineTool::setWindowsVersion(target, s.version);
      r = c.ok() ? Result::success() : Result::failure("winecfg -v " + s.version + ": " + c.describe());
    } else if (s.action == "registry") {
      const CommandResult c = WineTool::importRegistry(target, s.reg, task);
      r = c.ok() ? Result::success() : Result::failure("registry import: " + c.describe());
    } else if (s.action == "override") {
      QString reg = QStringLiteral("REGEDIT4\n\n[HKEY_CURRENT_USER\\Software\\Wine\\DllOverrides]\n");
      for (auto it = s.dlls.cbegin(); it != s.dlls.cend(); ++it)
        reg += QStringLiteral("\"%1\"=\"%2\"\n").arg(it.key(), it.value());
      const CommandResult c = WineTool::importRegistry(target, reg, task);
      r = c.ok() ? Result::success() : Result::failure("DLL overrides: " + c.describe());
    } else if (s.action == "component") {
      r = runComponent(s, target, task);
    } else if (s.action == "wine") {
      const CommandResult c = WineTool::wine(target, QStringList{s.program} + s.arguments, task);
      WineTool::wineserver(target, {"-w"}, 120000);
      r = c.ok() ? Result::success() : Result::failure(s.program + ": " + c.describe());
    }
    if (!r) return Result::failure(QStringLiteral("Step %1 (%2): %3").arg(i + 1).arg(s.action, r.error));
    stepDone();
  }

  QStringList missing;
  for (const QString &c : recipe.checkFiles) {
    const QString unix = toUnixPath(target.prefixPath, c);
    if (unix.isEmpty() || !QFileInfo::exists(unix)) missing << c;
  }
  if (!missing.isEmpty())
    return Result::failure(QStringLiteral("Installation finished but expected files are missing: %1")
                               .arg(missing.join(", ")));

  if (outcome) {
    for (const RecipeLauncher &l : recipe.launchers) {
      const QString unix = toUnixPath(target.prefixPath, l.path);
      if (unix.isEmpty() || !QFileInfo::exists(unix)) {
        outcome->warnings << QStringLiteral("Launcher target not found: %1").arg(l.path);
        continue;
      }
      outcome->launchers << l;
      outcome->launcherExecs << unix;
    }
  }
  stepDone();
  return Result::success();
}

}  // namespace Recipes
}  // namespace q4w
