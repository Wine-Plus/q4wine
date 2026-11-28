/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_GUI_RUNNERSDIALOG_H
#define Q4WINE_GUI_RUNNERSDIALOG_H

#include <QDialog>
#include <QHash>

#include "backend/componentrepository.h"

class BackgroundTask;
class QAction;
class QComboBox;
class QLineEdit;
class QTreeWidget;
class QTreeWidgetItem;
class TaskPanel;

/*! \brief Wine runner manager: installed builds and the components
 *  repository in one tree. Installing registers the build as a Q4Wine
 *  version, so it shows up in the existing prefix settings. */
class RunnersDialog : public QDialog {
  Q_OBJECT
 public:
  explicit RunnersDialog(QWidget *parent = nullptr);

  //! True if versions were added/removed (callers refresh their lists).
  bool versionsChanged() const { return versionsChanged_; }

 private slots:
  void refreshRepository();
  void populate();
  void install();
  void remove();
  void registerSelected();
  void updateSelected();
  void updateActions();

 private:
  QTreeWidgetItem *selected() const;
  void done(int r) override;

  BackgroundTask *task_;
  TaskPanel *panel_;
  QTreeWidget *tree_;
  QLineEdit *filter_;
  QComboBox *channel_;
  QComboBox *type_;
  QAction *refreshAction_, *installAction_, *removeAction_, *registerAction_, *updateAction_;
  QHash<QString, int> updates_;  //!< runner name -> q4w::RunnerManager::UpdateState
  q4w::ComponentRepository repo_;
  bool versionsChanged_ = false;
};

#endif
