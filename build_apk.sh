#!/bin/bash
# Build APK for Artillery game from Termux
# No Gradle, no NDK, no aapt — pure manual build
set -e

PROJECT_DIR="$HOME/artillery-game"
SDL_DIR="$PROJECT_DIR/extern/SDL"
SDL_BUILD="$PROJECT_DIR/build-sdl"
BUILD_DIR="$PROJECT_DIR/build-apk"
ANDROID_JAR="$HOME/android-sdk/platforms/android-35/android.jar"
BUILD_TOOLS="$HOME/android-sdk/build-tools/34.0.0"
SDL_JAVA="$SDL_DIR/android-project/app/src/main/java"
JDK17=/data/data/com.termux/files/usr/lib/jvm/java-17-openjdk

cd "$PROJECT_DIR"

rm -rf "$BUILD_DIR"
mkdir -p "$BUILD_DIR"/{classes,dex,lib/arm64-v8a,apk}

echo "=== Step 1: Native libraries ==="

cp "$SDL_BUILD/libSDL3.so" "$BUILD_DIR/lib/arm64-v8a/"

clang++ -shared -fPIC -O2 \
    -I"$PROJECT_DIR/src" \
    -I"$PROJECT_DIR/extern/libraries/src" \
    -I"$SDL_DIR/include" \
    -I"$SDL_BUILD/include" \
    -I"$SDL_BUILD/include-config-release" \
    -L"$SDL_BUILD" \
    -o "$BUILD_DIR/lib/arm64-v8a/libmain.so" \
    "$PROJECT_DIR/src/game_android.cpp" \
    -lSDL3 -lm -llog \
    -Wl,-rpath,'$ORIGIN'

echo "   libmain.so + libSDL3.so built"

echo "=== Step 2: Java → classes ==="

find "$SDL_JAVA" -name "*.java" > "$BUILD_DIR/java_sources.txt"

$JDK17/bin/javac \
    -source 8 -target 8 \
    -classpath "$ANDROID_JAR" \
    -d "$BUILD_DIR/classes" \
    -Xlint:none \
    @"$BUILD_DIR/java_sources.txt" 2>&1

echo "   $(find "$BUILD_DIR/classes" -name '*.class' | wc -l) classes"

echo "=== Step 3: classes → DEX ==="

find "$BUILD_DIR/classes" -name "*.class" \
    | grep -v "HIDDeviceBLESteam" \
    > "$BUILD_DIR/class_files.txt"

java -cp "$BUILD_TOOLS/lib/d8.jar" com.android.tools.r8.D8 \
    --min-api 26 \
    --output "$BUILD_DIR/dex" \
    --lib "$ANDROID_JAR" \
    @"$BUILD_DIR/class_files.txt"

echo "   DEX created"

echo "=== Step 4: Binary manifest ==="

python3 "$PROJECT_DIR/tools/build_manifest.py" "$BUILD_DIR/apk/AndroidManifest.xml"

echo "=== Step 5: Assemble APK ==="

cp "$BUILD_DIR/dex/classes.dex" "$BUILD_DIR/apk/"
cp -r "$BUILD_DIR/lib" "$BUILD_DIR/apk/"

cd "$BUILD_DIR/apk"
zip -r "$BUILD_DIR/artillery-unsigned.apk" \
    AndroidManifest.xml classes.dex lib/

echo "   APK assembled"

echo "=== Step 6: Sign ==="

KEYSTORE="$PROJECT_DIR/debug.keystore"
if [ ! -f "$KEYSTORE" ]; then
    keytool -genkeypair \
        -keystore "$KEYSTORE" \
        -storepass android -keypass android \
        -alias debug -keyalg RSA -keysize 2048 \
        -validity 10000 -dname "CN=Debug,O=Artillery,C=US"
    echo "   Generated debug keystore"
fi

apksigner sign \
    --ks "$KEYSTORE" \
    --ks-pass pass:android \
    --key-pass pass:android \
    --ks-key-alias debug \
    --out "$BUILD_DIR/artillery.apk" \
    "$BUILD_DIR/artillery-unsigned.apk"

echo "   Signed"

echo ""
echo "=== BUILD COMPLETE ==="
APK_SIZE=$(du -h "$BUILD_DIR/artillery.apk" | cut -f1)
echo "APK: $BUILD_DIR/artillery.apk ($APK_SIZE)"
echo ""
echo "Install: pm install $BUILD_DIR/artillery.apk"
