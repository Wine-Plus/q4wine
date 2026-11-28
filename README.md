# Q4Wine-Plus

Q4Wine-Plus is a Qt GUI and command line tool for managing Wine prefixes,
Wine builds and the Windows programs you run with them. It is an extended
version of [Q4Wine](https://github.com/brezerk/q4wine) 1.4.2 and keeps its
compact, power-user interface; existing Q4Wine settings and prefixes keep
working.

It works with any Wine, and comes with [Wine-Plus](https://github.com/Wine-Plus/wine),
a Wine build with fixes for applications that don't run on upstream Wine:
install Q4Wine-Plus, and on first start it downloads Wine-Plus for you. No
system Wine package is needed.

Q4Wine-Plus is developed with the help of an AI coding assistant (Claude, by
Anthropic). It is not affiliated with the original Q4Wine project or with WineHQ.

## Features

Everything Q4Wine does — prefixes, program launchers organised in folders,
running programs with per-launcher settings, the process list, Wine
versions, prefix and drive settings, ISO mounting, icon extraction — plus:

| Feature | GUI | Command line |
|---|---|---|
| Download, verify and install Wine builds (Kron4ek, Soda, Caffe, GE-Proton, ...) from the Bottles components repository; installed builds become Wine versions you can pick per prefix | *Prefixes > Manage Wine runners* | `q4wine-ctl runner` |
| One-click Wine-Plus install on first start, or whenever the default Wine is missing | First startup wizard | `q4wine-ctl runner install wine-plus --default` |
| Your own runner repositories next to the Bottles and Wine-Plus ones | Runners dialog | `q4wine-ctl repo` |
| Unattended winetricks installs with progress, log and an optional snapshot first | *Prefixes > Dependencies* | `q4wine-ctl deps` |
| DXVK and VKD3D-Proton per prefix; disabling restores the original DLLs | *Prefixes > DXVK / VKD3D* | `q4wine-ctl component` |
| Prefix snapshots (tar.zst) with atomic restore | *Prefixes > Snapshots* | `q4wine-ctl snapshot` |
| Move a prefix to another computer: one archive with the prefix, its launchers and settings (Wine's own files are left out and re-created); on import the Windows profile, paths and drives are adapted to the new user | Right-click a prefix > *Export prefix to archive*; *File > Import prefix from archive* | `q4wine-ctl prefix export` / `import` |
| Installation recipes in YAML: prepare a prefix, install a program, add its launchers ([format](recipes/README.md)) | *Prefixes > Install from recipe* | `q4wine-ctl recipe` |
| System and prefix health checks, debug runs with WINEDEBUG presets, log analysis that maps missing DLLs to winetricks verbs | *Tools > System diagnostics*, *Prefixes > Diagnostics* | `q4wine-ctl doctor` |
| Create prefixes, switch their runner, set the Windows version, add launchers | — | `q4wine-ctl prefix` |

`q4wine-ctl --help` lists all commands. See the [changelog](Changelog.md) for
what changed in each version.

## Download

**Debian and Ubuntu package** — for Debian 12, Ubuntu 22.04 and newer:
download `q4wine-plus_<version>_amd64.deb` from
[Releases](https://github.com/Wine-Plus/q4wine/releases) and run
`sudo apt install ./q4wine-plus_<version>_amd64.deb`. It installs to
`/opt/q4wine-plus` with a menu entry and the `q4wine`, `q4wine-ctl` commands,
and replaces the distribution's `q4wine` package (settings and prefixes are
kept).

**Portable build** — for x86_64 Linux with glibc 2.35 or newer (Ubuntu 22.04,
Debian 12, Fedora 36, openSUSE Tumbleweed and newer):

1. Download `q4wine-plus-<version>-linux-x86_64.tar.gz` from
   [Releases](https://github.com/Wine-Plus/q4wine/releases).
2. Unpack it anywhere and run `./q4wine`.
3. Optionally run `./install.sh` to add a menu entry and the `q4wine`,
   `q4wine-ctl` commands to `~/.local/bin` (no root needed;
   `sudo ./install.sh --system` for all users, `--uninstall` to remove).

Qt and all other libraries are included. Wine doesn't need to be installed
either: the first startup wizard offers to download
[Wine-Plus](https://github.com/Wine-Plus/wine) (about a minute) and uses it as
the default Wine. You can also keep your distribution's Wine, or add other
builds later in *Prefixes > Manage Wine runners*. From the command line:

```sh
q4wine-ctl runner install wine-plus --default   # newest stable Wine-Plus
```

The Wine-Plus repository is built in; set `Q4WINE_NO_WINE_PLUS=1` to hide it.

Optional tools Q4Wine-Plus uses when installed: `winetricks` (and
`cabextract`, `unzip`) for dependencies, `icoutils` for program icons,
`fuseiso` for mounting ISO images, `vulkan-tools` and `mesa-utils` for the
graphics diagnostics.

## Building from source

Needs CMake 3.24 or newer, a C++17 compiler, Qt 6 (Core, Gui, Widgets,
Network, Sql with the SQLite driver, Svg, Xml, DBus, LinguistTools),
libarchive 3.3 or newer and yaml-cpp. Tested with Qt 6.8 on Debian 13; on
distributions with older Qt or CMake use the portable build instead.

On Debian 13:

```sh
sudo apt install cmake ninja-build g++ qt6-base-dev qt6-tools-dev qt6-tools-dev-tools \
  qt6-l10n-tools qt6-svg-dev libqt6sql6-sqlite libarchive-dev libyaml-cpp-dev icoutils
```

Other distributions (package names not tested): Fedora
`cmake qt6-qtbase-devel qt6-qttools-devel qt6-qtsvg-devel libarchive-devel yaml-cpp-devel icoutils`;
Arch `cmake qt6-base qt6-tools qt6-svg libarchive yaml-cpp icoutils`;
openSUSE `cmake qt6-base-devel qt6-tools-devel qt6-svg-devel libarchive-devel yaml-cpp-devel icoutils`.

Build and install:

```sh
cmake -S . -B build -G Ninja -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
sudo cmake --install build
```

Uninstall with `sudo xargs rm < build/install_manifest.txt`.

Useful CMake options:

| Option | Default | Meaning |
|---|---|---|
| `CMAKE_INSTALL_PREFIX` | `/usr/local` | Installation prefix |
| `RELEASE` | `ON` | `OFF` runs Q4Wine-Plus from the build tree (development) |
| `BUILD_TESTING` | `ON` | Build the unit, integration and GUI tests |
| `Q4WINE_PORTABLE` | `OFF` | Relocatable layout (`$ORIGIN` library paths), used by the portable build |
| `WITH_ICOUTILS` | `ON` | Icon extraction with icoutils (needs `wrestool`/`icotool` at configure time) |
| `WITH_DBUS` | `ON` | Desktop notifications through D-Bus |
| `DEBUG` | `OFF` | Debug messages on stdout |

The portable tarball is built with `packaging/build-portable.sh`; see
[packaging/README.md](packaging/README.md).

## Where things are

| What | Where |
|---|---|
| Settings and database | `~/.config/q4wine` |
| Default location for new prefixes | `~/.local/share/wineprefixes` (GUI), `~/wine` (`q4wine-ctl prefix create`) |
| Installed runners and DXVK/VKD3D builds | `~/.local/share/q4wine/runners`, `.../components` |
| Snapshots | `~/.local/share/q4wine/snapshots` |
| Your own recipes | `~/.local/share/q4wine/recipes` |
| Downloads and debug logs | `~/.cache/q4wine` |
| Extra runner repositories | `~/.config/q4wine/repositories` |

## Development

- `cmake -S . -B build -G Ninja -DRELEASE=OFF` builds a version that runs
  from the build tree: `./build/src/q4wine-gui/q4wine`.
- `ctest --test-dir build` runs the tests. `test_winetool` also uses a real
  Wine when one is installed; `Q4WINE_TEST_NETWORK=1` additionally installs
  the 7-Zip recipe end to end.
- [docs/MODERNIZATION.md](docs/MODERNIZATION.md) describes the design of the
  backend (`src/backend`), `q4wine-ctl` and the new dialogs.

Bugs and ideas: [issues](https://github.com/Wine-Plus/q4wine/issues).

## Credits and license

Q4Wine was written by Oleksii S. Malakhov (John Brezerk); the general idea
came from WineTools by Frank Hendriksen. See [AUTHORS.md](AUTHORS.md) for all
contributors and translators. The original project is at
https://github.com/brezerk/q4wine, its documentation at
https://q4wine.brezblock.org.ua.

[![Stand With Ukraine](https://raw.githubusercontent.com/vshymanskyy/StandWithUkraine/main/banner-direct.svg)](https://stand-with-ukraine.pp.ua)

Q4Wine-Plus is free software under the [GNU GPL version 3](COPYING) or later
and comes with absolutely no warranty.
