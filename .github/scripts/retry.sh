#!/usr/bin/env bash
# Runs a command until it succeeds, five times at most, waiting longer after each failure.
set -uo pipefail

delays=(10 30 60 120)
for attempt in 1 2 3 4 5; do
  "$@" && exit 0
  status=$?
  if ((attempt == 5)); then
    echo "::error::Failed $attempt times: $*" >&2
    exit "$status"
  fi
  echo "::warning::Attempt $attempt of 5 failed with status $status; retrying in ${delays[attempt - 1]} s: $*" >&2
  sleep "${delays[attempt - 1]}"
done
