/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "recipesdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSplitter>
#include <QTextBrowser>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <memory>

#include "backend/database.h"
#include "backend/runner.h"
#include "backend/snapshots.h"
#include "backgroundtask.h"
#include "taskpanel.h"

RecipesDialog::RecipesDialog(const QString &defaultPrefix, QWidget *parent) : QDialog(parent) {
  setWindowTitle(tr("Install from recipe"));
  resize(900, 640);
  task_ = new BackgroundTask(this);

  list_ = new QTreeWidget(this);
  list_->setHeaderLabels({tr("Recipe")});
  list_->setUniformRowHeights(true);
  details_ = new QTextBrowser(this);
  details_->setOpenExternalLinks(false);

  // Target
  auto *targetBox = new QGroupBox(tr("Target prefix"), this);
  newPrefix_ = new QRadioButton(tr("New prefix:"), targetBox);
  existingPrefix_ = new QRadioButton(tr("Existing prefix:"), targetBox);
  prefixName_ = new QLineEdit(targetBox);
  prefixName_->setObjectName("prefixName");
  prefixName_->setPlaceholderText(tr("name (created in ~/wine/NAME)"));
  runner_ = new QComboBox(targetBox);
  runner_->setObjectName("runner");
  for (const q4w::WineRunner &r : q4w::RunnerManager().installed())
    runner_->addItem(r.kind == q4w::WineRunner::Kind::System ? tr("%1 (system Wine)").arg(r.name) : r.name, r.name);
  prefixes_ = new QComboBox(targetBox);
  if (q4w::Database::ensureOpen())
    for (const q4w::PrefixRecord &p : q4w::Database::prefixes()) prefixes_->addItem(p.name, p.name);
  snapshot_ = new QCheckBox(tr("Snapshot the existing prefix first"), targetBox);
  snapshot_->setChecked(true);
  auto *tg = new QGridLayout(targetBox);
  tg->addWidget(newPrefix_, 0, 0);
  tg->addWidget(prefixName_, 0, 1);
  tg->addWidget(new QLabel(tr("Wine:"), targetBox), 0, 2);
  tg->addWidget(runner_, 0, 3);
  tg->addWidget(existingPrefix_, 1, 0);
  tg->addWidget(prefixes_, 1, 1);
  tg->addWidget(snapshot_, 1, 2, 1, 2);
  tg->setColumnStretch(1, 1);
  // "Default" (~/.wine) is only pre-selected on request, never implicitly.
  if (!defaultPrefix.isEmpty() && defaultPrefix != QLatin1String("Default") &&
      prefixes_->findData(defaultPrefix) >= 0) {
    prefixes_->setCurrentIndex(prefixes_->findData(defaultPrefix));
    existingPrefix_->setChecked(true);
  } else {
    newPrefix_->setChecked(true);
  }

  filesBox_ = new QGroupBox(tr("Installer files"), this);
  filesForm_ = new QFormLayout(filesBox_);

  auto *right = new QWidget(this);
  auto *rl = new QVBoxLayout(right);
  rl->setContentsMargins(0, 0, 0, 0);
  rl->addWidget(details_, 1);
  rl->addWidget(filesBox_);
  rl->addWidget(targetBox);
  auto *split = new QSplitter(this);
  split->addWidget(list_);
  split->addWidget(right);
  split->setStretchFactor(1, 2);

  panel_ = new TaskPanel(task_, this);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  run_ = buttons->addButton(tr("Run recipe"), QDialogButtonBox::ActionRole);
  run_->setIcon(QIcon::fromTheme("run-build-install"));
  auto *reloadBtn = buttons->addButton(tr("Reload"), QDialogButtonBox::ResetRole);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(run_, &QPushButton::clicked, this, &RecipesDialog::run);
  connect(reloadBtn, &QPushButton::clicked, this, &RecipesDialog::reload);

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(6, 6, 6, 6);
  layout->addWidget(split, 1);
  layout->addWidget(panel_);
  layout->addWidget(buttons);

  connect(list_, &QTreeWidget::currentItemChanged, this, &RecipesDialog::selectionChanged);
  for (QObject *o : {static_cast<QObject *>(newPrefix_), static_cast<QObject *>(existingPrefix_)})
    connect(static_cast<QRadioButton *>(o), &QRadioButton::toggled, this, &RecipesDialog::updateButtons);
  connect(prefixName_, &QLineEdit::textChanged, this, &RecipesDialog::updateButtons);
  connect(task_, &BackgroundTask::finished, this, &RecipesDialog::updateButtons);
  reload();
}

void RecipesDialog::done(int r) {
  if (task_->isRunning()) {
    if (QMessageBox::question(this, tr("Recipe running"),
                              tr("A recipe is still running. Cancel it and close?")) != QMessageBox::Yes)
      return;
    task_->cancel();
  }
  QDialog::done(r);
}

