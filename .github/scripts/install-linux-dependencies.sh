#!/usr/bin/env bash
# Installs what every Linux build of the game needs, GCC 16 among it from the Ubuntu Toolchain PPA, and the packages named
# as arguments, and makes GCC 16 the job's compiler. loop/Containerfile uses it too: as root, outside a job, and with
# TOOLCHAIN_PPA naming a dated snapshot of the PPA.
set -euo pipefail

build_packages=(g++-16 ninja-build libgl-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev
  libwayland-dev libxkbcommon-dev wayland-protocols)
ppa=${TOOLCHAIN_PPA:-https://ppa.launchpadcontent.net/ubuntu-toolchain-r/test/ubuntu/}

# An image being built has root and no sudo.
as_root=(sudo)
if ((EUID == 0)); then
  as_root=()
fi

here="$(cd "$(dirname "$0")" && pwd)"

# The PPA's signing key is kept here, so that no key server is asked for it.
key="$here/../keys/ubuntu-toolchain-r-test.asc"
fingerprint=C8EC952E2A0E1FBDC5090F6A2C277A0A352154E5
found="$(gpg --show-keys --with-colons "$key" | awk -F: '$1 == "fpr" {print $10}')"
if [[ "$found" != "$fingerprint" ]]; then
  echo "::error::$key should hold the key $fingerprint alone, but holds: $found" >&2
  exit 1
fi
"${as_root[@]}" install -D -m 644 "$key" /etc/apt/keyrings/ubuntu-toolchain-r-test.asc
codename="$(. /etc/os-release && echo "$VERSION_CODENAME")"
"${as_root[@]}" tee /etc/apt/sources.list.d/ubuntu-toolchain-r-test.sources > /dev/null << EOF
Types: deb
URIs: $ppa
Suites: $codename
Components: main
Signed-By: /etc/apt/keyrings/ubuntu-toolchain-r-test.asc
EOF

# Nothing is installed from the runner image's Microsoft source, so a refusal from it should not fail the update.
mapfile -t microsoft < <(grep -l packages.microsoft.com /etc/apt/sources.list.d/* 2> /dev/null || true)
if ((${#microsoft[@]})); then
  "${as_root[@]}" rm "${microsoft[@]}"
fi

"$here/retry.sh" "${as_root[@]}" apt-get -o Acquire::Retries=3 update -qq
"$here/retry.sh" "${as_root[@]}" apt-get -o Acquire::Retries=3 install -y --no-install-recommends "${build_packages[@]}" "$@"
if [[ -n ${GITHUB_ENV:-} ]]; then
  echo CC=gcc-16 >> "$GITHUB_ENV"
  echo CXX=g++-16 >> "$GITHUB_ENV"
fi
