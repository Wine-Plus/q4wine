/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "runnersdialog.h"

#include <QAction>
#include <QComboBox>
#include <QDateTime>
#include <QHash>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <memory>

#include "backend/database.h"
#include "backend/downloader.h"
#include "backend/runner.h"
#include "backgroundtask.h"
#include "taskpanel.h"

namespace {
enum Column { ColName, ColType, ColChannel, ColDate, ColStatus };
enum Role { RoleKind = Qt::UserRole, RoleName };
enum Kind { KindInstalled = 1, KindAvailable = 2 };
}  // namespace

RunnersDialog::RunnersDialog(QWidget *parent) : QDialog(parent) {
  setWindowTitle(tr("Wine runners"));
  resize(820, 560);

  task_ = new BackgroundTask(this);

  auto *bar = new QToolBar(this);
  bar->setIconSize(QSize(22, 22));
  refreshAction_ = bar->addAction(QIcon::fromTheme("view-refresh"), tr("Refresh repository"),
                                  this, &RunnersDialog::refreshRepository);
  bar->addSeparator();
  installAction_ = bar->addAction(QIcon::fromTheme("download"), tr("Install"), this,
                                  &RunnersDialog::install);
  updateAction_ = bar->addAction(QIcon::fromTheme("system-software-update"), tr("Update"), this,
                                 &RunnersDialog::updateSelected);
  updateAction_->setToolTip(tr("Replace the selected runner with the repository's current build"));
  removeAction_ = bar->addAction(QIcon::fromTheme("edit-delete"), tr("Remove"), this,
                                 &RunnersDialog::remove);
  registerAction_ = bar->addAction(QIcon::fromTheme("list-add"),
                                   tr("Register as Wine version"), this,
                                   &RunnersDialog::registerSelected);
  bar->addSeparator();
  filter_ = new QLineEdit(this);
  filter_->setPlaceholderText(tr("Filter (e.g. staging, 11.2, ge)"));
  filter_->setClearButtonEnabled(true);
  filter_->setMaximumWidth(240);
  bar->addWidget(filter_);
  type_ = new QComboBox(this);
  type_->addItem(tr("Wine"), "wine");
  type_->addItem(tr("Proton"), "proton");
  type_->addItem(tr("All types"), "");
  bar->addWidget(type_);
  channel_ = new QComboBox(this);
  channel_->addItem(tr("Stable"), "stable");
  channel_->addItem(tr("Release candidates"), "rc");
  channel_->addItem(tr("Unstable"), "unstable");
  channel_->addItem(tr("All channels"), "all");
  bar->addWidget(channel_);

  tree_ = new QTreeWidget(this);
  tree_->setHeaderLabels({tr("Name"), tr("Type"), tr("Channel"), tr("Date"), tr("Status")});
  tree_->setRootIsDecorated(true);
  tree_->setUniformRowHeights(true);
  tree_->setAlternatingRowColors(true);
  tree_->setSelectionMode(QAbstractItemView::SingleSelection);
  tree_->header()->setSectionResizeMode(ColName, QHeaderView::Stretch);
  tree_->header()->setStretchLastSection(false);
  for (int c = ColType; c <= ColStatus; ++c)
    tree_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);

  auto *hint = new QLabel(
      tr("Builds come from the Wine-Plus repository and the Bottles components repository "
         "(Kron4ek, Soda, Caffe, GE...). Installed runners are registered as Wine versions and "
         "can be selected in the prefix settings. Update replaces a runner with a newer build "
         "of the same name; prefixes using it keep working."),
      this);
  hint->setWordWrap(true);
  hint->setEnabled(false);

  panel_ = new TaskPanel(task_, this);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(6, 6, 6, 6);
  layout->setSpacing(4);
  layout->addWidget(bar);
  layout->addWidget(tree_, 1);
  layout->addWidget(hint);
  layout->addWidget(panel_);
  layout->addWidget(buttons);

  connect(filter_, &QLineEdit::textChanged, this, &RunnersDialog::populate);
  connect(channel_, &QComboBox::currentIndexChanged, this, &RunnersDialog::populate);
  connect(type_, &QComboBox::currentIndexChanged, this, &RunnersDialog::populate);
  connect(tree_, &QTreeWidget::currentItemChanged, this, &RunnersDialog::updateActions);
  connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) {
    if (item && item->data(0, RoleKind).toInt() == KindAvailable) install();
  });
  connect(task_, &BackgroundTask::finished, this, &RunnersDialog::updateActions);

  // Show what is cached right away, then refresh from the network.
  repo_.refresh(true);
  populate();
  refreshRepository();
}

