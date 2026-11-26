/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "backgroundtask.h"

#include <QPointer>

BackgroundTask::BackgroundTask(QObject *parent) : QObject(parent) {
  // Connected first, so handlers of finished() may start the next job.
  connect(this, &BackgroundTask::finished, this, [this]() { busy_ = false; });
}

BackgroundTask::~BackgroundTask() {
  if (thread_) {
    if (cancel_) *cancel_ = true;
    thread_->wait();
    delete thread_;
  }
}

bool BackgroundTask::isRunning() const { return busy_; }

void BackgroundTask::cancel() {
  if (cancel_) *cancel_ = true;
}

bool BackgroundTask::start(const QString &title, Job job) {
  if (busy_) return false;
  if (thread_) {  // previous job has reported; its thread is about to exit
    thread_->wait();
    delete thread_;
    thread_ = nullptr;
  }
  cancel_ = std::make_shared<std::atomic_bool>(false);
  auto cancelFlag = cancel_;
  QPointer<BackgroundTask> self(this);

  thread_ = QThread::create([self, job = std::move(job), cancelFlag]() {
    q4w::Task task;
    task.cancel = cancelFlag.get();
    task.log = [self](const QString &line) {
      if (self) QMetaObject::invokeMethod(self, "logLine", Qt::QueuedConnection, Q_ARG(QString, line));
    };
    task.progress = [self](qint64 done, qint64 total) {
      if (self)
        QMetaObject::invokeMethod(self, "progress", Qt::QueuedConnection, Q_ARG(qint64, done),
                                  Q_ARG(qint64, total));
    };
    q4w::Result result;
    try {
      result = job(task);
    } catch (const std::exception &e) {
      result = q4w::Result::failure(QString::fromLocal8Bit(e.what()));
    }
    if (self)
      QMetaObject::invokeMethod(self, "finished", Qt::QueuedConnection, Q_ARG(bool, result.ok),
                                Q_ARG(QString, result.error));
  });
  busy_ = true;
  emit started(title);
  thread_->start();
  return true;
}
