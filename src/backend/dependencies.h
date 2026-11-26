/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_BACKEND_DEPENDENCIES_H
#define Q4WINE_BACKEND_DEPENDENCIES_H

#include <QList>
#include <QString>
#include <QStringList>
#include <memory>

#include "backend/common.h"
#include "backend/winetool.h"

namespace q4w {

struct Dependency {
  QString id;        //!< provider-specific identifier, e.g. winetricks verb "dotnet48"
  QString title;     //!< human readable description
  QString category;  //!< "dlls", "fonts", "apps", "settings", ...
  bool cached = false;  //!< installer files already downloaded
};

/*! \brief Source of installable runtime dependencies for a prefix.
 *
 * The first implementation wraps winetricks (the established tool, already
 * used by Q4Wine). Other providers (e.g. Bottles-style manifests) can be
 * added behind the same interface.
 */
class DependencyProvider {
 public:
  virtual ~DependencyProvider() = default;
  virtual QString id() const = 0;
  virtual QString displayName() const = 0;
  //! Usable on this system? Fills *why otherwise.
  virtual bool isAvailable(QString *why = nullptr) const = 0;
  virtual QList<Dependency> catalog(const Task &task = {}) const = 0;
  virtual QStringList installed(const WineTarget &target) const = 0;
  virtual Result install(const WineTarget &target, const QStringList &ids,
                         const Task &task = {}) const = 0;
};

class WinetricksProvider : public DependencyProvider {
 public:
  //! binary: explicit path; default = Q4Wine's own copy, then PATH.
  explicit WinetricksProvider(const QString &binary = QString());

  QString id() const override { return QStringLiteral("winetricks"); }
  QString displayName() const override { return QStringLiteral("winetricks"); }
  bool isAvailable(QString *why = nullptr) const override;
  QList<Dependency> catalog(const Task &task = {}) const override;
  QStringList installed(const WineTarget &target) const override;
  Result install(const WineTarget &target, const QStringList &ids,
                 const Task &task = {}) const override;

  QString binary() const { return binary_; }
  QString version() const;

  //! Parse `winetricks list-all` output (exposed for tests).
  static QList<Dependency> parseListAll(const QString &output);
  //! Verbs recorded in <prefix>/winetricks.log, in order, deduplicated.
  static QStringList parseLog(const QString &logText);
  //! Verb names are restricted to winetricks' own charset (no options).
  static bool isValidVerb(const QString &verb);

 private:
  QString binary_;
};

//! All providers known to the backend, in preference order.
QList<std::shared_ptr<DependencyProvider>> dependencyProviders();

}  // namespace q4w

#endif
