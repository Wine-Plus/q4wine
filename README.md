# Q4Wine-Plus

Q4Wine-Plus is an extended version of [Q4Wine](https://github.com/brezerk/q4wine)
1.4.2, the Qt GUI for Wine that helps manage Wine prefixes and installed
applications. It keeps Q4Wine's compact, power-user interface and adds Wine
runner management, winetricks dependencies, DXVK/VKD3D-Proton, prefix
snapshots, installation recipes, diagnostics and the `q4wine-ctl` command line
tool (see [Wine manager features](#wine-manager-features) and the
[changelog](Changelog.md)). Existing Q4Wine settings and prefixes keep working.

It works with any Wine, and pairs well with [Wine-Plus](https://github.com/Wine-Plus/wine),
a Wine build with fixes for applications that don't run on upstream Wine.

Q4Wine-Plus is developed with the help of an AI coding assistant (Claude, by
Anthropic). It is not affiliated with the original Q4Wine project or with WineHQ.

### Download

- **Portable build** (x86_64, glibc 2.35+: Ubuntu 22.04, Debian 12 and newer):
  download `q4wine-plus-<version>-linux-x86_64.tar.gz` from
  [Releases](https://github.com/Wine-Plus/q4wine/releases), unpack it anywhere
  and run `./q4wine`. `./install.sh` adds a menu entry and the commands to
  `~/.local/bin` (no root needed); see `README.txt` inside.
- **From source**: see [Installation](#installation) below.
- **Wine-Plus runners** in Q4Wine-Plus:
  `q4wine-ctl repo add https://raw.githubusercontent.com/Wine-Plus/wine/repo/`,
  then install one under *Prefixes > Manage Wine runners*.

Bugs and ideas: [issues](https://github.com/Wine-Plus/q4wine/issues).

---

*The rest of this file is Q4Wine's documentation, extended where Q4Wine-Plus
differs.*

# Qt GUI for Wine

Q4Wine is a Qt GUI for Wine that helps manage Wine prefixes and installed applications.

[![Stand With Ukraine](https://raw.githubusercontent.com/vshymanskyy/StandWithUkraine/main/banner-direct.svg)](https://stand-with-ukraine.pp.ua)

## Notice

This software is published under the terms of the [GNU GPL V3](./COPYING) and comes with absolutely no warranty. You will NOT get any support or help for WineTools,
Wine, software installations, Linux, Microsoft Windows, and so forth from the author.

If you need help with Wine, send a message to the mailing lists at: http://www.winehq.org/site/forums.

If you want support, buy the commercial versions of Wine: CodeWeavers CrossOver Office
http://www.codeweavers.com for Desktop Applications.

Q4Wine was initially written by Oleksii S. Malakhov (also known as John Brezerk).

The general idea came from WineTools, which was initially written by Frank Hendriksen.

## Dependencies

- sqlite
- sudo
- which
- cmake >= 3.24
- qt6 >= 6.2.1 (core, gui, svg, network, xml, widgets, sql, test)
- libarchive >= 3.3 (with zstd and xz support)
- yaml-cpp
- wine
- wget

Build dependencies by distribution:

| Distribution | Packages |
|---|---|
| Debian 12+ / Ubuntu 22.04+ | `cmake qt6-base-dev qt6-tools-dev qt6-tools-dev-tools qt6-l10n-tools qt6-svg-dev libqt6sql6-sqlite libarchive-dev libyaml-cpp-dev icoutils` |
| Fedora | `cmake qt6-qtbase-devel qt6-qttools-devel qt6-qtsvg-devel libarchive-devel yaml-cpp-devel icoutils` |
| Arch Linux | `cmake qt6-base qt6-tools qt6-svg libarchive yaml-cpp icoutils` |
| openSUSE | `cmake qt6-base-devel qt6-tools-devel qt6-svg-devel libarchive-devel yaml-cpp-devel icoutils` |

## Optional dependencies

- fuseiso
- icoutils
- winetricks, cabextract, unzip, 7z (dependency installation)
- vulkan-tools, mesa-utils (graphics diagnostics)

## Wine manager features

Q4Wine-Plus adds a GUI-free backend (`src/backend`), the `q4wine-ctl` command
line tool and new dialogs, while keeping all existing Q4Wine functionality.
See [docs/MODERNIZATION.md](docs/MODERNIZATION.md) for the design.

| Feature | GUI | Command line |
|---|---|---|
| Download, verify, install and remove Wine builds (Kron4ek, Soda, Caffe, GE-Proton, ...) from the Bottles components repository; installed builds become Q4Wine Wine versions | Prefixes tab > *Manage Wine runners*, Tools > *Wine runners* | `q4wine-ctl runner available\|install\|remove\|list` |
| Extra runner repositories in the Bottles format, e.g. your own Wine builds published from GitHub; listed next to the Bottles builds | Runners dialog (own group per repository) | `q4wine-ctl repo add\|remove\|list` |
| Install winetricks dependencies unattended, with progress and log | Prefixes tab > *Dependencies* | `q4wine-ctl deps list\|install\|installed` |
| Enable, switch and disable DXVK / VKD3D-Proton per prefix (original DLLs restored) | Prefixes tab > *DXVK / VKD3D* | `q4wine-ctl component ...` |
| Prefix snapshots (tar.zst), atomic restore | Prefixes tab > *Snapshots* | `q4wine-ctl snapshot ...` |
| Installation recipes (YAML, see [recipes/README.md](recipes/README.md)) | Prefixes tab > *Install from recipe* | `q4wine-ctl recipe list\|show\|check\|run` |
| System and prefix health checks, debug runs with WINEDEBUG presets, Wine log analysis (missing DLLs -> winetricks verbs) | Tools > *System diagnostics*, Prefixes tab > *Diagnostics* | `q4wine-ctl doctor system\|prefix\|run\|analyze` |

Data locations: runners and components in `~/.local/share/q4wine/{runners,components}`,
snapshots in `~/.local/share/q4wine/snapshots`, your own recipes in
`~/.local/share/q4wine/recipes`, downloads in `~/.cache/q4wine/downloads`.

Run the tests with `ctest` in the build directory. `test_winetool` uses a real
Wine build when one is installed; set `Q4WINE_TEST_NETWORK=1` to also install
the 7-Zip recipe end to end.

## Installation

1. `$ tar -xvzf q4wine-x.xxx-rx.tar.gz`
2. `$ cd q4wine`
3. `$ mkdir build`
4. `$ cd build`
5. `$ cmake -DCMAKE_INSTALL_PREFIX=/usr ..`

## Build options:

By default, q4wine will install all files into these directories:

```
    CMAKE_INSTALL_PREFIX      : /usr/local
    DESKTOP_ENTRY_PATH        : /usr/local/share/applications
    PIXMAPS_ENTRY_PATH        : /usr/local/share/pixmaps
    MANPAGE_ENTRY_PATH        : /usr/local/share/man
    LIBS_ENTRY_PATH           : /usr/local/lib/q4wine   (for x86    systems)
    LIBS_ENTRY_PATH           : /usr/local/lib64/q4wine (for x86_64 systems)

    By default, q4wine will build and install all translations:

    LINGUAS                   : "af;cs;de;en;es;fa;fr;he;it;ja;pl;pt_BR;ru;uk;zh_TW"

    Optional build flags:     : Default | Possible


    DEBUG                     : OFF | ON
    RELEASE                   : ON  | OFF
    WITH_SYSTEM_SINGLEAPP     : ON  | OFF
    WITH_ICOUTILS             : ON  | OFF
    WITH_WINEAPPDB            : OFF | ON
    USE_BZIP2                 : OFF | ON
    USE_GZIP                  : OFF | ON
    WITH_DBUS                 : ON  | OFF

    DEBUG                     : If ON, then q4wine will send debug messages to STDOUT.
                             : Use it for development or bug reportint purposes;
    RELEASE                   : If OFF, then force q4wine to use APP_BUILD as CMAKE_INSTALL_PREFIX.
                             : Use it for development purposes;
    WITH_ICOUTILS             : If ON, then build q4wine with icoutils support;
    WITH_SYSTEM_SINGLEAPP     : If ON, then use system SingleApplication library instead building one;
    WITH_WINEAPPDB            : If ON, then build q4wine with Wine AppDB browser support (OBSOLETE);
    USE_BZIP2                 : Use bzip2 to compress man pages;
    USE_GZIP                  : Use gzip to compress man pages;
    WITH_DBUS                 : If ON, then build q4wine with QtDBus notification support;
```

6. `$ make`
7. `$ make install`
8. `$ q4wine`
9. Enjoy :)

## Post-install

> **NOTE**: 
These instructions may be outdated, so please see the latest version of this howto here: https://q4wine.brezblock.org.ua/documentation/en_us/02-post-installation.html

If you plan to use `kdesu`, `gksu` or `xdg-su`, then you may wish to add the following lines to `/etc/sudoers` (using `visudo`). This will allow one to run `/sbin/losetup`, which is used for building the mounted `.iso` menu lists without prompting for root password.

```
#---------- Cut here -------------------------
Cmnd_Alias Q4WINE_COMMS=/sbin/losetup
User_Alias Q4WINE_USERS=%games,%users

Q4WINE_USERS ALL=(ALL) NOPASSWD: Q4WINE_COMMS
#---------- End of Cut -----------------------
```

## Uninstall

To uninstall q4wine, run the following command from within q4wine's build root:

```bash
xargs rm < install_manifest.txt
```

You may wish to remove Desktop menu structure as well:

```bash
$HOME/.local/share/applications/q4wine
```

Use kbuildsycoca or kbuildsycoca6 (for KDE) to refresh application menu.


## Known Issues:

### Non-standard directories

If you have installed q4wine in a non-standard directory,
and you get the following error message: "error while loading shared libraries: libq4wine-core.so",
then you need to override LD_LIBRARY_PATH variable.

```bash
LD_LIBRARY_PATH={$path_to_q4wine_prefix}/lib/ q4wine
```

### q4wine prevents user from running winecfg from KRunner even after uninstalling:

You may wish to remove Desktop menu structure as well:

```bash
$HOME/.local/share/applications/q4wine
```

Use kbuildsycoca or kbuildsycoca6 (for KDE) to refresh application menu.

## Changelog

See [ChangeLog](./Changelog.md) file for details
