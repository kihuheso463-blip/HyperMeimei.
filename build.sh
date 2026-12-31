#!/usr/bin/env bash
# HyperMiemie v1.0 构建（主题三选项+液态玻璃）（HyperChanger AGPL-3.0 精简二改）
# NDK clang 编原生库 + javac/d8/aapt2 手动打包，限内存。
set -euo pipefail
export JAVA_HOME="${JAVA_HOME:-$HOME/workspace/tools/jdk17}"
ANDROID_HOME="${ANDROID_HOME:-$HOME/workspace/tools/android-sdk}"
NDK="${NDK:-$HOME/workspace/tools/android-ndk-r27c}"
BT="$ANDROID_HOME/build-tools/34.0.0"
ANDROID_JAR="$ANDROID_HOME/platforms/android-34/android.jar"
KEYSTORE="${KEYSTORE:-$HOME/workspace/miemie-xsmooth-build/miemie.keystore}"
SRC_DIR="$(cd "$(dirname "$0")" && pwd)"
OUT_DIR="$(dirname "$SRC_DIR")"
BUILD_DIR="$(mktemp -d /tmp/miemie-tilt-build.XXXXXX)"
trap 'rm -rf "$BUILD_DIR"' EXIT
export JAVA_TOOL_OPTIONS="-Xmx256m"
export PATH="$JAVA_HOME/bin:$PATH"

CLANG="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android35-clang++"
echo "== native lib =="
mkdir -p "$BUILD_DIR/lib/arm64-v8a"
# v0.5.0 ROOT CAUSE FIX: manual clang++ defaults to libc++_shared.so, which
# was NOT packaged in the APK -> LSPosed dlopen of libhyperchanger_folder.so in the
# launcher process fails, native_init never runs, status file never updates
# (user screenshot showed the stale 2026-12-11 upstream status). Static STL.
"$CLANG" -std=c++20 -O2 -fvisibility=hidden -fPIC -shared -static-libstdc++ \
    -Wall -Wextra -Wno-unused-parameter \
    -I"$SRC_DIR/cpp" \
    "$SRC_DIR/cpp/folder_entry.cpp" \
    "$SRC_DIR/cpp/targets/home/home_compatibility_probe.cpp" \
    "$SRC_DIR/cpp/targets/home/dock_native_reveal.cpp" \
    "$SRC_DIR/cpp/targets/home/dock_reveal_capture_arm64.S" \
    "$SRC_DIR/cpp/targets/home/widgets/widget_capabilities.cpp" \
    "$SRC_DIR/cpp/targets/home/widgets/widget_support_arm64.S" \
    "$SRC_DIR/cpp/targets/home/folder_spacing.cpp" \
    "$SRC_DIR/cpp/targets/home/folder_spacing_arm64.S" \
    "$SRC_DIR/cpp/targets/home/folder_blur_arm64.S" \
    "$SRC_DIR/cpp/targets/home/home_appearance_arm64.S" \
    "$SRC_DIR/cpp/targets/home/shortcut_nomask_arm64.S" \
    "$SRC_DIR/cpp/targets/home/shortcut_icon_arm64.S" \
    "$SRC_DIR/cpp/targets/home/app_nomask_arm64.S" \
    "$SRC_DIR/cpp/targets/home/night_icon_arm64.S" \
    "$SRC_DIR/cpp/targets/home/home_launch_tilt.cpp" \
    -o "$BUILD_DIR/lib/arm64-v8a/libhyperchanger_folder.so" \
    -landroid -llog -ldl -Wl,-z,max-page-size=16384
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-unneeded "$BUILD_DIR/lib/arm64-v8a/libhyperchanger_folder.so"
ls -lh "$BUILD_DIR/lib/arm64-v8a/libhyperchanger_folder.so"
READELF="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf"
"$READELF" -d "$BUILD_DIR/lib/arm64-v8a/libhyperchanger_folder.so" | grep NEEDED
if "$READELF" -d "$BUILD_DIR/lib/arm64-v8a/libhyperchanger_folder.so" | grep -q 'libc++_shared'; then
    echo "FATAL: still depends on unpackaged libc++_shared.so" >&2; exit 1
fi
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm" -D "$BUILD_DIR/lib/arm64-v8a/libhyperchanger_folder.so" | grep ' T native_init'

echo "== java =="
mkdir -p "$BUILD_DIR/classes" "$BUILD_DIR/dex"
# libxposed API stub is compile-only (framework supplies real class); exclude from dex.
mkdir -p "$BUILD_DIR/stub-classes"
find "$SRC_DIR/stubs" -name '*.java' > "$BUILD_DIR/stub-sources.txt"
"$JAVA_HOME/bin/javac" -encoding UTF-8 -source 8 -target 8 \
    -d "$BUILD_DIR/stub-classes" @"$BUILD_DIR/stub-sources.txt"
find "$SRC_DIR/java" -name '*.java' > "$BUILD_DIR/sources.txt"
"$JAVA_HOME/bin/javac" -encoding UTF-8 -source 8 -target 8 \
    -classpath "$ANDROID_JAR:$BUILD_DIR/stub-classes" -d "$BUILD_DIR/classes" @"$BUILD_DIR/sources.txt"
