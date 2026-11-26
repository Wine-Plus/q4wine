/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_BACKEND_WINETOOL_H
#define Q4WINE_BACKEND_WINETOOL_H

#include <QMap>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

#include "backend/common.h"
#include "backend/runner.h"

namespace q4w {

//! Where and with what a Wine command runs.
struct WineTarget {
  QString prefixPath;
  QString arch;  //!< "win32"/"win64"/empty; only used when creating a prefix
  WineRunner runner;
  QMap<QString, QString> env;  //!< extra environment (wins over defaults)
};

struct CommandResult {
  int exitCode = -1;
  bool crashed = false;
  bool timedOut = false;
  bool cancelled = false;
  QString output;  //!< merged stdout+stderr

  bool ok() const { return !crashed && !timedOut && !cancelled && exitCode == 0; }
  QString describe() const;
};

/*! \brief Runs Wine and Wine tools without a shell.
 *
 * argv and environment are passed directly to QProcess. Used by the backend
 * for wineboot, reg, wineserver, winetricks... The interactive program
 * launcher (q4wine-helper with run-string templates) is intentionally left
 * untouched.
 */
namespace WineTool {
QProcessEnvironment environment(const WineTarget &target);

//! Run an arbitrary program with the Wine environment (e.g. winetricks).
CommandResult runProgram(const WineTarget &target, const QString &program,
                         const QStringList &args, const Task &task = {},
                         int timeoutMs = -1, const QString &workDir = QString());

//! `wine <args...>`
CommandResult wine(const WineTarget &target, const QStringList &args,
                   const Task &task = {}, int timeoutMs = -1);

//! `wineserver <args...>`
CommandResult wineserver(const WineTarget &target, const QStringList &args,
                         int timeoutMs = 60000);

//! Create or update a prefix: `wineboot -i` (or -u) then wait for wineserver.
CommandResult wineboot(const WineTarget &target, bool update = false,
                       const Task &task = {});

//! Stop all processes of the prefix (`wineserver -k`, then wait).
CommandResult killPrefix(const WineTarget &target);

/*! Import registry content (REGEDIT4 text) via `wine regedit /S`.
 *  Content is written to a temp file inside the prefix so it is reachable
 *  even without a Z: drive. */
CommandResult importRegistry(const WineTarget &target, const QString &regContent,
                             const Task &task = {});

/*! Read one value (via `reg export`, which is Unicode-safe); empty if absent.
 *  REG_SZ values are unescaped, DWORDs returned in decimal, binary raw. */
QString queryRegistry(const WineTarget &target, const QString &key,
                      const QString &value);
//! Parse a value out of .reg text for the given key (exposed for tests).
QString parseRegValue(const QString &regText, const QString &key, const QString &value);

//! Set the Windows version (`winecfg -v <ver>`, e.g. win10, win7, winxp).
CommandResult setWindowsVersion(const WineTarget &target, const QString &version);
}  // namespace WineTool

}  // namespace q4w

#endif
