/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "backend/paths.h"

#include <QDir>
#include <QStandardPaths>

namespace q4w::Paths {

namespace {
QString fromEnvOr(const char *var, QStandardPaths::StandardLocation loc) {
  const QString env = qEnvironmentVariable(var);
  if (!env.isEmpty()) return QDir::cleanPath(env);
  return QDir::cleanPath(QStandardPaths::writableLocation(loc) + "/q4wine");
}
}  // namespace

QString dataRoot() {
  return fromEnvOr("Q4WINE_DATA_HOME", QStandardPaths::GenericDataLocation);
}

QString cacheRoot() {
  return fromEnvOr("Q4WINE_CACHE_HOME", QStandardPaths::GenericCacheLocation);
}

QString configRoot() {
  return fromEnvOr("Q4WINE_CONFIG_HOME", QStandardPaths::GenericConfigLocation);
}

QString runnersDir() { return dataRoot() + "/runners"; }

QString componentsDir(const QString &type) {
  return dataRoot() + "/components/" + type;
}

QString snapshotsDir() { return dataRoot() + "/snapshots"; }

QString userRecipesDir() { return dataRoot() + "/recipes"; }

QString downloadsDir() { return cacheRoot() + "/downloads"; }

QString repositoryCacheDir() { return cacheRoot() + "/repositories"; }

QString databaseFile() { return configRoot() + "/db/generic.dat"; }

QString ensure(const QString &dir) {
  QDir().mkpath(dir);
  return dir;
}

}  // namespace q4w::Paths
