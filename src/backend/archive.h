/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_BACKEND_ARCHIVE_H
#define Q4WINE_BACKEND_ARCHIVE_H

#include <QString>
#include <QStringList>

#include "backend/common.h"

namespace q4w::Archive {

/*! \brief Extract any archive format libarchive understands into destDir.
 *
 * Entries with absolute paths or ".." components are rejected, and nothing is
 * written through a symlink (ARCHIVE_EXTRACT_SECURE_SYMLINKS). Symlinks
 * themselves are restored as-is (Wine prefixes need dosdevices/z: -> /).
 * topLevel receives the distinct first path components seen.
 * progress reports compressed bytes consumed / archive size.
 */
Result extract(const QString &archivePath, const QString &destDir,
               const Task &task = {}, QStringList *topLevel = nullptr);

/*! \brief Create a tar archive of srcDir's contents (paths relative to srcDir).
 *
 * The compression filter is chosen from the file suffix: .tar.zst, .tar.xz,
 * .tar.gz or .tar. Symlinks are stored as links, never followed.
 * exclude: relative paths (files or directories) to skip.
 * progress reports bytes of file data written / total (pre-computed).
 */
Result create(const QString &srcDir, const QString &archivePath,
              const QStringList &exclude = {}, const Task &task = {});

//! List entry paths (for tests and inspection).
QStringList list(const QString &archivePath, QString *error = nullptr);

}  // namespace q4w::Archive

#endif