void RunnersDialog::done(int r) {
  if (task_->isRunning()) {
    if (QMessageBox::question(this, tr("Operation running"),
                              tr("An operation is still running. Cancel it and close?")) !=
        QMessageBox::Yes)
      return;
    task_->cancel();
  }
  QDialog::done(r);
}

QTreeWidgetItem *RunnersDialog::selected() const {
  QTreeWidgetItem *item = tree_->currentItem();
  return item && item->data(0, RoleKind).isValid() ? item : nullptr;
}

void RunnersDialog::updateActions() {
  const QTreeWidgetItem *item = selected();
  const bool busy = task_->isRunning();
  const int kind = item ? item->data(0, RoleKind).toInt() : 0;
  const bool managed = item && item->data(0, RoleName).toString() != "system";
  refreshAction_->setEnabled(!busy);
  installAction_->setEnabled(!busy && kind == KindAvailable);
  removeAction_->setEnabled(!busy && kind == KindInstalled && managed);
  registerAction_->setEnabled(!busy && kind == KindInstalled && managed);
  using State = q4w::RunnerManager::UpdateState;
  const int state = item ? updates_.value(item->data(0, RoleName).toString(), int(State::NotListed))
                         : int(State::NotListed);
  updateAction_->setText(state == int(State::Unknown) ? tr("Reinstall") : tr("Update"));
  updateAction_->setToolTip(
      state == int(State::Available)
          ? tr("Update: the repository has a newer build of this runner")
      : state == int(State::Unknown)
          ? tr("Reinstall: replace this runner with the repository's current build (installed "
               "by an older version, so updates can't be detected)")
          : tr("Update: replace a runner with a newer build of the same name"));
  updateAction_->setEnabled(!busy && kind == KindInstalled && managed &&
                            (state == int(State::Available) || state == int(State::Unknown)));
}

void RunnersDialog::refreshRepository() {
  if (task_->isRunning()) return;
  auto fresh = std::make_shared<q4w::ComponentRepository>();
  auto states = std::make_shared<QHash<QString, int>>();
  connect(task_, &BackgroundTask::finished, this, [this, fresh, states](bool ok, const QString &) {
    if (ok) {
      repo_ = *fresh;
      updates_ = *states;
      for (const QString &w : repo_.warnings()) panel_->appendLog(tr("Warning: %1").arg(w));
      int available = 0;
      for (int st : std::as_const(updates_))
        if (st == int(q4w::RunnerManager::UpdateState::Available)) ++available;
      if (available) panel_->setStatus(tr("%n runner update(s) available", "", available));
      populate();
    }
  }, Qt::SingleShotConnection);
  task_->start(tr("Loading the components repository..."), [fresh, states](const q4w::Task &) {
    if (q4w::Result r = fresh->refresh(); !r) return r;
    // Rebuilt runners keep their name: compare the installed build with the listed one
    q4w::RunnerManager rm;
    for (const q4w::WineRunner &r : rm.installed())
      if (r.kind == q4w::WineRunner::Kind::Managed) (*states)[r.name] = int(rm.updateState(*fresh, r.name));
    return q4w::Result::success();
  });
  updateActions();
}

