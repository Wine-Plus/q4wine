/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "prefixtoolsdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSplitter>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <memory>

#include "backend/database.h"
#include "backend/dllcomponents.h"
#include "backend/downloader.h"
#include "backend/snapshots.h"
#include "backgroundtask.h"
#include "taskpanel.h"

namespace {
QPushButton *button(const QString &icon, const QString &text, QWidget *parent) {
  auto *b = new QPushButton(QIcon::fromTheme(icon), text, parent);
  b->setAutoDefault(false);
  return b;
}
}  // namespace

PrefixToolsDialog::PrefixToolsDialog(const QString &prefixName, Page page, QWidget *parent)
    : QDialog(parent), title_(prefixName) {
  if (q4w::Result r = q4w::Database::ensureOpen(); !r) {
    error_ = r.error;
  } else if (const auto rec = q4w::Database::prefix(prefixName); !rec) {
    error_ = tr("Unknown prefix '%1'").arg(prefixName);
  } else {
    target_.prefixPath = rec->path;
    target_.arch = rec->arch;
    target_.runner = rec->runner;
    if (!target_.runner.isValid()) {
      if (auto sys = q4w::WineRunner::system()) target_.runner = *sys;
    }
    valid_ = true;
  }
  build(page);
}

PrefixToolsDialog::PrefixToolsDialog(const QString &title, const q4w::WineTarget &target,
                                     Page page, QWidget *parent)
    : QDialog(parent), target_(target), title_(title), valid_(true) {
  build(page);
}

void PrefixToolsDialog::build(Page page) {
  setWindowTitle(tr("Prefix tools - %1").arg(title_));
  resize(860, 620);
  task_ = new BackgroundTask(this);

  auto *header = new QLabel(this);
  header->setTextInteractionFlags(Qt::TextSelectableByMouse);
  if (valid_) {
    header->setText(tr("<b>%1</b> &nbsp; %2 &nbsp; | &nbsp; Wine: %3")
                        .arg(title_.toHtmlEscaped(), target_.prefixPath.toHtmlEscaped(),
                             target_.runner.isValid() ? target_.runner.name.toHtmlEscaped()
                                                      : tr("<span style='color:#c00'>none</span>")));
  } else {
    header->setText(tr("<b>Error:</b> %1").arg(error_.toHtmlEscaped()));
  }

  tabs_ = new QTabWidget(this);
  tabs_->addTab(buildDependencies(), QIcon::fromTheme("run-build-install"), tr("Dependencies"));
  tabs_->addTab(buildComponents(), QIcon::fromTheme("video-display"), tr("DXVK / VKD3D"));
  tabs_->addTab(buildSnapshots(), QIcon::fromTheme("document-save-all"), tr("Snapshots"));
  tabs_->addTab(buildDiagnostics(), QIcon::fromTheme("tools-report-bug"), tr("Diagnostics"));
  tabs_->setEnabled(valid_ && target_.runner.isValid());
  tabs_->setCurrentIndex(page);

  panel_ = new TaskPanel(task_, this);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(6, 6, 6, 6);
  layout->setSpacing(4);
  layout->addWidget(header);
  layout->addWidget(tabs_, 1);
  layout->addWidget(panel_);
  layout->addWidget(buttons);

  connect(task_, &BackgroundTask::finished, this, &PrefixToolsDialog::updateButtons);
  connect(task_, &BackgroundTask::started, this, &PrefixToolsDialog::updateButtons);
  // Load lazily per tab; the snapshot list is cheap.
  connect(tabs_, &QTabWidget::currentChanged, this, [this](int i) {
    if (i == Dependencies && catalog_.isEmpty()) loadCatalog();
    if (i == Components && !repo_.isLoaded()) refreshComponents();
  });
  if (valid_ && target_.runner.isValid()) {
    refreshSnapshots();
    if (page == Dependencies) loadCatalog();
    if (page == Components) refreshComponents();
  }
  updateButtons();
}

void PrefixToolsDialog::done(int r) {
  if (task_->isRunning()) {
    if (QMessageBox::question(this, tr("Operation running"),
                              tr("An operation is still running. Cancel it and close?")) !=
        QMessageBox::Yes)
      return;
    task_->cancel();
  }
  QDialog::done(r);
}

