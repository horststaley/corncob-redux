#!/usr/bin/env bash
# Builds the Android app from the game's own sources, for phones and tablets (arm64-v8a) and for the emulator (x86_64):
#
#   ports/android/build-apk.sh BUILD_FOLDER [BUILD_NUMBER]
#
# which leaves Corncob.apk in the folder, a test build signed with a debug key, and in symbols/ each library with the
# names a crash's calls are told by, and in tests/ the program that emulator-test.py's pictures are drawn by. It needs
# CMake, Ninja, a JDK, Android's SDK, at ANDROID_HOME, with a platform and build tools from version 36 on, and its NDK, at
# ANDROID_NDK_HOME or in the SDK. It installs none of them, and accepts nobody's licence. See README.md here.
set -euo pipefail

build=${1:?the folder to build in}
number=${2:-1}
[[ $number =~ ^[1-9][0-9]*$ ]] || { echo "The build number is a whole number from 1 on, not $number" >&2; exit 2; }
port=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$port/../.." && pwd)
mkdir -p "$build"
build=$(cd "$build" && pwd)

fail() {
  echo "$1" >&2
  exit 1
}
# The newest of a folder's versions, or nothing if there is no such folder.
newest() {
  { find "$1" -mindepth 1 -maxdepth 1 -name "$2" 2> /dev/null || true; } | sort -V | tail -n 1
}

sdk=${ANDROID_HOME:-${ANDROID_SDK_ROOT:-}}
[[ -n $sdk && -d $sdk ]] || fail "ANDROID_HOME names no Android SDK"
ndk=${ANDROID_NDK_HOME:-$(newest "$sdk/ndk" '*')}
[[ -n $ndk && -f $ndk/build/cmake/android.toolchain.cmake ]] || fail "There is no Android NDK at ANDROID_NDK_HOME or in the SDK"
tools=$(newest "$sdk/build-tools" '[0-9]*')
[[ -n $tools && $(basename "$tools" | cut -d. -f1) -ge 36 ]] || fail "The Android SDK has no build tools from version 36 on"
platform=$sdk/platforms/android-36
[[ -f $platform/android.jar ]] || fail "The Android SDK has no platform android-36"
strip=$(newest "$ndk/toolchains/llvm/prebuilt" '*')/bin/llvm-strip
echo "with $(grep -m 1 '^Pkg.Revision' "$ndk/source.properties" | tr -d ' ' | sed 's/.*=/NDK /'), build tools $(basename "$tools") and $(cmake --version | head -n 1)"

oldest=30  # Android 11: the least that std::format and the insets this app reads need.
target=35
version=$(sed -nE 's/^project\(corncob VERSION ([0-9.]+).*/\1/p' "$root/CMakeLists.txt")
[[ -n $version ]] || fail "CMakeLists.txt names no version"

# Everything but the libraries, made anew.
package=$build/package
rm -rf "$package"
mkdir -p "$package/res/drawable-nodpi" "$package/classes" "$package/apk"

for abi in arm64-v8a x86_64; do
  cmake -S "$root" -B "$build/$abi" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" -DANDROID_ABI="$abi" \
    -DANDROID_PLATFORM="android-$oldest" -DANDROID_STL=c++_static
  cmake --build "$build/$abi" --target corncob_android
  library=$build/$abi/ports/android/libcorncob.so
  mkdir -p "$build/symbols/$abi" "$package/apk/lib/$abi"
  cp "$library" "$build/symbols/$abi/libcorncob.so"
  "$strip" --strip-unneeded -o "$package/apk/lib/$abi/libcorncob.so" "$library"
done
# Not in the app: fixed scenes drawn by its GPU renderer, for the emulator to draw from adb's shell.
cmake --build "$build/x86_64" --target corncob_gpu_pictures
mkdir -p "$build/tests"
"$strip" --strip-unneeded -o "$build/tests/gpu_pictures" "$build/x86_64/ports/android/corncob_gpu_pictures"

cp "$root/assets/icon/corncob-icon-ios-1024.png" "$package/res/drawable-nodpi/icon_picture.png"
"$tools/aapt2" compile --dir "$port/res" -o "$package/resources.zip"
"$tools/aapt2" compile --dir "$package/res" -o "$package/icon.zip"
# A debuggable app, whose files adb can read and which can be started with options, as the test does.
"$tools/aapt2" link -I "$platform/android.jar" --manifest "$port/AndroidManifest.xml" --min-sdk-version "$oldest" --target-sdk-version "$target" --version-code "$number" \
  --version-name "$version" --debug-mode -o "$package/unsigned.apk" "$package/resources.zip" "$package/icon.zip"

find "$port/java" -name '*.java' -print0 | xargs -0 javac -Xlint:all,-options,-deprecation -Werror -source 17 -target 17 -classpath "$platform/android.jar" -d "$package/classes"
# javac can't tell a call that the oldest Android doesn't have yet, on which the app would end there; Android's own lint can.
lint=$sdk/cmdline-tools/latest/bin/lint
if [[ -x $lint ]]; then
  mkdir "$package/lint"
  sed "s|^  <uses-feature android:glEsVersion|  <uses-sdk android:minSdkVersion=\"$oldest\" android:targetSdkVersion=\"$target\" />\n&|" "$port/AndroidManifest.xml" > "$package/lint/AndroidManifest.xml"
  grep -q '<uses-sdk ' "$package/lint/AndroidManifest.xml" || fail "AndroidManifest.xml has no place for the versions"
  "$lint" --quiet --exitcode --check NewApi --sdk-home "$sdk" --compile-sdk-version 36 --sources "$port/java" --resources "$port/res" --classpath "$package/classes" "$package/lint"
else
  echo "WARNING: not checked for calls that Android $oldest doesn't have, as the SDK has no command-line tools" >&2
fi
find "$package/classes" -name '*.class' -print0 | xargs -0 "$tools/d8" --release --min-api "$oldest" --lib "$platform/android.jar" --output "$package/apk"

# The libraries as they are, for Android to use from within the APK without a copy, each at a 16 KB page's start.
(cd "$package/apk" && zip -q "$package/unsigned.apk" classes.dex && zip -q -0 -r "$package/unsigned.apk" lib)
"$tools/zipalign" -f -P 16 4 "$package/unsigned.apk" "$package/aligned.apk"

# A debug key is no secret, and says nothing of who built the app: made here where there is none, and never kept in the
# repository. Android updates an app only with one signed by the same key.
key=${ANDROID_USER_HOME:-$HOME/.android}/debug.keystore
if [[ ! -f $key ]]; then
  mkdir -p "$(dirname "$key")"
  keytool -genkeypair -keystore "$key" -storetype PKCS12 -storepass android -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Android Debug,O=Android,C=US"
fi
"$tools/apksigner" sign --ks "$key" --ks-pass pass:android --ks-key-alias androiddebugkey --min-sdk-version "$oldest" --out "$build/Corncob.apk" "$package/aligned.apk"

# What was made, looked at again.
"$tools/apksigner" verify --min-sdk-version "$oldest" "$build/Corncob.apk"
"$tools/zipalign" -c -P 16 4 "$build/Corncob.apk"
about=$("$tools/aapt2" dump badging "$build/Corncob.apk")
grep -E '^(package|minSdkVersion|targetSdkVersion|native-code|application-label:)' <<< "$about"
if grep '^uses-permission' <<< "$about"; then fail "The app asks for a permission, and it is to ask for none"; fi
for abi in arm64-v8a x86_64; do grep -q "native-code:.*'$abi'" <<< "$about" || fail "The app has no library for $abi"; done
ls -l "$build/Corncob.apk"
