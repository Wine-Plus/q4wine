/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "taskpanel.h"

#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QTime>
#include <QToolButton>
#include <QVBoxLayout>

#include "backgroundtask.h"

TaskPanel::TaskPanel(BackgroundTask *task, QWidget *parent) : QWidget(parent) {
  status_ = new QLabel(tr("Ready"), this);
  status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  // Long status lines must clip, not widen the dialog.
  status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  bar_ = new QProgressBar(this);
  bar_->setMaximumHeight(16);
  bar_->setMaximumWidth(220);
  bar_->setVisible(false);
  cancel_ = new QToolButton(this);
  cancel_->setIcon(QIcon::fromTheme("process-stop"));
  cancel_->setToolTip(tr("Cancel the running operation"));
  cancel_->setAutoRaise(true);
  cancel_->setVisible(false);
  toggleLog_ = new QToolButton(this);
  toggleLog_->setText(tr("Log"));
  toggleLog_->setCheckable(true);
  toggleLog_->setAutoRaise(true);
  toggleLog_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  toggleLog_->setIcon(QIcon::fromTheme("text-x-generic"));

  log_ = new QPlainTextEdit(this);
  log_->setReadOnly(true);
  log_->setMaximumBlockCount(5000);
  log_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  log_->setMinimumHeight(120);
  log_->setVisible(false);

  auto *row = new QHBoxLayout;
  row->setContentsMargins(0, 0, 0, 0);
  row->addWidget(status_, 1);
  row->addWidget(bar_);
  row->addWidget(cancel_);
  row->addWidget(toggleLog_);

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 2, 0, 0);
  layout->setSpacing(2);
  layout->addLayout(row);
  layout->addWidget(log_);

  connect(toggleLog_, &QToolButton::toggled, log_, &QWidget::setVisible);
  connect(cancel_, &QToolButton::clicked, task, &BackgroundTask::cancel);
  connect(task, &BackgroundTask::started, this, &TaskPanel::onStarted);
  connect(task, &BackgroundTask::progress, this, &TaskPanel::onProgress);
  connect(task, &BackgroundTask::logLine, this, &TaskPanel::appendLog);
  connect(task, &BackgroundTask::finished, this, &TaskPanel::onFinished);
}

void TaskPanel::appendLog(const QString &line) {
  log_->appendPlainText(QTime::currentTime().toString("HH:mm:ss ") + line);
  setStatus(line);
}

void TaskPanel::setStatus(const QString &text) {
  status_->setText(text.left(160));
  status_->setToolTip(text);
}

QString TaskPanel::logText() const { return log_->toPlainText(); }

void TaskPanel::onStarted(const QString &title) {
  appendLog(title);
  bar_->setRange(0, 0);  // busy until the first progress report
  bar_->setVisible(true);
  cancel_->setVisible(true);
}

void TaskPanel::onProgress(qint64 done, qint64 total) {
  if (total <= 0) {
    bar_->setRange(0, 0);
    return;
  }
  bar_->setRange(0, 1000);
  bar_->setValue(int(done * 1000 / total));
}

void TaskPanel::onFinished(bool ok, const QString &error) {
  bar_->setVisible(false);
  cancel_->setVisible(false);
  if (ok) {
    appendLog(tr("Done."));
  } else {
    appendLog(tr("Failed: %1").arg(error));
    toggleLog_->setChecked(true);
  }
}
