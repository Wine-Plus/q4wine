/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "prefixtransferdialogs.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QLocale>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSqlQuery>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>
#include <memory>

#include "backend/database.h"
#include "backend/prefixtransfer.h"
#include "backgroundtask.h"
#include "runnersdialog.h"
#include "taskpanel.h"

namespace {

const char *kArchiveFilter = QT_TRANSLATE_NOOP("PrefixTransfer", "Q4Wine prefix archives (*.tar.zst)");

//! A dialog that can't be closed while its job runs.
class ProgressDialog : public QDialog {
 public:
  using QDialog::QDialog;
  bool running = false;
  void reject() override {
    if (!running) QDialog::reject();
  }
};

/*! Runs job on a worker thread with a progress panel. onSuccess runs in the
 *  GUI thread afterwards (database work) and may fail. Returns true if both
 *  succeeded. The dialog stays open with the log until the user closes it. */
bool runWithProgress(QWidget *parent, const QString &title, const QString &intro,
                     BackgroundTask::Job job,
                     const std::function<q4w::Result(TaskPanel *)> &onSuccess,
                     const std::function<QString()> &doneText) {
  ProgressDialog dlg(parent);
  dlg.setWindowTitle(title);
  auto *layout = new QVBoxLayout(&dlg);
  auto *label = new QLabel(intro, &dlg);
  label->setWordWrap(true);
  layout->addWidget(label);
  auto *task = new BackgroundTask(&dlg);
  auto *panel = new TaskPanel(task, &dlg);
  layout->addWidget(panel);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
  buttons->setEnabled(false);
  layout->addWidget(buttons);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

  bool ok = false;
  QObject::connect(task, &BackgroundTask::finished, &dlg, [&](bool jobOk, const QString &) {
    dlg.running = false;
    buttons->setEnabled(true);
    if (!jobOk) return;
    if (q4w::Result r = onSuccess ? onSuccess(panel) : q4w::Result::success(); !r) {
      panel->setStatus(QObject::tr("Failed: %1").arg(r.error));
      return;
    }
    ok = true;
    panel->setStatus(QObject::tr("Done."));
    label->setText(doneText());
  });
  QTimer::singleShot(0, &dlg, [&] {
    dlg.running = true;
    task->start(title, job);
  });
  dlg.resize(560, dlg.sizeHint().height());
  dlg.exec();
  return ok;
}

//! Is a wineserver running for this prefix (same user)?
bool prefixRunning(const QString &prefixPath) {
  const QByteArray wanted = "WINEPREFIX=" + QFile::encodeName(QDir::cleanPath(prefixPath));
  for (const QString &pid : QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    if (pid.toInt() <= 0) continue;
    QFile comm("/proc/" + pid + "/comm");
    if (!comm.open(QIODevice::ReadOnly) || comm.readAll().trimmed() != "wineserver") continue;
    QFile env("/proc/" + pid + "/environ");
    if (!env.open(QIODevice::ReadOnly)) continue;
    for (const QByteArray &var : env.readAll().split('\0'))
      if (var == wanted || var == wanted + "/") return true;
  }
  return false;
}

QFileDialog::Options dialogOptions() { return QFileDialog::Options(); }

}  // namespace

void exportPrefixToArchive(QWidget *parent, const QString &prefixName) {
  if (!q4w::Database::ensureOpen().ok) return;
  QString error;
  const auto plan = q4w::PrefixTransfer::planExport(prefixName, &error);
  if (!plan) {
    QMessageBox::warning(parent, QObject::tr("Export prefix"), error);
    return;
  }
  QString file = QFileDialog::getSaveFileName(
      parent, QObject::tr("Export prefix '%1' to archive").arg(prefixName),
      QDir::homePath() + "/" + prefixName + "-prefix.tar.zst",
      QCoreApplication::translate("PrefixTransfer", kArchiveFilter), nullptr, dialogOptions());
  if (file.isEmpty()) return;
  if (!file.endsWith(".tar.zst")) file += ".tar.zst";

  if (prefixRunning(plan->prefixPath) &&
      QMessageBox::question(parent, QObject::tr("Export prefix"),
                            QObject::tr("Programs are running in '%1'. They will be closed "
                                        "before the export. Continue?").arg(prefixName)) != QMessageBox::Yes)
    return;

  const q4w::PrefixTransfer::ExportPlan p = *plan;
  const int launchers = p.manifest.value("launchers").toArray().size();
  runWithProgress(
      parent, QObject::tr("Export prefix"),
      QObject::tr("Packing <b>%1</b> with its %n launcher(s) and settings into<br><tt>%2</tt>", "",
                  launchers).arg(prefixName.toHtmlEscaped(), file.toHtmlEscaped()),
      [p, file](const q4w::Task &t) { return q4w::PrefixTransfer::writeExport(p, file, t); },
      nullptr,
      [prefixName, file] {
        return QObject::tr("<p><b>%1</b> is exported to <tt>%2</tt> (%3 MiB).</p><p>On the other "
                           "computer, use <i>File &gt; Import prefix from archive</i>.</p>")
            .arg(prefixName.toHtmlEscaped(), file.toHtmlEscaped())
            .arg(QFileInfo(file).size() / (1024 * 1024));
      });
}

