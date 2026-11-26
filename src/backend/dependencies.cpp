/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "backend/dependencies.h"

#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

#include "backend/paths.h"

namespace q4w {

namespace {
bool isExec(const QString &p) {
  const QFileInfo fi(p);
  return fi.isFile() && fi.isExecutable();
}
}  // namespace

WinetricksProvider::WinetricksProvider(const QString &binary) : binary_(binary) {
  if (binary_.isEmpty()) {
    // Same lookup order as Q4Wine's winetricks widget: own copy, then PATH.
    const QString own = Paths::configRoot() + "/winetricks";
    binary_ = isExec(own) ? own : QStandardPaths::findExecutable("winetricks");
  }
}

bool WinetricksProvider::isAvailable(QString *why) const {
  if (isExec(binary_)) return true;
  if (why)
    *why = QStringLiteral("winetricks was not found. Install the 'winetricks' package or use "
                          "the Setup tab to download it.");
  return false;
}

QString WinetricksProvider::version() const {
  if (!isAvailable()) return QString();
  QProcess p;
  p.start(binary_, {"--version"});
  if (!p.waitForFinished(15000)) return QString();
  return QString::fromLocal8Bit(p.readAllStandardOutput()).trimmed().section(' ', 0, 0);
}

bool WinetricksProvider::isValidVerb(const QString &verb) {
  static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9_.+=-]*$"));
  return re.match(verb).hasMatch();
}

QList<Dependency> WinetricksProvider::parseListAll(const QString &output) {
  QList<Dependency> out;
  static const QRegularExpression header(QStringLiteral("^=+\\s*(\\S+)\\s*=+$"));
  static const QRegularExpression line(
      QStringLiteral("^(\\S+)\\s+(.*?)\\s*(?:\\[(downloadable|cached)\\])?\\s*$"));
  QString category;
  for (const QString &raw : output.split('\n')) {
    const QString l = raw.trimmed();
    if (l.isEmpty()) continue;
    if (const auto h = header.match(l); h.hasMatch()) {
      category = h.captured(1);
      continue;
    }
    const auto m = line.match(l);
    if (!m.hasMatch() || category.isEmpty() || !isValidVerb(m.captured(1))) continue;
    Dependency d;
    d.id = m.captured(1);
    d.title = m.captured(2);
    d.category = category;
    d.cached = m.captured(3) == "cached";
    out << d;
  }
  return out;
}

QStringList WinetricksProvider::parseLog(const QString &logText) {
  QStringList out;
  QSet<QString> seen;
  for (const QString &raw : logText.split('\n')) {
    const QString verb = raw.trimmed();
    // winetricks also logs pseudo-verbs like "w_workaround_wine_bug-..." lines.
    if (verb.isEmpty() || !isValidVerb(verb) || seen.contains(verb)) continue;
    seen.insert(verb);
    out << verb;
  }
  return out;
}

QList<Dependency> WinetricksProvider::catalog(const Task &task) const {
  if (!isAvailable()) return {};
  // list-all needs no prefix; use a throw-away one so nothing is created.
  QProcess p;
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  env.insert("WINEDEBUG", "-all");
  env.insert("WINEPREFIX", Paths::cacheRoot() + "/winetricks-list-prefix");
  p.setProcessEnvironment(env);
  p.start(binary_, {"list-all"});
  task.say(QStringLiteral("Reading the winetricks catalog..."));
  if (!p.waitForFinished(120000)) {
    p.kill();
    p.waitForFinished(2000);
    return {};
  }
  return parseListAll(QString::fromLocal8Bit(p.readAllStandardOutput()));
}

QStringList WinetricksProvider::installed(const WineTarget &target) const {
  QFile f(target.prefixPath + "/winetricks.log");
  if (!f.open(QIODevice::ReadOnly)) return {};
  return parseLog(QString::fromUtf8(f.readAll()));
}

Result WinetricksProvider::install(const WineTarget &target, const QStringList &ids,
                                   const Task &task) const {
  QString why;
  if (!isAvailable(&why)) return Result::failure(why);
  if (ids.isEmpty()) return Result::failure(QStringLiteral("Nothing to install"));
  for (const QString &id : ids)
    if (!isValidVerb(id)) return Result::failure(QStringLiteral("Invalid winetricks verb '%1'").arg(id));

  // -q: unattended. Verbs are passed as separate argv entries (no shell).
  QStringList args{"-q"};
  args << ids;
  task.say(QStringLiteral("winetricks %1").arg(args.join(' ')));
  WineTarget t = target;
  t.env.insert("WINETRICKS_LATEST_VERSION_CHECK", "disabled");
  const CommandResult r = WineTool::runProgram(t, binary_, args, task, -1, target.prefixPath);
  WineTool::wineserver(target, {"-w"}, 120000);
  if (r.cancelled) {
    WineTool::killPrefix(target);
    return Result::failure(QStringLiteral("Cancelled"));
  }
  if (!r.ok()) return Result::failure(QStringLiteral("winetricks failed (%1)").arg(r.describe()));

  const QStringList now = installed(target);
  QStringList missing;
  for (const QString &id : ids) {
    // Settings verbs (e.g. win10, fontsmooth=rgb) are not all logged.
    if (!now.contains(id) && !id.contains('=') && !id.startsWith("win")) missing << id;
  }
  if (!missing.isEmpty())
    task.say(QStringLiteral("Note: not recorded in winetricks.log: %1").arg(missing.join(", ")));
  return Result::success();
}

QList<std::shared_ptr<DependencyProvider>> dependencyProviders() {
  return {std::make_shared<WinetricksProvider>()};
}

}  // namespace q4w
