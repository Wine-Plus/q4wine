/***************************************************************************
 *   Copyright (C) 2008-2025 by Oleksii S. Malakhov <brezerk@gmail.com>    *
 *                                                                         *
 *   This program is free software: you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation, either version 3 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program.  If not, see <http://www.gnu.org/licenses/>. *
 *                                                                         *
 ***************************************************************************/

#include "prefixsettings.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QVBoxLayout>

PrefixSettings::PrefixSettings(QString prefix_name, QWidget *parent,
                               Qt::WindowFlags f)
    : QDialog(parent, f) {
  // Setup base UI
  setupUi(this);

  // Setting class prefix name
  this->prefix_name = prefix_name;

  // Loading libq4wine-core.so
#ifdef RELEASE
  libq4wine.setFileName(_CORELIB_PATH_);
#else
  libq4wine.setFileName(QString("%1/q4wine-lib/libq4wine-core").arg(QString::fromUtf8(APP_BUILD)));
#endif
  if (!libq4wine.load()) {
    libq4wine.load();
  }

  // Getting corelib class pointer
  CoreLibClassPointer =
      reinterpret_cast<CoreLibPrototype *>(libq4wine.resolve("createCoreLib"));
  CoreLib.reset(static_cast<corelib *>(CoreLibClassPointer(true)));

  this->addNew = false;
  this->loadThemeIcons();

  setWindowIcon(CoreLib->loadIcon(
      CoreLib->getSetting("app", "icon", false, "q4wine").toString()));

  QHash<QString, QString> result = db_prefix.getByName(prefix_name);
  if (result.value("id").isEmpty()) return;

  prefix_id = result.value("id");

  Version ver;
  ver.id_ = result.value("version_id");
  if (!ver.load()) {
    ver.clear();
    ver.name_ = "Default";
    if (!ver.load()) {
      QMessageBox::critical(
          this, tr("Error"),
          tr("Unable to load version by name: %1").arg(ver.name_));
      return;
    }
  }
  version_name = ver.name_;

  txtMountPoint->setText(result.value("mount"));

  connect(txtMountPoint, SIGNAL(editingFinished()), this,
          SLOT(getWineCdromLetter()));

  if (prefix_name == "Default") {
    txtPrefixName->setEnabled(false);
    txtPrefixPath->setEnabled(false);

    cmdGetPrefixPath->setEnabled(false);

    txtWineLibs->setText("");
    txtWineLoaderBin->setText("");
    txtWineServerBin->setText("");
    txtWineBin->setText("");
  } else {
    cmdGetPrefixPath->installEventFilter(this);

    txtWineLibs->setText(result.value("libs"));
    txtWineLoaderBin->setText(result.value("loader"));
    txtWineServerBin->setText(result.value("server"));
    txtWineBin->setText(result.value("bin"));

    if (!result.value("libs").isEmpty()) cmdClnWineLibs->setEnabled(true);

    if (!result.value("loader").isEmpty())
      cmdClnWineLoaderBin->setEnabled(true);

    if (!result.value("server").isEmpty())
      cmdClnWineServerBin->setEnabled(true);

    if (!result.value("bin").isEmpty()) cmdClnWineBin->setEnabled(true);
  }

  // Hide advanced settings if there are no deprecated settings defined
  if ((txtWineBin->text().isEmpty()) && (txtWineLoaderBin->text().isEmpty()) &&
      (txtWineServerBin->text().isEmpty()) && (txtWineBin->text().isEmpty())) {
    widDeprecated->setVisible(false);
  }

  if (!result.value("arch").isEmpty())
    comboArchList->setCurrentIndex(
        comboArchList->findText(result.value("arch")));
  if (!result.value("mountpoint_windrive").isEmpty()) {
    comboWinDrive->setCurrentIndex(
        comboWinDrive->findText(result.value("mountpoint_windrive")));
  } else {
    this->getWineCdromLetter();
  }

  txtPrefixName->setText(prefix_name);
  txtPrefixPath->setText(result.value("path"));

  connect(cmdCancel, SIGNAL(clicked()), this, SLOT(cmdCancel_Click()));
  connect(cmdOk, SIGNAL(clicked()), this, SLOT(cmdOk_Click()));
  connect(cmdHelp, SIGNAL(clicked()), this, SLOT(cmdHelp_Click()));

  connect(cmdClnWineBin, SIGNAL(clicked()), this, SLOT(cmdClnWineBin_Click()));
  connect(cmdClnWineServerBin, SIGNAL(clicked()), this,
          SLOT(cmdClnWineServerBin_Click()));
  connect(cmdClnWineLoaderBin, SIGNAL(clicked()), this,
          SLOT(cmdClnWineLoaderBin_Click()));
  connect(cmdClnWineLibs, SIGNAL(clicked()), this,
          SLOT(cmdClnWineLibs_Click()));

  connect(comboVersionList, SIGNAL(currentTextChanged(QString)), this,
          SLOT(comboVersionList_Change(const QString)));
  connect(comboTemplatesList, SIGNAL(currentIndexChanged(const int)), this,
          SLOT(comboTemplatesList_Change(int)));
  connect(cmdAddVersion, SIGNAL(clicked()), this, SLOT(cmdAddVersion_Click()));

  getVersionsList();
  connect(txtRunString, SIGNAL(textChanged()), this,
          SLOT(txtRunString_Changed()));
  // comboArchList->setEnabled(false);

  txtRunString->setText(result.value("run_string"));

  createOptionsTab();
  showOptions(PrefixOptions::fromJson(db_prefix.getOptions(prefix_name)));

  cmdGetMountPoint->installEventFilter(this);

  cmdOk->setFocus(Qt::ActiveWindowFocusReason);

  return;
}