bool PrefixToolsDialog::startJob(const QString &title,
                                 std::function<q4w::Result(const q4w::Task &)> job,
                                 std::function<void(bool)> done) {
  if (task_->isRunning()) return false;
  if (done)
    connect(task_, &BackgroundTask::finished, this,
            [done](bool ok, const QString &) { done(ok); }, Qt::SingleShotConnection);
  task_->start(title, std::move(job));
  return true;
}

void PrefixToolsDialog::updateButtons() {
  const bool idle = !task_->isRunning();
  if (depInstall_) {
    int checked = 0;
    for (int i = 0; i < depTree_->topLevelItemCount(); ++i) {
      QTreeWidgetItem *cat = depTree_->topLevelItem(i);
      for (int j = 0; j < cat->childCount(); ++j)
        checked += cat->child(j)->checkState(0) == Qt::Checked &&
                   (cat->child(j)->flags() & Qt::ItemIsUserCheckable);
    }
    depInstall_->setEnabled(idle && checked > 0);
    depInstall_->setText(checked ? tr("Install %n selected", "", checked) : tr("Install selected"));
  }
  for (auto it = componentRows_.begin(); it != componentRows_.end(); ++it) {
    const bool enabled = q4w::DllComponentManager::state(target_.prefixPath, it.key()).has_value();
    it->enable->setEnabled(idle && it->versions->count() > 0);
    it->disable->setEnabled(idle && enabled);
  }
  const bool snapSel = snapTree_ && snapTree_->currentItem();
  if (snapCreate_) snapCreate_->setEnabled(idle);
  if (snapRestore_) snapRestore_->setEnabled(idle && snapSel);
  if (snapDelete_) snapDelete_->setEnabled(idle && snapSel);
  if (installSuggested_) {
    bool any = false;
    for (int i = 0; findings_ && i < findings_->topLevelItemCount(); ++i)
      any |= !findings_->topLevelItem(i)->data(0, Qt::UserRole).toString().isEmpty();
    installSuggested_->setEnabled(idle && any);
  }
}

// ---------------------------------------------------------------- Dependencies

QWidget *PrefixToolsDialog::buildDependencies() {
  auto *w = new QWidget(this);
  depFilter_ = new QLineEdit(w);
  depFilter_->setPlaceholderText(tr("Search verbs and descriptions (e.g. dotnet, vcrun, font)"));
  depFilter_->setClearButtonEnabled(true);
  depShowInstalled_ = new QCheckBox(tr("Installed only"), w);
  depTree_ = new QTreeWidget(w);
  depTree_->setObjectName("dependencies");
  depTree_->setHeaderLabels({tr("Verb"), tr("Description"), tr("State")});
  depTree_->setUniformRowHeights(true);
  depTree_->setAlternatingRowColors(true);
  depTree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  depTree_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
  depTree_->header()->setStretchLastSection(false);
  depTree_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  depStatus_ = new QLabel(w);
  depSnapshot_ = new QCheckBox(tr("Snapshot the prefix first"), w);
  depSnapshot_->setChecked(true);
  depInstall_ = button("run-build-install", tr("Install selected"), w);
  auto *reload = button("view-refresh", tr("Reload"), w);

  auto *top = new QHBoxLayout;
  top->addWidget(depFilter_, 1);
  top->addWidget(depShowInstalled_);
  auto *bottom = new QHBoxLayout;
  bottom->addWidget(depStatus_, 1);
  bottom->addWidget(depSnapshot_);
  bottom->addWidget(reload);
  bottom->addWidget(depInstall_);
  auto *l = new QVBoxLayout(w);
  l->addLayout(top);
  l->addWidget(depTree_, 1);
  l->addLayout(bottom);

  connect(depFilter_, &QLineEdit::textChanged, this, &PrefixToolsDialog::fillDependencies);
  connect(depShowInstalled_, &QCheckBox::toggled, this, &PrefixToolsDialog::fillDependencies);
  connect(depTree_, &QTreeWidget::itemChanged, this, &PrefixToolsDialog::updateButtons);
  connect(depInstall_, &QPushButton::clicked, this, &PrefixToolsDialog::installDependencies);
  connect(reload, &QPushButton::clicked, this, &PrefixToolsDialog::loadCatalog);
  return w;
}

