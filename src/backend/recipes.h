/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_BACKEND_RECIPES_H
#define Q4WINE_BACKEND_RECIPES_H

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <optional>

#include "backend/common.h"
#include "backend/winetool.h"

namespace q4w {

/*! \brief One installation step of a recipe.
 *
 * action:
 *   install   run an installer (.exe/.msi) from `url` (verified with sha256)
 *             or from a file the user supplies (`local: true`)
 *   winetricks  install `verbs`
 *   windows   set the Windows version (`version`)
 *   registry  import `reg` (REGEDIT4 text)
 *   override  set DLL overrides (`dlls`: name -> "native,builtin" etc.)
 *   component enable a DLL component (`type`: dxvk|vkd3d, `version` or "latest")
 *   wine      run a Wine program (`program`, `arguments`), e.g. regsvr32
 */
struct RecipeStep {
  QString action;
  QString label;
  // install
  QUrl url;
  QString sha256;
  QString fileName;
  bool local = false;
  QString localPrompt;  //!< shown when asking for the local file
  QStringList localPatterns;  //!< file dialog filters, e.g. "setup*.exe"
  QStringList arguments;
  QList<int> successCodes{0};
  // winetricks
  QStringList verbs;
  // windows / component
  QString version;
  QString type;
  // registry
  QString reg;
  // override
  QMap<QString, QString> dlls;
  // wine
  QString program;
};

struct RecipeLauncher {
  QString name;
  QString path;  //!< Windows path, e.g. C:\Program Files\App\app.exe
  QString arguments;
  QString folder;  //!< Q4Wine folder, default "Programs"
  QString description;
};

struct Recipe {
  QString id;
  QString name;
  QString description;
  QString category;
  QString notes;  //!< known issues / tips, shown before running
  QString sourceFile;
  // Prefix defaults when the recipe creates a prefix.
  QString arch = QStringLiteral("win64");
  QString windows;  //!< e.g. win10
  QString runnerHint;
  QStringList dependencies;  //!< winetricks verbs installed before steps
  QList<RecipeStep> steps;
  QList<RecipeLauncher> launchers;
  QStringList checkFiles;  //!< Windows paths that must exist afterwards

  //! Steps needing a user-supplied file, in order.
  QList<int> localSteps() const;
};

struct RecipeOutcome {
  QList<RecipeLauncher> launchers;  //!< to register (resolved exec/workdir below)
  QStringList launcherExecs;        //!< unix paths matching launchers
  QStringList warnings;
};

namespace Recipes {
//! Parse and validate. Errors list every problem found.
std::optional<Recipe> parse(const QByteArray &yaml, QStringList *errors,
                            const QString &sourceFile = QString());
std::optional<Recipe> load(const QString &file, QStringList *errors);

//! Bundled recipe directories (installed data dir, source tree in dev builds).
QStringList searchPaths();
//! All valid recipes from searchPaths() + the user dir; later dirs override ids.
QList<Recipe> available(QStringList *problems = nullptr);

//! Convert C:\... to a path inside the prefix (case-insensitive lookup).
QString toUnixPath(const QString &prefixPath, const QString &windowsPath);

/*! Run a recipe against an existing, initialised prefix.
 *  localFiles maps step index -> file chosen by the user.
 *  Does not touch the Q4Wine database: callers register outcome.launchers. */
Result run(const Recipe &recipe, const WineTarget &target,
           const QMap<int, QString> &localFiles, const Task &task,
           RecipeOutcome *outcome);
}  // namespace Recipes

}  // namespace q4w

#endif
