#!/bin/bash
#
# Builds the portable Q4Wine tarball: one folder with the binaries, Qt and
# everything else they need, which runs wherever it is unpacked.
#
# Usage: packaging/build-portable.sh <qt-prefix> [out-dir]
#
#   qt-prefix   the gcc_64 directory of an official Qt build, e.g.
#               ~/Qt/6.8.3/gcc_64 (the same Qt GitHub CI uses)
#   out-dir     default: ../q4wine-portable next to the source tree
#
# The glibc the result needs is the build host's (see packaging/README.md):
# CI builds on Ubuntu 22.04 so the tarball also runs on Debian 12 and other
# older distributions. A local build is fine for testing.
#
# Environment: NAME (archive name), JOBS.
#
set -euo pipefail

SRC=$(cd "$(dirname "$0")/.." && pwd)
QT=$(cd "${1:?usage: build-portable.sh <qt-prefix> [out-dir]}" && pwd)
OUT=${2:-$(dirname "$SRC")/q4wine-portable}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
JOBS=${JOBS:-$(nproc)}
ARCH=$(uname -m)

[ -x "$QT/bin/qmake" ] || [ -d "$QT/lib/cmake/Qt6" ] || {
  echo "build-portable: $QT is not a Qt installation" >&2; exit 1; }

# <Q4Wine version>-<commits on top of it>-g<commit>, e.g. 1.4.2-20-g4039eed.
# Counted from the upstream release tag when the clone has it, otherwise
# from the commit that set APP_VERSION.
base=$(sed -n 's/^SET(APP_VERSION "\(.*\)")/\1/p' "$SRC/src/CMakeLists.txt")
if [ "$(git -C "$SRC" describe --tags --exact-match --match "plus-$base" 2>/dev/null)" = "plus-$base" ]; then
  version=$base        # a release build: plain version
elif tag=$(git -C "$SRC" describe --tags --abbrev=0 --match "v$base" 2>/dev/null); then
  version=$(git -C "$SRC" describe --tags --match "$tag" | sed 's/^v//')
else
  since=$(git -C "$SRC" log -1 --format=%H -S"SET(APP_VERSION \"$base\")" -- src/CMakeLists.txt 2>/dev/null)
  count=$(git -C "$SRC" rev-list --count "${since:+$since..}HEAD" 2>/dev/null || echo 0)
  version="$base-$count-g$(git -C "$SRC" rev-parse --short HEAD 2>/dev/null || echo unknown)"
fi
NAME=${NAME:-q4wine-plus-$version-linux-$ARCH}
BUNDLE=$OUT/$NAME
DEPS=$OUT/deps
BUILD=$OUT/build

echo "== static dependencies"
bash "$SRC/packaging/build-deps.sh" "$DEPS"

echo "== configure (Qt $QT)"
export PKG_CONFIG_PATH=$DEPS/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}
cmake -S "$SRC" -B "$BUILD" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DRELEASE=ON -DQ4WINE_PORTABLE=ON -DBUILD_TESTING=OFF \
  -DCMAKE_INSTALL_PREFIX=/opt/q4wine-plus \
  -DCMAKE_PREFIX_PATH="$QT;$DEPS" \
  -DLibArchive_LIBRARY="$DEPS/lib/libarchive.a" -DLibArchive_INCLUDE_DIR="$DEPS/include" \
  > "$OUT/configure.log" || { tail -30 "$OUT/configure.log" >&2; exit 1; }

echo "== build"
cmake --build "$BUILD" -j"$JOBS" > "$OUT/build.log" || { tail -40 "$OUT/build.log" >&2; exit 1; }

echo "== install into $BUNDLE"
rm -rf "$OUT/stage" "$BUNDLE" "$OUT/$NAME.tar.gz"
DESTDIR=$OUT/stage cmake --install "$BUILD" > "$OUT/install.log"
mv "$OUT/stage/opt/q4wine-plus" "$BUNDLE"
rm -rf "$OUT/stage"

echo "== bundle Qt"
bash "$SRC/packaging/deploy-linux.sh" "$BUNDLE" "$QT"

cp "$SRC/packaging/install.sh" "$BUNDLE/install.sh"
chmod 755 "$BUNDLE/install.sh"
cp "$SRC/packaging/README-tarball.txt" "$BUNDLE/README.txt"
cp "$SRC/COPYING" "$BUNDLE/COPYING" 2>/dev/null || cp "$SRC/LICENSE" "$BUNDLE/COPYING"
ln -sf bin/q4wine "$BUNDLE/q4wine"
echo "$version" > "$BUNDLE/VERSION"

echo "== verify the bundle resolves against itself"
fail=0
for bin in "$BUNDLE"/bin/q4wine "$BUNDLE"/bin/q4wine-helper "$BUNDLE"/bin/q4wine-cli "$BUNDLE"/bin/q4wine-ctl; do
  out=$(env -u LD_LIBRARY_PATH ldd "$bin")
  if echo "$out" | grep -q "not found"; then
    echo "build-portable: $(basename "$bin") has unresolved libraries:" >&2
    echo "$out" | grep "not found" >&2; fail=1
  fi
  if echo "$out" | grep -E "libQt6|libq4wine-core" | grep -qv "$BUNDLE/"; then
    echo "build-portable: $(basename "$bin") resolves Qt or libq4wine-core outside the bundle:" >&2
    echo "$out" | grep -E "libQt6|libq4wine-core" | grep -v "$BUNDLE/" >&2; fail=1
  fi
done
[ $fail = 0 ] || exit 1

floor=$(for f in "$BUNDLE"/bin/q4wine* "$BUNDLE"/lib/*.so* "$BUNDLE"/plugins/*/*.so; do
          [ -f "$f" ] && objdump -T "$f" 2>/dev/null | grep -o 'GLIBC_[0-9.]*'
        done | sed 's/GLIBC_//' | sort -uV | tail -1)
echo "$floor" > "$OUT/glibc-floor"

echo "== package"
tar -C "$OUT" -czf "$OUT/$NAME.tar.gz" "$NAME"
ls -lh "$OUT/$NAME.tar.gz"
echo "build-portable: $NAME needs glibc $floor"
