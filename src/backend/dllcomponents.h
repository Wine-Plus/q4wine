/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_BACKEND_DLLCOMPONENTS_H
#define Q4WINE_BACKEND_DLLCOMPONENTS_H

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

#include "backend/common.h"
#include "backend/winetool.h"

namespace q4w {

class ComponentRepository;
class Downloader;
struct ComponentInfo;

//! A family of DLL-replacement components (DXVK, VKD3D-Proton, ...).
struct DllComponentType {
  QString id;            //!< repository category: "dxvk", "vkd3d"
  QString displayName;   //!< "DXVK"
  QStringList dlls;      //!< base names without .dll
  QStringList dirs64;    //!< subdirs with 64-bit DLLs
  QStringList dirs32;    //!< subdirs with 32-bit DLLs

  static QList<DllComponentType> all();
  static std::optional<DllComponentType> byId(const QString &id);
};

//! What is enabled in a prefix (stored in <prefix>/.q4wine/components.json).
struct DllComponentState {
  QString type;
  QString version;
  QDateTime installed;
  QStringList files;    //!< prefix-relative DLL paths written
  QStringList backups;  //!< prefix-relative paths of backed-up originals
};

/*! \brief Download component versions and enable/disable them per prefix.
 *
 * Enabling copies the version's DLLs into system32 (and syswow64 for 64-bit
 * prefixes), backs up the files they replace as <dll>.q4wine-orig, and sets
 * native overrides in HKCU\Software\Wine\DllOverrides with a single registry
 * import. Disabling restores the backups and removes the overrides.
 */
class DllComponentManager {
 public:
  explicit DllComponentManager(const QString &root = QString());

  QString versionsDir(const QString &type) const;
  QStringList installedVersions(const QString &type) const;  //!< newest name first
  bool hasVersion(const QString &type, const QString &version) const;

  Result downloadVersion(const ComponentRepository &repo, const ComponentInfo &info,
                         const Downloader &downloader, const Task &task = {}) const;
  Result removeVersion(const QString &type, const QString &version) const;

  static std::optional<DllComponentState> state(const QString &prefixPath, const QString &type);
  static QList<DllComponentState> states(const QString &prefixPath);

  Result enable(const WineTarget &target, const QString &type, const QString &version,
                const Task &task = {}) const;
  Result disable(const WineTarget &target, const QString &type, const Task &task = {}) const;

  //! Registry text that sets (or with remove=true deletes) the overrides.
  static QString overridesReg(const QStringList &dlls, bool remove);

 private:
  QString root_;
};

}  // namespace q4w

#endif
