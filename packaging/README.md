# Portable build

`packaging/build-portable.sh` produces `q4wine-plus-<version>-linux-x86_64.tar.gz`:
one folder that runs wherever it is unpacked, with no installation.

```
q4wine-plus-<version>-linux-x86_64/
  q4wine              -> bin/q4wine (start the GUI)
  install.sh          adds a menu entry and ~/.local/bin links (optional)
  bin/                q4wine, q4wine-helper, q4wine-cli, q4wine-ctl, qt.conf
  lib/                libq4wine-core.so, Qt, ICU, libstdc++, xcb-util ...
  plugins/            Qt plugins (xcb, sqlite, image formats, tls ...)
  share/q4wine/       themes, translations, recipes
```

It is an ordinary installation prefix made relocatable:

- Binaries and libraries find each other through `RUNPATH $ORIGIN/../lib`
  (`-DQ4WINE_PORTABLE=ON`). Qt's own libraries and plugins use `$ORIGIN` and
  `$ORIGIN/../../lib`, which resolve because `lib/` and `plugins/` are siblings
  exactly as in a Qt installation; `bin/qt.conf` points Qt at them.
- Q4Wine resolves its prefix at runtime (`src/appprefix.h.in`): the parent of
  the directory the binary is in, when `share/q4wine` is there. So the helper,
  themes, translations and recipes are found wherever the folder is.
- libarchive and yaml-cpp are built statically (`packaging/build-deps.sh`,
  pinned versions and SHA-256). zlib, xz, zstd and bzip2 stay dynamic (base
  system, stable SONAMEs).
- `packaging/deploy-linux.sh` (adapted from TaskExplorer) copies Qt, its
  plugins and the libraries Qt 6 needs but many distributions don't install.
  glibc, X11/OpenGL, D-Bus, fontconfig/freetype and OpenSSL are deliberately
  the system's.

## Building

```sh
packaging/build-portable.sh ~/Qt/6.8.3/gcc_64 [out-dir]
```

Needs an official Qt build (the Qt online installer or
[aqtinstall](https://github.com/miurahr/aqtinstall)), CMake, Ninja, a C++
compiler and the zlib, xz, zstd and bzip2 development packages.

## glibc

The tarball needs the glibc of the machine it was **built** on (copying newer
libraries in can only raise that, never lower it). GitHub CI builds on Ubuntu
22.04 and fails if the result needs more than glibc 2.36 (Debian 12), so
releases run on Debian 12, Ubuntu 22.04, Fedora 36, openSUSE Tumbleweed and
newer. A local build on a newer distribution only runs on that or newer —
fine for testing.

## Releases

`.github/workflows/portable.yml` builds on every push to `plus` (artifact) and
attaches the tarball to a GitHub release for tags `plus-*`.
