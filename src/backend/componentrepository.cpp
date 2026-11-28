/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "backend/componentrepository.h"

#include <yaml-cpp/yaml.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QSysInfo>
#include <algorithm>

#include "backend/downloader.h"
#include "backend/paths.h"

namespace q4w {

namespace {
QString str(const YAML::Node &node, const char *key) {
  const YAML::Node v = node[key];
  if (!v || !v.IsScalar()) return QString();
  return QString::fromStdString(v.as<std::string>());
}

QString hostArch() {
  const QString cpu = QSysInfo::currentCpuArchitecture();
  if (cpu == "x86_64") return QStringLiteral("x86_64");
  if (cpu == "arm64") return QStringLiteral("aarch64");
  return cpu;
}

QUrl withSlash(QUrl url) {
  QString p = url.path();
  if (!p.endsWith('/')) url.setPath(p + '/');
  return url;
}
}  // namespace

std::optional<ComponentFile> ComponentManifest::fileForHost() const {
  const QString arch = hostArch();
  for (const ComponentFile &f : files)
    if (!f.architecture.isEmpty() && f.architecture == arch) return f;
  for (const ComponentFile &f : files)
    if (f.architecture.isEmpty()) return f;
  return std::nullopt;
}

ComponentRepository::ComponentRepository()
    : ComponentRepository(defaultSources(), QString(), extraSources()) {}

ComponentRepository::ComponentRepository(const QList<QUrl> &sources,
                                         const QString &cacheDir,
                                         const QList<QUrl> &extraSources)
    : sources_(sources),
      extras_(extraSources),
      cacheDir_(cacheDir.isEmpty() ? Paths::repositoryCacheDir() + "/components"
                                   : cacheDir) {}

QString ComponentRepository::extraSourcesFile() {
  return Paths::configRoot() + "/repositories";
}

QList<QUrl> ComponentRepository::configuredExtraSources() {
  QList<QUrl> out;
  QFile f(extraSourcesFile());
  if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return out;
  for (const QByteArray &raw : f.readAll().split('\n')) {
    const QString line = QString::fromUtf8(raw).trimmed();
    if (line.isEmpty() || line.startsWith('#')) continue;
    const QUrl url = QUrl::fromUserInput(line);
    if (url.isValid() && !out.contains(url)) out << url;
  }
  return out;
}

QUrl ComponentRepository::winePlusSource() {
  return QUrl(QStringLiteral("https://raw.githubusercontent.com/Wine-Plus/wine/repo/"));
}

bool ComponentRepository::winePlusEnabled() {
  return qEnvironmentVariable("Q4WINE_NO_WINE_PLUS") != QLatin1String("1");
}

QList<QUrl> ComponentRepository::extraSources() {
  QList<QUrl> out;
  if (winePlusEnabled()) out << winePlusSource();
  for (const QUrl &url : configuredExtraSources())
    if (!out.contains(url)) out << url;
  const QStringList env = qEnvironmentVariable("Q4WINE_EXTRA_REPOS")
                              .split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
  for (const QString &e : env) {
    const QUrl url = QUrl::fromUserInput(e);
    if (url.isValid() && !out.contains(url)) out << url;
  }
  return out;
}

static Result writeExtraSources(const QList<QUrl> &list) {
  const QString file = ComponentRepository::extraSourcesFile();
  QDir().mkpath(QFileInfo(file).absolutePath());
  QFile f(file);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
    return Result::failure(QStringLiteral("Cannot write %1: %2").arg(file, f.errorString()));
  f.write("# Extra component repositories (Bottles format), one URL per line.\n");
  for (const QUrl &u : list) f.write(u.toString().toUtf8() + '\n');
  return Result::success();
}

Result ComponentRepository::addExtraSource(const QUrl &url) {
  if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http" && !url.isLocalFile()))
    return Result::failure(QStringLiteral("Not a http(s):// or file:// URL: %1").arg(url.toString()));
  QList<QUrl> list = configuredExtraSources();
  if (list.contains(withSlash(url))) return Result::success();
  list << withSlash(url);
  return writeExtraSources(list);
}

Result ComponentRepository::removeExtraSource(const QUrl &url) {
  if (withSlash(url) == winePlusSource() && !configuredExtraSources().contains(winePlusSource()))
    return Result::failure(QStringLiteral("%1 is built in; set Q4WINE_NO_WINE_PLUS=1 to disable it")
                               .arg(url.toString()));
  QList<QUrl> list = configuredExtraSources();
  if (!list.removeAll(url) && !list.removeAll(withSlash(url)))
    return Result::failure(QStringLiteral("%1 is not configured").arg(url.toString()));
  return writeExtraSources(list);
}

QList<QUrl> ComponentRepository::defaultSources() {
  const QString override = qEnvironmentVariable("Q4WINE_COMPONENTS_REPO");
  if (!override.isEmpty()) return {QUrl::fromUserInput(override)};
  return {
      QUrl(QStringLiteral("https://raw.githubusercontent.com/bottlesdevs/components/"
                          "d5d0a9ad226d80568ab92ef29c61211be57546e5/")),
      QUrl(QStringLiteral("https://proxy.usebottles.com/repo/components/")),
  };
}

QString ComponentRepository::cacheFile(const QUrl &source,
                                       const QString &relative) const {
  const QString key = QString::fromLatin1(
      QCryptographicHash::hash(source.toEncoded(), QCryptographicHash::Sha256)
          .toHex()
          .left(16));
  return cacheDir_ + "/" + key + "/" + relative;
}

bool ComponentRepository::fetchCached(const QUrl &source, const QString &relative,
                                      bool offline, QByteArray *data,
                                      QString *error) const {
  const QString cached = cacheFile(source, relative);
  if (!offline) {
    const QUrl url = withSlash(source).resolved(QUrl(relative));
    if (Downloader::get(url, data, error)) {
      QDir().mkpath(QFileInfo(cached).absolutePath());
      QFile f(cached + ".tmp");
      if (f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(*data) == data->size()) {
        f.close();
        QFile::remove(cached);
        QFile::rename(cached + ".tmp", cached);
      }
      return true;
    }
  }
  QFile f(cached);
  if (f.open(QIODevice::ReadOnly)) {
    *data = f.readAll();
    return true;
  }
  if (error && error->isEmpty())
    *error = QStringLiteral("%1 is not cached").arg(relative);
  return false;
}

QList<ComponentInfo> ComponentRepository::parseIndex(const QByteArray &yaml,
                                                     QString *error) {
  QList<ComponentInfo> out;
  try {
    const YAML::Node root = YAML::Load(yaml.toStdString());
    if (!root.IsMap()) {
      if (error) *error = QStringLiteral("Index is not a YAML map");
      return out;
    }
    for (const auto &kv : root) {
      if (!kv.second.IsMap()) continue;
      ComponentInfo info;
      info.name = QString::fromStdString(kv.first.as<std::string>());
      info.category = str(kv.second, "Category");
      info.subCategory = str(kv.second, "Sub-category");
      info.channel = str(kv.second, "Channel");
      info.date = str(kv.second, "Date").toLongLong();
      if (info.name.isEmpty() || info.category.isEmpty()) continue;
      out << info;
    }
  } catch (const YAML::Exception &e) {
    if (error) *error = QStringLiteral("Invalid index YAML: %1").arg(e.what());
    out.clear();
  }
  return out;
}

std::optional<ComponentManifest> ComponentRepository::parseManifest(
    const QByteArray &yaml, QString *error) {
  try {
    const YAML::Node root = YAML::Load(yaml.toStdString());
    if (!root.IsMap()) {
      if (error) *error = QStringLiteral("Manifest is not a YAML map");
      return std::nullopt;
    }
    ComponentManifest m;
    m.name = str(root, "Name");
    m.provider = str(root, "Provider");
    m.channel = str(root, "Channel");
    if (const YAML::Node files = root["File"]; files && files.IsSequence()) {
      for (const auto &f : files) {
        ComponentFile cf;
        cf.fileName = str(f, "file_name");
        cf.url = QUrl(str(f, "url"));
        cf.md5 = str(f, "file_checksum");
        cf.rename = str(f, "rename");
        cf.architecture = str(f, "architecture");
        const QString size = str(f, "file_size");
        cf.size = size.isEmpty() ? -1 : size.toLongLong();
        if (cf.fileName.isEmpty() || !cf.url.isValid()) continue;
        m.files << cf;
      }
    }
    if (const YAML::Node post = root["Post"]; post && post.IsSequence()) {
      for (const auto &p : post) {
        if (str(p, "action") == "rename")
          m.renames << qMakePair(str(p, "source"), str(p, "dest"));
      }
    }
    if (m.files.isEmpty()) {
      if (error) *error = QStringLiteral("Manifest %1 has no files").arg(m.name);
      return std::nullopt;
    }
    return m;
  } catch (const YAML::Exception &e) {
    if (error) *error = QStringLiteral("Invalid manifest YAML: %1").arg(e.what());
    return std::nullopt;
  }
}

bool ComponentRepository::loadIndex(const QUrl &source, bool offline,
                                    QList<ComponentInfo> *out, QString *error) const {
  QByteArray data;
  if (!fetchCached(source, QStringLiteral("index.yml"), offline, &data, error)) return false;
  QList<ComponentInfo> parsed = parseIndex(data, error);
  if (parsed.isEmpty()) {
    if (error && error->isEmpty()) *error = QStringLiteral("%1: empty index").arg(source.toString());
    return false;
  }
  for (ComponentInfo &c : parsed) c.source = source;
  *out = parsed;
  return true;
}

Result ComponentRepository::refresh(bool offline) {
  QStringList problems;
  QList<ComponentInfo> merged;
  active_ = QUrl();
  warnings_.clear();
  for (const QUrl &source : sources_) {
    QString error;
    if (loadIndex(source, offline, &merged, &error)) {
      active_ = source;
      break;
    }
    problems << error;
  }
  // Extra repositories come first, so their entries win on name clashes.
  QList<ComponentInfo> extra;
  for (const QUrl &source : extras_) {
    QList<ComponentInfo> parsed;
    QString error;
    if (loadIndex(source, offline, &parsed, &error)) {
      extra << parsed;
    } else {
      warnings_ << QStringLiteral("%1: %2").arg(source.toString(), error);
    }
  }
  if (!active_.isValid() && extra.isEmpty())
    return Result::failure(QStringLiteral("Cannot load components index: %1")
                               .arg((problems + warnings_).join("; ")));
  QSet<QString> names;
  QList<ComponentInfo> all;
  for (const ComponentInfo &c : extra + merged)
    if (!names.contains(c.name)) {
      names.insert(c.name);
      all << c;
    }
  std::stable_sort(all.begin(), all.end(),
                   [](const ComponentInfo &a, const ComponentInfo &b) { return a.date > b.date; });
  index_ = all;
  return Result::success();
}

QList<ComponentInfo> ComponentRepository::components(const QString &category,
                                                     const QString &subCategory) const {
  QList<ComponentInfo> out;
  for (const ComponentInfo &c : index_)
    if (c.category == category && (subCategory.isEmpty() || c.subCategory == subCategory))
      out << c;
  return out;
}

std::optional<ComponentInfo> ComponentRepository::find(const QString &name) const {
  for (const ComponentInfo &c : index_)
    if (c.name == name) return c;
  return std::nullopt;
}

std::optional<ComponentInfo> ComponentRepository::recommendedRunner() const {
  // The index is sorted newest first.
  for (const ComponentInfo &c : index_)
    if (c.category == "runners" && c.channel == "stable" && c.source == winePlusSource())
      return c;
  return std::nullopt;
}

std::optional<ComponentManifest> ComponentRepository::manifest(
    const ComponentInfo &info, QString *error, bool offline) const {
  QString relative = info.category + "/";
  if (!info.subCategory.isEmpty()) relative += info.subCategory + "/";
  relative += info.name + ".yml";
  const QUrl source = info.source.isValid() ? info.source
                     : active_.isValid()   ? active_
                                           : sources_.value(0);
  QByteArray data;
  if (!fetchCached(source, relative, offline, &data, error)) return std::nullopt;
  return parseManifest(data, error);
}

}  // namespace q4w
