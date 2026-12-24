#!/usr/bin/env bash
# Checks that a receiver's address given to the build, as the TestFlight job gives it, reaches the app and nothing else:
# it gives a made-up one to a build already made, which then makes its Info.plist again, and looks for it in all that the
# build printed. A wrong address must fail the build without being said. What this prints is then for
# receiver-address-search.sh to find masked in the job's public log.
#
#   ports/ios/receiver-address-checks.sh BUILD_DIRECTORY SDK
set -uo pipefail

build=${1:?the build directory}
sdk=${2:?iphonesimulator or iphoneos}
here=$(dirname "$0")
address=https://made-up-receiver.made-up-tailnet.ts.net:8147
output=$(mktemp) || exit 1
trap 'rm -f "$output"' EXIT

fail() {
  echo "::error::$1"
  exit 1
}

"$here/mask-receiver.sh" "$address" | tee "$output"
[[ $(grep -c '^::add-mask::.' "$output") == 4 && $(grep -vc '^::add-mask::' "$output") == 0 ]] || fail "The address's parts are not all masked, or are said"

{
  cmake -S . -B "$build" -DCORNCOB_IOS_RECEIVER="$address" && cmake --build "$build" --config Release --target corncob_ios -- -sdk "$sdk" -quiet
} > "$output" 2>&1
built=$?
cat "$output"
(( built == 0 )) || fail "The app could not be built with a receiver's address"
! grep -qi made-up "$output" || fail "The build prints the receiver's address"
app=$(find "$build" -type d -path "*/Release-$sdk/Corncob.app" -prune | head -n 1)
[[ $(plutil -extract CorncobSessionReceiver raw "$app/Info.plist") == "$address" ]] || fail "The app was not given the receiver's address"

for wrong in "${address/https/http}" "$address/session?key=1" "${address/8147/0}" "${address/8147/65536}" "https://made-up.example:8147" "made-up" "OFF"; do
  ! cmake -S . -B "$build" -DCORNCOB_IOS_RECEIVER="$wrong" > "$output" 2>&1 || fail "A wrong address builds"
  ! grep -qi made-up "$output" || fail "A wrong address is said"
done
echo "A made-up receiver's address was built in, and this log has it as $address"
