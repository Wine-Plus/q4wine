/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include <QCoreApplication>

#include "ctl.h"

namespace {
void usage() {
  using ctl::out;
  out() << "q4wine-ctl: manage Wine runners, components, dependencies, snapshots,\n"
           "recipes and diagnostics for Q4Wine prefixes.\n\n"
           "Usage: q4wine-ctl GROUP COMMAND [ARGS...]\n\n";
  QString group;
  for (const ctl::Command &c : ctl::registry()) {
    if (c.group != group) {
      group = c.group;
      out() << group << ":\n";
    }
    out() << "  q4wine-ctl " << c.usage << "\n      " << c.help << "\n";
  }
  out() << "\nCommands that take PREFIX also accept --path DIR [--runner NAME] to act on\n"
           "a prefix directory that is not registered in Q4Wine.\n";
  out().flush();
}
}  // namespace

int main(int argc, char *argv[]) {
  QCoreApplication app(argc, argv);
  QCoreApplication::setApplicationName("q4wine");

  ctl::registerRunnerCommands();
  ctl::registerPrefixCommands();
  ctl::registerPrefixToolCommands();
  ctl::registerRecipeCommands();

  QStringList argList = app.arguments().mid(1);
  if (argList.size() < 2 || argList.first() == "--help" || argList.first() == "-h") {
    usage();
    return argList.isEmpty() || argList.first().startsWith('-') ? 0 : 2;
  }
  const QString group = argList.takeFirst();
  const QString name = argList.takeFirst();
  for (const ctl::Command &c : ctl::registry()) {
    if (c.group == group && c.name == name) {
      QStringList valueOptions = c.valueOptions;
      valueOptions << "path" << "runner" << "arch";
      return c.run(ctl::parse(argList, valueOptions));
    }
  }
  ctl::err() << "Unknown command: " << group << " " << name << "\n\n";
  usage();
  return 2;
}