PrefixSettings::PrefixSettings(QWidget *parent, Qt::WindowFlags f)
    : QDialog(parent, f) {
  // Setup base UI
  setupUi(this);

  this->setWindowTitle(tr("Add new Prefix"));
  this->addNew = true;

  // Loading libq4wine-core.so
#ifdef RELEASE
  libq4wine.setFileName(_CORELIB_PATH_);
#else
  libq4wine.setFileName(QString("%1/q4wine-lib/libq4wine-core").arg(QString::fromUtf8(APP_BUILD)));
#endif

  if (!libq4wine.load()) {
    libq4wine.load();
  }

  // Getting corelib class pointer
  CoreLibClassPointer =
      reinterpret_cast<CoreLibPrototype *>(libq4wine.resolve("createCoreLib"));
  CoreLib.reset(static_cast<corelib *>(CoreLibClassPointer(true)));

  setWindowIcon(CoreLib->loadIcon("q4wine"));
  this->loadThemeIcons();

  cmdGetPrefixPath->installEventFilter(this);
  cmdGetMountPoint->installEventFilter(this);

  // Hide deprecated options
  widDeprecated->setVisible(false);

  connect(cmdCancel, SIGNAL(clicked()), this, SLOT(cmdCancel_Click()));
  connect(cmdOk, SIGNAL(clicked()), this, SLOT(cmdOk_Click()));
  connect(cmdHelp, SIGNAL(clicked()), this, SLOT(cmdHelp_Click()));

  connect(cmdClnWineBin, SIGNAL(clicked()), this, SLOT(cmdClnWineBin_Click()));
  connect(cmdClnWineServerBin, SIGNAL(clicked()), this,
          SLOT(cmdClnWineServerBin_Click()));
  connect(cmdClnWineLoaderBin, SIGNAL(clicked()), this,
          SLOT(cmdClnWineLoaderBin_Click()));
  connect(cmdClnWineLibs, SIGNAL(clicked()), this,
          SLOT(cmdClnWineLibs_Click()));

  connect(txtPrefixName, SIGNAL(textChanged(QString)), this,
          SLOT(setDefPath(QString)));

  connect(comboVersionList, SIGNAL(currentTextChanged(QString)), this,
          SLOT(comboVersionList_Change(const QString)));
  connect(comboTemplatesList, SIGNAL(currentIndexChanged(const int)), this,
          SLOT(comboTemplatesList_Change(int)));
  connect(cmdAddVersion, SIGNAL(clicked()), this, SLOT(cmdAddVersion_Click()));

  getVersionsList();
  comboVersionList->setCurrentIndex(0);
  connect(txtRunString, SIGNAL(textChanged()), this,
          SLOT(txtRunString_Changed()));

  txtRunString->setText(RUN_STRING_TEMPLATE_DEFAULT);
  // comboArchList->setEnabled(false);

  createOptionsTab();
  showOptions(PrefixOptions());

  txtPrefixName->setFocus(Qt::ActiveWindowFocusReason);
  return;
}

