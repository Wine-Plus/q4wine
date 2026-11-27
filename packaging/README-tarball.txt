Q4Wine (Wine-Plus edition) - portable build
============================================

A Qt GUI and command-line tool to manage Wine prefixes, Wine runners
(including Wine-Plus), winetricks dependencies, DXVK/VKD3D, snapshots,
installation recipes and diagnostics.

Run it
------
  ./q4wine                  start the GUI from this folder
  ./bin/q4wine-ctl --help   the command-line tool

Add it to the menu and the command line
---------------------------------------
  ./install.sh              for you only (no root)
  sudo ./install.sh --system   for all users
  ./install.sh --uninstall  remove it again

The menu entry points into this folder, so keep it where it is (or run
install.sh again after moving it).

Requirements
------------
  - x86_64 Linux with glibc 2.36 or newer (Debian 12, Ubuntu 22.04 and newer)
  - X11 or XWayland
  - Wine is not included: use your distribution's Wine, or download a runner
    in Q4Wine (Prefixes > Manage Wine runners), e.g. Wine-Plus:
      bin/q4wine-ctl repo add https://raw.githubusercontent.com/Wine-Plus/wine/repo/
  - winetricks for installing dependencies (optional)

Everything Q4Wine needs (Qt and a few libraries) is in lib/ and plugins/;
nothing is installed outside this folder unless you run install.sh. Settings
and prefixes are shared with any other Q4Wine on the same account
(~/.config/q4wine, ~/.local/share/q4wine).

Source and issues: https://github.com/Wine-Plus/q4wine
This edition is developed with AI assistance and is not affiliated with
the original Q4Wine project or with WineHQ. License: GPL-3.0-or-later (COPYING).
