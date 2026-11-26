/***************************************************************************
 *   Copyright (C) 2026 by Q4Wine contributors                             *
 *   GPL-3.0-or-later, see COPYING                                         *
 ***************************************************************************/

#include "backend/diagnostics.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QSysInfo>
#include <unistd.h>

#include "backend/dependencies.h"
#include "backend/dllcomponents.h"
#include "backend/paths.h"
#include "backend/runner.h"
#include "backend/snapshots.h"

namespace q4w {

QString Check::levelName(Level l) {
  switch (l) {
    case Level::Ok: return QStringLiteral("ok");
    case Level::Info: return QStringLiteral("info");
    case Level::Warning: return QStringLiteral("warning");
    case Level::Error: return QStringLiteral("error");
  }
  return QString();
}

QString LogFinding::kindName(Kind k) {
  switch (k) {
    case Kind::MissingDll: return QStringLiteral("missing-dll");
    case Kind::Unimplemented: return QStringLiteral("unimplemented");
    case Kind::Exception: return QStringLiteral("exception");
    case Kind::DotNet: return QStringLiteral("dotnet");
    case Kind::Graphics: return QStringLiteral("graphics");
    case Kind::Other: return QStringLiteral("other");
  }
  return QString();
}

int Report::count(Check::Level level) const {
  int n = 0;
  for (const Check &c : checks) n += c.level == level;
  return n;
}

QString Report::toText() const {
  QString out = title + "\n" + QString(title.size(), '=') + "\n";
  QString section;
  for (const Check &c : checks) {
    if (c.section != section) {
      section = c.section;
      out += "\n[" + section + "]\n";
    }
    out += QStringLiteral("  %1 %2: %3\n").arg(("[" + Check::levelName(c.level) + "]").leftJustified(10),
                                              c.title, c.detail);
    if (!c.hint.isEmpty()) out += QStringLiteral("             -> %1\n").arg(c.hint);
  }
  out += QStringLiteral("\n%1 error(s), %2 warning(s)\n")
             .arg(count(Check::Level::Error))
             .arg(count(Check::Level::Warning));
  return out;
}

QJsonObject Report::toJson() const {
  QJsonArray arr;
  for (const Check &c : checks)
    arr.append(QJsonObject{{"section", c.section},
                           {"title", c.title},
                           {"level", Check::levelName(c.level)},
                           {"detail", c.detail},
                           {"hint", c.hint}});
  return {{"title", title}, {"checks", arr}};
}

namespace Diagnostics {

namespace {
using L = Check::Level;

struct Run {
  bool started = false;
  int exitCode = -1;
  QString out;
};

Run run(const QString &program, const QStringList &args, int timeoutMs = 15000,
        const QProcessEnvironment &env = QProcessEnvironment::systemEnvironment()) {
  Run r;
  const QString exe = program.contains('/') ? program : QStandardPaths::findExecutable(program);
  if (exe.isEmpty()) return r;
  QProcess p;
  p.setProcessEnvironment(env);
  p.setProcessChannelMode(QProcess::MergedChannels);
  p.start(exe, args);
  if (!p.waitForStarted(5000)) return r;
  r.started = true;
  if (!p.waitForFinished(timeoutMs)) {
    p.kill();
    p.waitForFinished(2000);
  }
  r.exitCode = p.exitCode();
  r.out = QString::fromLocal8Bit(p.readAll());
  return r;
}

QString readText(const QString &path, qint64 max = 1 << 20) {
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.read(max)) : QString();
}

QString gib(qint64 bytes) { return QString::number(double(bytes) / (1024.0 * 1024 * 1024), 'f', 1) + " GiB"; }

void tool(Report &rep, const QString &name, const QString &purpose, L missingLevel,
          const QString &package) {
  const QString path = QStandardPaths::findExecutable(name);
  if (path.isEmpty())
    rep.checks << Check{"Tools", name, missingLevel, QStringLiteral("not found (%1)").arg(purpose),
                        QStringLiteral("install the '%1' package").arg(package)};
  else
    rep.checks << Check{"Tools", name, L::Ok, path, {}};
}
}  // namespace

Report system(const Task &task) {
  Report rep;
  rep.title = QStringLiteral("Q4Wine system report (%1)")
                  .arg(QDateTime::currentDateTime().toString(Qt::ISODate));

  // --- Host
  QString distro = QSysInfo::prettyProductName();
  rep.checks << Check{"System", "Operating system", L::Info,
                      QStringLiteral("%1, kernel %2, %3").arg(distro, QSysInfo::kernelVersion(),
                                                             QSysInfo::currentCpuArchitecture()),
                      {}};
  const QString meminfo = readText("/proc/meminfo", 4096);
  const auto mem = QRegularExpression("MemTotal:\\s+(\\d+) kB").match(meminfo);
  if (mem.hasMatch())
    rep.checks << Check{"System", "Memory", L::Info, gib(mem.captured(1).toLongLong() * 1024), {}};
  const QStorageInfo home(QDir::homePath());
  const qint64 freeBytes = home.bytesAvailable();
  rep.checks << Check{"System", "Free disk space (home)",
                      freeBytes < 5LL * 1024 * 1024 * 1024 ? L::Warning : L::Ok, gib(freeBytes),
                      freeBytes < 5LL * 1024 * 1024 * 1024
                          ? QStringLiteral("prefixes with .NET or Office need several GiB")
                          : QString()};
  if (::geteuid() == 0)
    rep.checks << Check{"System", "User", L::Warning, "running as root",
                        "run Q4Wine and Wine as your normal user; prefixes must be owned by it"};

  // --- Display
  const bool x11 = !qEnvironmentVariable("DISPLAY").isEmpty();
  const bool wayland = !qEnvironmentVariable("WAYLAND_DISPLAY").isEmpty();
  rep.checks << Check{"Graphics", "Display", x11 || wayland ? L::Ok : L::Warning,
                      QStringLiteral("X11: %1, Wayland: %2").arg(x11 ? "yes" : "no", wayland ? "yes" : "no"),
                      x11 || wayland ? QString() : QStringLiteral("GUI programs need a display")};

  task.say(QStringLiteral("Checking OpenGL..."));
  const Run glx = run("glxinfo", {"-B"}, 10000);
  if (!glx.started) {
    rep.checks << Check{"Graphics", "OpenGL", L::Info, "glxinfo not installed",
                        "install 'mesa-utils' for OpenGL diagnostics"};
  } else {
    const auto m = QRegularExpression("OpenGL renderer string:\\s*(.+)").match(glx.out);
    const QString renderer = m.hasMatch() ? m.captured(1).trimmed() : QStringLiteral("unknown");
    // VMs without 3D acceleration fall back to Mesa's llvmpipe.
    const bool software = renderer.contains("llvmpipe") || renderer.contains("softpipe") ||
                          glx.out.contains("No 3D enabled");
    rep.checks << Check{"Graphics", "OpenGL renderer", software ? L::Warning : L::Ok, renderer,
                        software ? QStringLiteral("software rendering: Direct3D/WPF/OpenGL apps will be slow "
                                                  "or draw incorrectly. In a VM, enable 3D acceleration.")
                                 : QString()};
  }
  task.say(QStringLiteral("Checking Vulkan..."));
  const Run vk = run("vulkaninfo", {"--summary"}, 15000);
  if (!vk.started) {
    rep.checks << Check{"Graphics", "Vulkan", L::Info, "vulkaninfo not installed",
                        "install 'vulkan-tools' to check DXVK/VKD3D support"};
  } else {
    const auto dev = QRegularExpression("deviceName\\s*=\\s*(.+)").match(vk.out);
    const bool ok = vk.exitCode == 0 && dev.hasMatch();
    const bool cpu = vk.out.contains("PHYSICAL_DEVICE_TYPE_CPU");
    rep.checks << Check{"Graphics", "Vulkan", ok && !cpu ? L::Ok : L::Warning,
                        ok ? dev.captured(1).trimmed() : QStringLiteral("no usable Vulkan device"),
                        ok && !cpu ? QString()
                                   : QStringLiteral("DXVK and VKD3D-Proton need a hardware Vulkan driver; "
                                                    "keep Wine's built-in Direct3D (wined3d)")};
  }

  // --- Wine
  task.say(QStringLiteral("Checking Wine runners..."));
  RunnerManager rm;
  const QList<WineRunner> runners = rm.installed();
  bool haveSystem = false;
  for (const WineRunner &r : runners) {
    const QString version = r.queryVersion();
    if (r.kind == WineRunner::Kind::System) haveSystem = true;
    rep.checks << Check{"Wine", QStringLiteral("Runner %1").arg(r.name),
                        version.isEmpty() ? L::Error : L::Ok,
                        QStringLiteral("%1 (%2)").arg(version.isEmpty() ? "does not start" : version, r.wine),
                        version.isEmpty() ? QStringLiteral("reinstall this runner") : QString()};
    rep.checks << Check{"Wine", QStringLiteral("Runner %1 32-bit").arg(r.name),
                        r.dllPath32.isEmpty() ? L::Warning : L::Ok,
                        r.dllPath32.isEmpty() ? "no 32-bit Windows DLLs found" : r.dllPath32,
                        r.dllPath32.isEmpty() ? QStringLiteral("32-bit Windows programs and installers may not run")
                                              : QString()};
  }
  if (!haveSystem)
    rep.checks << Check{"Wine", "System Wine", L::Info, "not installed",
                        "install a runner from the Runners dialog or the WineHQ packages"};
  if (QFileInfo::exists("/dev/ntsync"))
    rep.checks << Check{"Wine", "NTSync", L::Ok, "/dev/ntsync available", {}};

  // --- Tools
  WinetricksProvider wt;
  if (wt.isAvailable())
    rep.checks << Check{"Tools", "winetricks", L::Ok, QStringLiteral("%1 (%2)").arg(wt.binary(), wt.version()), {}};
  else
    rep.checks << Check{"Tools", "winetricks", L::Warning, "not found",
                        "install the 'winetricks' package for dependency installation"};
  tool(rep, "cabextract", "needed by many winetricks verbs", L::Warning, "cabextract");
  tool(rep, "unzip", "needed by some winetricks verbs", L::Warning, "unzip");
  tool(rep, "7z", "needed by some winetricks verbs", L::Info, "p7zip-full / 7zip");
  tool(rep, "fuseiso", "mounting CD/DVD images", L::Info, "fuseiso");
  tool(rep, "wrestool", "extracting program icons", L::Info, "icoutils");
  return rep;
}

Report prefix(const WineTarget &target, const Task &task) {
  Report rep;
  rep.title = QStringLiteral("Prefix report: %1").arg(target.prefixPath);
  const QString p = target.prefixPath;
  const QFileInfo dir(p);
  if (!dir.isDir()) {
    rep.checks << Check{"Prefix", "Directory", L::Error, "does not exist", "create the prefix first"};
    return rep;
  }
  const bool initialised = QFileInfo::exists(p + "/system.reg");
  rep.checks << Check{"Prefix", "Initialised", initialised ? L::Ok : L::Error,
                      initialised ? "system.reg present" : "no system.reg",
                      initialised ? QString() : QStringLiteral("run wineboot (create/update prefix)")};
  if (dir.ownerId() != ::geteuid())
    rep.checks << Check{"Prefix", "Ownership", L::Error,
                        QStringLiteral("owned by uid %1, you are uid %2").arg(dir.ownerId()).arg(::geteuid()),
                        "Wine refuses prefixes owned by another user: chown -R the prefix"};
  else
    rep.checks << Check{"Prefix", "Ownership", L::Ok, "owned by you", {}};

  const QString sysreg = readText(p + "/system.reg", 4096);
  const auto arch = QRegularExpression("#arch=(win32|win64)").match(sysreg);
  rep.checks << Check{"Prefix", "Architecture", L::Info,
                      arch.hasMatch() ? arch.captured(1) : QStringLiteral("unknown"), {}};

  qint64 size = 0;
  QDirIterator it(p, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
  while (it.hasNext()) {
    it.next();
    if (!it.fileInfo().isSymLink()) size += it.fileInfo().size();
  }
  rep.checks << Check{"Prefix", "Size", L::Info, gib(size), {}};

  const QFileInfo c(p + "/dosdevices/c:");
  rep.checks << Check{"Prefix", "Drive C:", c.exists() ? L::Ok : L::Error,
                      c.exists() ? c.symLinkTarget() : QStringLiteral("missing dosdevices/c:"),
                      c.exists() ? QString() : QStringLiteral("run wineboot -u to repair")};
  const QFileInfo z(p + "/dosdevices/z:");
  rep.checks << Check{"Prefix", "Drive Z: (host filesystem)", L::Info,
                      z.exists() ? z.symLinkTarget() : QStringLiteral("not mapped (sandboxed)"), {}};

  if (target.runner.isValid() && initialised) {
    task.say(QStringLiteral("Reading Windows version..."));
    const QString winver = WineTool::queryRegistry(
        target, "HKLM\\Software\\Microsoft\\Windows NT\\CurrentVersion", "ProductName");
    rep.checks << Check{"Prefix", "Windows version", winver.isEmpty() ? L::Warning : L::Info,
                        winver.isEmpty() ? QStringLiteral("unknown") : winver, {}};
    const QString mono = WineTool::queryRegistry(
        target, "HKLM\\Software\\Microsoft\\NET Framework Setup\\NDP\\v4\\Full", "Release");
    rep.checks << Check{"Prefix", ".NET Framework 4.x", L::Info,
                        mono.isEmpty() ? QStringLiteral("not installed (Wine Mono, if present, is used)")
                                       : QStringLiteral("release %1%2").arg(mono, mono.toInt() >= 528040 ? " (4.8)" : ""),
                        {}};
  }
  rep.checks << Check{"Prefix", "Runner", target.runner.isValid() ? L::Ok : L::Error,
                      target.runner.isValid() ? QStringLiteral("%1 (%2)").arg(target.runner.name, target.runner.wine)
                                              : QStringLiteral("no usable Wine build"),
                      target.runner.isValid() ? QString() : QStringLiteral("select a Wine version for this prefix")};

  const QStringList verbs = WinetricksProvider().installed(target);
  rep.checks << Check{"Prefix", "winetricks verbs", L::Info,
                      verbs.isEmpty() ? QStringLiteral("none") : verbs.join(", "), {}};
  for (const DllComponentState &s : DllComponentManager::states(p))
    rep.checks << Check{"Prefix", QStringLiteral("Component %1").arg(s.type), L::Info, s.version, {}};
  const auto snaps = SnapshotManager().list(p);
  rep.checks << Check{"Prefix", "Snapshots", snaps.isEmpty() ? L::Info : L::Ok,
                      QString::number(snaps.size()),
                      snaps.isEmpty() ? QStringLiteral("take a snapshot before risky changes") : QString()};
  return rep;
}

QList<DebugPreset> debugPresets() {
  return {
      {"default", "Default (hide fixme messages)", "fixme-all"},
      {"errors", "Errors only", "-all,err+all"},
      {"loaddll", "DLL loading (+loaddll)", "fixme-all,+loaddll"},
      {"module", "DLL loading and imports (+loaddll,+module)", "fixme-all,+loaddll,+module"},
      {"seh", "Crashes and exceptions (+seh,+tid)", "fixme-all,+seh,+tid"},
      {"dotnet", ".NET / COM (+mscoree,+ole)", "fixme-all,+mscoree,+ole"},
      {"file", "File access (+file)", "fixme-all,+file"},
      {"reg", "Registry access (+reg)", "fixme-all,+reg"},
      {"graphics", "Graphics (+d3d,+wgl,+vulkan)", "fixme-all,+d3d,+wgl,+vulkan"},
      {"relay", "Every API call (+relay, very large and slow)", "+relay,+tid"},
  };
}

QString verbForDll(const QString &dllIn) {
  QString dll = dllIn.toLower();
  if (dll.endsWith(".dll")) dll.chop(4);
  static const QList<QPair<QRegularExpression, QString>> table = {
      {QRegularExpression("^(msvcp140|vcruntime140(_1)?|msvcp140_[12]|concrt140|vcomp140|mfc140u?|ucrtbase)$"), "vcrun2022"},
      {QRegularExpression("^(msvcp120|msvcr120|mfc120u?|vcomp120)$"), "vcrun2013"},
      {QRegularExpression("^(msvcp110|msvcr110|mfc110u?|vcomp110)$"), "vcrun2012"},
      {QRegularExpression("^(msvcp100|msvcr100|mfc100u?|vcomp100|atl100)$"), "vcrun2010"},
      {QRegularExpression("^(msvcp90|msvcr90|mfc90u?|atl90)$"), "vcrun2008"},
      {QRegularExpression("^(msvcp80|msvcr80|mfc80u?|atl80)$"), "vcrun2005"},
      {QRegularExpression("^(mfc42u?|msvcp60)$"), "mfc42"},
      {QRegularExpression("^msvbvm60$"), "vb6run"},
      {QRegularExpression("^(d3dx9_\\d+)$"), "d3dx9"},
      {QRegularExpression("^(d3dx10_\\d+)$"), "d3dx10"},
      {QRegularExpression("^(d3dx11_\\d+)$"), "d3dx11_43"},
      {QRegularExpression("^d3dcompiler_47$"), "d3dcompiler_47"},
      {QRegularExpression("^d3dcompiler_43$"), "d3dcompiler_43"},
      {QRegularExpression("^(xinput1_\\d|xinput9_1_0)$"), "xinput"},
      {QRegularExpression("^(xaudio2_\\d|x3daudio1_\\d)$"), "xact"},
      {QRegularExpression("^gdiplus$"), "gdiplus"},
      {QRegularExpression("^(riched20|riched32|msftedit)$"), "riched20"},
      {QRegularExpression("^msxml6$"), "msxml6"},
      {QRegularExpression("^msxml4$"), "msxml4"},
      {QRegularExpression("^msxml3$"), "msxml3"},
      {QRegularExpression("^(mscoree|mscorwks|clr)$"), "dotnet48"},
      {QRegularExpression("^(comctl32ocx|mscomctl|mscomct2)$"), "mfc42"},
      {QRegularExpression("^(msflxgrd|richtx32|comdlg32ocx)$"), "vb6run"},
      {QRegularExpression("^(mshtml|ieframe)$"), "ie8"},
      {QRegularExpression("^(physxloader|physxcudart_\\d+)$"), "physx"},
      {QRegularExpression("^(quartz|devenum)$"), "quartz"},
      {QRegularExpression("^(wmvcore|wmasf)$"), "wmp9"},
      {QRegularExpression("^(dxvk|nvapi64?)$"), ""},
  };
  for (const auto &entry : table)
    if (entry.first.match(dll).hasMatch()) return entry.second;
  return QString();
}

QList<LogFinding> analyzeLog(const QString &log) {
  QMap<QString, LogFinding> found;  // key: kind|subject
  auto add = [&](LogFinding::Kind kind, const QString &subject, const QString &line,
                 const QString &suggestion, const QString &verb = QString()) {
    const QString key = LogFinding::kindName(kind) + "|" + subject.toLower();
    LogFinding &f = found[key];
    if (f.count == 0) {
      f.kind = kind;
      f.subject = subject;
      f.detail = line.trimmed().left(400);
      f.suggestion = suggestion;
      f.winetricksVerb = verb;
    }
    ++f.count;
  };

  static const QRegularExpression missingDll(
      "err:module:import_dll (?:Library|Loading library) ([^\\s]+?)(?: \\(which is needed by [^)]*\\))? (?:not found|failed)",
      QRegularExpression::CaseInsensitiveOption);
  static const QRegularExpression unimplemented(
      "unimplemented function ([^\\s,]+)", QRegularExpression::CaseInsensitiveOption);
  static const QRegularExpression exception(
      "wine: Unhandled (exception|page fault)[^\\n]*?(?:(0x[0-9a-fA-F]+)|on (read|write|execute) access to ([0-9a-fA-Fx]+))");
  static const QRegularExpression monoMissing("Wine Mono is not installed|mscoree:.*(?:not found|Unable to find)");

  // Modern Wine prefixes lines with "pid:tid:" (e.g. "0024:err:module:...").
  static const QRegularExpression threadPrefix("^(?:[0-9a-fA-F]{4,8}:)+");
  for (const QString &raw : log.split('\n')) {
    const QString line = QString(raw).remove(threadPrefix);
    if (line.startsWith("fixme:")) continue;
    if (auto m = missingDll.match(line); m.hasMatch()) {
      const QString dll = m.captured(1);
      const QString verb = verbForDll(dll);
      add(LogFinding::Kind::MissingDll, dll, line,
          verb.isEmpty() ? QStringLiteral("%1 is missing; install the program's runtime or copy the DLL "
                                          "next to the executable").arg(dll)
                         : QStringLiteral("%1 is missing; install winetricks verb '%2'").arg(dll, verb),
          verb);
      continue;
    }
    if (auto m = unimplemented.match(line); m.hasMatch()) {
      const QString fn = m.captured(1);
      const QString dll = fn.section('.', 0, -2);
      const QString verb = verbForDll(dll);
      add(LogFinding::Kind::Unimplemented, fn, line,
          verb.isEmpty() ? QStringLiteral("Wine does not implement %1; try a newer runner (e.g. Staging) or a "
                                          "native %2").arg(fn, dll)
                         : QStringLiteral("Wine does not implement %1; native %2 via '%3' may help")
                               .arg(fn, dll, verb),
          verb);
      continue;
    }
    if (auto m = exception.match(line); m.hasMatch()) {
      const QString code = m.captured(2).toLower();
      if (code == "0xe0434352") {
        add(LogFinding::Kind::DotNet, "CLR exception 0xe0434352", line,
            "a .NET exception was not handled; install dotnet48 (or the framework the app targets) "
            "and check the .NET preset log",
            "dotnet48");
      } else {
        const QString subject = m.captured(1) == "page fault"
                                    ? QStringLiteral("page fault (%1 at %2)").arg(m.captured(3), m.captured(4))
                                    : QStringLiteral("exception %1").arg(code);
        add(LogFinding::Kind::Exception, subject, line,
            "the program crashed; run again with the 'Crashes and exceptions' preset and compare "
            "with another runner");
      }
      continue;
    }
    if (monoMissing.match(line).hasMatch()) {
      add(LogFinding::Kind::DotNet, "mscoree", line,
          ".NET runtime not available; install winetricks 'dotnet48' or Wine Mono", "dotnet48");
      continue;
    }
    if (line.startsWith("err:d3d") || line.startsWith("err:wgl") || line.startsWith("err:vulkan") ||
        line.contains("wined3d_adapter_create") || line.contains("No 3D enabled")) {
      add(LogFinding::Kind::Graphics, line.section(':', 0, 1), line,
          "graphics problem: check the OpenGL/Vulkan checks in the system report; try "
          "renderer=gdi for 2D apps or enable 3D acceleration");
    }
  }
  QList<LogFinding> out = found.values();
  std::stable_sort(out.begin(), out.end(), [](const LogFinding &a, const LogFinding &b) {
    return int(a.kind) < int(b.kind);
  });
  return out;
}

Result runWithDebug(const WineTarget &target, const QString &program, const QStringList &args,
                    const QString &channels, const Task &task, QString *logFile, int *exitCode) {
  if (!target.runner.isValid()) return Result::failure(QStringLiteral("No usable Wine build"));
  QString path = logFile ? *logFile : QString();
  if (path.isEmpty()) {
    path = Paths::ensure(Paths::cacheRoot() + "/logs") + "/" +
           QFileInfo(program).completeBaseName() + "-" +
           QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + ".log";
  }
  QFile out(path);
  if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
    return Result::failure(QStringLiteral("Cannot write %1").arg(path));
  out.write(QStringLiteral("# q4wine debug run %1\n# runner: %2 (%3)\n# prefix: %4\n# WINEDEBUG=%5\n# command: %6 %7\n\n")
                .arg(QDateTime::currentDateTime().toString(Qt::ISODate), target.runner.name,
                     target.runner.wine, target.prefixPath, channels, program, args.join(' '))
                .toUtf8());

  WineTarget t = target;
  t.env.insert("WINEDEBUG", channels);
  t.env.remove("WINEDLLOVERRIDES");
  Task tee = task;
  qint64 lines = 0;
  tee.log = [&](const QString &line) {
    out.write(line.toUtf8() + '\n');
    // Keep the UI responsive with +relay: forward only a sample.
    if (++lines <= 200 || !line.startsWith("trace:")) task.say(line);
  };
  const QFileInfo fi(program);
  const QString workDir = fi.isAbsolute() && fi.exists() ? fi.absolutePath() : target.prefixPath;
  const CommandResult r = WineTool::runProgram(t, t.runner.wine, QStringList{program} + args, tee, -1, workDir);
  if (r.cancelled) WineTool::killPrefix(target);
  out.write(QStringLiteral("\n# exit: %1\n").arg(r.describe()).toUtf8());
  out.close();
  if (logFile) *logFile = path;
  if (exitCode) *exitCode = r.exitCode;
  if (r.cancelled) return Result::failure(QStringLiteral("Stopped by user; log saved to %1").arg(path));
  return Result::success();
}

}  // namespace Diagnostics
}  // namespace q4w
