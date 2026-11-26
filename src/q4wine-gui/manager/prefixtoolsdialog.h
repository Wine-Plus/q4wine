/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#ifndef Q4WINE_GUI_PREFIXTOOLSDIALOG_H
#define Q4WINE_GUI_PREFIXTOOLSDIALOG_H

#include <QDialog>
#include <QMap>
#include <functional>

#include "backend/componentrepository.h"
#include "backend/dependencies.h"
#include "backend/diagnostics.h"
#include "backend/winetool.h"

class BackgroundTask;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;
class TaskPanel;

/*! \brief Per-prefix tools: dependencies (winetricks), DXVK/VKD3D-Proton,
 *  snapshots and diagnostics, sharing one task panel. */
class PrefixToolsDialog : public QDialog {
  Q_OBJECT
 public:
  enum Page { Dependencies = 0, Components, Snapshots, Diagnostics };

  //! name: Q4Wine prefix name (resolved through the database), or a target.
  explicit PrefixToolsDialog(const QString &prefixName, Page page = Dependencies,
                             QWidget *parent = nullptr);
  PrefixToolsDialog(const QString &title, const q4w::WineTarget &target, Page page,
                    QWidget *parent = nullptr);

  bool isValid() const { return valid_; }
  QString errorString() const { return error_; }

 private slots:
  // dependencies
  void loadCatalog();
  void fillDependencies();
  void installDependencies();
  // components
  void refreshComponents();
  void enableComponent(const QString &type);
  void disableComponent(const QString &type);
  // snapshots
  void refreshSnapshots();
  void createSnapshot();
  void restoreSnapshot();
  void deleteSnapshot();
  // diagnostics
  void checkPrefix();
  void debugRun();
  void analyzeLogFile();
  void installSuggested();
  void saveReport();

  void updateButtons();

 private:
  void build(Page page);
  QWidget *buildDependencies();
  QWidget *buildComponents();
  QWidget *buildSnapshots();
  QWidget *buildDiagnostics();
  void showFindings(const QList<q4w::LogFinding> &findings);
  bool snapshotFirst(const QString &why, std::function<void()> then);
  bool startJob(const QString &title, std::function<q4w::Result(const q4w::Task &)> job,
                std::function<void(bool)> done = {});
  void done(int r) override;

  q4w::WineTarget target_;
  QString title_;
  bool valid_ = false;
  QString error_;

  BackgroundTask *task_ = nullptr;
  TaskPanel *panel_ = nullptr;
  QTabWidget *tabs_ = nullptr;

  // dependencies
  QList<q4w::Dependency> catalog_;
  QTreeWidget *depTree_ = nullptr;
  QLineEdit *depFilter_ = nullptr;
  QCheckBox *depShowInstalled_ = nullptr;
  QCheckBox *depSnapshot_ = nullptr;
  QPushButton *depInstall_ = nullptr;
  QLabel *depStatus_ = nullptr;

  // components
  q4w::ComponentRepository repo_;
  struct ComponentRow {
    QLabel *state = nullptr;
    QComboBox *versions = nullptr;
    QPushButton *enable = nullptr;
    QPushButton *disable = nullptr;
  };
  QMap<QString, ComponentRow> componentRows_;
  QLabel *vulkanNote_ = nullptr;

  // snapshots
  QTreeWidget *snapTree_ = nullptr;
  QPushButton *snapCreate_ = nullptr, *snapRestore_ = nullptr, *snapDelete_ = nullptr;

  // diagnostics
  QPlainTextEdit *report_ = nullptr;
  QTreeWidget *findings_ = nullptr;
  QComboBox *preset_ = nullptr;
  QLineEdit *debugArgs_ = nullptr;
  QPushButton *installSuggested_ = nullptr;
  QString lastLog_;
};

#endif