void PrefixToolsDialog::loadCatalog() {
  auto result = std::make_shared<QList<q4w::Dependency>>();
  auto why = std::make_shared<QString>();
  startJob(tr("Loading the winetricks catalog..."),
           [result, why](const q4w::Task &t) {
             q4w::WinetricksProvider wt;
             if (!wt.isAvailable(why.get())) return q4w::Result::failure(*why);
             *result = wt.catalog(t);
             return result->isEmpty() ? q4w::Result::failure(QObject::tr("winetricks returned no verbs"))
                                      : q4w::Result::success();
           },
           [this, result](bool ok) {
             if (ok) catalog_ = *result;
             fillDependencies();
           });
}

void PrefixToolsDialog::fillDependencies() {
  const QSet<QString> checked = [this]() {
    QSet<QString> s;
    for (int i = 0; i < depTree_->topLevelItemCount(); ++i)
      for (int j = 0; j < depTree_->topLevelItem(i)->childCount(); ++j) {
        QTreeWidgetItem *c = depTree_->topLevelItem(i)->child(j);
        if (c->checkState(0) == Qt::Checked && (c->flags() & Qt::ItemIsUserCheckable)) s.insert(c->text(0));
      }
    return s;
  }();
  const QStringList installedList = q4w::WinetricksProvider().installed(target_);
  const QSet<QString> installed(installedList.begin(), installedList.end());
  const QString filter = depFilter_->text().trimmed();

  QSignalBlocker block(depTree_);
  depTree_->clear();
  QMap<QString, QTreeWidgetItem *> cats;
  // Most useful categories first for application work.
  for (const char *c : {"dlls", "fonts", "settings", "apps", "benchmarks"}) {
    auto *item = new QTreeWidgetItem(depTree_, {QString::fromLatin1(c)});
    item->setFirstColumnSpanned(true);
    cats.insert(c, item);
  }
  for (const q4w::Dependency &d : catalog_) {
    const bool isInstalled = installed.contains(d.id);
    if (depShowInstalled_->isChecked() && !isInstalled) continue;
    if (!filter.isEmpty() && !d.id.contains(filter, Qt::CaseInsensitive) &&
        !d.title.contains(filter, Qt::CaseInsensitive))
      continue;
    QTreeWidgetItem *parent = cats.value(d.category);
    if (!parent) {
      parent = new QTreeWidgetItem(depTree_, {d.category});
      parent->setFirstColumnSpanned(true);
      cats.insert(d.category, parent);
    }
    auto *item = new QTreeWidgetItem(parent, {d.id, d.title,
                                              isInstalled ? tr("installed") : (d.cached ? tr("cached") : QString())});
    if (isInstalled) {
      item->setFlags(item->flags() & ~Qt::ItemIsUserCheckable);
      item->setCheckState(0, Qt::Checked);
      item->setDisabled(true);
    } else {
      item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
      item->setCheckState(0, checked.contains(d.id) ? Qt::Checked : Qt::Unchecked);
    }
  }
  int shown = 0;
  for (QTreeWidgetItem *cat : cats) {
    shown += cat->childCount();
    cat->setText(0, QStringLiteral("%1 (%2)").arg(cat->text(0).section(' ', 0, 0)).arg(cat->childCount()));
    if (cat->childCount() == 0) delete cat;
  }
  if (!filter.isEmpty() || depShowInstalled_->isChecked()) depTree_->expandAll();
  else if (cats.contains("dlls") && depTree_->indexOfTopLevelItem(cats.value("dlls")) >= 0)
    cats.value("dlls")->setExpanded(true);
  depStatus_->setText(catalog_.isEmpty() ? tr("Catalog not loaded")
                                         : tr("%1 verbs shown, %2 installed in this prefix")
                                               .arg(shown)
                                               .arg(installed.size()));
  updateButtons();
}

