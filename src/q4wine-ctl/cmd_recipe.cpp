/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

// q4wine-ctl recipe ... | doctor ...

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>

#include "backend/database.h"
#include "backend/diagnostics.h"
#include "backend/recipes.h"
#include "backend/snapshots.h"
#include "ctl.h"

namespace ctl {

namespace {

std::optional<q4w::Recipe> findRecipe(const QString &idOrFile, QString *error) {
  if (QFileInfo(idOrFile).isFile()) {
    QStringList errors;
    auto r = q4w::Recipes::load(idOrFile, &errors);
    if (!r) *error = errors.join("\n");
    return r;
  }
  for (const q4w::Recipe &r : q4w::Recipes::available())
    if (r.id == idOrFile) return r;
  *error = QStringLiteral("No recipe '%1' (see: q4wine-ctl recipe list)").arg(idOrFile);
  return std::nullopt;
}

int recipeList(const Args &) {
  QStringList problems;
  for (const q4w::Recipe &r : q4w::Recipes::available(&problems))
    out() << r.id << "\t" << r.category << "\t" << r.name
          << (r.localSteps().isEmpty() ? "" : "\t[needs installer file]") << Qt::endl;
  for (const QString &p : problems) err() << "warning: invalid recipe " << p << Qt::endl;
  return 0;
}

int recipeShow(const Args &a) {
  QString error;
  const auto r = findRecipe(a.at(0), &error);
  if (!r) return fail(error);
  out() << r->name << " (" << r->id << ")\n" << r->description << "\n\n";
  if (!r->notes.isEmpty()) out() << "Notes: " << r->notes << "\n\n";
  out() << "Prefix: " << r->arch << (r->windows.isEmpty() ? "" : ", " + r->windows) << "\n";
  if (!r->dependencies.isEmpty()) out() << "Dependencies: " << r->dependencies.join(", ") << "\n";
  for (int i = 0; i < r->steps.size(); ++i) {
    const q4w::RecipeStep &s = r->steps[i];
    out() << "  " << i + 1 << ". " << s.action << (s.label.isEmpty() ? "" : ": " + s.label);
    if (s.local) out() << "  (needs --installer)";
    out() << "\n";
  }
  for (const q4w::RecipeLauncher &l : r->launchers) out() << "Launcher: " << l.name << " -> " << l.path << "\n";
  out() << "Source: " << r->sourceFile << Qt::endl;
  return 0;
}

int recipeCheck(const Args &a) {
  if (a.positional.isEmpty()) return fail("usage: q4wine-ctl recipe check FILE.yml...");
  int bad = 0;
  for (const QString &file : a.positional) {
    QStringList errors;
    if (q4w::Recipes::load(file, &errors)) {
      out() << file << ": ok" << Qt::endl;
    } else {
      ++bad;
      out() << file << ":\n  " << errors.join("\n  ") << Qt::endl;
    }
  }
  return bad ? 1 : 0;
}

int recipeRun(const Args &a) {
  QString error;
  const auto recipe = findRecipe(a.at(0), &error);
  if (!recipe) return fail(error);

  // Local installer files: --installer PATH (repeatable via comma) map to the
  // recipe's local steps in order.
  QMap<int, QString> files;
  const QStringList given = a.value("installer").split(',', Qt::SkipEmptyParts);
  const QList<int> needed = recipe->localSteps();
  if (given.size() != needed.size())
    return fail(QString("recipe needs %1 installer file(s) via --installer PATH[,PATH]").arg(needed.size()));
  for (int i = 0; i < needed.size(); ++i) {
    if (!QFileInfo(given[i]).isFile()) return fail(QString("%1 is not a file").arg(given[i]));
    files.insert(needed[i], QFileInfo(given[i]).absoluteFilePath());
  }

  std::optional<q4w::WineTarget> t;
  QString prefixName;
  if (a.has("new-prefix")) {
    prefixName = a.value("new-prefix");
    t = createPrefix(prefixName, a.value("dir"), recipe->arch, a.value("runner", recipe->runnerHint),
                     a.has("quiet"), &error);
  } else {
    Args sub = a;
    sub.positional = a.positional.mid(1);
    t = target(sub, 0, &error, &prefixName);
    if (t && a.has("snapshot")) {
      if (!q4w::SnapshotManager().create(*t, "auto: before recipe " + recipe->id, consoleTask(a.has("quiet")), &error))
        return fail("snapshot failed: " + error);
    }
  }
  if (!t) return fail(error);

  if (!recipe->notes.isEmpty()) err() << "Note: " << recipe->notes << Qt::endl;
  q4w::RecipeOutcome outcome;
  const q4w::Result r = q4w::Recipes::run(*recipe, *t, files, consoleTask(a.has("quiet")), &outcome);
  if (!r) return fail(r.error);
  for (const QString &w : outcome.warnings) err() << "warning: " << w << Qt::endl;

  if (!prefixName.isEmpty()) {
    for (int i = 0; i < outcome.launchers.size(); ++i) {
      const q4w::RecipeLauncher &l = outcome.launchers[i];
      const QFileInfo exe(outcome.launcherExecs[i]);
      const q4w::Result added = q4w::Database::addLauncher(prefixName, l.folder, l.name, exe.filePath(),
                                                           l.arguments, exe.absolutePath(), l.description);
      if (added)
        out() << "Added launcher " << prefixName << "/" << l.folder << "/" << l.name << Qt::endl;
      else
        err() << "warning: " << added.error << Qt::endl;
    }
  }
  out() << "Recipe " << recipe->id << " completed" << Qt::endl;
  return 0;
}

// ---- doctor
int printReport(const q4w::Report &rep, const Args &a) {
  if (a.has("json"))
    out() << QJsonDocument(rep.toJson()).toJson();
  else
    out() << rep.toText();
  out().flush();
  return rep.count(q4w::Check::Level::Error) ? 1 : 0;
}

int doctorSystem(const Args &a) { return printReport(q4w::Diagnostics::system(), a); }

int doctorPrefix(const Args &a) {
  QString error;
  auto t = target(a, 0, &error);
  if (!t) return fail(error);
  return printReport(q4w::Diagnostics::prefix(*t), a);
}

void printFindings(const QList<q4w::LogFinding> &findings) {
  if (findings.isEmpty()) {
    out() << "No known problem patterns found in the log." << Qt::endl;
    return;
  }
  QStringList verbs;
  for (const q4w::LogFinding &f : findings) {
    out() << "[" << q4w::LogFinding::kindName(f.kind) << "] " << f.subject
          << (f.count > 1 ? QString(" (x%1)").arg(f.count) : QString()) << "\n    " << f.suggestion << "\n";
    if (!f.winetricksVerb.isEmpty() && !verbs.contains(f.winetricksVerb)) verbs << f.winetricksVerb;
  }
  if (!verbs.isEmpty()) out() << "\nSuggested: q4wine-ctl deps install PREFIX " << verbs.join(' ') << "\n";
  out().flush();
}

int doctorAnalyze(const Args &a) {
  QFile f(a.at(0));
  if (!f.open(QIODevice::ReadOnly)) return fail("usage: q4wine-ctl doctor analyze LOGFILE");
  printFindings(q4w::Diagnostics::analyzeLog(QString::fromUtf8(f.readAll())));
  return 0;
}

int doctorRun(const Args &a) {
  QString error;
  auto t = target(a, 0, &error);
  if (!t) return fail(error);
  const int b = a.has("path") ? 0 : 1;
  const QString program = a.at(b);
  if (program.isEmpty()) return fail("usage: q4wine-ctl doctor run PREFIX PROGRAM [ARGS...] [--preset ID]");
  QString channels = a.value("winedebug");
  const QString preset = a.value("preset", "module");
  if (channels.isEmpty()) {
    for (const q4w::DebugPreset &p : q4w::Diagnostics::debugPresets())
      if (p.id == preset) channels = p.channels;
    if (channels.isEmpty()) return fail("unknown --preset; see: q4wine-ctl doctor presets");
  }
  QString logFile = a.value("log");
  q4w::Task task = consoleTask(true);  // the log goes to the file
  int code = -1;
  const q4w::Result r = q4w::Diagnostics::runWithDebug(*t, program, a.positional.mid(b + 1), channels,
                                                       task, &logFile, &code);
  if (!r) return fail(r.error);
  out() << "Exit code " << code << "; log: " << logFile << "\n\n";
  QFile f(logFile);
  f.open(QIODevice::ReadOnly);
  printFindings(q4w::Diagnostics::analyzeLog(QString::fromUtf8(f.readAll())));
  return 0;
}

int doctorPresets(const Args &) {
  for (const q4w::DebugPreset &p : q4w::Diagnostics::debugPresets())
    out() << p.id << "\t" << p.channels << "\t" << p.title << Qt::endl;
  return 0;
}

}  // namespace

void registerRecipeCommands() {
  add({"recipe", "list", "recipe list", "Available installation recipes", {}, recipeList});
  add({"recipe", "show", "recipe show ID|FILE", "Describe a recipe's steps", {}, recipeShow});
  add({"recipe", "check", "recipe check FILE.yml...", "Validate recipe files", {}, recipeCheck});
  add({"recipe", "run",
       "recipe run ID|FILE (PREFIX | --new-prefix NAME [--dir DIR] [--runner NAME]) "
       "[--installer PATH[,PATH]] [--snapshot]",
       "Run a recipe and add its launchers to the prefix", {"new-prefix", "dir", "installer"}, recipeRun});

  add({"doctor", "system", "doctor system [--json]", "Check the host: Wine, graphics, tools, disk",
       {}, doctorSystem});
  add({"doctor", "prefix", "doctor prefix PREFIX [--json]", "Check one prefix", {}, doctorPrefix});
  add({"doctor", "run",
       "doctor run PREFIX PROGRAM [ARGS...] [--preset ID | --winedebug CHANNELS] [--log FILE]",
       "Run a program with Wine debug channels, save the log and analyse it",
       {"preset", "winedebug", "log"}, doctorRun});
  add({"doctor", "analyze", "doctor analyze LOGFILE",
       "Find missing DLLs, unimplemented functions and crashes in a Wine log", {}, doctorAnalyze});
  add({"doctor", "presets", "doctor presets", "List WINEDEBUG presets", {}, doctorPresets});
}

}  // namespace ctl
