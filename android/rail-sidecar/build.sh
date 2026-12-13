#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# The SDK and JDK are the only build dependencies. Keep the signing identity outside the tree.
set -euo pipefail
umask 077
cd "$(dirname "$0")"
sdk=${ANDROID_HOME:-${ANDROID_SDK_ROOT:?Set ANDROID_HOME}}
tools="$sdk/build-tools/36.0.0"
lib="$sdk/platforms/android-36/android.jar"
key=${SIDECAR_KEY_DIR:-"${XDG_DATA_HOME:-$HOME/.local/share}/rail-sidecar"}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
mkdir -p "$out"/{gen,classes,dex} "$key" build
"$tools/aapt2" compile --dir res -o "$out/resources.zip"
"$tools/aapt2" link -I "$lib" --manifest AndroidManifest.xml --java "$out/gen" \
    -o "$out/base.apk" "$out/resources.zip"
javac --release 11 -encoding UTF-8 -classpath "$lib" -d "$out/classes" \
    "$out"/gen/org/railbadge/sidecar/R.java src/org/railbadge/sidecar/*.java
jar cf "$out/input.jar" -C "$out/classes" .
"$tools/d8" --release --min-api 34 --lib "$lib" --output "$out/dex" "$out/input.jar"
jar uf "$out/base.apk" -C "$out/dex" classes.dex
"$tools/zipalign" -f 4 "$out/base.apk" "$out/aligned.apk"
if [[ ! -e "$key/signer.p12" ]]; then
    [[ -s "$key/pass" ]] || openssl rand -hex 32 > "$key/pass"
    keytool -genkeypair -keystore "$key/signer.p12" -storetype PKCS12 -storepass:file "$key/pass" \
        -alias rail -dname 'CN=Rail Sidecar' -keyalg RSA -keysize 3072 -validity 10000
fi
"$tools/apksigner" sign --ks "$key/signer.p12" --ks-pass "file:$key/pass" \
    --out "$out/rail-sidecar.apk" "$out/aligned.apk"
"$tools/apksigner" verify --verbose --print-certs "$out/rail-sidecar.apk"
cp "$out/rail-sidecar.apk" build/rail-sidecar.apk
sha256sum build/rail-sidecar.apk
