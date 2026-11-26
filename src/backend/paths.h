/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_BACKEND_PATHS_H
#define Q4WINE_BACKEND_PATHS_H

#include <QString>

namespace q4w {

/*! \brief On-disk locations used by the backend (XDG based).
 *
 * Data:   $XDG_DATA_HOME/q4wine/{runners,components,snapshots,recipes}
 * Cache:  $XDG_CACHE_HOME/q4wine/{downloads,repositories}
 * Config: $XDG_CONFIG_HOME/q4wine (shared with the existing Q4Wine settings)
 *
 * Q4WINE_DATA_HOME / Q4WINE_CACHE_HOME override the roots (used by tests and
 * for portable setups).
 */
namespace Paths {
QString dataRoot();
QString cacheRoot();
QString configRoot();

QString runnersDir();
QString componentsDir(const QString &type);  // e.g. "dxvk", "vkd3d"
QString snapshotsDir();
QString userRecipesDir();
QString downloadsDir();
QString repositoryCacheDir();
QString databaseFile();  // Q4Wine's SQLite DB (~/.config/q4wine/db/generic.dat)

//! Create the directory (and parents); returns the path.
QString ensure(const QString &dir);
}  // namespace Paths

}  // namespace q4w

#endif
