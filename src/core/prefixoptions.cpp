/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "prefixoptions.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QRegularExpression>

namespace {

QStringList cleaned(const QStringList &lines) {
  QStringList out;
  for (const QString &line : lines) {
    const QString t = line.trimmed();
    if (!t.isEmpty()) out << t;
  }
  return out;
}

QStringList fromArray(const QJsonValue &v) {
  QStringList out;
  for (const QJsonValue &e : v.toArray())
    if (e.isString()) out << e.toString();
  return cleaned(out);
}

// What must not appear in text that is pasted into a shell command between
// single quotes, which in turn may sit between double quotes.
bool shellSafe(const QString &s) {
  static const QRegularExpression bad(QStringLiteral("['\"`$\\\\\\x00-\\x1f]"));
  return !s.contains(bad);
}

QString quoted(const QString &path) { return QStringLiteral("'%1'").arg(path); }

// The directory to make writable for a path that may not exist yet: the
// path itself, or the closest directory above it that does.
QString existingDir(const QString &path) {
  QString p = QDir::cleanPath(path);
  while (!p.isEmpty() && p != QLatin1String("/")) {
    const QFileInfo fi(p);
    if (fi.isDir()) return fi.canonicalFilePath();
    p = QFileInfo(p).path();
  }
  return QString();
}

}  // namespace

bool PrefixOptions::isDefault() const {
  return !blockNetwork && !protectFiles && cleaned(writablePaths).isEmpty() &&
         !noMenuEntries && desktop.trimmed().isEmpty() &&
         dllOverrides.trimmed().isEmpty() && cleaned(env).isEmpty();
}

QString PrefixOptions::toJson() const {
  if (isDefault()) return QString();

  QJsonObject o;
  if (blockNetwork) o["blockNetwork"] = true;
  if (protectFiles) o["protectFiles"] = true;
  if (noMenuEntries) o["noMenuEntries"] = true;
  if (!desktop.trimmed().isEmpty()) o["desktop"] = desktop.trimmed();
  if (!dllOverrides.trimmed().isEmpty())
    o["dllOverrides"] = dllOverrides.trimmed();
  const QStringList paths = cleaned(writablePaths);
  if (!paths.isEmpty()) o["writablePaths"] = QJsonArray::fromStringList(paths);
  const QStringList vars = cleaned(env);
  if (!vars.isEmpty()) o["env"] = QJsonArray::fromStringList(vars);
  return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

PrefixOptions PrefixOptions::fromJson(const QString &json) {
  PrefixOptions opts;
  if (json.trimmed().isEmpty()) return opts;

  const QJsonObject o = QJsonDocument::fromJson(json.toUtf8()).object();
  opts.blockNetwork = o.value("blockNetwork").toBool();
  opts.protectFiles = o.value("protectFiles").toBool();
  opts.noMenuEntries = o.value("noMenuEntries").toBool();
  opts.desktop = o.value("desktop").toString().trimmed();
  opts.dllOverrides = o.value("dllOverrides").toString().trimmed();
  opts.writablePaths = fromArray(o.value("writablePaths"));
  opts.env = fromArray(o.value("env"));
  return opts;
}

QString PrefixOptions::envLineError(const QString &line) {
  const QString t = line.trimmed();
  if (t.isEmpty()) return QString();

  static const QRegularExpression rx(
      QStringLiteral("^([A-Za-z_][A-Za-z0-9_]*)=(.*)$"));
  const QRegularExpressionMatch m = rx.match(t);
  if (!m.hasMatch())
    return QObject::tr("\"%1\" is not of the form NAME=value.").arg(t);
  if (!shellSafe(m.captured(2)))
    return QObject::tr("The value of %1 contains a quote, a backslash, a "
                       "backtick or a dollar sign, which cannot be used here.")
        .arg(m.captured(1));
  return QString();
}

QString PrefixOptions::validationError() const {
  for (const QString &line : env) {
    const QString error = envLineError(line);
    if (!error.isEmpty()) return error;
  }

  static const QRegularExpression size(QStringLiteral("^[0-9]{3,5}x[0-9]{3,5}$"));
  if (!desktop.trimmed().isEmpty() && !desktop.trimmed().contains(size))
    return QObject::tr("The virtual desktop size has to look like 1024x768.");

  if (!shellSafe(dllOverrides))
    return QObject::tr("The DLL overrides contain a quote, a backslash, a "
                       "backtick or a dollar sign, which cannot be used here.");
  return QString();
}

QStringList PrefixOptions::envAssignments() const {
  QStringList out;
  for (const QString &line : cleaned(env)) {
    if (!envLineError(line).isEmpty()) continue;
    const int eq = line.indexOf('=');
    out << QStringLiteral("%1='%2'").arg(line.left(eq), line.mid(eq + 1));
  }
  return out;
}

QString PrefixOptions::mergedDllOverrides(
    const QString &launcherOverrides) const {
  QStringList parts;
  if (noMenuEntries) parts << QStringLiteral("winemenubuilder.exe=d");
  if (shellSafe(dllOverrides)) {
    for (const QString &part : dllOverrides.split(';', Qt::SkipEmptyParts))
      if (!part.trimmed().isEmpty()) parts << part.trimmed();
  }

  // The launcher's own come with quotes around them from the command line.
  QString own = launcherOverrides.trimmed();
  while (own.size() >= 2 && own.startsWith('\'') && own.endsWith('\''))
    own = own.mid(1, own.size() - 2).trimmed();
  if (shellSafe(own)) {
    for (const QString &part : own.split(';', Qt::SkipEmptyParts))
      if (!part.trimmed().isEmpty()) parts << part.trimmed();
  }

  if (parts.isEmpty()) return QString();
  return quoted(parts.join(';'));
}

QString PrefixOptions::sandboxCommand(const QString &bwrap,
                                      const QString &prefixPath,
                                      const QString &runtimeDir) const {
  if (!wantsSandbox() || bwrap.contains('\'')) return QString();

  QStringList cmd;
  cmd << quoted(bwrap);

  if (!protectFiles) {
    // Everything as it is, only without a network.
    cmd << "--dev-bind" << "/" << "/";
  } else {
    // The whole system read-only, then what has to be written to on top of
    // it: devices, /tmp (Wine keeps the wineserver socket there, and it has
    // to be the same for every program of the prefix), the session's sockets
    // for sound and display, and the prefix.
    cmd << "--ro-bind" << "/" << "/";
    cmd << "--dev-bind" << "/dev" << "/dev";
    cmd << "--proc" << "/proc";
    cmd << "--bind" << "/tmp" << "/tmp";

    QStringList writable;
    if (!runtimeDir.isEmpty() && QFileInfo(runtimeDir).isDir())
      writable << QFileInfo(runtimeDir).canonicalFilePath();
    const QString prefixDir = existingDir(prefixPath);
    if (!prefixDir.isEmpty()) writable << prefixDir;
    for (const QString &path : cleaned(writablePaths)) {
      // One that is not there cannot be bound, and would stop the program
      // from starting at all.
      const QFileInfo fi(path);
      if (fi.isAbsolute() && fi.isDir()) writable << fi.canonicalFilePath();
    }
    writable.removeDuplicates();
    for (const QString &path : writable) {
      if (path.isEmpty() || path == QLatin1String("/") || path.contains('\''))
        continue;
      cmd << "--bind" << quoted(path) << quoted(path);
    }
  }

  if (blockNetwork) cmd << "--unshare-net";
  return cmd.join(' ') + ' ';
}