QString PrefixSettings::getPrefixName() { return txtPrefixName->text(); }

void PrefixSettings::loadThemeIcons() {
  cmdClnWineBin->setIcon(CoreLib->loadIcon("edit-delete"));
  cmdClnWineServerBin->setIcon(CoreLib->loadIcon("edit-delete"));
  cmdClnWineLoaderBin->setIcon(CoreLib->loadIcon("edit-delete"));
  cmdClnWineLibs->setIcon(CoreLib->loadIcon("edit-delete"));
  cmdGetMountPoint->setIcon(CoreLib->loadIcon("document-open"));
  cmdGetPrefixPath->setIcon(CoreLib->loadIcon("document-open"));
  cmdAddVersion->setIcon(CoreLib->loadIcon("document-new"));
  return;
}

void PrefixSettings::cmdCancel_Click() {
  reject();
  return;
}

void PrefixSettings::cmdOk_Click() {
  if (txtPrefixName->text().isEmpty()) {
    QMessageBox::warning(this, tr("Error"), tr("Enter a prefix name"));
    return;
  }

  if (prefix_name != txtPrefixName->text()) {
    if (db_prefix.isExistsByName(txtPrefixName->text())) {
      QMessageBox::warning(this, tr("Error"),
                           tr("Sorry, but prefix named %1 already exists.")
                               .arg(txtPrefixName->text()));
      return;
    }
  }

  QString path = txtPrefixPath->text();
  if (path.right(1) == "/") {
    path = path.left(path.length() - 1);
    txtPrefixPath->setText(path);
  }

  Version ver;
  ver.name_ = comboVersionList->currentText();
  if (!ver.load()) {
    QMessageBox::critical(
        this, tr("Error"),
        tr("Fail to load version by name: %1").arg(ver.name_));
    return;
  }

  const PrefixOptions options = readOptions();
  const QString optionsError = options.validationError();
  if (!optionsError.isEmpty()) {
    QMessageBox::warning(this, tr("Error"), optionsError);
    return;
  }

  if (this->addNew) {
    QDir directory(path);
    if (directory.exists()) {
      if (QMessageBox::warning(this, tr("Warning"),
                               tr("Directory \"%1\" already exists. Do you "
                                  "wish to use it anyway?")
                                   .arg(path),
                               QMessageBox::Yes,
                               QMessageBox::No) == QMessageBox::No)
        return;
    } else {
      // In case of non default arch, wine will fail to run wine programs from
      // existent empty prefix directory. So we will try to create parent
      // folders, but not prefix dir itself.
      if (!directory.mkpath("./../")) {
        QMessageBox::critical(
            this, tr("Error"),
            tr("The directory \"%1\" could not be created.").arg(path),
            QMessageBox::Ok);
        return;
      }
    }

    if (!db_prefix.addPrefix(
            txtPrefixName->text(), txtPrefixPath->text(), txtWineBin->text(),
            txtWineServerBin->text(), txtWineLoaderBin->text(),
            txtWineLibs->text(), txtMountPoint->text(),
            comboArchList->currentText(), this->comboWinDrive->currentText(),
            this->txtRunString->toPlainText(), ver.id_))
      reject();

    CoreLib->createPrefixDBStructure(txtPrefixName->text());
#ifndef _OS_DARWIN_
    if (CoreLib->getSetting("Plugins", "enableMenuDesktop", false, true)
            .toBool())
      sys_menu.generateSystemMenu(txtPrefixName->text());
#endif
  } else {
    if (!db_prefix.updatePrefix(
            txtPrefixName->text(), txtPrefixPath->text(), txtWineBin->text(),
            txtWineServerBin->text(), txtWineLoaderBin->text(),
            txtWineLibs->text(), txtMountPoint->text(), this->prefix_name,
            comboArchList->currentText(), this->comboWinDrive->currentText(),
            this->txtRunString->toPlainText(), ver.id_))
      reject();
#ifndef _OS_DARWIN_
    if (CoreLib->getSetting("Plugins", "enableMenuDesktop", false, true)
            .toBool()) {
      if (this->prefix_name != txtPrefixName->text()) {
        sys_menu.remove_dir_info(this->prefix_name);
        sys_menu.generateSystemMenu(txtPrefixName->text());
      }
    }
#endif
  }

  db_prefix.setOptions(txtPrefixName->text(), options.toJson());

  accept();
  return;
}

