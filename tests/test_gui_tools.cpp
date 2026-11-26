// Drives the Prefix tools and Recipes dialogs offscreen with a fake Wine and
// a fake winetricks. Set Q4WINE_SCREENSHOT_DIR to save screenshots.

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QSqlQuery>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalSpy>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>

#include "backend/database.h"
#include "backend/snapshots.h"
#include "q4wine-gui/manager/backgroundtask.h"
#include "q4wine-gui/manager/prefixtoolsdialog.h"
#include "q4wine-gui/manager/recipesdialog.h"
#include "q4wine-gui/manager/systemreportdialog.h"
#include "q4wine-gui/manager/taskpanel.h"
#include "testutil.h"

using namespace testutil;

class TestGuiTools : public QObject {
  Q_OBJECT
  Sandbox sandbox;
  q4w::WineTarget target;

  static void shot(QWidget *w, const QString &name) {
    const QString dir = qEnvironmentVariable("Q4WINE_SCREENSHOT_DIR");
    QCoreApplication::processEvents();  // let queued show events of new children run
    if (!dir.isEmpty()) w->grab().save(dir + "/" + name + ".png");
  }
  static QPushButton *buttonByText(QWidget *w, const QString &prefix) {
    for (QPushButton *b : w->findChildren<QPushButton *>())
      if (b->text().startsWith(prefix)) return b;
    return nullptr;
  }
  static QTreeWidgetItem *child(QTreeWidget *tree, const QString &text) {
    for (QTreeWidgetItemIterator it(tree); *it; ++it)
      if ((*it)->text(0) == text) return *it;
    return nullptr;
  }
  //! Dismiss message boxes the dialogs show at the end of a run.
  static void autoCloseModals(QObject *owner) {
    auto *t = new QTimer(owner);
    QObject::connect(t, &QTimer::timeout, []() {
      if (QWidget *m = QApplication::activeModalWidget())
        if (m->inherits("QMessageBox")) m->close();
    });
    t->start(100);
  }

 private slots:
  void initTestCase() {
    makeFakeWineTree(sandbox.path("wine"));
    makeFakeWinetricks();
    target.runner = *q4w::WineRunner::fromRoot(sandbox.path("wine"), q4w::WineRunner::Kind::Custom);
    target.prefixPath = sandbox.path("prefixes/office");
    target.arch = "win64";
    QVERIFY(q4w::WineTool::wineboot(target).ok());
    QVERIFY(createQ4WineDatabase());
    QVERIFY(q4w::Database::ensureOpen().ok);
    autoCloseModals(this);
  }

  void dependenciesInstallWithSnapshotFirst() {
    PrefixToolsDialog dialog("office", target, PrefixToolsDialog::Dependencies);
    dialog.show();
    auto *task = dialog.findChild<BackgroundTask *>();
    QTRY_VERIFY_WITH_TIMEOUT(!task->isRunning(), 10000);
    auto *tree = dialog.findChild<QTreeWidget *>("dependencies");
    QVERIFY(tree);
    QTreeWidgetItem *vc = child(tree, "vcrun2022");
    QVERIFY(vc);
    QVERIFY(child(tree, "corefonts"));
    vc->setCheckState(0, Qt::Checked);
    QPushButton *install = buttonByText(&dialog, "Install 1 selected");
    QVERIFY(install && install->isEnabled());
    shot(&dialog, "tools-dependencies");
    install->click();
    // Snapshot job, then the winetricks job.
    QTRY_VERIFY_WITH_TIMEOUT(q4w::WinetricksProvider().installed(target).contains("vcrun2022"), 20000);
    QTRY_VERIFY_WITH_TIMEOUT(!task->isRunning(), 10000);
    const auto snaps = q4w::SnapshotManager().list(target.prefixPath);
    QCOMPARE(snaps.size(), 1);
    QVERIFY(snaps.first().message.startsWith("auto: before winetricks vcrun2022"));
    // Installed verbs are shown checked and disabled.
    QTRY_VERIFY(child(tree, "vcrun2022") && child(tree, "vcrun2022")->isDisabled());

    auto *tabs = dialog.findChild<QTabWidget *>();
    tabs->setCurrentIndex(PrefixToolsDialog::Snapshots);
    auto *snapTree = dialog.findChild<QTreeWidget *>("snapshots");
    QVERIFY(snapTree);
    QCOMPARE(snapTree->topLevelItemCount(), 1);
    shot(&dialog, "tools-snapshots");
  }