bool PrefixToolsDialog::snapshotFirst(const QString &why, std::function<void()> then) {
  const q4w::WineTarget t = target_;
  return startJob(tr("Snapshot before %1...").arg(why),
                  [t, why](const q4w::Task &task) {
                    QString error;
                    return q4w::SnapshotManager().create(t, "auto: before " + why, task, &error)
                               ? q4w::Result::success()
                               : q4w::Result::failure(error);
                  },
                  [this, then](bool ok) {
                    refreshSnapshots();
                    if (ok) then();
                  });
}

void PrefixToolsDialog::installDependencies() {
  QStringList verbs;
  for (int i = 0; i < depTree_->topLevelItemCount(); ++i)
    for (int j = 0; j < depTree_->topLevelItem(i)->childCount(); ++j) {
      QTreeWidgetItem *c = depTree_->topLevelItem(i)->child(j);
      if (c->checkState(0) == Qt::Checked && (c->flags() & Qt::ItemIsUserCheckable)) verbs << c->text(0);
    }
  if (verbs.isEmpty()) return;
  const q4w::WineTarget t = target_;
  auto run = [this, t, verbs]() {
    startJob(tr("winetricks %1").arg(verbs.join(' ')),
             [t, verbs](const q4w::Task &task) { return q4w::WinetricksProvider().install(t, verbs, task); },
             [this](bool) { fillDependencies(); });
  };
  if (depSnapshot_->isChecked())
    snapshotFirst("winetricks " + verbs.join(' '), run);
  else
    run();
}

// ---------------------------------------------------------------- Components

QWidget *PrefixToolsDialog::buildComponents() {
  auto *w = new QWidget(this);
  auto *l = new QVBoxLayout(w);
  vulkanNote_ = new QLabel(w);
  vulkanNote_->setWordWrap(true);
  l->addWidget(vulkanNote_);
  for (const q4w::DllComponentType &type : q4w::DllComponentType::all()) {
    auto *box = new QGroupBox(type.displayName, w);
    auto *form = new QGridLayout(box);
    ComponentRow row;
    row.state = new QLabel(box);
    row.versions = new QComboBox(box);
    row.versions->setMinimumContentsLength(28);
    row.enable = button("dialog-ok-apply", tr("Enable / switch"), box);
    row.disable = button("edit-undo", tr("Disable (restore Wine DLLs)"), box);
    form->addWidget(new QLabel(tr("In this prefix:"), box), 0, 0);
    form->addWidget(row.state, 0, 1, 1, 3);
    form->addWidget(new QLabel(tr("Version:"), box), 1, 0);
    form->addWidget(row.versions, 1, 1);
    form->addWidget(row.enable, 1, 2);
    form->addWidget(row.disable, 1, 3);
    form->setColumnStretch(1, 1);
    auto *dlls = new QLabel(tr("Replaces: %1").arg(type.dlls.join(", ")), box);
    dlls->setEnabled(false);
    form->addWidget(dlls, 2, 0, 1, 4);
    l->addWidget(box);
    const QString id = type.id;
    connect(row.enable, &QPushButton::clicked, this, [this, id]() { enableComponent(id); });
    connect(row.disable, &QPushButton::clicked, this, [this, id]() { disableComponent(id); });
    componentRows_.insert(id, row);
  }
  auto *refresh = button("view-refresh", tr("Refresh versions"), w);
  auto *row = new QHBoxLayout;
  row->addStretch(1);
  row->addWidget(refresh);
  l->addLayout(row);
  l->addStretch(1);
  connect(refresh, &QPushButton::clicked, this, &PrefixToolsDialog::refreshComponents);
  return w;
}