void PrefixSettings::createOptionsTab() {
  QWidget *tab = new QWidget(twbGeneral);
  QVBoxLayout *layout = new QVBoxLayout(tab);

  const bool haveBwrap = !CoreLib->getWhichOut("bwrap", false).isEmpty();

  // ---- isolation
  QGroupBox *isolation = new QGroupBox(tr("Isolation"), tab);
  QVBoxLayout *isolationLayout = new QVBoxLayout(isolation);

  chkBlockNetwork = new QCheckBox(tr("Block network access"), isolation);
  chkBlockNetwork->setToolTip(
      tr("Programs of this prefix run without any network: no Internet, no "
         "local network, no update checks.\n"
         "Each program started from Q4Wine gets a network of its own with "
         "nothing in it, so two programs started separately cannot talk to "
         "each other over 127.0.0.1 either."));
  isolationLayout->addWidget(chkBlockNetwork);

  chkProtectFiles = new QCheckBox(
      tr("Protect my files: programs can write inside the prefix only"),
      isolation);
  chkProtectFiles->setToolTip(
      tr("Everything outside of the prefix is read-only for the programs of "
         "this prefix - your home directory included, also through the Z: "
         "drive and the Documents and Desktop folders Wine links to it.\n"
         "Saving a file anywhere else fails unless the folder is listed "
         "below."));
  isolationLayout->addWidget(chkProtectFiles);

  QLabel *lblWritable = new QLabel(
      tr("Folders that stay writable, one per line:"), isolation);
  isolationLayout->addWidget(lblWritable);
  txtWritablePaths = new QPlainTextEdit(isolation);
  txtWritablePaths->setPlaceholderText(
      QString("%1/Documents/Work").arg(QDir::homePath()));
  txtWritablePaths->setMaximumHeight(58);
  txtWritablePaths->setTabChangesFocus(true);
  isolationLayout->addWidget(txtWritablePaths);
  lblWritable->setEnabled(false);
  txtWritablePaths->setEnabled(false);
  connect(chkProtectFiles, SIGNAL(toggled(bool)), lblWritable,
          SLOT(setEnabled(bool)));
  connect(chkProtectFiles, SIGNAL(toggled(bool)), txtWritablePaths,
          SLOT(setEnabled(bool)));

  QLabel *lblIsolation = new QLabel(isolation);
  lblIsolation->setWordWrap(true);
  if (haveBwrap) {
    lblIsolation->setText(
        tr("Applies to programs started from Q4Wine and its menu entries, "
           "from the next start on. Winetricks and the component installers "
           "are not restricted - they have to download."));
  } else {
    lblIsolation->setText(
        tr("Both need bubblewrap (the \"bwrap\" program), which is not "
           "installed. With one of them switched on, programs of this prefix "
           "will not start until it is."));
  }
  isolationLayout->addWidget(lblIsolation);
  layout->addWidget(isolation);

  // ---- defaults for the programs
  QGroupBox *programs = new QGroupBox(tr("For every program"), tab);
  QFormLayout *form = new QFormLayout(programs);

  comboDesktop = new QComboBox(programs);
  comboDesktop->setEditable(true);
  comboDesktop->addItem(QString());
  comboDesktop->addItems(QStringList() << "800x600" << "1024x768" << "1280x720"
                                       << "1280x1024" << "1600x900"
                                       << "1920x1080");
  comboDesktop->lineEdit()->setPlaceholderText(tr("none"));
  comboDesktop->setToolTip(
      tr("Run programs in a virtual desktop of this size. A launcher that "
         "sets a desktop size of its own keeps that."));
  form->addRow(tr("Virtual desktop:"), comboDesktop);

  txtDllOverrides = new QLineEdit(programs);
  txtDllOverrides->setPlaceholderText("d3d9=n,b;dinput8=n");
  txtDllOverrides->setToolTip(
      tr("WINEDLLOVERRIDES for every program of the prefix. What a launcher "
         "overrides itself is added to it, and wins where both name a DLL."));
  form->addRow(tr("DLL overrides:"), txtDllOverrides);

  chkNoMenuEntries =
      new QCheckBox(tr("Do not let Wine create menu and desktop entries"),
                    programs);
  chkNoMenuEntries->setToolTip(
      tr("Installers ask Wine to add their shortcuts to the system's "
         "application menu and desktop, and to register file types. This "
         "switches that off (winemenubuilder) for the prefix."));
  form->addRow(QString(), chkNoMenuEntries);

  txtEnvironment = new QPlainTextEdit(programs);
  txtEnvironment->setPlaceholderText("WINEESYNC=1\nDXVK_HUD=fps");
  txtEnvironment->setToolTip(
      tr("Environment variables, one NAME=value per line. They are set last "
         "and so win over what Q4Wine sets itself."));
  txtEnvironment->setMaximumHeight(72);
  txtEnvironment->setTabChangesFocus(true);
  form->addRow(tr("Environment:"), txtEnvironment);
  layout->addWidget(programs);

  layout->addStretch();
  twbGeneral->addTab(tab, tr("Options"));
}

