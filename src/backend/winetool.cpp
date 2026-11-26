/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "backend/winetool.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QUuid>

namespace q4w {

QString CommandResult::describe() const {
  if (cancelled) return QStringLiteral("cancelled");
  if (timedOut) return QStringLiteral("timed out");
  if (crashed) return QStringLiteral("crashed");
  return QStringLiteral("exit code %1").arg(exitCode);
}

namespace WineTool {

QProcessEnvironment environment(const WineTarget &target) {
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  const WineRunner &r = target.runner;
  env.insert("WINEPREFIX", target.prefixPath);
  if (!r.wine.isEmpty()) {
    env.insert("WINE", r.wine);
    env.insert("WINELOADER", r.wine);
    // So tools that call plain `wine`/`wineserver` (winetricks) pick this build.
    const QString bin = QFileInfo(r.wine).absolutePath();
    env.insert("PATH", bin + ":" + env.value("PATH"));
  }
  if (!r.wineserver.isEmpty()) env.insert("WINESERVER", r.wineserver);
  if (!target.arch.isEmpty()) env.insert("WINEARCH", target.arch);
  if (!env.contains("WINEDEBUG")) env.insert("WINEDEBUG", "-all");
  // Backend operations should not litter the desktop menu; Q4Wine manages
  // launchers itself.
  env.insert("WINEDLLOVERRIDES", "winemenubuilder.exe=d");
  for (auto it = target.env.cbegin(); it != target.env.cend(); ++it) env.insert(it.key(), it.value());
  return env;
}

CommandResult runProgram(const WineTarget &target, const QString &program,
                         const QStringList &args, const Task &task, int timeoutMs,
                         const QString &workDir) {
  CommandResult result;
  QProcess p;
  p.setProcessEnvironment(environment(target));
  p.setProcessChannelMode(QProcess::MergedChannels);
  p.setWorkingDirectory(workDir.isEmpty() ? QDir::homePath() : workDir);
  p.start(program, args);
  if (!p.waitForStarted(30000)) {
    result.output = QStringLiteral("Cannot start %1: %2").arg(program, p.errorString());
    task.say(result.output);
    result.crashed = true;
    return result;
  }

  QElapsedTimer clock;
  clock.start();
  QByteArray pending;
  auto drain = [&](bool flushAll) {
    pending += p.readAll();
    int nl;
    while ((nl = pending.indexOf('\n')) >= 0) {
      const QString line = QString::fromLocal8Bit(pending.left(nl)).trimmed();
      pending.remove(0, nl + 1);
      result.output += line + '\n';
      if (!line.isEmpty()) task.say(line);
    }
    if (flushAll && !pending.isEmpty()) {
      const QString line = QString::fromLocal8Bit(pending).trimmed();
      result.output += line + '\n';
      if (!line.isEmpty()) task.say(line);
      pending.clear();
    }
  };

  while (!p.waitForFinished(200)) {
    drain(false);
    if (task.cancelled()) {
      result.cancelled = true;
      p.kill();
      p.waitForFinished(5000);
      break;
    }
    if (timeoutMs > 0 && clock.elapsed() > timeoutMs) {
      result.timedOut = true;
      p.kill();
      p.waitForFinished(5000);
      break;
    }
    if (p.state() == QProcess::NotRunning) break;
  }
  drain(true);
  result.crashed = result.crashed || p.exitStatus() == QProcess::CrashExit;
  result.exitCode = p.exitCode();
  return result;
}

CommandResult wine(const WineTarget &target, const QStringList &args,
                   const Task &task, int timeoutMs) {
  return runProgram(target, target.runner.wine, args, task, timeoutMs);
}

CommandResult wineserver(const WineTarget &target, const QStringList &args,
                         int timeoutMs) {
  return runProgram(target, target.runner.wineserver, args, {}, timeoutMs);
}

CommandResult wineboot(const WineTarget &target, bool update, const Task &task) {
  QDir().mkpath(target.prefixPath);
  CommandResult r = wine(target, {"wineboot", update ? "-u" : "-i"}, task, 15 * 60 * 1000);
  // wineboot returns before services finish writing the registry.
  CommandResult w = wineserver(target, {"-w"}, 5 * 60 * 1000);
  if (r.ok() && !w.ok()) return w;
  return r;
}

CommandResult killPrefix(const WineTarget &target) {
  CommandResult k = wineserver(target, {"-k"}, 30000);
  wineserver(target, {"-w"}, 30000);
  // wineserver -k exits 1 when no server is running: not an error for us.
  if (!k.crashed && !k.timedOut) k.exitCode = 0;
  return k;
}

CommandResult importRegistry(const WineTarget &target, const QString &regContent,
                             const Task &task) {
  QString content = regContent;
  if (content.startsWith("REGEDIT4"))
    content.replace(0, 8, QStringLiteral("Windows Registry Editor Version 5.00"));
  if (!content.endsWith('\n')) content += '\n';
  content.replace(QRegularExpression("\r?\n"), "\r\n");

  const QString tempDir = target.prefixPath + "/drive_c/windows/temp";
  QDir().mkpath(tempDir);
  const QString name = "q4wine-" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".reg";
  QFile f(tempDir + "/" + name);
  CommandResult r;
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    r.output = QStringLiteral("Cannot write %1").arg(f.fileName());
    return r;
  }
  // UTF-16LE with BOM, as regedit 5.00 files are on Windows.
  const char bom[] = {'\xFF', '\xFE'};
  f.write(bom, 2);
  f.write(reinterpret_cast<const char *>(content.utf16()), content.size() * 2);
  f.close();
  r = wine(target, {"reg", "import", "C:\\windows\\temp\\" + name}, task, 120000);
  QFile::remove(f.fileName());
  return r;
}

QString queryRegistry(const WineTarget &target, const QString &key, const QString &value) {
  // `reg query` prints in the OEM code page when piped, which mangles
  // non-ASCII data. `reg export` writes UTF-16, so export the key and parse.
  const QString tempDir = target.prefixPath + "/drive_c/windows/temp";
  QDir().mkpath(tempDir);
  const QString name = "q4wine-" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".reg";
  const CommandResult r =
      wine(target, {"reg", "export", key, "C:\\windows\\temp\\" + name, "/y"}, {}, 60000);
  QFile f(tempDir + "/" + name);
  if (!r.ok() || !f.open(QIODevice::ReadOnly)) {
    QFile::remove(f.fileName());
    return QString();
  }
  QByteArray raw = f.readAll();
  f.close();
  QFile::remove(f.fileName());
  if (raw.startsWith("\xFF\xFE")) raw.remove(0, 2);
  const QString text = QString::fromUtf16(reinterpret_cast<const char16_t *>(raw.constData()),
                                          raw.size() / 2);
  return parseRegValue(text, key, value);
}

QString parseRegValue(const QString &regText, const QString &key, const QString &value) {
  // Only the first [section] (the key itself) is searched, not subkeys.
  bool inKey = false;
  const QStringList lines = regText.split(QRegularExpression("\r?\n"));
  for (int i = 0; i < lines.size(); ++i) {
    QString line = lines.at(i);
    if (line.startsWith('[')) {
      if (inKey) break;
      inKey = line.mid(1, line.size() - 2).endsWith(key.section('\\', 1), Qt::CaseInsensitive);
      continue;
    }
    if (!inKey) continue;
    // Continuation lines for hex values end with a backslash.
    while (line.endsWith('\\') && i + 1 < lines.size()) line = line.chopped(1) + lines.at(++i).trimmed();
    QString name;
    int pos = 0;
    if (line.startsWith('@')) {
      pos = 1;
    } else if (line.startsWith('"')) {
      for (pos = 1; pos < line.size() && line.at(pos) != '"'; ++pos) {
        if (line.at(pos) == '\\' && pos + 1 < line.size()) ++pos;
        name += line.at(pos);
      }
      ++pos;
    } else {
      continue;
    }
    if (name.compare(value, Qt::CaseInsensitive) != 0 || pos >= line.size() || line.at(pos) != '=')
      continue;
    const QString data = line.mid(pos + 1);
    if (data.startsWith('"')) {
      QString out;
      for (int j = 1; j < data.size() && data.at(j) != '"'; ++j) {
        if (data.at(j) == '\\' && j + 1 < data.size()) ++j;
        out += data.at(j);
      }
      return out;
    }
    if (data.startsWith("dword:")) return QString::number(data.mid(6).toUInt(nullptr, 16));
    return data;  // hex:..., hex(2):... returned raw
  }
  return QString();
}

CommandResult setWindowsVersion(const WineTarget &target, const QString &version) {
  CommandResult r = wine(target, {"winecfg", "-v", version}, {}, 120000);
  wineserver(target, {"-w"}, 60000);
  return r;
}

}  // namespace WineTool
}  // namespace q4w
