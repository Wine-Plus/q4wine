#!/bin/sh
#
# Repackages the portable tarball as a .deb for Debian and Ubuntu.
#
#   packaging/build-deb.sh q4wine-plus-<version>-linux-x86_64.tar.gz [outdir]
#
# The bundle goes to /opt/q4wine-plus unchanged (Qt included), with the
# commands linked into /usr/bin and the menu entry, icons and man pages in
# /usr/share. Works wherever the portable build does (glibc 2.35 or newer).
# Replaces the distribution's q4wine package, which uses the same commands
# and settings.
#
set -eu

TARBALL=$(realpath "$1")
OUT=$(realpath "${2:-.}")
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

tar -C "$WORK" -xzf "$TARBALL"
SRC=$(ls -d "$WORK"/*/)
VERSION=$(cat "$SRC/VERSION")
# Test builds are <version>-<commits>-g<hash>: as <version>+<commits>.g<hash> they
# install over <version> and are replaced by the next release
VERSION=$(echo "$VERSION" | sed -E 's/^([0-9.]+)-([0-9]+)-g([0-9a-f]+)$/\1+\2.g\3/')
PKG=q4wine-plus
ROOT=$WORK/root
OPT=$ROOT/opt/$PKG

mkdir -p "$ROOT/opt" "$ROOT/usr/bin" "$ROOT/usr/share/doc/$PKG" "$ROOT/DEBIAN"
cp -a "$SRC" "$OPT"
# Bundles up to 2.0.1 lack RUNPATH on the copied system libraries (fixed in
# deploy-linux.sh); give them $ORIGIN so they find each other.
for f in "$OPT"/lib/*.so*; do
  [ -f "$f" ] && [ ! -L "$f" ] || continue
  [ -n "$(patchelf --print-rpath "$f")" ] || patchelf --set-rpath '$ORIGIN' "$f"
done
# install.sh is for the tarball; the package does its job
rm -f "$OPT/install.sh" "$OPT/q4wine"
for c in q4wine q4wine-ctl q4wine-cli; do ln -s "/opt/$PKG/bin/$c" "$ROOT/usr/bin/$c"; done
for d in applications metainfo man; do
  [ -d "$OPT/share/$d" ] && cp -a "$OPT/share/$d" "$ROOT/usr/share/"
done
# only hicolor: other icon theme folders belong to their theme packages
mkdir -p "$ROOT/usr/share/icons"
cp -a "$OPT/share/icons/hicolor" "$ROOT/usr/share/icons/"
gzip -9n "$ROOT"/usr/share/man/man1/*.1
cp "$OPT/COPYING" "$ROOT/usr/share/doc/$PKG/copyright"

# Libraries the bundle takes from the system (see objdump -p); names valid on
# Debian 12/13 and Ubuntu 22.04/24.04 (t64 variants for the 2024 transition).
DEPENDS="libc6 (>= 2.35), libbz2-1.0, libdbus-1-3, libegl1, libfontconfig1, libfreetype6,
 libgl1, libglx0, libopengl0, libglib2.0-0t64 | libglib2.0-0, libgssapi-krb5-2, liblzma5,
 libx11-6, libx11-xcb1, libxcb1, libxcb-glx0, libxcb-randr0, libxcb-render0, libxcb-shape0,
 libxcb-shm0, libxcb-sync1, libxcb-xfixes0, libxcb-xkb1, zlib1g, libzstd1"
SIZE=$(du -sk --exclude=DEBIAN "$ROOT" | cut -f1)

cat > "$ROOT/DEBIAN/control" <<EOF
Package: $PKG
Version: $VERSION
Architecture: amd64
Maintainer: Wine-Plus <3890945+DavidXanatos@users.noreply.github.com>
Installed-Size: $SIZE
Depends: $(echo "$DEPENDS" | tr -d '\n')
Recommends: winetricks, cabextract, unzip, icoutils, zstd, xterm | x-terminal-emulator
Suggests: fuseiso, vulkan-tools, mesa-utils
Conflicts: q4wine
Replaces: q4wine
Provides: q4wine
Section: otherosfs
Priority: optional
Homepage: https://github.com/Wine-Plus/q4wine
Description: Wine prefix, runner and program manager
 Q4Wine-Plus is a Qt GUI and command line tool (q4wine-ctl) for managing
 Wine prefixes, Wine builds and the Windows programs run with them: program
 launchers, Wine runner downloads, winetricks, DXVK/VKD3D-Proton, prefix
 snapshots, installation recipes and diagnostics.
 .
 No Wine package is needed: on first start Q4Wine-Plus offers to download
 Wine-Plus, a Wine build with fixes for programs that don't run on upstream
 Wine. Existing Q4Wine settings and prefixes keep working.
EOF

cat > "$ROOT/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = configure ]; then
  command -v update-desktop-database > /dev/null 2>&1 && update-desktop-database -q /usr/share/applications || true
  command -v gtk-update-icon-cache > /dev/null 2>&1 && gtk-update-icon-cache -q -t /usr/share/icons/hicolor || true
fi
exit 0
EOF
sed 's/= configure/= remove/' "$ROOT/DEBIAN/postinst" > "$ROOT/DEBIAN/postrm"
chmod 755 "$ROOT/DEBIAN/postinst" "$ROOT/DEBIAN/postrm"

mkdir -p "$OUT"
DEB=$OUT/${PKG}_${VERSION}_amd64.deb
dpkg-deb --root-owner-group --build -Zxz "$ROOT" "$DEB" > /dev/null
echo "$DEB"
