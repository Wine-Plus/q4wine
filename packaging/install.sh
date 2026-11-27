#!/bin/sh
#
# Adds this portable Q4Wine to the application menu and the command line.
#
#   ./install.sh               for you only (~/.local), no root needed
#   sudo ./install.sh --system for all users (/usr/local)
#   ./install.sh --uninstall   remove it again (add --system if installed so)
#
# Nothing is copied: the menu entry and commands point into this folder, so
# keep it where it is (or run install.sh again after moving it).
#
set -eu

DIR=$(cd "$(dirname "$0")" && pwd)
MODE=user
ACTION=install
for arg in "$@"; do
  case "$arg" in
    --system) MODE=system ;;
    --uninstall) ACTION=uninstall ;;
    -h|--help) sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "unknown option: $arg" >&2; exit 1 ;;
  esac
done

if [ "$MODE" = system ]; then
  DATA=/usr/local/share
  BINDIR=/usr/local/bin
else
  DATA=${XDG_DATA_HOME:-$HOME/.local/share}
  BINDIR=$HOME/.local/bin
fi
APPS=$DATA/applications
ICONS=$DATA/icons/hicolor/scalable/apps
DESKTOP=$APPS/q4wine-plus.desktop
COMMANDS="q4wine q4wine-ctl q4wine-cli"

refresh() {
  command -v update-desktop-database > /dev/null 2>&1 && update-desktop-database -q "$APPS" 2>/dev/null || true
  command -v gtk-update-icon-cache > /dev/null 2>&1 && gtk-update-icon-cache -q -t "$DATA/icons/hicolor" 2>/dev/null || true
}

if [ "$ACTION" = uninstall ]; then
  rm -f "$DESKTOP" "$ICONS/q4wine-plus.svg"
  for c in $COMMANDS; do
    # only remove our own links
    if [ -L "$BINDIR/$c" ] && readlink "$BINDIR/$c" | grep -q "/bin/$c\$"; then rm -f "$BINDIR/$c"; fi
  done
  refresh
  echo "Removed the Q4Wine menu entry and commands."
  exit 0
fi

mkdir -p "$APPS" "$ICONS" "$BINDIR"
cp "$DIR/share/icons/hicolor/scalable/apps/q4wine.svg" "$ICONS/q4wine-plus.svg" 2>/dev/null || true
cat > "$DESKTOP" <<EOF
[Desktop Entry]
Type=Application
Name=Q4Wine-Plus
GenericName=Wine manager
Comment=Manage Wine prefixes, runners and Windows programs
Exec="$DIR/bin/q4wine" %u
Icon=q4wine-plus
Terminal=false
Categories=Qt;System;Emulator;
Keywords=wine;windows;prefix;runner;
EOF
for c in $COMMANDS; do ln -sf "$DIR/bin/$c" "$BINDIR/$c"; done
refresh

echo "Q4Wine is in your application menu, and '$COMMANDS' are in $BINDIR."
case ":$PATH:" in
  *":$BINDIR:"*) ;;
  *) echo "Note: $BINDIR is not in your PATH; add it to use the commands from a terminal." ;;
esac