(cd "$BUILD_DIR/classes" && zip -qr "$BUILD_DIR/classes.jar" .)
"$BT/d8" --release --min-api 35 --lib "$ANDROID_JAR" \
    --output "$BUILD_DIR/dex" "$BUILD_DIR/classes.jar"

echo "== package =="
"$BT/aapt2" compile --dir "$SRC_DIR/res" -o "$BUILD_DIR/compiled_res.zip"
"$BT/aapt2" link -I "$ANDROID_JAR" \
    --manifest "$SRC_DIR/AndroidManifest.xml" \
    -o "$BUILD_DIR/unsigned.apk" "$BUILD_DIR/compiled_res.zip"
# v0.5.2 ROOT CAUSE FIX: LSPosed/Vector dlopens the native lib directly from
# the module APK (zygote). A DEFLATED .so cannot be dlopened from a zip, so
# native_init never ran and status stayed MISSING (v0.4.x/v0.5.0 manual zip).
# Upstream AGP packaging stores .so uncompressed + page-aligned
# (extractNativeLibs=false). Reproduce that: .so STORED, data offset aligned
# to 16384, META-INF/xposed/* STORED.
SRC_DIR="$SRC_DIR" BUILD_DIR="$BUILD_DIR" python3 - << 'PYEOF'
import os, struct, zipfile
src, build = os.environ["SRC_DIR"], os.environ["BUILD_DIR"]
entries = []  # (arcname, data, compress_type, align)
with zipfile.ZipFile(os.path.join(build, "unsigned.apk")) as z:
    for i in z.infolist():
        entries.append((i.filename, z.read(i.filename), i.compress_type, 4))
entries.append(("classes.dex", open(os.path.join(build, "dex/classes.dex"), "rb").read(),
                zipfile.ZIP_DEFLATED, 4))
entries.append(("lib/arm64-v8a/libhyperchanger_folder.so",
                open(os.path.join(build, "lib/arm64-v8a/libhyperchanger_folder.so"), "rb").read(),
                zipfile.ZIP_STORED, 16384))
for name in ("java_init.list", "native_init.list", "scope.list", "module.prop"):
    entries.append((f"META-INF/xposed/{name}",
                    open(os.path.join(src, "META-INF/xposed", name), "rb").read(),
                    zipfile.ZIP_STORED, 4))
out = os.path.join(build, "aligned.apk")
with zipfile.ZipFile(out, "w") as z:
    for arcname, data, ctype, align in entries:
        info = zipfile.ZipInfo(arcname, date_time=(2026, 12, 31, 0, 0, 0))
        info.compress_type = ctype
        info.external_attr = 0o100644 << 16
        if ctype == zipfile.ZIP_STORED:
            offset = z.fp.tell()
            base = offset + 30 + len(arcname.encode())
            pad = (-base) % align
            if 0 < pad < 4:
                pad += align
            if pad:
                info.extra = struct.pack("<HH", 0xD935, pad - 4) + b"\0" * (pad - 4)
        z.writestr(info, data)
with zipfile.ZipFile(out) as z:
    for i in z.infolist():
        data_off = i.header_offset + 30 + len(i.filename.encode()) + len(i.extra)
        print(i.filename, "compress", i.compress_type, "data_offset", data_off,
              "mod16384", data_off % 16384)
        if i.filename.endswith(".so"):
            assert i.compress_type == zipfile.ZIP_STORED, ".so must be STORED"
            assert data_off % 16384 == 0, ".so data offset must be 16K aligned"
PYEOF
"$BT/zipalign" -c -p -v 4 "$BUILD_DIR/aligned.apk" | tail -5
APK_OUT="$OUT_DIR/HyperMiemie-v1.0.apk"
"$BT/apksigner" sign --ks "$KEYSTORE" --ks-key-alias miemie \
    --ks-pass "pass:android" --key-pass "pass:android" \
    --out "$APK_OUT" "$BUILD_DIR/aligned.apk"
"$BT/apksigner" verify --verbose "$APK_OUT"
"$BT/aapt2" dump badging "$APK_OUT" | head -5
unzip -l "$APK_OUT"
python3 - "$APK_OUT" << 'PYEOF'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as z:
    names = z.namelist()
    for req in ("META-INF/xposed/java_init.list", "META-INF/xposed/native_init.list",
                "META-INF/xposed/scope.list", "META-INF/xposed/module.prop",
                "lib/arm64-v8a/libhyperchanger_folder.so"):
        assert req in names, f"missing {req}"
    i = z.getinfo("lib/arm64-v8a/libhyperchanger_folder.so")
    off = i.header_offset + 30 + len(i.filename.encode()) + len(i.extra)
    print("signed .so compress", i.compress_type, "data_offset", off, "mod16384", off % 16384)
    assert i.compress_type == zipfile.ZIP_STORED and off % 16384 == 0
PYEOF
sha256sum "$APK_OUT"
echo "DONE: $APK_OUT"
