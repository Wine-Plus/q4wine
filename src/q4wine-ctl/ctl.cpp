/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "ctl.h"

#include <QDir>
#include <QFileInfo>
#include <memory>

#include "backend/runner.h"

namespace ctl {

QTextStream &out() {
  static QTextStream s(stdout);
  return s;
}

QTextStream &err() {
  static QTextStream s(stderr);
  return s;
}

int fail(const QString &message) {
  err() << "error: " << message << Qt::endl;
  return 1;
}

Args parse(const QStringList &argv, const QStringList &valueOptions) {
  Args a;
  for (int i = 0; i < argv.size(); ++i) {
    const QString s = argv.at(i);
    if (s == "--") {
      a.positional += argv.mid(i + 1);
      break;
    }
    if (s.startsWith("--")) {
      const int eq = s.indexOf('=');
      const QString key = s.mid(2, eq < 0 ? -1 : eq - 2);
      if (eq >= 0) {
        a.options.insert(key, s.mid(eq + 1));
      } else if (valueOptions.contains(key) && i + 1 < argv.size()) {
        a.options.insert(key, argv.at(++i));
      } else {
        a.options.insert(key, QString());
      }
    } else {
      a.positional << s;
    }
  }
  return a;
}

q4w::Task consoleTask(bool quiet) {
  q4w::Task t;
  auto lastPct = std::make_shared<int>(-1);
  t.log = [quiet, lastPct](const QString &line) {
    if (quiet) return;
    if (*lastPct >= 0) {
      err() << '\n';
      *lastPct = -1;
    }
    err() << line << Qt::endl;
  };
  t.progress = [quiet, lastPct](qint64 done, qint64 total) {
    if (quiet || total <= 0) return;
    const int pct = int(done * 100 / total);
    if (pct == *lastPct) return;
    *lastPct = pct;
    err() << "\r  " << pct << "% (" << done / (1024 * 1024) << " / "
          << total / (1024 * 1024) << " MiB)";
    err().flush();
    if (pct >= 100) {
      err() << '\n';
      *lastPct = -1;
    }
  };
  return t;
}

std::optional<q4w::WineTarget> target(const Args &args, int nameIndex,
                                      QString *error, QString *prefixName) {
  q4w::WineTarget t;
  if (args.has("path")) {
    t.prefixPath = QDir(args.value("path")).absolutePath();
    t.arch = args.value("arch");
    const QString runnerName = args.value("runner", "system");
    q4w::RunnerManager rm;
    auto r = rm.findInstalled(runnerName);
    if (!r) {
      *error = QStringLiteral("Unknown runner '%1' (see: q4wine-ctl runner list)").arg(runnerName);
      return std::nullopt;
    }
    t.runner = *r;
    if (prefixName) prefixName->clear();
    return t;
  }

  const QString name = args.at(nameIndex);
  if (name.isEmpty()) {
    *error = QStringLiteral("Missing prefix name (or use --path DIR [--runner NAME])");
    return std::nullopt;
  }
  if (q4w::Result r = q4w::Database::ensureOpen(); !r) {
    *error = r.error;
    return std::nullopt;
  }
  const auto rec = q4w::Database::prefix(name);
  if (!rec) {
    *error = QStringLiteral("Unknown prefix '%1' (see: q4wine-ctl prefix list)").arg(name);
    return std::nullopt;
  }
  t.prefixPath = rec->path;
  t.arch = rec->arch;
  t.runner = rec->runner;
  if (!t.runner.isValid()) {
    // Prefix uses a version with empty/invalid paths: fall back to system Wine.
    if (auto sys = q4w::WineRunner::system()) {
      t.runner = *sys;
    } else {
      *error = QStringLiteral("Prefix '%1' has no usable Wine version").arg(name);
      return std::nullopt;
    }
  }
  if (prefixName) *prefixName = rec->name;
  return t;
}

QList<Command> &registry() {
  static QList<Command> commands;
  return commands;
}

void add(Command c) { registry() << std::move(c); }

}  // namespace ctl
