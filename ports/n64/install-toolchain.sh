#!/usr/bin/env bash
# Installs what the N64 build needs into one folder, which the Makefile takes as N64_INST: libdragon's prebuilt MIPS
# toolchain (GCC 16) and libdragon itself, each pinned. Linux x86-64 only; nothing is installed outside the folder.
#
#   ports/n64/install-toolchain.sh FOLDER
set -euo pipefail

# libdragon's preview branch.
LIBDRAGON_COMMIT=39d0d6096130836a65710da6730290701d060272
# libdragon's prebuilt toolchain, V16.2.0-34909605681. The release is libdragon's continuous one, whose files are replaced
# as libdragon updates its toolchain: when they are, this checksum no longer matches, and the new file's (checked
# against libdragon's release) goes here.
TOOLCHAIN_URL=https://github.com/DragonMinded/libdragon/releases/download/toolchain-continuous-prerelease/gcc-toolchain-mips64-x86_64.deb
TOOLCHAIN_SHA256=fac8e6572493a66468b7d45df41b042f90b1a630ec96aa218bd5fb1f320a0a4d

if [[ $# -ne 1 ]]; then
  echo "usage: $0 FOLDER" >&2
  exit 2
fi
prefix=$(realpath -m "$1")
if [[ -x $prefix/bin/mips64-elf-g++ && -f $prefix/mips64-elf/lib/libdragon.a && -f $prefix/.libdragon-commit
      && $(cat "$prefix/.libdragon-commit") == "$LIBDRAGON_COMMIT" ]]; then
  echo "The toolchain and libdragon $LIBDRAGON_COMMIT are already in $prefix"
  exit 0
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

curl --fail --location --retry 3 --silent --show-error -o "$work/toolchain.deb" "$TOOLCHAIN_URL"
found=$(sha256sum "$work/toolchain.deb" | cut -d ' ' -f 1)
if [[ $found != "$TOOLCHAIN_SHA256" ]]; then
  cat >&2 <<EOF
::error::The N64 toolchain that was downloaded is not the pinned one, so nothing was installed.
  from:   $TOOLCHAIN_URL
  pinned: $TOOLCHAIN_SHA256
  found:  $found
libdragon replaces this file when it updates its toolchain. Compare the SHA-256 found with the one GitHub shows for the
file at https://github.com/DragonMinded/libdragon/releases/tag/toolchain-continuous-prerelease . If they are the same,
put it in TOOLCHAIN_SHA256 in ports/n64/install-toolchain.sh, with the version that "dpkg-deb -f" gives in the comment
above it, and check that the ROMs still build and run. If they differ, don't use the file.
EOF
  exit 1
fi
dpkg-deb -x "$work/toolchain.deb" "$work/root"
mkdir -p "$prefix"
cp -a "$work/root/opt/libdragon/." "$prefix/"

git init --quiet "$work/libdragon"
git -C "$work/libdragon" fetch --quiet --depth 1 https://github.com/DragonMinded/libdragon.git "$LIBDRAGON_COMMIT"
git -C "$work/libdragon" checkout --quiet --detach FETCH_HEAD
export N64_INST=$prefix
jobs=$(getconf _NPROCESSORS_ONLN)
make -C "$work/libdragon" -j"$jobs" install
make -C "$work/libdragon" -j"$jobs" tools-install
echo "$LIBDRAGON_COMMIT" > "$prefix/.libdragon-commit"
echo "Installed the toolchain and libdragon $LIBDRAGON_COMMIT in $prefix"
