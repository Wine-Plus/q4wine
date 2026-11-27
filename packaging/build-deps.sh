#!/bin/bash
#
# Builds the two non-Qt libraries Q4Wine needs, statically, for the portable
# tarball: libarchive (snapshots, runner archives) and yaml-cpp (recipes).
#
# Usage: packaging/build-deps.sh <prefix>
#
# Why static, and why built here instead of bundling the distribution's .so:
#
#   libarchive on Ubuntu 22.04 links libxml2, which in turn pulls in that
#   distribution's ICU (a second ICU next to Qt's, ~35 MB), plus nettle, acl
#   and lz4. Built here it only needs what Q4Wine uses - zlib, xz, zstd and
#   bzip2 for archives and compression - and those four stay dynamic: they
#   are part of every distribution's base system with stable SONAMEs
#   (systemd itself links xz and zstd), so the system's copy is the right one.
#
#   yaml-cpp is plain C++ with no dependencies; static avoids depending on a
#   SONAME (libyaml-cpp.so.0.7 / 0.8 / 0.9) that differs between distributions.
#
# Sources are pinned by version and SHA-256 and built with -fPIC.
#
set -euo pipefail

PREFIX=$(mkdir -p "${1:?usage: build-deps.sh <prefix>}" && cd "$1" && pwd)
WORK=$PREFIX/src
JOBS=${JOBS:-$(nproc)}

LIBARCHIVE_VERSION=3.8.11
LIBARCHIVE_SHA256=a3dc0872b1b39da34dc18ef1b944f0f11ffd37425d70ae04be679279f1cf43d2
YAMLCPP_VERSION=0.9.0
YAMLCPP_SHA256=298593d9c440fd9034b8b193d96318b76d49bc97c6ceadb7b0836edf0b6d7539

fetch() {
  local url=$1 file=$2 sha=$3
  if [ ! -f "$WORK/$file" ]; then
    curl -fsSL -o "$WORK/$file.part" "$url"
    mv "$WORK/$file.part" "$WORK/$file"
  fi
  echo "$sha  $WORK/$file" | sha256sum -c --quiet - || {
    echo "build-deps: checksum mismatch for $file" >&2; rm -f "$WORK/$file"; exit 1; }
}

mkdir -p "$WORK"

if [ ! -f "$PREFIX/lib/libarchive.a" ]; then
  echo "== libarchive $LIBARCHIVE_VERSION"
  fetch "https://github.com/libarchive/libarchive/releases/download/v$LIBARCHIVE_VERSION/libarchive-$LIBARCHIVE_VERSION.tar.xz" \
        "libarchive-$LIBARCHIVE_VERSION.tar.xz" "$LIBARCHIVE_SHA256"
  rm -rf "$WORK/libarchive-$LIBARCHIVE_VERSION"
  tar -C "$WORK" -xf "$WORK/libarchive-$LIBARCHIVE_VERSION.tar.xz"
  cmake -S "$WORK/libarchive-$LIBARCHIVE_VERSION" -B "$WORK/build-libarchive" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DBUILD_SHARED_LIBS=OFF \
    -DENABLE_ZLIB=ON -DENABLE_LZMA=ON -DENABLE_ZSTD=ON -DENABLE_BZip2=ON \
    -DENABLE_LZ4=OFF -DENABLE_LIBB2=OFF -DENABLE_LZO=OFF \
    -DENABLE_LIBXML2=OFF -DENABLE_EXPAT=OFF -DENABLE_PCREPOSIX=OFF -DENABLE_PCRE2POSIX=OFF \
    -DENABLE_OPENSSL=OFF -DENABLE_MBEDTLS=OFF -DENABLE_NETTLE=OFF -DENABLE_CNG=OFF \
    -DENABLE_ACL=OFF -DENABLE_XATTR=OFF -DENABLE_ICONV=ON \
    -DENABLE_TAR=OFF -DENABLE_CPIO=OFF -DENABLE_CAT=OFF -DENABLE_UNZIP=OFF \
    -DENABLE_TEST=OFF -DENABLE_INSTALL=ON > "$WORK/libarchive-configure.log"
  cmake --build "$WORK/build-libarchive" -j"$JOBS" > "$WORK/libarchive-build.log"
  cmake --install "$WORK/build-libarchive" > /dev/null
  rm -f "$PREFIX"/lib/libarchive.so*
fi

if [ ! -f "$PREFIX/lib/libyaml-cpp.a" ]; then
  echo "== yaml-cpp $YAMLCPP_VERSION"
  fetch "https://github.com/jbeder/yaml-cpp/releases/download/yaml-cpp-$YAMLCPP_VERSION/yaml-cpp-yaml-cpp-$YAMLCPP_VERSION.tar.gz" \
        "yaml-cpp-$YAMLCPP_VERSION.tar.gz" "$YAMLCPP_SHA256"
  rm -rf "$WORK/yaml-cpp-$YAMLCPP_VERSION"
  mkdir -p "$WORK/yaml-cpp-$YAMLCPP_VERSION"
  tar -C "$WORK/yaml-cpp-$YAMLCPP_VERSION" -xf "$WORK/yaml-cpp-$YAMLCPP_VERSION.tar.gz"
  src=$WORK/yaml-cpp-$YAMLCPP_VERSION
  [ -f "$src/CMakeLists.txt" ] || src=$(dirname "$(find "$src" -maxdepth 2 -name CMakeLists.txt | head -1)")
  cmake -S "$src" -B "$WORK/build-yaml-cpp" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DBUILD_SHARED_LIBS=OFF -DYAML_BUILD_SHARED_LIBS=OFF \
    -DYAML_CPP_BUILD_TESTS=OFF -DYAML_CPP_BUILD_TOOLS=OFF -DYAML_CPP_BUILD_CONTRIB=OFF \
    > "$WORK/yaml-cpp-configure.log"
  cmake --build "$WORK/build-yaml-cpp" -j"$JOBS" > "$WORK/yaml-cpp-build.log"
  cmake --install "$WORK/build-yaml-cpp" > /dev/null
fi

echo "build-deps: static libarchive and yaml-cpp in $PREFIX"