void PrefixToolsDialog::refreshComponents() {
  auto repo = std::make_shared<q4w::ComponentRepository>();
  auto vulkan = std::make_shared<QString>();
  startJob(tr("Loading DXVK/VKD3D versions..."),
           [repo, vulkan](const q4w::Task &) {
             // Quick Vulkan probe for the warning label.
             QProcess p;
             const QString vk = QStandardPaths::findExecutable("vulkaninfo");
             if (vk.isEmpty()) {
               *vulkan = "unknown";
             } else {
               p.start(vk, {"--summary"});
               p.waitForFinished(15000);
               const QString out = QString::fromLocal8Bit(p.readAll());
               *vulkan = p.exitCode() != 0 ? "none" : out.contains("PHYSICAL_DEVICE_TYPE_CPU") ? "cpu" : "ok";
             }
             q4w::Result r = repo->refresh();
             if (!r) repo->refresh(true);  // fall back to the cache
             return q4w::Result::success();
           },
           [this, repo, vulkan](bool) {
             repo_ = *repo;
             if (*vulkan == "ok") {
               vulkanNote_->setText(tr("A hardware Vulkan driver is available."));
             } else {
               vulkanNote_->setText(
                   tr("<b>No hardware Vulkan driver detected</b> (%1). DXVK and VKD3D-Proton need Vulkan; "
                      "without it keep Wine's built-in Direct3D. In a VM, enable 3D acceleration.")
                       .arg(*vulkan == "cpu" ? tr("software renderer only") : *vulkan == "none" ? tr("none")
                                                                                       : tr("vulkaninfo missing")));
             }
             q4w::DllComponentManager m;
             for (auto it = componentRows_.begin(); it != componentRows_.end(); ++it) {
               const auto st = q4w::DllComponentManager::state(target_.prefixPath, it.key());
               it->state->setText(st ? tr("<b>%1</b> enabled %2").arg(st->version,
                                                                        st->installed.toLocalTime().toString("yyyy-MM-dd HH:mm"))
                                     : tr("not enabled (Wine built-in)"));
               it->versions->clear();
               QStringList seen;
               for (const QString &v : m.installedVersions(it.key())) {
                 it->versions->addItem(QIcon::fromTheme("folder-download"), tr("%1 (downloaded)").arg(v), v);
                 seen << v;
               }
               for (const q4w::ComponentInfo &c : repo_.components(it.key())) {
                 if (c.channel != "stable" || seen.contains(c.name)) continue;
                 it->versions->addItem(c.name, c.name);
               }
               int idx = st ? it->versions->findData(st->version) : -1;
               if (idx < 0) {
                 // Prefer upstream builds ("dxvk-3.1.1", "vkd3d-proton-3.1")
                 // over forks such as dxvk-gplasync, which the repository
                 // may list first.
                 static const QRegularExpression upstream("^(dxvk|vkd3d-proton)-\\d");
                 for (int i = 0; i < it->versions->count() && idx < 0; ++i)
                   if (upstream.match(it->versions->itemData(i).toString()).hasMatch()) idx = i;
               }
               if (idx >= 0) it->versions->setCurrentIndex(idx);
             }
             updateButtons();
           });
}

void PrefixToolsDialog::enableComponent(const QString &type) {
  const QString version = componentRows_.value(type).versions->currentData().toString();
  if (version.isEmpty()) return;
  const q4w::WineTarget t = target_;
  const q4w::ComponentRepository repo = repo_;
  startJob(tr("Enabling %1...").arg(version),
           [t, type, version, repo](const q4w::Task &task) {
             q4w::DllComponentManager m;
             if (!m.hasVersion(type, version)) {
               const auto info = repo.find(version);
               if (!info) return q4w::Result::failure(QObject::tr("%1 is not in the repository").arg(version));
               if (q4w::Result r = m.downloadVersion(repo, *info, q4w::Downloader(), task); !r) return r;
             }
             return m.enable(t, type, version, task);
           },
           [this](bool) { refreshComponents(); });
}

void PrefixToolsDialog::disableComponent(const QString &type) {
  const q4w::WineTarget t = target_;
  startJob(tr("Disabling %1...").arg(type),
           [t, type](const q4w::Task &task) { return q4w::DllComponentManager().disable(t, type, task); },
           [this](bool) { refreshComponents(); });
}

// ---------------------------------------------------------------- Snapshots

