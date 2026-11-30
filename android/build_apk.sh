#!/usr/bin/env bash
set -euo pipefail

# Packages zen-revival-android-arm64.apk using Android SDK build-tools (aapt2, d8, zipalign, apksigner).
# Required environment variables (with sensible defaults):
#   ANDROID_SDK_ROOT   - Path to Android SDK (with platforms/android-* and build-tools/*)
#   ANDROID_NDK_HOME   - Path to Android NDK (for llvm-strip)
#   SDL2_SRC           - Path to SDL2 source tree (contains android-project/app/src/main/java)
#   SDL2_LIB           - Path to arm64-v8a libSDL2.so
#   MAIN_LIB           - Path to arm64-v8a libmain.so
#   OUT_APK            - Output APK path (default: build-android-arm64/zen-revival-android-arm64.apk)

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
SDK="${ANDROID_SDK_ROOT:-$HOME/Android/Sdk}"
NDK="${ANDROID_NDK_HOME:-$HOME/android-deps/android-ndk-r26d}"
SDL2_SRC="${SDL2_SRC:-$HOME/android-deps/SDL2-2.30.11}"
SDL2_LIB="${SDL2_LIB:-$HOME/sdl2-build-android-arm64/libSDL2.so}"
MAIN_LIB="${MAIN_LIB:-$ROOT_DIR/build-android-arm64/libmain.so}"
OUT_APK="${OUT_APK:-$ROOT_DIR/build-android-arm64/zen-revival-android-arm64.apk}"

BUILD_TOOLS="$(ls -d "$SDK"/build-tools/* 2>/dev/null | sort -V | tail -n 1)"
PLATFORM_JAR="$(ls "$SDK"/platforms/android-*/android.jar 2>/dev/null | sort -V | tail -n 1)"

if [ -z "$BUILD_TOOLS" ] || [ -z "$PLATFORM_JAR" ]; then
    echo "ERROR: Could not find build-tools or android.jar under $SDK" >&2
    exit 1
fi

WORK="$ROOT_DIR/build-android-arm64/apk_stage"
rm -rf "$WORK"
mkdir -p "$WORK/res_flat" "$WORK/gen" "$WORK/obj" "$WORK/dex" "$WORK/apk/lib/arm64-v8a"

echo "[1/6] Compiling Android resources..."
"$BUILD_TOOLS/aapt2" compile --dir "$ROOT_DIR/android/res" -o "$WORK/res_flat/res.zip"
"$BUILD_TOOLS/aapt2" link \
    -I "$PLATFORM_JAR" \
    --manifest "$ROOT_DIR/android/AndroidManifest.xml" \
    --java "$WORK/gen" \
    -o "$WORK/base.apk" \
    "$WORK/res_flat/res.zip"

echo "[2/6] Compiling SDL2 + ZenRevivalActivity Java sources..."
SDL_JAVA_DIR="$SDL2_SRC/android-project/app/src/main/java"
find "$SDL_JAVA_DIR" "$ROOT_DIR/android/java" "$WORK/gen" -name "*.java" | sed 's/^/"/;s/$/"/' > "$WORK/sources.txt"
javac -encoding UTF-8 --release 11 -classpath "$PLATFORM_JAR" -d "$WORK/obj" @"$WORK/sources.txt"

echo "[3/6] Converting bytecode to DEX..."
(cd "$WORK/obj" && jar cf "$WORK/classes.jar" .)
"$BUILD_TOOLS/d8" --min-api 24 --lib "$PLATFORM_JAR" --output "$WORK/dex" "$WORK/classes.jar"

echo "[4/6] Stripping & bundling arm64-v8a native libraries..."
STRIP="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
cp "$SDL2_LIB" "$WORK/apk/lib/arm64-v8a/libSDL2.so"
cp "$MAIN_LIB" "$WORK/apk/lib/arm64-v8a/libmain.so"
if [ -x "$STRIP" ]; then
    "$STRIP" --strip-unneeded "$WORK/apk/lib/arm64-v8a/libSDL2.so" "$WORK/apk/lib/arm64-v8a/libmain.so"
fi

echo "[5/6] Assembling & aligning APK..."
cp "$WORK/base.apk" "$WORK/unaligned.apk"
cp "$WORK/dex/classes.dex" "$WORK/apk/classes.dex"
python3 - "$WORK/unaligned.apk" "$WORK/apk" <<'PY'
import os, sys, zipfile
apk_path, stage_dir = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(apk_path, "a") as z:
    for root, _, files in os.walk(stage_dir):
        for fn in files:
            full = os.path.join(root, fn)
            arc = os.path.relpath(full, stage_dir).replace("\\", "/")
            # Store .so uncompressed for Android direct mmap / fast startup
            comp = zipfile.ZIP_STORED if arc.endswith(".so") else zipfile.ZIP_DEFLATED
            z.write(full, arc, compress_type=comp)
PY

"$BUILD_TOOLS/zipalign" -f -p 4 "$WORK/unaligned.apk" "$WORK/aligned.apk"

echo "[6/6] Signing APK..."
KEYSTORE="${ANDROID_KEYSTORE:-$WORK/debug.keystore}"
if [ ! -f "$KEYSTORE" ]; then
    keytool -genkeypair -v -keystore "$KEYSTORE" -storepass android -keypass android \
        -alias zenrevival -keyalg RSA -keysize 2048 -validity 10000 \
        -dname "CN=Zenonia Revival,O=zen-revival,C=US" >/dev/null 2>&1
fi
"$BUILD_TOOLS/apksigner" sign \
    --ks "$KEYSTORE" \
    --ks-pass pass:"${ANDROID_KEYSTORE_PASS:-android}" \
    --key-pass pass:"${ANDROID_KEY_PASS:-android}" \
    --out "$OUT_APK" \
    "$WORK/aligned.apk"

ls -lh "$OUT_APK"
echo "DONE: $OUT_APK"
