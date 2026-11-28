/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_GUI_WINEPLUSWIDGET_H
#define Q4WINE_GUI_WINEPLUSWIDGET_H

#include <QGroupBox>

#include "backend/runner.h"

class BackgroundTask;
class QLabel;
class QPushButton;
class TaskPanel;

/*! \brief "Install Wine-Plus" box: downloads the newest stable Wine-Plus
 *  runner and registers it as a Q4Wine version.
 *
 * Used by the first startup wizard and when no working Wine is configured,
 * so Q4Wine-Plus can be installed on its own and fetch Wine itself.
 */
class WinePlusWidget : public QGroupBox {
  Q_OBJECT
 public:
  //! systemWine: the Wine found on PATH, empty if there is none.
  //! intro: say whether Wine was found (off when the caller already explains it).
  explicit WinePlusWidget(const QString &systemWine, bool intro = true, QWidget *parent = nullptr);

  bool isRunning() const;

 public slots:
  void install();

 signals:
  //! The runner is installed and registered as a version under its own name.
  void installed(const q4w::WineRunner &runner);
  void runningChanged(bool running);

 private:
  BackgroundTask *task_;
  TaskPanel *panel_;
  QLabel *info_;
  QPushButton *button_;
};

/*! Install Wine-Plus and make it the Default version, in a small dialog.
 *  Returns true if it was installed. */
bool installWinePlusAsDefault(QWidget *parent, const QString &reason);

#endif