QWidget *PrefixToolsDialog::buildSnapshots() {
  auto *w = new QWidget(this);
  snapTree_ = new QTreeWidget(w);
  snapTree_->setObjectName("snapshots");
  snapTree_->setHeaderLabels({tr("Date"), tr("Description"), tr("Size"), tr("Wine")});
  snapTree_->setRootIsDecorated(false);
  snapTree_->setAlternatingRowColors(true);
  snapTree_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
  snapTree_->header()->setStretchLastSection(false);
  snapCreate_ = button("document-save", tr("Create snapshot..."), w);
  snapRestore_ = button("document-revert", tr("Restore"), w);
  snapDelete_ = button("edit-delete", tr("Delete"), w);
  auto *hint = new QLabel(tr("Snapshots are compressed copies of the whole prefix, stored in %1. "
                             "Restoring replaces the prefix atomically; Wine processes of the prefix are "
                             "stopped first.")
                              .arg(q4w::SnapshotManager().storageDir(target_.prefixPath)),
                          w);
  hint->setWordWrap(true);
  hint->setEnabled(false);
  hint->setTextInteractionFlags(Qt::TextSelectableByMouse);
  auto *buttons = new QHBoxLayout;
  buttons->addWidget(snapCreate_);
  buttons->addStretch(1);
  buttons->addWidget(snapRestore_);
  buttons->addWidget(snapDelete_);
  auto *l = new QVBoxLayout(w);
  l->addWidget(snapTree_, 1);
  l->addWidget(hint);
  l->addLayout(buttons);
  connect(snapTree_, &QTreeWidget::currentItemChanged, this, &PrefixToolsDialog::updateButtons);
  connect(snapCreate_, &QPushButton::clicked, this, &PrefixToolsDialog::createSnapshot);
  connect(snapRestore_, &QPushButton::clicked, this, &PrefixToolsDialog::restoreSnapshot);
  connect(snapDelete_, &QPushButton::clicked, this, &PrefixToolsDialog::deleteSnapshot);
  return w;
}

void PrefixToolsDialog::refreshSnapshots() {
  if (!snapTree_) return;
  snapTree_->clear();
  QLocale locale;
  for (const q4w::Snapshot &s : q4w::SnapshotManager().list(target_.prefixPath)) {
    auto *item = new QTreeWidgetItem(snapTree_, {s.created.toLocalTime().toString("yyyy-MM-dd HH:mm:ss"),
                                                 s.message, locale.formattedDataSize(s.archiveSize), s.runner});
    item->setData(0, Qt::UserRole, s.id);
    item->setToolTip(0, s.id);
  }
  updateButtons();
}

void PrefixToolsDialog::createSnapshot() {
  bool ok = false;
  const QString message = QInputDialog::getText(this, tr("Create snapshot"), tr("Description:"),
                                                QLineEdit::Normal, tr("manual"), &ok);
  if (!ok) return;
  const q4w::WineTarget t = target_;
  startJob(tr("Creating snapshot..."),
           [t, message](const q4w::Task &task) {
             QString error;
             return q4w::SnapshotManager().create(t, message, task, &error) ? q4w::Result::success()
                                                                            : q4w::Result::failure(error);
           },
           [this](bool) { refreshSnapshots(); });
}

void PrefixToolsDialog::restoreSnapshot() {
  QTreeWidgetItem *item = snapTree_->currentItem();
  if (!item) return;
  const QString id = item->data(0, Qt::UserRole).toString();
  if (QMessageBox::warning(this, tr("Restore snapshot"),
                           tr("Replace the prefix with the snapshot from %1?\n\nAll changes made since then "
                              "are lost, and running programs of this prefix are closed.")
                               .arg(item->text(0)),
                           QMessageBox::Yes | QMessageBox::Cancel) != QMessageBox::Yes)
    return;
  const q4w::WineTarget t = target_;
  startJob(tr("Restoring snapshot..."),
           [t, id](const q4w::Task &task) { return q4w::SnapshotManager().restore(t, id, task); },
           [this](bool) {
             refreshSnapshots();
             fillDependencies();
           });
}

