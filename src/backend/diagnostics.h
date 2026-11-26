/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_BACKEND_DIAGNOSTICS_H
#define Q4WINE_BACKEND_DIAGNOSTICS_H

#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

#include "backend/common.h"
#include "backend/winetool.h"

namespace q4w {

struct Check {
  enum class Level { Ok, Info, Warning, Error };
  QString section;  //!< "System", "Graphics", "Tools", "Prefix"...
  QString title;
  Level level = Level::Info;
  QString detail;
  QString hint;  //!< what to do about it

  static QString levelName(Level l);
};

struct Report {
  QString title;
  QList<Check> checks;

  int count(Check::Level level) const;
  QString toText() const;
  QJsonObject toJson() const;
};

//! A finding from a Wine debug log, with an optional fix.
struct LogFinding {
  enum class Kind { MissingDll, Unimplemented, Exception, DotNet, Graphics, Other };
  Kind kind = Kind::Other;
  QString subject;  //!< DLL / function / exception code
  QString detail;   //!< first matching log line
  int count = 0;
  QString suggestion;  //!< human readable
  QString winetricksVerb;  //!< verb that likely fixes it, if known

  static QString kindName(Kind k);
};

//! A WINEDEBUG preset for troubleshooting.
struct DebugPreset {
  QString id;
  QString title;
  QString channels;  //!< WINEDEBUG value
};

namespace Diagnostics {
//! Host: runners, 32-bit support, graphics (OpenGL/Vulkan), tools, disk...
Report system(const Task &task = {});
//! One prefix: structure, ownership, arch, Windows version, components...
Report prefix(const WineTarget &target, const Task &task = {});

QList<DebugPreset> debugPresets();

//! Winetricks verb providing a DLL (lowercase name with or without .dll).
QString verbForDll(const QString &dll);

//! Parse a Wine log for common causes of failure.
QList<LogFinding> analyzeLog(const QString &log);

/*! Run a Windows program with WINEDEBUG=channels, saving the full output to
 *  logFile (default: ~/.cache/q4wine/logs/...). Waits until it exits or the
 *  task is cancelled (which stops the prefix). */
Result runWithDebug(const WineTarget &target, const QString &program, const QStringList &args,
                    const QString &channels, const Task &task, QString *logFile,
                    int *exitCode = nullptr);
}  // namespace Diagnostics

}  // namespace q4w

#endif
