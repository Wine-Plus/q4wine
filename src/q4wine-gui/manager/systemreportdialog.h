/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_GUI_SYSTEMREPORTDIALOG_H
#define Q4WINE_GUI_SYSTEMREPORTDIALOG_H

#include <QDialog>

class BackgroundTask;
class QTreeWidget;
class TaskPanel;

//! Host health check (Wine runners, graphics, tools) in a compact tree.
class SystemReportDialog : public QDialog {
  Q_OBJECT
 public:
  explicit SystemReportDialog(QWidget *parent = nullptr);

 private slots:
  void refresh();
  void copy();

 private:
  BackgroundTask *task_;
  TaskPanel *panel_;
  QTreeWidget *tree_;
  QString text_;
};

#endif
