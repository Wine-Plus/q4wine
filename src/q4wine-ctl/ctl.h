/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_CTL_H
#define Q4WINE_CTL_H

#include <QMap>
#include <QString>
#include <QStringList>
#include <QTextStream>
#include <functional>
#include <optional>

#include "backend/common.h"
#include "backend/database.h"
#include "backend/winetool.h"

namespace ctl {

QTextStream &out();
QTextStream &err();

//! Parsed "--flag" / "--key value" options and positional arguments.
struct Args {
  QStringList positional;
  QMap<QString, QString> options;
  bool has(const QString &flag) const { return options.contains(flag); }
  QString value(const QString &key, const QString &def = QString()) const {
    return options.value(key, def);
  }
  QString at(int i) const { return positional.value(i); }
};

/*! Split argv into positionals and options. valueOptions lists options that
 *  take a value ("--key value" or "--key=value"). */
Args parse(const QStringList &argv, const QStringList &valueOptions);

//! Task printing log lines and a progress percentage to stderr.
q4w::Task consoleTask(bool quiet = false);

//! Resolve a prefix by Q4Wine prefix name, or by path with --path.
std::optional<q4w::WineTarget> target(const Args &args, int nameIndex,
                                      QString *error, QString *prefixName = nullptr);

int fail(const QString &message);

struct Command {
  QString group;
  QString name;
  QString usage;
  QString help;
  QStringList valueOptions;
  std::function<int(const Args &)> run;
};

QList<Command> &registry();
void add(Command c);

//! Create a prefix with wineboot and register it in Q4Wine's database.
std::optional<q4w::WineTarget> createPrefix(const QString &name, const QString &dir,
                                            const QString &arch, const QString &runner,
                                            bool quiet, QString *error);

void registerRunnerCommands();
void registerPrefixCommands();
void registerPrefixToolCommands();
void registerRecipeCommands();

}  // namespace ctl

#endif