  void diagnosticsTabChecksPrefix() {
    PrefixToolsDialog dialog("office", target, PrefixToolsDialog::Diagnostics);
    dialog.show();
    auto *task = dialog.findChild<BackgroundTask *>();
    QTRY_VERIFY_WITH_TIMEOUT(!task->isRunning(), 10000);
    buttonByText(&dialog, "Check prefix")->click();
    QTRY_VERIFY_WITH_TIMEOUT(!task->isRunning(), 20000);
    auto *report = dialog.findChild<QPlainTextEdit *>("report");
    QVERIFY(report);
    QVERIFY(report->toPlainText().contains("Prefix report"));
    QVERIFY(report->toPlainText().contains("vcrun2022"));
    QVERIFY(report->toPlainText().contains("Snapshots: 1"));
    shot(&dialog, "tools-diagnostics");
  }

  void recipeCreatesPrefixAndLaunchers() {
    // A recipe with a local installer whose "result" the fake installer creates.
    const QString recipes = sandbox.path("recipes");
    writeFile(recipes + "/tool.yml",
              "id: tool\nname: Test Tool\ncategory: Testing\ndescription: d\n"
              "steps:\n  - {action: install, local: true, label: Setup}\n"
              "  - {action: wine, program: cmd}\n"
              "launchers:\n  - {name: Tool, path: 'C:\\windows\\system32\\tool.exe', folder: Tools}\n");
    qputenv("Q4WINE_RECIPES_PATH", recipes.toUtf8());
    writeFile(sandbox.path("media/setup.exe"), "MZ");
    // The fake runner must be selectable: put it where managed runners live.
    QDir().mkpath(q4w::Paths::runnersDir());
    QVERIFY(QFile::link(sandbox.path("wine"), q4w::Paths::runnersDir() + "/fake-runner"));

    RecipesDialog dialog;
    dialog.show();
    auto *list = dialog.findChild<QTreeWidget *>();
    QTreeWidgetItem *item = child(list, "Test Tool");
    QVERIFY(item);
    list->setCurrentItem(item);
    auto *runner = dialog.findChild<QComboBox *>("runner");
    QVERIFY(runner);
    QVERIFY2(runner->findData("fake-runner") >= 0, "fake runner not offered");
    runner->setCurrentIndex(runner->findData("fake-runner"));
    auto *name = dialog.findChild<QLineEdit *>("prefixName");
    auto *file = dialog.findChild<QLineEdit *>("installerFile");
    QVERIFY(name);
    QVERIFY(file);
    name->setText("tooling");
    QPushButton *run = buttonByText(&dialog, "Run recipe");
    QVERIFY(!run->isEnabled());  // installer file missing
    file->setText(sandbox.path("media/setup.exe"));
    QVERIFY(run->isEnabled());
    shot(&dialog, "recipes");

    // The launcher target must exist afterwards. The fake installer creates
    // nothing, so pre-seed the (not yet initialised) prefix directory;
    // wineboot keeps existing files.
    auto *task = dialog.findChild<BackgroundTask *>();
    qputenv("HOME", sandbox.path("home").toUtf8());
    writeFile(sandbox.path("home") + "/wine/tooling/drive_c/windows/system32/tool.exe", "MZ");
    run->click();
    QTRY_VERIFY_WITH_TIMEOUT(!task->isRunning(), 20000);
    QCoreApplication::processEvents();

    const auto rec = q4w::Database::prefix("tooling");
    QVERIFY2(rec, "prefix not registered");
    QCOMPARE(rec->versionName, QString("fake-runner"));
    QVERIFY(dialog.databaseChanged());
    QSqlQuery q("SELECT i.exec FROM icon i JOIN dir d ON i.dir_id=d.id WHERE d.name='Tools' AND i.name='Tool'");
    QVERIFY(q.next());
    QVERIFY(q.value(0).toString().endsWith("/drive_c/windows/system32/tool.exe"));
  }

  void systemReportDialogFills() {
    SystemReportDialog dialog;
    dialog.show();
    auto *task = dialog.findChild<BackgroundTask *>();
    QTRY_VERIFY_WITH_TIMEOUT(!task->isRunning(), 60000);
    auto *tree = dialog.findChild<QTreeWidget *>();
    QVERIFY(tree->topLevelItemCount() >= 3);
    shot(&dialog, "system-report");
  }
};

QTEST_MAIN(TestGuiTools)
#include "test_gui_tools.moc"