void RunnersDialog::populate() {
  const QString keep = selected() ? selected()->data(0, RoleName).toString() : QString();
  tree_->clear();
  const QString filter = filter_->text().trimmed();
  const QString channel = channel_->currentData().toString();
  const QString type = type_->currentData().toString();
  const bool db = q4w::Database::ensureOpen().ok;

  q4w::RunnerManager rm;
  auto *installed = new QTreeWidgetItem(tree_, {tr("Installed")});
  installed->setFirstColumnSpanned(true);
  QFont bold = installed->font(0);
  bold.setBold(true);
  installed->setFont(0, bold);
  QTreeWidgetItem *reselect = nullptr;
  for (const q4w::WineRunner &r : rm.installed()) {
    QStringList status;
    if (db) {
      const QStringList users = q4w::Database::prefixesUsingVersion(
          r.kind == q4w::WineRunner::Kind::System ? QStringLiteral("Default") : r.name);
      if (!users.isEmpty()) status << tr("used by %1").arg(users.join(", "));
    }
    const bool hasUpdate =
        updates_.value(r.name, -1) == int(q4w::RunnerManager::UpdateState::Available);
    if (hasUpdate) status.prepend(tr("update available"));
    auto *item = new QTreeWidgetItem(installed, {r.name, r.proton ? "proton" : "wine",
                                                 r.kindName(), QString(), status.join("; ")});
    if (hasUpdate) {
      QFont f = item->font(ColStatus);
      f.setBold(true);
      item->setFont(ColStatus, f);
      item->setIcon(ColName, QIcon::fromTheme("system-software-update"));
    }
    item->setToolTip(ColName, r.wine);
    item->setData(0, RoleKind, KindInstalled);
    item->setData(0, RoleName, r.name);
    if (r.name == keep) reselect = item;
  }

  // One group per repository; extra repositories (your own builds) first.
  auto sourceLabel = [this](const QUrl &u) {
    if (!u.isValid()) return tr("repository");
    if (u.isLocalFile()) return tr("local: %1").arg(u.toLocalFile());
    const QStringList parts = u.path().split('/', Qt::SkipEmptyParts);
    if (u.host() == "raw.githubusercontent.com" && parts.size() >= 2)
      return QStringLiteral("github: %1/%2").arg(parts[0], parts[1]);
    return u.host();
  };
  QList<QUrl> order = q4w::ComponentRepository::extraSources();
  QHash<QString, QPair<QTreeWidgetItem *, int>> groups;
  auto groupFor = [&](const QUrl &source) {
    const QString key = source.toString();
    if (!groups.contains(key)) {
      auto *g = new QTreeWidgetItem(tree_, {tr("Available (%1)").arg(sourceLabel(source))});
      g->setFirstColumnSpanned(true);
      g->setFont(0, bold);
      groups.insert(key, {g, 0});
    }
    return key;
  };
  if (repo_.isLoaded()) {
    for (const QUrl &u : order) groupFor(u);  // keep extras on top, even if empty
  } else {
    auto *none = new QTreeWidgetItem(tree_, {tr("Available (repository not loaded)")});
    none->setFirstColumnSpanned(true);
    none->setFont(0, bold);
  }
  for (const q4w::ComponentInfo &c : repo_.components("runners", type)) {
    if (channel != "all" && c.channel != channel) continue;
    if (!filter.isEmpty() && !c.name.contains(filter, Qt::CaseInsensitive)) continue;
    const QString date = c.date > 0
        ? QDateTime::fromSecsSinceEpoch(c.date).date().toString(Qt::ISODate)
        : QString();
    const bool have = rm.isInstalled(c.name);
    auto &group = groups[groupFor(c.source)];
    auto *item = new QTreeWidgetItem(group.first, {c.name, c.subCategory, c.channel, date,
                                                   have ? tr("installed") : QString()});
    item->setData(0, RoleKind, KindAvailable);
    item->setData(0, RoleName, c.name);
    item->setToolTip(ColName, c.source.toString());
    if (have) item->setForeground(ColName, palette().color(QPalette::Disabled, QPalette::Text));
    if (c.name == keep) reselect = item;
    ++group.second;
  }
  for (const auto &g : std::as_const(groups))
    g.first->setText(0, g.first->text(0) + " - " + tr("%n build(s)", "", g.second));
  tree_->expandAll();
  if (reselect) tree_->setCurrentItem(reselect);
  updateActions();
}

void RunnersDialog::install() {
  if (task_->isRunning()) return;
  QTreeWidgetItem *item = selected();
  if (!item || item->data(0, RoleKind).toInt() != KindAvailable) return;
  const QString name = item->data(0, RoleName).toString();
  const auto info = repo_.find(name);
  if (!info) return;
  q4w::RunnerManager rm;
  if (rm.isInstalled(name)) {
    QMessageBox::information(this, tr("Runner installed"), tr("%1 is already installed.").arg(name));
    return;
  }
  const q4w::ComponentRepository repo = repo_;
  const q4w::ComponentInfo component = *info;
  connect(task_, &BackgroundTask::finished, this, [this, name](bool ok, const QString &) {
    if (!ok) {
      populate();
      return;
    }
    q4w::RunnerManager mgr;
    if (auto runner = mgr.findInstalled(name); runner && q4w::Database::ensureOpen().ok) {
      QString error;
      if (q4w::Database::registerRunner(*runner, &error) < 0) {
        panel_->appendLog(tr("Could not register version: %1").arg(error));
      } else {
        panel_->appendLog(tr("Registered Wine version '%1'.").arg(name));
        versionsChanged_ = true;
      }
    }
    populate();
  }, Qt::SingleShotConnection);
  task_->start(tr("Installing %1...").arg(name), [repo, component](const q4w::Task &t) {
    q4w::RunnerManager mgr;
    q4w::Downloader dl;
    return mgr.install(repo, component, dl, t);
  });
  updateActions();
}