void PrefixSettings::showOptions(const PrefixOptions &options) {
  chkBlockNetwork->setChecked(options.blockNetwork);
  chkProtectFiles->setChecked(options.protectFiles);
  txtWritablePaths->setPlainText(options.writablePaths.join('\n'));
  chkNoMenuEntries->setChecked(options.noMenuEntries);
  comboDesktop->setCurrentText(options.desktop);
  txtDllOverrides->setText(options.dllOverrides);
  txtEnvironment->setPlainText(options.env.join('\n'));
}

PrefixOptions PrefixSettings::readOptions() const {
  PrefixOptions options;
  options.blockNetwork = chkBlockNetwork->isChecked();
  options.protectFiles = chkProtectFiles->isChecked();
  options.writablePaths =
      txtWritablePaths->toPlainText().split('\n', Qt::SkipEmptyParts);
  options.noMenuEntries = chkNoMenuEntries->isChecked();
  options.desktop = comboDesktop->currentText().trimmed();
  options.dllOverrides = txtDllOverrides->text().trimmed();
  options.env = txtEnvironment->toPlainText().split('\n', Qt::SkipEmptyParts);
  return options;
}

bool PrefixSettings::eventFilter(QObject *obj, QEvent *event) {
  /*
   * Select folder dialog
   */

  if (event->type() == QEvent::MouseButtonRelease) {
    QString file;
    QString obj_name;
    QString search_path;

    obj_name.append("txt");
    obj_name.append(obj->objectName().right(obj->objectName().length() - 6));

    std::unique_ptr<QLineEdit> lineEdit(findChild<QLineEdit *>(obj_name));
    search_path = lineEdit.get()->text();

    if (obj->objectName().right(3) == "Bin") {
      QFileDialog::Options options;

      if (CoreLib->getSetting("advanced", "useNativeFileDialog", false, 1) == 0)
        options = QFileDialog::DontUseNativeDialog;

      file = QFileDialog::getOpenFileName(this, tr("Open File"), search_path,
                                          "All files (*)", 0, options);

    } else {
      QFileDialog::Options options;

      if (CoreLib->getSetting("advanced", "useNativeFileDialog", false, 1) == 0)
        options = QFileDialog::DontUseNativeDialog;

      file = QFileDialog::getExistingDirectory(this, tr("Open Directory"),
                                               search_path, options);
    }

    if (!file.isEmpty()) {
      if (file.right(1) == "/") {
        file = file.left(file.length() - 1);
      }

      if (lineEdit.get()) {
        lineEdit->setText(file);
      } else {
        qDebug("Error");
      }

      lineEdit.release();

      if (obj->objectName() == "cmdGetPrefixPath") {
        txtPrefixName->setText(txtPrefixPath->text().split("/").last());
      }

      if (obj->objectName() == "cmdGetMountPoint") {
        this->getWineCdromLetter();
      }
    }
    lineEdit.release();
  }

  return false;
}

