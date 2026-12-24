#!/usr/bin/env bash
# Archives the app unsigned, so that no signing certificate is needed or made, for xcodebuild -exportArchive to sign, and
# checks the archive: the app's bundle identifier and build number, no signature, and a dSYM that matches the app.
#
#   ports/ios/archive.sh BUILD_DIRECTORY NEW_ARCHIVE BUNDLE_ID BUILD_NUMBER
#
# BUILD_DIRECTORY is configured for iphoneos without a team. Derived data goes beside the archive.
set -euo pipefail

build=${1:?the build directory}
archive=${2:?the .xcarchive to make}
bundle=${3:?the bundle identifier the app must have}
number=${4:?the build number the app must have}
app="$archive/Products/Applications/Corncob.app"

fail() {
  echo "::error::$1"
  exit 1
}

uuid() {
  dwarfdump --uuid "$1" | cut -d' ' -f2
}

xcodebuild -project "$build/corncob.xcodeproj" -scheme corncob_ios -configuration Release -sdk iphoneos -destination 'generic/platform=iOS' \
  -derivedDataPath "$(dirname "$archive")/DerivedData" -archivePath "$archive" CODE_SIGNING_ALLOWED=NO -quiet archive

[[ -d $app ]] || fail "The archive holds no Corncob.app"
# The archive's own Info.plist, not the app's, which may name a receiver.
plutil -p "$archive/Info.plist"
[[ $(plutil -extract CFBundleIdentifier raw "$app/Info.plist") == "$bundle" ]] || fail "The archived app's bundle identifier is not $bundle"
[[ $(plutil -extract CFBundleVersion raw "$app/Info.plist") == "$number" ]] || fail "The archived app's build number is not $number"
! codesign -d "$app" 2> /dev/null || fail "The archived app is signed"

# Xcode archives only the dSYMs in its own products folder, and CMake has the app built in another.
wanted=$(uuid "$app/Corncob")
mkdir -p "$archive/dSYMs"
while IFS= read -r dsym; do
  [[ ! -d $archive/dSYMs/Corncob.app.dSYM && $(uuid "$dsym") == "$wanted" ]] || continue
  ditto "$dsym" "$archive/dSYMs/Corncob.app.dSYM"
done < <(find "$build" -type d -name Corncob.app.dSYM -prune)
if [[ -d $archive/dSYMs/Corncob.app.dSYM && $(uuid "$archive/dSYMs/Corncob.app.dSYM") == "$wanted" ]]; then
  echo "The archive's dSYM matches the app: $wanted"
else
  echo "::warning::The archive holds no dSYM that matches the app, so App Store Connect gets no symbols"
fi
