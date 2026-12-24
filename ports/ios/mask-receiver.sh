#!/usr/bin/env bash
# Has GitHub hide a receiver's address in a job's log from here on, as *** wherever it appears: the whole address, which
# GitHub hides by itself where it is a secret, and its parts, which it doesn't: the host with its port, the host, and
# the host's domain. Nothing for an empty address.
#
#   ports/ios/mask-receiver.sh ADDRESS
set -euo pipefail

address=${1?the address, or nothing}
[[ -n $address ]] || exit 0
authority=${address#*://}
authority=${authority%%/*}
host=${authority%%:*}
for part in "$address" "$authority" "$host" "${host#*.}"; do
  [[ -z $part ]] || echo "::add-mask::$part"
done