void PrefixSettings::cmdHelp_Click() {
  QString rawurl;
  switch (twbGeneral->currentIndex()) {
    case 0:
      rawurl = "10-prefix-settings.html#general";
      break;
    case 1:
      rawurl = "10-prefix-settings.html#winepath";
      break;
    case 2:
      rawurl = "10-prefix-settings.html#advanced";
      break;
  }

  CoreLib->openHelpUrl(rawurl);
}

void PrefixSettings::getWineCdromLetter() {
  if (!txtMountPoint->text().isEmpty()) {
    QChar letter = CoreLib->getCdromWineDrive(db_prefix.getPath(prefix_name),
                                              txtMountPoint->text());
    if (!letter.isNull()) {
      comboWinDrive->setCurrentIndex(
          comboWinDrive->findText(QString("%1:").arg(letter.toUpper())));
    }
  }
}

void PrefixSettings::setDefPath(QString prefix_name) {
  QString path =
      CoreLib->getSetting("advanced", "prefixDefaultPath").toString();
  if (this->txtPrefixPath->text().isEmpty() or
      this->txtPrefixPath->text().startsWith(path)) {
    if (!path.endsWith("/")) path.append("/");
    path.append(prefix_name);

    this->txtPrefixPath->setText(path);
  }
}

void PrefixSettings::cmdClnWineBin_Click() { txtWineBin->clear(); }

void PrefixSettings::cmdClnWineServerBin_Click() { txtWineServerBin->clear(); }

void PrefixSettings::cmdClnWineLoaderBin_Click() { txtWineLoaderBin->clear(); }

void PrefixSettings::cmdClnWineLibs_Click() { txtWineLibs->clear(); }

void PrefixSettings::cmdAddVersion_Click() {
  VersionManager *vers = new VersionManager();
  if (!comboVersionList->currentText().isEmpty())
    vers->setVersionFocus(comboVersionList->currentText());
  connect(vers, SIGNAL(setVersion(QString)), this, SLOT(setVersion(QString)));
  vers->exec();
  disconnect(this, SLOT(setVersion(QString)));
  delete (vers);
}

void PrefixSettings::getVersionsList() {
  comboVersionList->clear();
  Version ver;
  QList<Version> list = ver.load_all();

  for (int i = 0; i < list.size(); ++i)
    comboVersionList->addItem(list.at(i).name_);

  comboVersionList->setCurrentIndex(comboVersionList->findText(version_name));
}

