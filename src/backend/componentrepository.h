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
  QUrl source;          //!< repository the entry was read from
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
 * `sources` are alternatives: the first one that works is used.
 *
 * Extra repositories (e.g. your own Wine builds) are loaded in addition and
 * merged into the index; each entry remembers where it came from. The
 * Wine-Plus repository is always one of them (unless Q4WINE_NO_WINE_PLUS=1);
 * others are listed one URL per line in <config>/repositories (see
 * addExtraSource()) and in Q4WINE_EXTRA_REPOS (whitespace separated).
 *
 * Successful fetches are cached and used when offline.
 */
class ComponentRepository {
 public:
  //! Default sources plus the configured extra repositories.
  ComponentRepository();
  explicit ComponentRepository(const QList<QUrl> &sources,
                               const QString &cacheDir = QString(),
                               const QList<QUrl> &extraSources = {});

  static QList<QUrl> defaultSources();
  //! The Wine-Plus runner repository, loaded as a built-in extra repository.
  static QUrl winePlusSource();
  static bool winePlusEnabled();

  //! Extra repositories from the config file and Q4WINE_EXTRA_REPOS.
  static QList<QUrl> extraSources();
  //! Extra repositories from the config file only (editable list).
  static QList<QUrl> configuredExtraSources();
  static Result addExtraSource(const QUrl &url);
  static Result removeExtraSource(const QUrl &url);
  static QString extraSourcesFile();

  //! Load the index (network first unless offline, then cache).
  Result refresh(bool offline = false);

  QList<ComponentInfo> components(const QString &category,
                                  const QString &subCategory = QString()) const;
  std::optional<ComponentInfo> find(const QString &name) const;
  //! The newest stable Wine-Plus runner in the loaded index: what Q4Wine
  //! offers to install when it is set up.
  std::optional<ComponentInfo> recommendedRunner() const;
  std::optional<ComponentManifest> manifest(const ComponentInfo &info,
                                            QString *error = nullptr,
                                            bool offline = false) const;

  bool isLoaded() const { return !index_.isEmpty(); }
  QUrl activeSource() const { return active_; }
  //! Problems with extra repositories during the last refresh (non-fatal).
  QStringList warnings() const { return warnings_; }

  static QList<ComponentInfo> parseIndex(const QByteArray &yaml, QString *error);
  static std::optional<ComponentManifest> parseManifest(const QByteArray &yaml,
                                                        QString *error);

 private:
  QString cacheFile(const QUrl &source, const QString &relative) const;
  bool fetchCached(const QUrl &source, const QString &relative, bool offline,
                   QByteArray *data, QString *error) const;

  bool loadIndex(const QUrl &source, bool offline, QList<ComponentInfo> *out,
                 QString *error) const;

  QList<QUrl> sources_;
  QList<QUrl> extras_;
  QStringList warnings_;
  QString cacheDir_;
  QList<ComponentInfo> index_;
  QUrl active_;
};

}  // namespace q4w

#endif
