/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_BACKEND_DATABASE_H
#define Q4WINE_BACKEND_DATABASE_H

#include <QList>
#include <QString>
#include <optional>

#include "backend/common.h"
#include "backend/runner.h"

namespace q4w {

//! A prefix as stored in Q4Wine's `prefix` table, with its resolved runner.
struct PrefixRecord {
  int id = -1;
  QString name;
  QString path;
  QString arch;  //!< "win32", "win64" or empty (Wine default)
  int versionId = -1;
  QString versionName;
  WineRunner runner;  //!< resolved from versions row or legacy prefix columns
};

/*! \brief Thin bridge to Q4Wine's existing SQLite schema.
 *
 * Uses the default Qt SQL connection when it is already open (inside the
 * GUI), otherwise opens Paths::databaseFile() (CLI, tools). The schema is
 * only read and extended with rows; tables are never altered here.
 */
namespace Database {
Result ensureOpen();

QList<PrefixRecord> prefixes();
std::optional<PrefixRecord> prefix(const QString &name);

//! Insert or update a `versions` row named runner.name. Returns the row id.
int registerRunner(const WineRunner &runner, QString *error = nullptr);
//! Remove the `versions` row for a runner unless a prefix still uses it.
Result unregisterRunner(const QString &name);
//! Names of prefixes whose version_id points at the named version.
QStringList prefixesUsingVersion(const QString &name);
//! The Wine build behind a version (by name; empty means Default).
std::optional<WineRunner> versionRunner(const QString &versionName, const QString &arch = QString());
//! Point a prefix at a version (by name).
Result setPrefixVersion(const QString &prefixName, const QString &versionName);

//! Add a launcher ("icon") to a prefix folder, creating the folder if needed.
Result addLauncher(const QString &prefixName, const QString &folder,
                   const QString &name, const QString &exec,
                   const QString &args, const QString &workdir,
                   const QString &description = QString());

//! Register a new prefix row (path must exist).
Result addPrefix(const QString &name, const QString &path, const QString &arch,
                 const QString &versionName);
}  // namespace Database

}  // namespace q4w

#endif