void PrefixSettings::comboVersionList_Change(const QString &text) {
  // version_name = text;
}

void PrefixSettings::comboTemplatesList_Change(int id) {
  if (id == 1) {
    txtRunString->setText(RUN_STRING_TEMPLATE_DEFAULT);
  } else if (id == 2) {
    txtRunString->setText(RUN_STRING_TEMPLATE_X11);
  } else if (id == 3) {
    txtRunString->setText(RUN_STRING_TEMPLATE_SETARCH);
  } else if (id == 4) {
    txtRunString->setText(RUN_STRING_TEMPLATE_OPTIRUN);
  } else if (id == 5) {
    txtRunString->setText(RUN_STRING_TEMPLATE_PRIMUSRUN);
  }
}

void PrefixSettings::setVersion(QString version_name) {
  this->version_name = version_name;
  getVersionsList();
}

void PrefixSettings::txtRunString_Changed() {
  QString run_string = txtRunString->toPlainText().replace("\"", "\\\"");

  QString console_bin = CoreLib->getSetting("console", "bin").toString();
  QString console_args =
      CoreLib->getSetting("console", "args", false).toString();

  if (console_bin.split("/").last() == "konsole") {
    console_args.append(" /bin/sh -c ");
  }

  run_string.replace("%CONSOLE_BIN%", console_bin);
  run_string.replace("%CONSOLE_ARGS%", QString("%1 \"").arg(console_args));

  Version ver;
  if (!txtWineBin->text().isEmpty()) {
    ver.wine_exec_ = txtWineBin->text();
    ver.wine_loader_ = txtWineLoaderBin->text();
    ver.wine_server_ = txtWineServerBin->text();
    ver.wine_dllpath32_ = txtWineLibs->text();
    ver.wine_dllpath64_ = txtWineLibs->text();
  } else {
    ver.clear();
    ver.name_ = comboVersionList->currentText();
    if (!ver.load()) {
      QMessageBox::critical(
          this, tr("Error"),
          tr("Unable to load version by name: %1").arg(ver.name_));
      return;
    }
  }

  QString env;
  env.append(QString(" WINE='%1' ").arg(ver.wine_exec_));
  env.append(QString(" WINEPREFIX='%1' ").arg(txtPrefixPath->text()));
  env.append(QString(" WINESERVER='%1' ").arg(ver.wine_server_));
  env.append(QString(" WINELOADER='%1' ").arg(ver.wine_loader_));
  if (comboArchList->currentText() == "win64") {
    env.append(QString(" WINEDLLPATH='%1' ").arg(ver.wine_dllpath64_));
  } else if (comboArchList->currentText() == "win32") {
    env.append(QString(" WINEDLLPATH='%1' ").arg(ver.wine_dllpath32_));
  }
  env.append(QString(" WINEARCH='%1' ").arg(comboArchList->currentText()));
  env.append(QString(" WINEDEBUG='%1' ").arg("-all"));
  env.append(QString(" WINEDLLOVERRIDES='' "));
  env.append(QString(" LC_ALL='' "));

  run_string.replace("%ENV_BIN%", CoreLib->getWhichOut("env"));
  run_string.replace("%ENV_ARGS%", env);

  run_string.replace("%WORK_DIR%",
                     QString("cd \'%1\' &&").arg(QDir::homePath()));
  run_string.replace(
      "%SET_NICE%",
      QString("%1 -n 10")
          .arg(CoreLib->getSetting("system", "nice", false).toString()));

  run_string.replace("%WINE_BIN%", ver.wine_exec_);

  run_string.replace("%VIRTUAL_DESKTOP%",
                     " explorer.exe /desktop=winecfg,800x600 ");
  run_string.replace("%PROGRAM_BIN%", "\'winecfg\'");
  run_string.replace("%PROGRAM_ARGS%", "-h");
  run_string.append(" \"");

  lblTemalate->setText(run_string);
}
