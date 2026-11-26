/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_GUI_TASKPANEL_H
#define Q4WINE_GUI_TASKPANEL_H

#include <QWidget>

class BackgroundTask;
class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QToolButton;

/*! \brief Compact status strip for a BackgroundTask:
 *  [status text] [progress bar] [Cancel] [Log▾], with an expandable log. */
class TaskPanel : public QWidget {
  Q_OBJECT
 public:
  explicit TaskPanel(BackgroundTask *task, QWidget *parent = nullptr);

  void appendLog(const QString &line);
  void setStatus(const QString &text);
  QString logText() const;

 private slots:
  void onStarted(const QString &title);
  void onProgress(qint64 done, qint64 total);
  void onFinished(bool ok, const QString &error);

 private:
  QLabel *status_;
  QProgressBar *bar_;
  QToolButton *cancel_;
  QToolButton *toggleLog_;
  QPlainTextEdit *log_;
};

#endif
