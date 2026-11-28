/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_BACKEND_RUNNER_H
#define Q4WINE_BACKEND_RUNNER_H

#include <QList>
#include <QString>
#include <optional>

#include "backend/common.h"

namespace q4w {

class ComponentRepository;
class Downloader;
struct ComponentInfo;

/*! \brief A Wine build that can run prefixes.
 *
 * Paths map 1:1 onto Q4Wine's `versions` table columns, so a runner can be
 * registered as a version and used by existing prefixes unchanged.
 */
struct WineRunner {
  enum class Kind { System, Managed, Custom };

  QString name;
  Kind kind = Kind::Custom;
  QString root;        //!< build root (contains bin/), empty for some system layouts
  QString wine;        //!< wine executable (WINE / WINELOADER)
  QString wineserver;  //!< wineserver executable
  QString dllPath32;   //!< 32-bit PE/unix DLL dir, may be empty (pure WoW64)
  QString dllPath64;   //!< 64-bit DLL dir
  bool proton = false;

  bool isValid() const;
  QString kindName() const;
  //! "wine-11.22 (Staging)" etc., runs `wine --version` (cached per instance use).
  QString queryVersion(int timeoutMs = 10000) const;

  //! Detect a Wine build rooted at dir (plain, Proton dist/ or files/ layouts).
  static std::optional<WineRunner> fromRoot(const QString &dir, Kind kind,
                                            const QString &name = QString());
  //! Wine found on PATH (WineHQ /opt/wine-*, distro packages).
  static std::optional<WineRunner> system();
};

/*! \brief Discovers, installs and removes managed runners.
 *
 * Managed runners live in Paths::runnersDir()/<name>/. Installation downloads
 * the archive listed in the components repository, verifies its checksum,
 * extracts into a staging directory and moves the build into place.
 */
class RunnerManager {
 public:
  explicit RunnerManager(const QString &runnersDir = QString());

  QString runnersDir() const { return dir_; }

  //! Managed runners (sorted by name) followed by the system runner, if any.
  QList<WineRunner> installed() const;
  std::optional<WineRunner> findInstalled(const QString &name) const;
  bool isInstalled(const QString &name) const;

  Result install(const ComponentRepository &repo, const ComponentInfo &info,
                 const Downloader &downloader, const Task &task = {}) const;

  /*! Replace an installed runner with the repository's current build of the
   *  same name (e.g. a rebuild with new fixes). The new build is unpacked
   *  first and swapped in, so the old one stays if anything fails. Paths
   *  don't change, so prefixes and versions keep working. */
  Result update(const ComponentRepository &repo, const ComponentInfo &info,
                const Downloader &downloader, const Task &task = {}) const;

  enum class UpdateState {
    UpToDate,   //!< the repository has the build that is installed
    Available,  //!< the repository has a different build of this name
    Unknown,    //!< installed before builds were recorded; can be reinstalled
    NotListed,  //!< not a managed runner, or not in the repository
  };
  //! Compares the installed build with the repository's (fetches its manifest).
  UpdateState updateState(const ComponentRepository &repo, const QString &name,
                          QString *error = nullptr) const;
  //! Checksum of the installed archive, if recorded at install time.
  QString installedChecksum(const QString &name) const;
  Result remove(const QString &name) const;

 private:
  Result installBuild(const ComponentRepository &repo, const ComponentInfo &info,
                      const Downloader &downloader, const Task &task, bool replace) const;
  QString dir_;
};

}  // namespace q4w

#endif
