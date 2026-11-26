/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "systemreportdialog.h"

#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <memory>

#include "backend/diagnostics.h"
#include "backgroundtask.h"
#include "taskpanel.h"

SystemReportDialog::SystemReportDialog(QWidget *parent) : QDialog(parent) {
  setWindowTitle(tr("System diagnostics"));
  resize(820, 520);
  task_ = new BackgroundTask(this);
  tree_ = new QTreeWidget(this);
  tree_->setHeaderLabels({tr("Check"), tr("Result"), tr("Hint")});
  tree_->setWordWrap(true);
  tree_->setAlternatingRowColors(true);
  tree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  tree_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
  panel_ = new TaskPanel(task_, this);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  auto *again = buttons->addButton(tr("Check again"), QDialogButtonBox::ActionRole);
  auto *copy = buttons->addButton(tr("Copy report"), QDialogButtonBox::ActionRole);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(again, &QPushButton::clicked, this, &SystemReportDialog::refresh);
  connect(copy, &QPushButton::clicked, this, &SystemReportDialog::copy);
  auto *l = new QVBoxLayout(this);
  l->setContentsMargins(6, 6, 6, 6);
  l->addWidget(tree_, 1);
  l->addWidget(panel_);
  l->addWidget(buttons);
  refresh();
}

void SystemReportDialog::refresh() {
  if (task_->isRunning()) return;
  auto report = std::make_shared<q4w::Report>();
  connect(task_, &BackgroundTask::finished, this, [this, report](bool, const QString &) {
    tree_->clear();
    text_ = report->toText();
    QTreeWidgetItem *section = nullptr;
    for (const q4w::Check &c : report->checks) {
      if (!section || section->text(0) != c.section) {
        section = new QTreeWidgetItem(tree_, {c.section});
        section->setFirstColumnSpanned(true);
        QFont f = section->font(0);
        f.setBold(true);
        section->setFont(0, f);
      }
      auto *item = new QTreeWidgetItem(section, {c.title, c.detail, c.hint});
      const char *icon = c.level == q4w::Check::Level::Ok        ? "dialog-ok"
                         : c.level == q4w::Check::Level::Warning ? "dialog-warning"
                         : c.level == q4w::Check::Level::Error   ? "dialog-error"
                                                                 : "dialog-information";
      item->setIcon(0, QIcon::fromTheme(icon));
      item->setToolTip(1, c.detail);
      item->setToolTip(2, c.hint);
    }
    tree_->expandAll();
    panel_->setStatus(tr("%1 error(s), %2 warning(s)")
                          .arg(report->count(q4w::Check::Level::Error))
                          .arg(report->count(q4w::Check::Level::Warning)));
  }, Qt::SingleShotConnection);
  task_->start(tr("Checking the system..."), [report](const q4w::Task &t) {
    *report = q4w::Diagnostics::system(t);
    return q4w::Result::success();
  });
}

void SystemReportDialog::copy() { QApplication::clipboard()->setText(text_); }
