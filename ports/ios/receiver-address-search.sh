#!/usr/bin/env bash
# Looks for a receiver's address, any name in a tailnet but the documents' receiver.example.ts.net, in everything this run
# of the iOS workflow has made public so far: the logs of its finished jobs, and its artifacts, the apps inside them
# unpacked. The logs must show the made-up address that receiver-address-checks.sh built in, masked.
#
#   GH_TOKEN=... GITHUB_REPOSITORY=... GITHUB_RUN_ID=... GITHUB_RUN_ATTEMPT=... ports/ios/receiver-address-search.sh NEW_DIRECTORY
set -euo pipefail

found=${1:?a folder to make for what is found}
mkdir "$found" "$found/logs" "$found/artifacts"
jobs=$(gh api --paginate "repos/$GITHUB_REPOSITORY/actions/runs/$GITHUB_RUN_ID/attempts/$GITHUB_RUN_ATTEMPT/jobs?per_page=100" \
  --jq '.jobs[] | select(.status == "completed" and .conclusion != "skipped" and .conclusion != "cancelled") | .id')
for job in $jobs; do
  # A job's log can come a little after its end.
  for try in 1 2 3 4 5 6; do
    if gh api "repos/$GITHUB_REPOSITORY/actions/jobs/$job/logs" > "$found/logs/$job.txt" 2> /dev/null && [[ -s $found/logs/$job.txt ]]; then break; fi
    (( try < 6 )) || { echo "::error::The log of job $job could not be read"; exit 1; }
    sleep 10
  done
done
gh run download "$GITHUB_RUN_ID" --repo "$GITHUB_REPOSITORY" --dir "$found/artifacts"
find "$found/artifacts" \( -name '*.zip' -o -name '*.ipa' \) -exec unzip -q {} -d {}.unpacked \;
ls "$found/logs" "$found/artifacts"

python3 -I - "$found" <<'PYTHON'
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
if not masked:
    print("::error::No log shows the made-up address masked")
print(f"{len(files)} files looked through, {len(apps)} apps and {len(masked)} logs of a build with a made-up address among them")
sys.exit(bool(naming) or not apps or not masked)
PYTHON
