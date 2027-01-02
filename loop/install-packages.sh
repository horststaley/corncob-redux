#!/usr/bin/env bash
# Installs in an image what .github/scripts/install-linux-dependencies.sh does, and the packages named as arguments, from
# Ubuntu's archive as it was at $UBUNTU_SNAPSHOT and the Ubuntu Toolchain PPA as it was at $PPA_SNAPSHOT, so that a
# rebuild gets the same packages. apt checks each against its archive's signed index. For loop/Containerfile, as root.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
export DEBIAN_FRONTEND=noninteractive
# The workspace's proxy is not there while an image is built.
unset HTTPS_PROXY HTTP_PROXY https_proxy http_proxy

rm -rf /etc/apt/sources.list /etc/apt/sources.list.d/* /var/lib/apt/lists/*
cat > /etc/apt/sources.list.d/ubuntu-snapshot.sources << EOF
Types: deb
URIs: https://snapshot.ubuntu.com/ubuntu/$UBUNTU_SNAPSHOT
Suites: noble noble-updates noble-security
Components: main universe
Signed-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg
EOF
# It waits out about five minutes without an archive.
printf '%s\n' 'Acquire::Retries "14";' 'Acquire::https::Timeout "5";' > /etc/apt/apt.conf.d/80-snapshots

# A plain Ubuntu has no certificates to check the archive's https with. Until they are installed the archive's signature
# alone is checked, which is what vouches for a package in any case.
unverified=()
if [[ ! -e /etc/ssl/certs/ca-certificates.crt ]]; then
  unverified=(-o Acquire::https::Verify-Peer=false -o Acquire::https::Verify-Host=false)
fi
apt-get "${unverified[@]}" update --error-on=any
apt-get "${unverified[@]}" install -y --no-install-recommends ca-certificates gpg

TOOLCHAIN_PPA="https://snapshot.ppa.launchpadcontent.net/ubuntu-toolchain-r/test/ubuntu/$PPA_SNAPSHOT/" \
  "$here/../.github/scripts/install-linux-dependencies.sh" "$@"
apt-get clean
rm -rf /var/lib/apt/lists/*
