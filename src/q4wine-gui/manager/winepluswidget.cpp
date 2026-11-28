/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "winepluswidget.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <memory>

#include "backend/componentrepository.h"
#include "backend/database.h"
#include "backend/downloader.h"
#include "backgroundtask.h"
#include "taskpanel.h"

WinePlusWidget::WinePlusWidget(const QString &systemWine, bool intro, QWidget *parent)
    : QGroupBox(tr("Wine-Plus (recommended)"), parent) {
  task_ = new BackgroundTask(this);
  auto *layout = new QVBoxLayout(this);

  info_ = new QLabel(this);
  info_->setWordWrap(true);
  info_->setOpenExternalLinks(true);
  const QString about =
      tr("<a href='https://github.com/Wine-Plus/wine'>Wine-Plus</a> is Wine with additional "
         "fixes for Windows programs that don't work on upstream Wine yet "
         "(<a href='https://github.com/Wine-Plus/wine/blob/plus/wine-plus/CHANGELOG.md'>"
         "what's fixed</a>). It is downloaded into Q4Wine's own folder, nothing is installed "
         "system-wide, and you can add other Wine builds later in <i>Manage Wine runners</i>.");
  info_->setText(!intro ? tr("<p>%1</p>").arg(about)
                 : systemWine.isEmpty()
                     ? tr("<p><b>No Wine was found on this system.</b> %1</p>").arg(about)
                     : tr("<p>%1</p><p>Or keep using the Wine installed on this system "
                          "(%2).</p>").arg(about, systemWine.toHtmlEscaped()));
  layout->addWidget(info_);

  auto *row = new QHBoxLayout;
  button_ = new QPushButton(QIcon::fromTheme("download"), tr("Download and install Wine-Plus"), this);
  row->addWidget(button_);
  row->addStretch();
  layout->addLayout(row);

  panel_ = new TaskPanel(task_, this);
  layout->addWidget(panel_);

  connect(button_, &QPushButton::clicked, this, &WinePlusWidget::install);
}

bool WinePlusWidget::isRunning() const { return task_->isRunning(); }

void WinePlusWidget::install() {
  if (task_->isRunning()) return;
  auto name = std::make_shared<QString>();
  connect(task_, &BackgroundTask::finished, this, [this, name](bool ok, const QString &) {
    button_->setEnabled(true);
    emit runningChanged(false);
    if (!ok) return;
    q4w::RunnerManager mgr;
    const auto runner = mgr.findInstalled(*name);
    if (!runner) {
      panel_->setStatus(tr("%1 was installed but cannot be found.").arg(*name));
      return;
    }
    if (q4w::Result db = q4w::Database::ensureOpen(); !db) {
      panel_->appendLog(tr("Could not register version: %1").arg(db.error));
    } else {
      QString error;
      if (q4w::Database::registerRunner(*runner, &error) < 0)
        panel_->appendLog(tr("Could not register version: %1").arg(error));
    }
    panel_->setStatus(tr("%1 is installed.").arg(*name));
    button_->setText(tr("Installed"));
    button_->setEnabled(false);
    emit installed(*runner);
  }, Qt::SingleShotConnection);

  button_->setEnabled(false);
  emit runningChanged(true);
  task_->start(tr("Installing Wine-Plus..."), [name](const q4w::Task &t) {
    q4w::ComponentRepository repo;
    t.say(QStringLiteral("Reading %1").arg(q4w::ComponentRepository::winePlusSource().toString()));
    if (q4w::Result r = repo.refresh(); !r) return r;
    const auto info = repo.recommendedRunner();
    if (!info)
      return q4w::Result::failure(QStringLiteral("No Wine-Plus build is available: %1")
                                      .arg(repo.warnings().join("; ")));
    *name = info->name;
    q4w::RunnerManager mgr;
    if (mgr.isInstalled(info->name)) {
      t.say(QStringLiteral("%1 is already installed").arg(info->name));
      return q4w::Result::success();
    }
    return mgr.install(repo, *info, q4w::Downloader(), t);
  });
}

bool installWinePlusAsDefault(QWidget *parent, const QString &reason) {
  QDialog dlg(parent);
  dlg.setWindowTitle(QObject::tr("Install Wine"));
  auto *layout = new QVBoxLayout(&dlg);
  auto *intro = new QLabel(reason, &dlg);
  intro->setWordWrap(true);
  layout->addWidget(intro);
  auto *box = new WinePlusWidget(QString(), false, &dlg);
  layout->addWidget(box);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
  layout->addWidget(buttons);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
  QObject::connect(box, &WinePlusWidget::runningChanged, buttons,
                   [buttons](bool running) { buttons->setEnabled(!running); });
  bool done = false;
  QObject::connect(box, &WinePlusWidget::installed, &dlg, [&](const q4w::WineRunner &runner) {
    q4w::WineRunner def = runner;
    def.name = QStringLiteral("Default");
    QString error;
    if (q4w::Database::registerRunner(def, &error) < 0) {
      QMessageBox::warning(&dlg, QObject::tr("Install Wine"),
                           QObject::tr("%1 is installed, but could not be made the default "
                                       "Wine: %2").arg(runner.name, error));
      return;
    }
    done = true;
    dlg.accept();
  });
  layout->setSizeConstraint(QLayout::SetMinimumSize);
  dlg.resize(560, layout->hasHeightForWidth() ? layout->heightForWidth(560) : dlg.sizeHint().height());
  dlg.exec();
  return done;
}
