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

## Debian package

`packaging/build-deb.sh <tarball> [out-dir]` repackages the portable tarball as
`q4wine-plus_<version>_amd64.deb`: the bundle in `/opt/q4wine-plus`, the
commands linked into `/usr/bin`, menu entry, icons and man pages in
`/usr/share`. It conflicts with and replaces the distribution's `q4wine`.
`Depends` lists the system libraries the bundle links to (`objdump -p` on
`bin/`, `lib/` and `plugins/`, minus the bundled ones); update it when the
bundle changes.

`.github/workflows/deb.yml` builds the package from a release's tarball,
installs and starts it on Ubuntu 22.04/24.04 and Debian 12/13, then adds it to
the release. Tag builds call it; to package an existing release, run it by
hand: `gh workflow run deb.yml -f tag=plus-<version>`.
