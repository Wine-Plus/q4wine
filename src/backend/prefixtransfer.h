/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_BACKEND_PREFIXTRANSFER_H
#define Q4WINE_BACKEND_PREFIXTRANSFER_H

#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <optional>

#include "backend/common.h"
#include "backend/runner.h"

namespace q4w {

/*! \brief Moving a prefix with its Q4Wine launchers to another machine.
 *
 * An export is a .tar.zst holding
 *   q4wine-prefix.json   the manifest: prefix settings, runner, folders and
 *                        launchers, the original path, home and user name
 *   icons/...            launcher icon files kept outside the prefix
 *   prefix/...           the prefix directory itself
 *
 * Each operation is split into a database step (GUI thread) and a file step
 * that may run on a worker thread.
 */
namespace PrefixTransfer {

constexpr const char *kManifestName = "q4wine-prefix.json";
constexpr int kFormatVersion = 1;

//! Everything needed to write an export, read from the database.
struct ExportPlan {
  QString prefixPath;
  WineRunner runner;  //!< to stop the prefix's processes first
  QJsonObject manifest;
  QList<QPair<QString, QString>> iconFiles;  //!< archive path -> local file
  //! Leave out Wine's own DLLs and programs (copies of the runner's files);
  //! the import re-creates them with wineboot. Typically halves the archive.
  bool omitWineFiles = true;
};

//! Files Wine copied into the prefix from its build (they carry Wine's
//! "builtin" signature) in the folders a prefix update re-creates (system32,
//! syswow64, winsxs, ...), relative to the prefix. DLLs installed by programs
//! or winetricks don't carry it, and Mono's and Gecko's files are left alone.
QStringList wineBuiltinFiles(const QString &prefixPath, qint64 *totalSize = nullptr);

//! Database step of an export.
std::optional<ExportPlan> planExport(const QString &prefixName, QString *error);
//! File step: stops the prefix's Wine processes, then writes the archive.
Result writeExport(const ExportPlan &plan, const QString &archivePath, const Task &task = {});

//! The manifest of an export archive (validated).
std::optional<QJsonObject> readManifest(const QString &archivePath, QString *error);

//! Where an imported prefix goes unless the user picks a folder.
QString defaultImportDir(const QString &name);

struct ImportResult {
  QString prefixPath;
  QStringList notes;  //!< fix-ups made, for the log
  QMap<QString, QString> icons;  //!< archive path -> installed icon file
};

/*! File step of an import: unpacks into destDir (which must not exist or be
 *  empty), then adapts the prefix to this machine: renames the user profile
 *  to the current user, rewrites the old home folder in the registry and in
 *  links, and drops drive links that don't resolve here. If the export left
 *  out Wine's own files, runner re-creates them (wineboot -u). */
std::optional<ImportResult> unpackImport(const QString &archivePath, const QJsonObject &manifest,
                                         const QString &name, const QString &destDir,
                                         const WineRunner &runner, const Task &task,
                                         QString *error);

/*! Database step of an import: registers the prefix under name with the
 *  given Wine version (empty: Default), and its folders and launchers. */
Result registerImport(const QJsonObject &manifest, const QString &name,
                      const ImportResult &unpacked, const QString &versionName);

//! The version an import should use: the exported one if it exists here.
QString suggestedVersion(const QJsonObject &manifest);

}  // namespace PrefixTransfer
}  // namespace q4w

#endif
