/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_GUI_BACKGROUNDTASK_H
#define Q4WINE_GUI_BACKGROUNDTASK_H

#include <QObject>
#include <QThread>
#include <QVariant>
#include <atomic>
#include <functional>
#include <memory>

#include "backend/common.h"

/*! \brief Runs one backend operation on a worker thread.
 *
 * The job receives a q4w::Task whose callbacks are forwarded to the GUI
 * thread as signals. Database access must stay in the GUI thread: do it in
 * the finished() handler, not inside the job.
 */
class BackgroundTask : public QObject {
  Q_OBJECT
 public:
  using Job = std::function<q4w::Result(const q4w::Task &)>;

  explicit BackgroundTask(QObject *parent = nullptr);
  ~BackgroundTask() override;

  bool isRunning() const;
  //! Start a job; returns false if another job is still running.
  bool start(const QString &title, Job job);

 public slots:
  void cancel();

 signals:
  void started(const QString &title);
  void progress(qint64 done, qint64 total);
  void logLine(const QString &line);
  void finished(bool ok, const QString &error);

 private:
  QThread *thread_ = nullptr;
  bool busy_ = false;
  std::shared_ptr<std::atomic_bool> cancel_;
};

#endif
