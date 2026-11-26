// Shared helpers for backend tests.
#ifndef Q4WINE_TESTUTIL_H
#define Q4WINE_TESTUTIL_H

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

namespace testutil {

inline bool writeFile(const QString &path, const QByteArray &data,
                      QFileDevice::Permissions perms = QFileDevice::Permissions()) {
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
  if (f.write(data) != data.size()) return false;
  f.close();
  if (perms) f.setPermissions(perms);
  return true;
}

inline QByteArray readFile(const QString &path) {
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

constexpr QFileDevice::Permissions kExec =
    QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
    QFileDevice::ReadGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther |
    QFileDevice::ExeOther;

//! A fake Wine build: bin/wine prints a version, bin/wineserver succeeds.
inline void makeFakeWineTree(const QString &root, const QString &version = "wine-9.99 (Fake)") {
  writeFile(root + "/bin/wine",
            "#!/bin/sh\nif [ \"$1\" = \"--version\" ]; then echo '" + version.toUtf8() +
                "'; exit 0; fi\necho \"fake wine $*\"\n",
            kExec);
  writeFile(root + "/bin/wineserver", "#!/bin/sh\nexit 0\n", kExec);
  writeFile(root + "/lib/wine/x86_64-windows/kernel32.dll", "MZ64");
  writeFile(root + "/lib/wine/i386-windows/kernel32.dll", "MZ32");
}

//! Point all backend paths into a temporary directory.
struct Sandbox {
  QTemporaryDir dir;
  Sandbox() {
    qputenv("Q4WINE_DATA_HOME", (dir.path() + "/data").toUtf8());
    qputenv("Q4WINE_CACHE_HOME", (dir.path() + "/cache").toUtf8());
    qputenv("Q4WINE_CONFIG_HOME", (dir.path() + "/config").toUtf8());
  }
  QString path(const QString &rel = QString()) const {
    return rel.isEmpty() ? dir.path() : dir.path() + "/" + rel;
  }
};

}  // namespace testutil

#endif
