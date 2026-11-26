/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_GUI_RECIPESDIALOG_H
#define Q4WINE_GUI_RECIPESDIALOG_H

#include <QDialog>
#include <QList>

#include "backend/recipes.h"

class BackgroundTask;
class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QTextBrowser;
class QTreeWidget;
class TaskPanel;

/*! \brief Browse installation recipes and run one into a new or existing
 *  prefix; launchers are added to Q4Wine afterwards. */
class RecipesDialog : public QDialog {
  Q_OBJECT
 public:
  explicit RecipesDialog(const QString &defaultPrefix = QString(), QWidget *parent = nullptr);

  bool databaseChanged() const { return databaseChanged_; }

 private slots:
  void reload();
  void selectionChanged();
  void run();
  void updateButtons();

 private:
  const q4w::Recipe *current() const;
  void done(int r) override;

  QList<q4w::Recipe> recipes_;
  BackgroundTask *task_;
  TaskPanel *panel_;
  QTreeWidget *list_;
  QTextBrowser *details_;
  QRadioButton *newPrefix_, *existingPrefix_;
  QLineEdit *prefixName_;
  QComboBox *runner_, *prefixes_;
  QCheckBox *snapshot_;
  QFormLayout *filesForm_;
  QWidget *filesBox_;
  QList<QLineEdit *> fileEdits_;
  QPushButton *run_;
  bool databaseChanged_ = false;
};

#endif