void RunnersDialog::updateSelected() {
  if (task_->isRunning()) return;
  QTreeWidgetItem *item = selected();
  if (!item || item->data(0, RoleKind).toInt() != KindInstalled) return;
  const QString name = item->data(0, RoleName).toString();
  const auto info = repo_.find(name);
  if (!info) return;
  using State = q4w::RunnerManager::UpdateState;
  const bool unknown = updates_.value(name) == int(State::Unknown);
  QStringList users;
  if (q4w::Database::ensureOpen().ok) users = q4w::Database::prefixesUsingVersion(name);
  QString text = unknown
      ? tr("<p>Q4Wine-Plus doesn't know which build of <b>%1</b> is installed (it was installed "
           "by an older version). Reinstall it from the repository?</p>").arg(name)
      : tr("<p>The repository has a newer build of <b>%1</b>. Replace the installed one?</p>").arg(name);
  if (!users.isEmpty())
    text += tr("<p>Used by: %1. These prefixes keep working with the new build; close programs "
               "running in them first.</p>").arg(users.join(", ").toHtmlEscaped());
  if (QMessageBox::question(this, unknown ? tr("Reinstall runner") : tr("Update runner"), text) !=
      QMessageBox::Yes)
    return;

  const q4w::ComponentRepository repo = repo_;
  const q4w::ComponentInfo component = *info;
  connect(task_, &BackgroundTask::finished, this, [this, name](bool ok, const QString &) {
    if (ok) {
      updates_[name] = int(q4w::RunnerManager::UpdateState::UpToDate);
      // Same paths, but keep the version row in sync anyway
      q4w::RunnerManager mgr;
      if (auto runner = mgr.findInstalled(name); runner && q4w::Database::ensureOpen().ok) {
        QString error;
        if (q4w::Database::registerRunner(*runner, &error) >= 0) versionsChanged_ = true;
      }
      panel_->setStatus(tr("%1 is up to date.").arg(name));
    }
    populate();
  }, Qt::SingleShotConnection);
  task_->start(tr("Updating %1...").arg(name), [repo, component](const q4w::Task &t) {
    q4w::RunnerManager mgr;
    q4w::Downloader dl;
    return mgr.update(repo, component, dl, t);
  });
  updateActions();
}

void RunnersDialog::remove() {
  if (task_->isRunning()) return;
  QTreeWidgetItem *item = selected();
  if (!item) return;
  const QString name = item->data(0, RoleName).toString();
  if (q4w::Database::ensureOpen().ok) {
    const QStringList users = q4w::Database::prefixesUsingVersion(name);
    if (!users.isEmpty()) {
      QMessageBox::warning(this, tr("Runner in use"),
                           tr("%1 is used by: %2.\nSwitch these prefixes to another Wine "
                              "version first.").arg(name, users.join(", ")));
      return;
    }
  }
  if (QMessageBox::question(this, tr("Remove runner"),
                            tr("Delete %1 and its files?").arg(name)) != QMessageBox::Yes)
    return;
  if (q4w::Database::ensureOpen().ok) {
    q4w::Result r = q4w::Database::unregisterRunner(name);
    if (r) versionsChanged_ = true;
  }
  connect(task_, &BackgroundTask::finished, this, &RunnersDialog::populate,
          Qt::SingleShotConnection);
  task_->start(tr("Removing %1...").arg(name),
               [name](const q4w::Task &) { return q4w::RunnerManager().remove(name); });
  updateActions();
}

void RunnersDialog::registerSelected() {
  QTreeWidgetItem *item = selected();
  if (!item) return;
  const QString name = item->data(0, RoleName).toString();
  q4w::RunnerManager rm;
  auto runner = rm.findInstalled(name);
  if (!runner) return;
  if (q4w::Result db = q4w::Database::ensureOpen(); !db) {
    QMessageBox::warning(this, tr("Database"), db.error);
    return;
  }
  QString error;
  if (q4w::Database::registerRunner(*runner, &error) < 0) {
    QMessageBox::warning(this, tr("Register runner"), error);
    return;
  }
  versionsChanged_ = true;
  panel_->appendLog(tr("Registered Wine version '%1'.").arg(name));
  populate();
}
