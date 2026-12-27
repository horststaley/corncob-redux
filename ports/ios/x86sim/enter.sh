#!/usr/bin/env bash
# The first process of the one container that has a network, the download from Apple's: as the container's root, it closes
# the ways to the machine and the networks around it, then gives up root for good. Any step that fails ends the container.
set -euo pipefail

# Private networks, a tailnet's addresses, link-local ones with a cloud's metadata, and podman's way to the machine's DNS.
for net in 10.0.0.0/8 172.16.0.0/12 192.168.0.0/16 100.64.0.0/10 169.254.0.0/16 10.0.2.3/32; do
  ip route add blackhole "$net"
done
if [[ -n $(ip -6 route show default) ]]; then
  echo "The container has an IPv6 route out, which nothing here closes." >&2
  exit 1
fi
exec setpriv --reuid sim --regid sim --init-groups --inh-caps=-all --bounding-set=-all --no-new-privs "$@"
