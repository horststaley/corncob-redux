#!/usr/bin/env bash
# Looks for a receiver's address, any name in a tailnet but the documents' receiver.example.ts.net, in everything this run
# of the iOS workflow has made public so far, in all its attempts: the logs of its finished jobs, and its artifacts, the
# apps inside them unpacked. What can't be read is a failure, but for the log of a job cancelled partway, which GitHub may
# not keep: that is one on a push alone, whose TestFlight job has the real address. MADE_UP=true says that the simulator
# app's job succeeded, so that a log must show the made-up address that receiver-address-checks.sh built in, masked.
#
#   GH_TOKEN=... GITHUB_REPOSITORY=... GITHUB_RUN_ID=... GITHUB_EVENT_NAME=... MADE_UP=... \
#     ports/ios/receiver-address-search.sh NEW_DIRECTORY
set -euo pipefail

found=${1:?a folder to make for what is found}
: "${MADE_UP:?true or false}"
mkdir "$found" "$found/logs" "$found/artifacts"
run="repos/$GITHUB_REPOSITORY/actions/runs/$GITHUB_RUN_ID"

# A log holds colours, which newer versions of gh write only when told to.
as_is=()
[[ $(gh api --help) != *--allow-escape-sequences* ]] || as_is=(--allow-escape-sequences)
# The jobs that ran at all: one cancelled while it waited for a runner has no log.
jobs=$(gh api --paginate "$run/jobs?filter=all&per_page=100" \
  --jq '.jobs[] | select(.status == "completed" and .conclusion != "skipped" and (.steps | length) > 0) | "\(.id) \(.conclusion)"')
while read -r job conclusion; do
  [[ -n $job ]] || continue
  # A job's log can come a little after its end.
  for try in 1 2 3 4 5 6; do
    if problem=$(gh api "${as_is[@]}" "repos/$GITHUB_REPOSITORY/actions/jobs/$job/logs" 2>&1 > "$found/logs/$job.txt" < /dev/null) && [[ -s $found/logs/$job.txt ]]; then break; fi
    if (( try == 6 )); then
      # Without the rest of an address it may name, which signs for the log.
      problem=${problem%%\?*}
      if [[ $conclusion == cancelled && $GITHUB_EVENT_NAME != push ]]; then
        echo "::warning::The log of the cancelled job $job could not be read: $problem"
        break
      fi
      echo "::error::The log of job $job could not be read: $problem"
      exit 1
    fi
    sleep 10
  done
done <<< "$jobs"

# Each by its number, as an earlier attempt's can have the same name.
artifacts=$(gh api --paginate "$run/artifacts?per_page=100" --jq '.artifacts[] | select(.expired | not) | .id')
for artifact in $artifacts; do
  gh api "repos/$GITHUB_REPOSITORY/actions/artifacts/$artifact/zip" > "$found/artifacts/$artifact.zip"
  unzip -q "$found/artifacts/$artifact.zip" -d "$found/artifacts/$artifact"
done
find "$found/artifacts" -mindepth 2 \( -name '*.zip' -o -name '*.ipa' \) -print0 | while IFS= read -r -d '' packed; do
  unzip -q "$packed" -d "$packed.unpacked"
done
ls "$found/logs" "$found/artifacts"

python3 -I - "$found" "$MADE_UP" <<'PYTHON'
import pathlib, re, sys
found = pathlib.Path(sys.argv[1])
# As text, and as a binary property list or a string in the app may hold it, in UTF-16.
name = re.compile(rb"[a-z0-9-]+(?:\.[a-z0-9-]+)*\.ts\.net", re.IGNORECASE)
files = [path for path in found.rglob("*") if path.is_file()]
naming = []
for path in files:
    held = path.read_bytes()
    if any(match.lower() != b"receiver.example.ts.net" for text in (held, held.replace(b"\0", b"")) for match in name.findall(text)):
        naming.append(path)
# The file alone, not what it holds.
for path in naming:
    print(f"::error::{path.relative_to(found)} names a host in a tailnet")
apps = [path for path in files if path.name == "Info.plist" and path.parent.name == "Corncob.app"]
if not apps:
    print("::error::No app was found in the artifacts")
masked = [path for path in found.glob("logs/*.txt") if b"built in, and this log has it as ***" in path.read_bytes()]
unmasked = sys.argv[2] != "false" and not masked
if unmasked:
    print("::error::No log shows the made-up address masked")
print(f"{len(files)} files looked through, {len(apps)} apps and {len(masked)} logs of a build with a made-up address among them")
sys.exit(bool(naming) or not apps or unmasked)
PYTHON
