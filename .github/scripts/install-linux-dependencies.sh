#!/usr/bin/env bash
# Installs the packages named as arguments, GCC 16 among them from the Ubuntu Toolchain PPA, and makes GCC 16 the job's compiler.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"

# The PPA's signing key is kept here, so that no key server is asked for it.
key="$here/../keys/ubuntu-toolchain-r-test.asc"
fingerprint=C8EC952E2A0E1FBDC5090F6A2C277A0A352154E5
found="$(gpg --show-keys --with-colons "$key" | awk -F: '$1 == "fpr" {print $10}')"
if [[ "$found" != "$fingerprint" ]]; then
  echo "::error::$key should hold the key $fingerprint alone, but holds: $found" >&2
  exit 1
fi
sudo install -D -m 644 "$key" /etc/apt/keyrings/ubuntu-toolchain-r-test.asc
codename="$(. /etc/os-release && echo "$VERSION_CODENAME")"
sudo tee /etc/apt/sources.list.d/ubuntu-toolchain-r-test.sources > /dev/null << EOF
Types: deb
URIs: https://ppa.launchpadcontent.net/ubuntu-toolchain-r/test/ubuntu/
Suites: $codename
Components: main
Signed-By: /etc/apt/keyrings/ubuntu-toolchain-r-test.asc
EOF

# Nothing is installed from the runner image's Microsoft source, so a refusal from it should not fail the update.
mapfile -t microsoft < <(grep -l packages.microsoft.com /etc/apt/sources.list.d/* 2> /dev/null || true)
if ((${#microsoft[@]})); then
  sudo rm "${microsoft[@]}"
fi

"$here/retry.sh" sudo apt-get -o Acquire::Retries=3 update -qq
"$here/retry.sh" sudo apt-get -o Acquire::Retries=3 install -y --no-install-recommends "$@"
echo CC=gcc-16 >> "$GITHUB_ENV"
echo CXX=g++-16 >> "$GITHUB_ENV"
