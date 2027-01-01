#!/bin/sh
# build.sh OUT.apk: the app, with the Android SDK's own tools and nothing else.
# ANDROID_HOME has platforms/android-35 and build-tools/35.0.0. KEYSTORE (default: one made in
# ~/.config/ez2port-card) signs it: an update must have the same key as the app it replaces.
set -e
out=$(realpath -m "${1:?build.sh OUT.apk}"); cd "$(dirname "$0")"
t=$(mktemp -d); trap 'rm -r "$t"' EXIT; mkdir "$t/test" "$t/gen" "$t/classes" "$t/dex"
javac -d "$t/test" src/ez2port/card/Card.java src/ez2port/card/Cabinet.java src/ez2port/card/Kept.java test/CardTest.java; java -cp "$t/test" ez2port.card.CardTest
b="${ANDROID_HOME:?the Android SDK}/build-tools/35.0.0"; jar="$ANDROID_HOME/platforms/android-35/android.jar"
key=${KEYSTORE:-$HOME/.config/ez2port-card/card.keystore}
if [ ! -f "$key" ]; then
    mkdir -p "$(dirname "$key")"
    keytool -genkeypair -keystore "$key" -storepass ez2port -alias card -keyalg RSA -keysize 2048 -validity 20000 -dname CN=EZ2PORT
    chmod 600 "$key"
fi
"$b/aapt2" compile --dir res -o "$t/res.zip"
"$b/aapt2" link -o "$t/app.apk" -I "$jar" --manifest AndroidManifest.xml --java "$t/gen" --min-sdk-version 24 --target-sdk-version 35 -A assets --version-code 7 --version-name 7 "$t/res.zip"
javac -Xlint:all,-options --release 11 -cp "$jar" -d "$t/classes" $(find src "$t/gen" -name '*.java')
"$b/d8" --release --min-api 24 --lib "$jar" --output "$t/dex" $(find "$t/classes" -name '*.class')
(cd "$t/dex" && python3 -c "import zipfile; zipfile.ZipFile('$t/app.apk', 'a', zipfile.ZIP_DEFLATED).write('classes.dex')")
"$b/zipalign" -f 4 "$t/app.apk" "$t/aligned.apk"
"$b/apksigner" sign --ks "$key" --ks-pass pass:ez2port --out "$out" "$t/aligned.apk"
"$b/apksigner" verify "$out"; rm -f "$out.idsig"; echo "$out"
