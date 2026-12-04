/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_PREFIXOPTIONS_H
#define Q4WINE_PREFIXOPTIONS_H

#include <QString>
#include <QStringList>

/*! \brief What applies to every program started in a prefix.
 *
 * Stored as JSON in the "options" column of the prefix table (see
 * Prefix::getOptions), set in the prefix settings dialog, and put into effect
 * by q4wine-helper when it builds the command for a launcher. Only what
 * differs from the defaults is stored, so an untouched prefix has no options
 * at all and runs exactly as it did before there were any.
 *
 * Everything here is plain data and string building, without a database or a
 * GUI, so that it can be tested on its own.
 */
struct PrefixOptions {
  //! No network: programs run in a network namespace with only loopback.
  bool blockNetwork = false;
  //! Programs can write to the prefix (and writablePaths) and nowhere else.
  bool protectFiles = false;
  //! Extra directories that stay writable with protectFiles.
  QStringList writablePaths;
  //! Keep Wine from creating menu and desktop entries (winemenubuilder).
  bool noMenuEntries = false;
  //! Virtual desktop size, "1024x768", for launchers that set none.
  QString desktop;
  //! WINEDLLOVERRIDES for every program, "d3d9=n,b;dinput8=n".
  QString dllOverrides;
  //! Environment variables, one "NAME=value" each.
  QStringList env;

  bool isDefault() const;
  bool wantsSandbox() const { return blockNetwork || protectFiles; }

  //! Empty for the defaults, so that nothing needs to be stored then.
  QString toJson() const;
  static PrefixOptions fromJson(const QString &json);

  /*! \brief Why a line cannot be used as an environment variable.
   *
   * The line ends up inside a shell command, possibly inside a quoted one,
   * so quotes, backslashes, backticks and dollar signs are not accepted in
   * it rather than escaped three levels deep.
   *
   * \return An empty string if the line is fine.
   */
  static QString envLineError(const QString &line);

  //! The first complaint about env, desktop or dllOverrides; empty if none.
  QString validationError() const;

  //! "NAME='value'" for each usable line of env.
  QStringList envAssignments() const;

  /*! \brief The value for WINEDLLOVERRIDES, quoted for the shell.
   *
   * \param launcherOverrides What the launcher itself asks for, with or
   *        without quotes around it; it comes last and so wins.
   * \return Empty if there is nothing to override.
   */
  QString mergedDllOverrides(const QString &launcherOverrides) const;

  /*! \brief The bubblewrap command to put in front of the program.
   *
   * \param bwrap      Path of the bwrap binary.
   * \param prefixPath The prefix directory; it need not exist yet.
   * \param runtimeDir XDG_RUNTIME_DIR, where the sound and display servers
   *                   have their sockets; may be empty.
   * \return Empty if no sandbox is asked for, else the command with a
   *         trailing space. Paths are single-quoted; one that contains a
   *         single quote is left out.
   */
  QString sandboxCommand(const QString &bwrap, const QString &prefixPath,
                         const QString &runtimeDir) const;
};

#endif  // Q4WINE_PREFIXOPTIONS_H