void PrefixToolsDialog::deleteSnapshot() {
  QTreeWidgetItem *item = snapTree_->currentItem();
  if (!item) return;
  if (QMessageBox::question(this, tr("Delete snapshot"), tr("Delete the snapshot from %1?").arg(item->text(0))) !=
      QMessageBox::Yes)
    return;
  const q4w::Result r = q4w::SnapshotManager().remove(target_.prefixPath, item->data(0, Qt::UserRole).toString());
  if (!r) QMessageBox::warning(this, tr("Delete snapshot"), r.error);
  refreshSnapshots();
}

// ---------------------------------------------------------------- Diagnostics

QWidget *PrefixToolsDialog::buildDiagnostics() {
  auto *w = new QWidget(this);
  auto *check = button("checkbox", tr("Check prefix"), w);
  auto *save = button("document-save-as", tr("Save report..."), w);
  preset_ = new QComboBox(w);
  for (const q4w::DebugPreset &p : q4w::Diagnostics::debugPresets()) preset_->addItem(p.title, p.channels);
  preset_->setCurrentIndex(3);  // DLL loading and imports
  debugArgs_ = new QLineEdit(w);
  debugArgs_->setPlaceholderText(tr("arguments"));
  auto *run = button("system-run", tr("Debug run..."), w);
  run->setToolTip(tr("Run a program with the selected WINEDEBUG channels, save the log and analyse it"));
  auto *analyze = button("document-open", tr("Analyse log..."), w);
  installSuggested_ = button("run-build-install", tr("Install suggested"), w);

  report_ = new QPlainTextEdit(w);
  report_->setObjectName("report");
  report_->setReadOnly(true);
  report_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  report_->setLineWrapMode(QPlainTextEdit::NoWrap);
  findings_ = new QTreeWidget(w);
  findings_->setHeaderLabels({tr("Problem"), tr("Count"), tr("Suggestion")});
  findings_->setRootIsDecorated(false);
  findings_->setWordWrap(true);
  findings_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  findings_->header()->setSectionResizeMode(2, QHeaderView::Stretch);

  auto *row1 = new QHBoxLayout;
  row1->addWidget(check);
  row1->addWidget(save);
  row1->addStretch(1);
  row1->addWidget(new QLabel(tr("Preset:"), w));
  row1->addWidget(preset_);
  row1->addWidget(debugArgs_);
  row1->addWidget(run);
  row1->addWidget(analyze);
  auto *split = new QSplitter(Qt::Vertical, w);
  split->addWidget(report_);
  auto *fw = new QWidget(split);
  auto *fl = new QVBoxLayout(fw);
  fl->setContentsMargins(0, 0, 0, 0);
  auto *frow = new QHBoxLayout;
  frow->addWidget(new QLabel(tr("Log analysis:"), fw), 1);
  frow->addWidget(installSuggested_);
  fl->addLayout(frow);
  fl->addWidget(findings_);
  split->addWidget(fw);
  auto *l = new QVBoxLayout(w);
  l->addLayout(row1);
  l->addWidget(split, 1);

  connect(check, &QPushButton::clicked, this, &PrefixToolsDialog::checkPrefix);
  connect(save, &QPushButton::clicked, this, &PrefixToolsDialog::saveReport);
  connect(run, &QPushButton::clicked, this, &PrefixToolsDialog::debugRun);
  connect(analyze, &QPushButton::clicked, this, &PrefixToolsDialog::analyzeLogFile);
  connect(installSuggested_, &QPushButton::clicked, this, &PrefixToolsDialog::installSuggested);
  return w;
}

void PrefixToolsDialog::checkPrefix() {
  auto text = std::make_shared<QString>();
  const q4w::WineTarget t = target_;
  startJob(tr("Checking prefix..."),
           [t, text](const q4w::Task &task) {
             *text = q4w::Diagnostics::prefix(t, task).toText();
             return q4w::Result::success();
           },
           [this, text](bool) { report_->setPlainText(*text); });
}

