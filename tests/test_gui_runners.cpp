// Drives the Runners dialog against a local repository (offscreen platform).
// Set Q4WINE_SCREENSHOT_DIR to save screenshots of the dialog.

#include <QAction>
#include <QApplication>
#include <QSignalSpy>
#include <QSqlQuery>
#include <QToolBar>
#include <QTreeWidget>

#include "backend/database.h"
#include "backend/runner.h"
#include "q4wine-gui/manager/backgroundtask.h"
#include "q4wine-gui/manager/runnersdialog.h"
#include "testutil.h"

using namespace testutil;

class TestGuiRunners : public QObject {
  Q_OBJECT
  Sandbox sandbox;

  static QAction *action(QWidget *w, const QString &text) {
    for (QToolBar *bar : w->findChildren<QToolBar *>())
      for (QAction *a : bar->actions())
        if (a->text() == text) return a;
    return nullptr;
  }
  static QTreeWidgetItem *findItem(QTreeWidget *tree, const QString &name, const QString &group) {
    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
      QTreeWidgetItem *top = tree->topLevelItem(i);
      if (!top->text(0).startsWith(group)) continue;
      for (int j = 0; j < top->childCount(); ++j)
        if (top->child(j)->text(0) == name) return top->child(j);
    }
    return nullptr;
  }
  static void shot(QWidget *w, const QString &name) {
    const QString dir = qEnvironmentVariable("Q4WINE_SCREENSHOT_DIR");
    if (!dir.isEmpty()) w->grab().save(dir + "/" + name + ".png");
  }

 private slots:
  void initTestCase() {
    qputenv("Q4WINE_COMPONENTS_REPO",
            makeRunnerRepo(sandbox.path(), "fake-wine-2.0").toString().toUtf8());
    QVERIFY(createQ4WineDatabase());
    QVERIFY(q4w::Database::ensureOpen().ok);
  }

  void installsAndRegistersThroughTheDialog() {
    RunnersDialog dialog;
    dialog.show();
    auto *task = dialog.findChild<BackgroundTask *>();
    QVERIFY(task);
    QTRY_VERIFY_WITH_TIMEOUT(!task->isRunning(), 10000);  // initial refresh
    auto *tree = dialog.findChild<QTreeWidget *>();
    QTreeWidgetItem *item = findItem(tree, "fake-wine-2.0", "Available");
    QVERIFY(item);
    shot(&dialog, "runners-available");

    tree->setCurrentItem(item);
    QAction *install = action(&dialog, "Install");
    QVERIFY(install && install->isEnabled());
    QSignalSpy done(task, &BackgroundTask::finished);
    install->trigger();
    QVERIFY(done.wait(20000));
    QVERIFY2(done.first().at(0).toBool(), qPrintable(done.first().at(1).toString()));
    QCoreApplication::processEvents();

    QVERIFY(q4w::RunnerManager().isInstalled("fake-wine-2.0"));
    QVERIFY(dialog.versionsChanged());
    QSqlQuery q("SELECT wine_exec FROM versions WHERE name='fake-wine-2.0'");
    QVERIFY(q.next());
    QVERIFY(q.value(0).toString().endsWith("runners/fake-wine-2.0/bin/wine"));

    QTreeWidgetItem *inst = findItem(tree, "fake-wine-2.0", "Installed");
    QVERIFY(inst);
    QCOMPARE(findItem(tree, "fake-wine-2.0", "Available")->text(4), QString("installed"));
    tree->setCurrentItem(inst);
    QVERIFY(action(&dialog, "Remove")->isEnabled());
    QVERIFY(!action(&dialog, "Install")->isEnabled());
    shot(&dialog, "runners-installed");
  }

  void removeIsRefusedWhileAPrefixUsesTheRunner() {
    QVERIFY(q4w::Database::addPrefix("office", sandbox.path("pfx"), "win64", "fake-wine-2.0").ok);
    QCOMPARE(q4w::Database::prefixesUsingVersion("fake-wine-2.0"), QStringList{"office"});
    QVERIFY(!q4w::Database::unregisterRunner("fake-wine-2.0").ok);
  }
};

QTEST_MAIN(TestGuiRunners)
#include "test_gui_runners.moc"
