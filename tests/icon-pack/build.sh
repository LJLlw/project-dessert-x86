#!/bin/sh
# Build the test icon pack into build/testpack.apk (throwaway key; needs the Android SDK and a JDK, like updater-app/build.sh).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); B=$HERE/../../build; SDK=${ANDROID_HOME:-$HOME/Android/Sdk}; BT=$(ls -d "$SDK"/build-tools/* | sort -V | tail -n 1)
mkdir -p "$B"; "$BT/aapt2" compile --dir "$HERE/res" -o "$B/testpack.zip"
"$BT/aapt2" link -I "$SDK/platforms/android-36/android.jar" --manifest "$HERE/AndroidManifest.xml" --min-sdk-version 30 --target-sdk-version 35 \
  --version-code "${VERSION_CODE:-1}" -o "$B/testpack.raw.apk" "$B/testpack.zip"
"$BT/zipalign" -f 4 "$B/testpack.raw.apk" "$B/testpack.apk"
KS=$B/testpack.p12; [ -f "$KS" ] || keytool -genkeypair -keystore "$KS" -storetype PKCS12 -storepass dessert86-test -alias t -keyalg RSA -validity 10000 -dname "CN=test" 2>/dev/null
"$BT/apksigner" sign --ks "$KS" --ks-pass pass:dessert86-test --out "$B/testpack.apk" "$B/testpack.apk"
ls -l "$B/testpack.apk"