void RecipesDialog::reload() {
  QStringList problems;
  recipes_ = q4w::Recipes::available(&problems);
  list_->clear();
  QMap<QString, QTreeWidgetItem *> cats;
  for (int i = 0; i < recipes_.size(); ++i) {
    const q4w::Recipe &r = recipes_[i];
    QTreeWidgetItem *cat = cats.value(r.category);
    if (!cat) {
      cat = new QTreeWidgetItem(list_, {r.category});
      cats.insert(r.category, cat);
    }
    auto *item = new QTreeWidgetItem(cat, {r.name});
    item->setData(0, Qt::UserRole, i);
    item->setToolTip(0, r.sourceFile);
  }
  list_->sortItems(0, Qt::AscendingOrder);
  list_->expandAll();
  for (const QString &p : problems) panel_->appendLog(tr("Invalid recipe: %1").arg(p));
  panel_->setStatus(tr("%n recipe(s). Your own recipes go in %1", "", recipes_.size())
                        .arg(q4w::Recipes::searchPaths().last()));
  selectionChanged();
}

const q4w::Recipe *RecipesDialog::current() const {
  QTreeWidgetItem *item = list_->currentItem();
  if (!item || !item->data(0, Qt::UserRole).isValid()) return nullptr;
  return &recipes_.at(item->data(0, Qt::UserRole).toInt());
}

void RecipesDialog::selectionChanged() {
  // Rebuild the per-recipe file pickers.
  while (filesForm_->rowCount() > 0) filesForm_->removeRow(0);
  fileEdits_.clear();
  const q4w::Recipe *r = current();
  if (!r) {
    details_->setHtml(tr("<p>Select a recipe.</p><p>Recipes prepare a prefix (Windows version, "
                         "winetricks dependencies, DXVK...) and install an application.</p>"));
    filesBox_->setVisible(false);
    updateButtons();
    return;
  }
  QString html = QStringLiteral("<h3>%1</h3><p>%2</p>").arg(r->name.toHtmlEscaped(), r->description.toHtmlEscaped());
  if (!r->notes.isEmpty())
    html += QStringLiteral("<p><b>%1</b> %2</p>").arg(tr("Notes:"), r->notes.toHtmlEscaped());
  html += QStringLiteral("<p><b>%1</b> %2%3</p>")
              .arg(tr("Prefix:"), r->arch, r->windows.isEmpty() ? QString() : ", " + r->windows);
  if (!r->dependencies.isEmpty())
    html += QStringLiteral("<p><b>%1</b> %2</p>").arg(tr("Dependencies:"), r->dependencies.join(", ").toHtmlEscaped());
  html += "<ol>";
  for (const q4w::RecipeStep &s : r->steps) {
    QString what = s.label.isEmpty() ? s.action : s.label;
    if (s.action == "install" && !s.local) what += " — " + s.url.host();
    html += "<li>" + what.toHtmlEscaped() + "</li>";
  }
  html += "</ol>";
  for (const q4w::RecipeLauncher &l : r->launchers)
    html += QStringLiteral("<p>%1 <code>%2</code> → %3</p>")
                .arg(tr("Launcher:"), l.path.toHtmlEscaped(), l.folder.toHtmlEscaped());
  details_->setHtml(html);
  if (newPrefix_->isChecked() && (prefixName_->text().isEmpty() || !prefixName_->isModified()))
    prefixName_->setText(r->id);

  const QList<int> local = r->localSteps();
  filesBox_->setVisible(!local.isEmpty());
  for (int idx : local) {
    const q4w::RecipeStep &s = r->steps[idx];
    auto *edit = new QLineEdit(filesBox_);
    edit->setObjectName("installerFile");
    edit->setPlaceholderText(s.localPrompt);
    auto *browse = new QToolButton(filesBox_);
    browse->setIcon(QIcon::fromTheme("document-open"));
    const QString filter = s.localPatterns.isEmpty() ? QStringLiteral("*.exe *.msi") : s.localPatterns.join(' ');
    connect(browse, &QToolButton::clicked, this, [this, edit, s, filter]() {
      const QString f = QFileDialog::getOpenFileName(this, s.localPrompt, QDir::homePath(),
                                                     tr("Installers (%1);;All files (*)").arg(filter));
      if (!f.isEmpty()) edit->setText(f);
    });
    connect(edit, &QLineEdit::textChanged, this, &RecipesDialog::updateButtons);
    auto *row = new QHBoxLayout;
    row->addWidget(edit, 1);
    row->addWidget(browse);
    filesForm_->addRow(s.label.isEmpty() ? tr("Installer:") : s.label + ":", row);
    fileEdits_ << edit;
  }
  updateButtons();
}

void RecipesDialog::updateButtons() {
  const bool idle = !task_->isRunning();
  bool ok = current() != nullptr;
  for (QLineEdit *e : fileEdits_) ok &= QFileInfo(e->text()).isFile();
  if (newPrefix_->isChecked())
    ok &= !prefixName_->text().trimmed().isEmpty() && runner_->count() > 0;
  else
    ok &= prefixes_->count() > 0;
  prefixName_->setEnabled(newPrefix_->isChecked());
  runner_->setEnabled(newPrefix_->isChecked());
  prefixes_->setEnabled(existingPrefix_->isChecked());
  snapshot_->setEnabled(existingPrefix_->isChecked());
  run_->setEnabled(idle && ok);
  list_->setEnabled(idle);
}

