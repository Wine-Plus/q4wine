/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_GUI_PREFIXTRANSFERDIALOGS_H
#define Q4WINE_GUI_PREFIXTRANSFERDIALOGS_H

#include <QString>

class QWidget;

/*! Export a prefix with its launchers and settings to a .tar.zst
 *  (q4w::PrefixTransfer): asks for the file, then shows progress. */
void exportPrefixToArchive(QWidget *parent, const QString &prefixName);

/*! Import a prefix archive as a new prefix: asks for the file, the name,
 *  folder and Wine version, then unpacks and registers it. Returns the new
 *  prefix's name, or an empty string if nothing was imported. */
QString importPrefixFromArchive(QWidget *parent);

#endif
