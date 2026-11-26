/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_BACKEND_COMPONENTREPOSITORY_H
#define Q4WINE_BACKEND_COMPONENTREPOSITORY_H

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <optional>

#include "backend/common.h"

namespace q4w {

//! One entry of the components index (runners, dxvk, vkd3d, ...).
struct ComponentInfo {
  QString name;
  QString category;     //!< "runners", "dxvk", "vkd3d", "nvapi", ...
  QString subCategory;  //!< for runners: "wine" or "proton"
  QString channel;      //!< "stable", "rc", "unstable"
  qint64 date = 0;      //!< unix time, 0 if unknown
};

struct ComponentFile {
  QString fileName;
  QUrl url;
  QString md5;
  QString rename;
  qint64 size = -1;
  QString architecture;  //!< optional host architecture filter
};

struct ComponentManifest {
  QString name;
  QString provider;
  QString channel;
  QList<ComponentFile> files;
  QList<QPair<QString, QString>> renames;  //!< Post: rename source -> dest

  //! First file matching the host architecture (or without a filter).
  std::optional<ComponentFile> fileForHost() const;
};

/*! \brief Client for a Bottles-compatible components repository.
 *
 * The index is a YAML map name -> {Category, Sub-category, Channel, Date};
 * manifests live at <base>/<Category>/[<Sub-category>/]<name>.yml.
 * By default the public bottlesdevs/components repository (commit-pinned)
 * is used; Q4WINE_COMPONENTS_REPO overrides it (http(s):// or file://).
 * Successful fetches are cached and used when offline.
 */
class ComponentRepository {
 public:
  explicit ComponentRepository(const QList<QUrl> &sources = defaultSources(),
                               const QString &cacheDir = QString());

  static QList<QUrl> defaultSources();

  //! Load the index (network first unless offline, then cache).
  Result refresh(bool offline = false);

  QList<ComponentInfo> components(const QString &category,
                                  const QString &subCategory = QString()) const;
  std::optional<ComponentInfo> find(const QString &name) const;
  std::optional<ComponentManifest> manifest(const ComponentInfo &info,
                                            QString *error = nullptr,
                                            bool offline = false) const;

  bool isLoaded() const { return !index_.isEmpty(); }
  QUrl activeSource() const { return active_; }

  static QList<ComponentInfo> parseIndex(const QByteArray &yaml, QString *error);
  static std::optional<ComponentManifest> parseManifest(const QByteArray &yaml,
                                                        QString *error);

 private:
  QString cacheFile(const QUrl &source, const QString &relative) const;
  bool fetchCached(const QUrl &source, const QString &relative, bool offline,
                   QByteArray *data, QString *error) const;

  QList<QUrl> sources_;
  QString cacheDir_;
  QList<ComponentInfo> index_;
  QUrl active_;
};

}  // namespace q4w

#endif