void RecipesDialog::run() {
  const q4w::Recipe *rp = current();
  if (!rp) return;
  const q4w::Recipe recipe = *rp;
  if (q4w::Result db = q4w::Database::ensureOpen(); !db) {
    QMessageBox::warning(this, tr("Database"), db.error);
    return;
  }
  QMap<int, QString> files;
  const QList<int> local = recipe.localSteps();
  for (int i = 0; i < local.size(); ++i) files.insert(local[i], fileEdits_[i]->text());

  // Resolve the target in the GUI thread (database access).
  q4w::WineTarget target;
  QString prefixName;
  const bool create = newPrefix_->isChecked();
  QString versionName = "Default";
  if (create) {
    prefixName = prefixName_->text().trimmed();
    if (q4w::Database::prefix(prefixName)) {
      QMessageBox::warning(this, tr("Prefix exists"), tr("A prefix named '%1' already exists.").arg(prefixName));
      return;
    }
    const QString dir = QDir::homePath() + "/wine/" + prefixName;
    if (QFileInfo::exists(dir + "/system.reg")) {
      QMessageBox::warning(this, tr("Prefix exists"), tr("%1 already contains a Wine prefix.").arg(dir));
      return;
    }
    auto runner = q4w::RunnerManager().findInstalled(runner_->currentData().toString());
    if (!runner) return;
    if (runner->kind != q4w::WineRunner::Kind::System) {
      QString error;
      if (q4w::Database::registerRunner(*runner, &error) < 0) {
        QMessageBox::warning(this, tr("Runner"), error);
        return;
      }
      versionName = runner->name;
    }
    target = q4w::WineTarget{dir, recipe.arch, *runner, {}};
  } else {
    prefixName = prefixes_->currentData().toString();
    const auto rec = q4w::Database::prefix(prefixName);
    if (!rec) return;
    target = q4w::WineTarget{rec->path, rec->arch, rec->runner, {}};
    if (!target.runner.isValid())
      if (auto sys = q4w::WineRunner::system()) target.runner = *sys;
  }
  if (!recipe.notes.isEmpty() &&
      QMessageBox::information(this, recipe.name, recipe.notes, QMessageBox::Ok | QMessageBox::Cancel) !=
          QMessageBox::Ok)
    return;

  const bool snapshot = !create && snapshot_->isChecked();
  auto outcome = std::make_shared<q4w::RecipeOutcome>();
  auto booted = std::make_shared<bool>(false);
  connect(task_, &BackgroundTask::finished, this,
          [this, create, prefixName, target, versionName, outcome, booted, recipe](bool ok, const QString &) {
            // Register a created prefix even if a later step failed, so the
            // user can inspect and fix it in Q4Wine.
            if (create && *booted) {
              if (q4w::Result r = q4w::Database::addPrefix(prefixName, target.prefixPath, target.arch, versionName); r)
                databaseChanged_ = true;
              else
                panel_->appendLog(tr("Could not register prefix: %1").arg(r.error));
            }
            for (int i = 0; i < outcome->launchers.size(); ++i) {
              const q4w::RecipeLauncher &l = outcome->launchers[i];
              const QFileInfo exe(outcome->launcherExecs[i]);
              const q4w::Result r = q4w::Database::addLauncher(prefixName, l.folder, l.name, exe.filePath(),
                                                               l.arguments, exe.absolutePath(), l.description);
              panel_->appendLog(r ? tr("Added launcher %1/%2").arg(l.folder, l.name) : r.error);
              databaseChanged_ |= r.ok;
            }
            for (const QString &w : outcome->warnings) panel_->appendLog(w);
            if (ok)
              QMessageBox::information(this, recipe.name,
                                       tr("%1 was installed into prefix '%2'.").arg(recipe.name, prefixName));
          },
          Qt::SingleShotConnection);
  task_->start(tr("Running recipe %1...").arg(recipe.name),
               [recipe, target, files, create, snapshot, outcome, booted](const q4w::Task &task) {
                 if (create) {
                   task.say(QObject::tr("Creating prefix %1 (wineboot)...").arg(target.prefixPath));
                   const q4w::CommandResult boot = q4w::WineTool::wineboot(target, false, task);
                   if (!boot.ok() || !QFileInfo::exists(target.prefixPath + "/system.reg"))
                     return q4w::Result::failure(QObject::tr("wineboot failed (%1)").arg(boot.describe()));
                   *booted = true;
                 } else if (snapshot) {
                   QString error;
                   if (!q4w::SnapshotManager().create(target, "auto: before recipe " + recipe.id, task, &error))
                     return q4w::Result::failure(error);
                 }
                 return q4w::Recipes::run(recipe, target, files, task, outcome.get());
               });
  updateButtons();
}