void PrefixToolsDialog::debugRun() {
  const QString exe = QFileDialog::getOpenFileName(this, tr("Program to debug"), target_.prefixPath + "/drive_c",
                                                   tr("Windows programs (*.exe *.msi *.bat);;All files (*)"));
  if (exe.isEmpty()) return;
  const QString channels = preset_->currentData().toString();
  const QStringList args = QProcess::splitCommand(debugArgs_->text());
  auto logFile = std::make_shared<QString>();
  auto code = std::make_shared<int>(-1);
  const q4w::WineTarget t = target_;
  report_->setPlainText(tr("Running %1 with WINEDEBUG=%2 ...\nClose the program (or press Cancel) to analyse "
                           "the log.").arg(exe, channels));
  startJob(tr("Debug run of %1").arg(QFileInfo(exe).fileName()),
           [t, exe, args, channels, logFile, code](const q4w::Task &task) {
             return q4w::Diagnostics::runWithDebug(t, exe, args, channels, task, logFile.get(), code.get());
           },
           [this, logFile, code](bool) {
             if (logFile->isEmpty()) return;
             lastLog_ = *logFile;
             QFile f(*logFile);
             f.open(QIODevice::ReadOnly);
             const QString text = QString::fromUtf8(f.readAll());
             report_->setPlainText(tr("Exit code %1. Full log: %2\n\n").arg(*code).arg(*logFile) + text.right(200000));
             showFindings(q4w::Diagnostics::analyzeLog(text));
           });
}

void PrefixToolsDialog::analyzeLogFile() {
  const QString file = QFileDialog::getOpenFileName(this, tr("Wine log file"), QDir::homePath(),
                                                    tr("Logs (*.log *.txt);;All files (*)"));
  if (file.isEmpty()) return;
  QFile f(file);
  if (!f.open(QIODevice::ReadOnly)) return;
  const QString text = QString::fromUtf8(f.readAll());
  report_->setPlainText(text.right(200000));
  showFindings(q4w::Diagnostics::analyzeLog(text));
}

void PrefixToolsDialog::showFindings(const QList<q4w::LogFinding> &findings) {
  findings_->clear();
  for (const q4w::LogFinding &f : findings) {
    auto *item = new QTreeWidgetItem(findings_, {QStringLiteral("[%1] %2").arg(q4w::LogFinding::kindName(f.kind), f.subject),
                                                 QString::number(f.count), f.suggestion});
    item->setToolTip(0, f.detail);
    item->setToolTip(2, f.suggestion);
    item->setData(0, Qt::UserRole, f.winetricksVerb);
  }
  if (findings.isEmpty())
    new QTreeWidgetItem(findings_, {tr("No known problem patterns found"), QString(), QString()});
  updateButtons();
}

void PrefixToolsDialog::installSuggested() {
  QStringList verbs;
  const QStringList have = q4w::WinetricksProvider().installed(target_);
  for (int i = 0; i < findings_->topLevelItemCount(); ++i) {
    const QString v = findings_->topLevelItem(i)->data(0, Qt::UserRole).toString();
    if (!v.isEmpty() && !verbs.contains(v) && !have.contains(v)) verbs << v;
  }
  if (verbs.isEmpty()) {
    QMessageBox::information(this, tr("Install suggested"), tr("The suggested verbs are already installed."));
    return;
  }
  if (QMessageBox::question(this, tr("Install suggested"),
                            tr("Install with winetricks: %1?").arg(verbs.join(", "))) != QMessageBox::Yes)
    return;
  const q4w::WineTarget t = target_;
  startJob(tr("winetricks %1").arg(verbs.join(' ')),
           [t, verbs](const q4w::Task &task) { return q4w::WinetricksProvider().install(t, verbs, task); },
           [this](bool) { fillDependencies(); });
}

void PrefixToolsDialog::saveReport() {
  const QString file = QFileDialog::getSaveFileName(this, tr("Save report"),
                                                    QDir::homePath() + "/q4wine-report.txt",
                                                    tr("Text files (*.txt)"));
  if (file.isEmpty()) return;
  QFile f(file);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
    QMessageBox::warning(this, tr("Save report"), f.errorString());
    return;
  }
  f.write(report_->toPlainText().toUtf8());
  f.write("\n\n--- Task log ---\n");
  f.write(panel_->logText().toUtf8());
}