QString importPrefixFromArchive(QWidget *parent) {
  if (!q4w::Database::ensureOpen().ok) return QString();
  const QString file = QFileDialog::getOpenFileName(
      parent, QObject::tr("Import prefix from archive"), QDir::homePath(),
      QCoreApplication::translate("PrefixTransfer", kArchiveFilter) + ";;" +
          QObject::tr("Old Q4Wine prefix archives (*.tbz)") + ";;" + QObject::tr("All files (*)"),
      nullptr, dialogOptions());
  if (file.isEmpty()) return QString();
  QString error;
  const auto manifest = q4w::PrefixTransfer::readManifest(file, &error);
  if (!manifest) {
    QMessageBox::warning(parent, QObject::tr("Import prefix"), error);
    return QString();
  }
  const QJsonObject m = *manifest;

  // ---- name, folder and Wine version ----
  QDialog dlg(parent);
  dlg.setWindowTitle(QObject::tr("Import prefix"));
  auto *layout = new QVBoxLayout(&dlg);
  QString about;
  if (m.value("legacy").toBool()) {
    about = QObject::tr("<p>An archive from the original Q4Wine. It holds only the prefix files; "
                        "add its launchers after the import.</p>");
  } else {
    const int launchers = m.value("launchers").toArray().size();
    const QDateTime created = QDateTime::fromString(m.value("created").toString(), Qt::ISODate);
    about = QObject::tr("<p><b>%1</b>, with %n launcher(s), exported %2 by user <i>%3</i>.</p>"
                        "<p>The Windows profile and paths are adapted to your user and home "
                        "folder, and drives that don't exist here are removed.</p>", "", launchers)
                .arg(m.value("name").toString().toHtmlEscaped(),
                     QLocale().toString(created.toLocalTime(), QLocale::ShortFormat),
                     m.value("user").toString().toHtmlEscaped());
  }
  auto *info = new QLabel(about, &dlg);
  info->setWordWrap(true);
  layout->addWidget(info);

  auto *form = new QFormLayout;
  auto *name = new QLineEdit(m.value("name").toString(), &dlg);
  form->addRow(QObject::tr("Prefix name:"), name);
  auto *dirRow = new QHBoxLayout;
  auto *dir = new QLineEdit(q4w::PrefixTransfer::defaultImportDir(name->text()), &dlg);
  auto *browse = new QPushButton(QObject::tr("Browse..."), &dlg);
  dirRow->addWidget(dir);
  dirRow->addWidget(browse);
  form->addRow(QObject::tr("Folder:"), dirRow);
  auto *versionRow = new QHBoxLayout;
  auto *version = new QComboBox(&dlg);
  auto *runners = new QPushButton(QObject::tr("Manage Wine runners..."), &dlg);
  versionRow->addWidget(version, 1);
  versionRow->addWidget(runners);
  form->addRow(QObject::tr("Wine version:"), versionRow);
  layout->addLayout(form);
  auto *note = new QLabel(&dlg);
  note->setWordWrap(true);
  layout->addWidget(note);
  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
  buttons->button(QDialogButtonBox::Ok)->setText(QObject::tr("Import"));
  layout->addWidget(buttons);

  const QString wanted = m.value("runner").toString();
  auto fillVersions = [&] {
    const QString keep = version->currentText();
    version->clear();
    QSqlQuery q("SELECT name FROM versions ORDER BY name<>'Default', name");
    while (q.next()) version->addItem(q.value(0).toString());
    const QString suggested = q4w::PrefixTransfer::suggestedVersion(m);
    version->setCurrentText(keep.isEmpty() || keep == "Default" ? suggested : keep);
    note->setVisible(suggested != wanted && !wanted.isEmpty());
    note->setText(QObject::tr("<i>%1</i>, which this prefix used, is not installed here. Install "
                              "it under <i>Manage Wine runners</i>, or use another version.")
                      .arg(wanted.toHtmlEscaped()));
  };
  fillVersions();

  // The folder follows the name until the user picks one
  bool dirEdited = false;
  QObject::connect(dir, &QLineEdit::textEdited, &dlg, [&] { dirEdited = true; });
  QObject::connect(name, &QLineEdit::textChanged, &dlg, [&](const QString &n) {
    if (!dirEdited) dir->setText(q4w::PrefixTransfer::defaultImportDir(n));
  });
  QObject::connect(browse, &QPushButton::clicked, &dlg, [&] {
    const QString d = QFileDialog::getExistingDirectory(&dlg, QObject::tr("Folder for the prefix"),
                                                        QFileInfo(dir->text()).absolutePath());
    if (d.isEmpty()) return;
    // An empty folder is used as is; otherwise create the prefix inside it
    dir->setText(QDir(d).isEmpty() ? d : d + "/" + name->text());
    dirEdited = true;
  });
  QObject::connect(runners, &QPushButton::clicked, &dlg, [&] {
    RunnersDialog r(&dlg);
    r.exec();
    fillVersions();
  });
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, [&] {
    const QString n = name->text().trimmed();
    const QString d = dir->text().trimmed();
    QString problem;
    if (n.isEmpty()) problem = QObject::tr("Enter a name for the prefix.");
    else if (q4w::Database::prefix(n)) problem = QObject::tr("A prefix named '%1' already exists.").arg(n);
    else if (d.isEmpty() || !QDir::isAbsolutePath(d)) problem = QObject::tr("Choose a folder for the prefix.");
    else if (QFileInfo::exists(d) && !QDir(d).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot))
      problem = QObject::tr("%1 is not empty. Choose another folder.").arg(d);
    if (!problem.isEmpty()) {
      QMessageBox::warning(&dlg, QObject::tr("Import prefix"), problem);
      return;
    }
    dlg.accept();
  });
  dlg.resize(600, dlg.sizeHint().height());
  if (dlg.exec() != QDialog::Accepted) return QString();

  // ---- unpack on a worker, register in the GUI thread ----
  const QString prefixName = name->text().trimmed();
  const QString destDir = dir->text().trimmed();
  const QString versionName = version->currentText();
  const q4w::WineRunner runner =
      q4w::Database::versionRunner(versionName, m.value("arch").toString()).value_or(q4w::WineRunner());
  auto unpacked = std::make_shared<std::optional<q4w::PrefixTransfer::ImportResult>>();
  const bool ok = runWithProgress(
      parent, QObject::tr("Import prefix"),
      QObject::tr("Importing <b>%1</b> into<br><tt>%2</tt>").arg(prefixName.toHtmlEscaped(),
                                                                destDir.toHtmlEscaped()),
      [=](const q4w::Task &t) {
        QString err;
        *unpacked = q4w::PrefixTransfer::unpackImport(file, m, prefixName, destDir, runner, t, &err);
        if (!*unpacked) return q4w::Result::failure(err);
        for (const QString &n : (*unpacked)->notes) t.say(n);
        return q4w::Result::success();
      },
      [=](TaskPanel *) {
        q4w::Result r = q4w::PrefixTransfer::registerImport(m, prefixName, **unpacked, versionName);
        if (!r) r.error += QObject::tr(" (the files are in %1)").arg((*unpacked)->prefixPath);
        return r;
      },
      [prefixName, destDir] {
        return QObject::tr("<p><b>%1</b> is imported into <tt>%2</tt> and ready to use. Its "
                           "launchers are in the Programs tab; the log lists what was adapted.</p>")
            .arg(prefixName.toHtmlEscaped(), destDir.toHtmlEscaped());
      });
  return ok ? prefixName : QString();
}
